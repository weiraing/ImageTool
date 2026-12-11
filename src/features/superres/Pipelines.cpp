#include "features/superres/Pipelines.h"

#include "infer/OnnxSession.h"
#include "features/superres/SuperResImg.h"

#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QRect>
#include <QSet>
#include <QStringList>
#include <QThread>

#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <utility>

namespace superres {

namespace {

[[maybe_unused]] QImage planesToImage(const std::vector<Plane> &planes, int width, int height, bool bgr)
{
    QImage out(width, height, QImage::Format_RGB888);
    const int stride = out.bytesPerLine();
    for (int y = 0; y < height; ++y) {
        uchar *line = out.bits() + size_t(y) * stride;
        for (int x = 0; x < width; ++x) {
            for (int c = 0; c < 3; ++c) {
                const float v = planes[size_t(c)][size_t(y) * width + x];
                line[x * 3 + c] = uchar(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    }
    if (bgr)
        out.rgbSwap();
    return out;
}

QImage planesToImage255(const std::vector<Plane> &planes, int width, int height, bool bgr)
{
    QImage out(width, height, QImage::Format_RGB888);
    const int stride = out.bytesPerLine();
    for (int y = 0; y < height; ++y) {
        uchar *line = out.bits() + size_t(y) * stride;
        for (int x = 0; x < width; ++x) {
            for (int c = 0; c < 3; ++c) {
                const float v = planes[size_t(c)][size_t(y) * width + x];
                line[x * 3 + c] = uchar(std::clamp(v, 0.0f, 255.0f) + 0.5f);
            }
        }
    }
    if (bgr)
        out.rgbSwap();
    return out;
}

// ---- feature 级会话驻留缓存（内存 + 速度双收） ----
// 抠图 / 上色 / 人脸三件套原先**每次运行重建会话**：rembg 与上色大模型 178~490MB，
// 一次加载（反序列化 + 图优化）要数秒（实测 ddcolor 9s、face 11s），连续处理多张图
// 每次都白等。现在按「模型路径 + 设备串」缓存会话，命中零加载。
// ⚠️ 原口径是 LRU-1 + keep 激进驱逐（keep 之外当场释放）：换一次档 / 切一次模式就
//    重建，是「每次运行都转圈」的根因。改为 LRU + 内存预算：保留最近多个会话，
//    总大小超预算才淘汰最旧的，keep 集合本轮保护。峰值驻留被预算钉住。
// ⚠️ 两个 feature 并发共用同一会话（如证件照与超分页都用 isnet-general）是允许的：
//    ORT 的 Run 线程安全；acquire/evict 用互斥锁串行。加载在锁内进行（本来就该串行）。
// 按模型文件大小估算驻留（ORT 实际略大），16GB 机器上留足余量；face 三件套约 260MB、
// ddcolor 468MB、anime 168MB 可同时驻留，再叠加才淘汰最旧的。
constexpr qint64 kSessionBudgetBytes = 900 * qint64(1024) * 1024;

struct CachedSession
{
    // 调用方拿到的是一份 shared_ptr：这里被淘汰 / 闲置回收时，正在用它的线程手里那份不会跟着析构
    std::shared_ptr<infer::OnnxSession> s;
    qint64 lastUseMs = 0;
    qint64 bytes = 0;
};

struct SessionCache
{
    QMutex mutex;
    QHash<QString, CachedSession> map;   // 键 = 模型路径 + '\n' + 设备串
};

SessionCache &sessionCache()
{
    // 进程退出不析构：DML 会话在静态析构期释放会卡住退出（与 upscalerCache 同口径）。
    // 运行时回收照常走 acquireSession 的超时/预算淘汰与 sweepIdleSessions/releaseIdleSessions。
    static SessionCache *c = new SessionCache;
    return *c;
}

QString sessionKey(const QString &modelPath, const QString &device)
{
    return modelPath + QLatin1Char('\n') + device;
}

// 取会话：命中复用并刷新时间戳；未命中新建（失败置 *error 返回空）。返回 shared_ptr —— 推理期间攥着它，
// 缓存这边怎么淘汰都伤不到正在跑的这一线程。
// 回收两情况：闲置超时；或总驻留超预算时淘汰最久未用的（keep 集合与本轮新取的这个键受保护）。
std::shared_ptr<infer::OnnxSession> acquireSession(const QString &modelPath, const QString &device,
                                            const QStringList &keepKeys, QString *error)
{
    SessionCache &c = sessionCache();
    QMutexLocker lock(&c.mutex);
    const QSet<QString> keep(keepKeys.cbegin(), keepKeys.cend());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString key = sessionKey(modelPath, device);

    qint64 total = 0;
    for (auto it = c.map.begin(); it != c.map.end();) {
        if (now - it.value().lastUseMs > kSessionIdleTimeoutMs) {
            it = c.map.erase(it);                 // 闲置超时
            continue;
        }
        total += it.value().bytes;
        ++it;
    }

    const auto found = c.map.find(key);
    if (found != c.map.end()) {
        found->lastUseMs = now;
        return found->s;
    }
    auto entry = std::make_shared<infer::OnnxSession>();
    if (!entry->create(modelPath, device)) {
        if (error)
            *error = entry->error();
        return nullptr;
    }
    const qint64 bytes = QFileInfo(modelPath).size();
    total += bytes;
    c.map.insert(key, CachedSession{entry, now, bytes});

    // 超预算：按最近使用时间淘汰最旧的项（keep 集合与刚取的这个键不动，避免本轮要用的被踢）。
    while (total > kSessionBudgetBytes) {
        auto oldest = c.map.end();
        for (auto it = c.map.begin(); it != c.map.end(); ++it) {
            if (it.key() == key || keep.contains(it.key()))
                continue;
            if (oldest == c.map.end() || it.value().lastUseMs < oldest.value().lastUseMs)
                oldest = it;
        }
        if (oldest == c.map.end())
            break;                              // 剩下的都在 keep 里，宁可超预算也不踢
        total -= oldest.value().bytes;
        c.map.erase(oldest);
    }
    return entry;
}

} // namespace

// ---- Upscaler 进程级缓存 ----
// 超分模式的 Upscaler 原先随 Engine::Context 走（页面/批次级），换模型或重建页就
// create 一次会话（数秒）。这里提到进程级缓存：同键命中零加载，新键替换旧键，
// 用 shared_ptr 让正在跑的批不悬空。Upscaler 自持 infer::OnnxSession（不进 sessionCache），
// 不会触发 keep 驱逐误伤抠图/上色/人脸的会话。
namespace {

struct UpscalerCache {
    QMutex mutex;                  // 保护 up / key / lastUseMs
    QMutex loadMutex;              // 串行化「建会话」：同一个键只建一份，后来者等它建完直接复用
    std::shared_ptr<Upscaler> up;
    QString key;
    qint64 lastUseMs = 0;
};

UpscalerCache &upscalerCache()
{
    // 进程退出不析构：DML 会话在静态析构期释放会卡死（srwarmgate 实测 6s → 卡到超时），
    // 换档/闲置淘汰仍走 acquireUpscaler 里的 reset，内存照常回收。
    static UpscalerCache *c = new UpscalerCache;
    return *c;
}

QString upscalerCacheKey(const QString &modelFile, int scale, int tile, int padding,
                         const QString &device)
{
    return QStringLiteral("%1|%2|%3|%4|%5")
        .arg(modelFile).arg(scale).arg(tile).arg(padding).arg(device);
}

} // namespace

std::shared_ptr<Upscaler> acquireUpscaler(const QString &modelFile, int scale, int tile,
                                          int padding, const QString &device, bool *created,
                                          QString *error, const std::function<void(bool)> &onLoad)
{
    UpscalerCache &c = upscalerCache();
    const QString key = upscalerCacheKey(modelFile, scale, tile, padding, device);
    // 命中判据与取用必须在同一把锁内（⚠️ 调用方先锁 mutex 再调它）
    const auto hit = [&]() -> std::shared_ptr<Upscaler> {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (c.up && c.key == key && now - c.lastUseMs <= kSessionIdleTimeoutMs) {
            c.lastUseMs = now;
            return c.up;
        }
        return nullptr;
    };
    {
        QMutexLocker lock(&c.mutex);
        if (const std::shared_ptr<Upscaler> up = hit()) {
            if (created)
                *created = false;
            return up;
        }
    }
    QMutexLocker loading(&c.loadMutex);
    {
        QMutexLocker lock(&c.mutex);
        if (const std::shared_ptr<Upscaler> up = hit()) {    // 等锁期间已被别的线程建好
            if (created)
                *created = false;
            return up;
        }
        c.up.reset();                       // 换键 / 闲置超时：丢掉旧会话
    }
    if (created)
        *created = true;
    // ⚠️ onLoad 是外来代码（页面发信号显示遮罩），必须在锁外回调：它在信号里等到的线程
    //    可能正排在这两把锁上。
    if (onLoad)
        onLoad(true);                       // create 前：遮罩显示「正在加载模型」
    auto up = std::make_shared<Upscaler>(modelFile, scale, tile, padding, device);
    if (onLoad)
        onLoad(false);                      // create 后（无论成败）：回到推理进度
    if (!up->ok()) {
        if (error)
            *error = up->error();
        return nullptr;
    }
    {
        QMutexLocker lock(&c.mutex);
        c.up = up;
        c.key = key;
        c.lastUseMs = QDateTime::currentMSecsSinceEpoch();
    }
    return up;
}

void releaseIdleSessions()
{
    {
        SessionCache &c = sessionCache();
        QMutexLocker lock(&c.mutex);
        c.map.clear();
    }
    UpscalerCache &u = upscalerCache();
    QMutexLocker lock(&u.mutex);
    u.up.reset();
    u.key.clear();
    u.lastUseMs = 0;
}

void sweepIdleSessions()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    {
        SessionCache &c = sessionCache();
        QMutexLocker lock(&c.mutex);
        for (auto it = c.map.begin(); it != c.map.end();) {
            if (now - it.value().lastUseMs > kSessionIdleTimeoutMs)
                it = c.map.erase(it);
            else
                ++it;
        }
    }
    UpscalerCache &u = upscalerCache();
    QMutexLocker lock(&u.mutex);
    if (u.up && now - u.lastUseMs > kSessionIdleTimeoutMs) {
        u.up.reset();
        u.key.clear();
        u.lastUseMs = 0;
    }
}

int cachedSessionCountForGate()
{
    SessionCache &c = sessionCache();
    QMutexLocker lock(&c.mutex);
    UpscalerCache &u = upscalerCache();
    QMutexLocker upLock(&u.mutex);
    return c.map.size() + (u.up ? 1 : 0);
}

void warmupModels(const EngineEnv &env, const Params &params, QString *error)
{
    QString why;
    switch (params.mode) {
    case Mode::Upscale: {
        const ModelSpec &m = modelByKey(params.modelKey);
        acquireUpscaler(modelFileFor(env, params.modelKey), m.scale, params.tile, params.padding,
                        params.device, nullptr, &why);
        break;
    }
    case Mode::Matting:
        acquireSession(mattingFileFor(env, params.mattingModelKey), params.device,
                       {sessionKey(mattingFileFor(env, params.mattingModelKey), params.device)},
                       &why);
        break;
    case Mode::Colorize:
        acquireSession(colorizeFileFor(env, params.colorModelKey), params.device,
                       {sessionKey(colorizeFileFor(env, params.colorModelKey), params.device)},
                       &why);
        break;
    case Mode::FaceEnhance: {
        const QString det = env.modelsRoot + QStringLiteral("/face/detection_Resnet50_Final.onnx");
        const QString parse = env.modelsRoot + QStringLiteral("/face/parsing_parsenet.onnx");
        const QString gfp = env.modelsRoot + QStringLiteral("/face/GFPGANv1.4.onnx");
        const QStringList keep = {sessionKey(det, QStringLiteral("cpu")),
                                  sessionKey(parse, QStringLiteral("cpu")),
                                  sessionKey(gfp, QStringLiteral("cpu"))};
        acquireSession(det, QStringLiteral("cpu"), keep, &why);
        acquireSession(parse, QStringLiteral("cpu"), keep, &why);
        acquireSession(gfp, QStringLiteral("cpu"), keep, &why);
        break;
    }
    }
    if (error)
        *error = why;
}

std::vector<Plane> imageToPlanes(const QImage &image, bool bgr, double scale)
{
    QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    // 通道序折进打包循环（原先 convertToFormat 后还整图 rgbSwap 一遍，白付一次全图遍）
    const int width = rgb.width(), height = rgb.height();
    std::vector<Plane> p(3, Plane(size_t(width) * height));
    const int stride = rgb.bytesPerLine();
    for (int y = 0; y < height; ++y) {
        const uchar *line = rgb.constBits() + size_t(y) * stride;
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < 3; ++c)
                p[size_t(c)][(size_t(y) * width + x)] =
                    float(line[x * 3 + (bgr ? 2 - c : c)] * scale);
    }
    return p;
}


Upscaler::Upscaler(const QString &modelFile, int scale, int tile, int padding,
                   const QString &device)
    : session_(std::make_unique<infer::OnnxSession>())
{
    scale_ = scale;
    tile_ = tile;
    padding_ = padding;
    ok_ = session_->create(modelFile, device);
    if (!ok_)
        error_ = session_->error();
}

// ⚠️ 必须是 unique_ptr：裸 new 会让每次换模型/换切片的旧会话连同 DML 显存一起漏掉，
//    大模型（HAT 161MB）漏一份后再建第二份就 OOM，DML 直接报设备丢失。
Upscaler::~Upscaler() = default;

namespace {

std::vector<std::array<int, 3>> axisSpans(int size, int tile, int pad)
{
    if (size <= tile)
        return {{0, 0, 0}};
    // 重叠必须 < tile/2，否则 pos 不再前进（tile=256/pad=128 会死循环）
    pad = std::clamp(pad, 0, (tile - 1) / 2);
    std::vector<std::array<int, 3>> spans;
    int pos = 0;
    while (true) {
        int padL, padR;
        if (pos == 0) { padL = 0; padR = pad; }
        else if (size - pos <= tile - pad) { padL = tile - (size - pos); padR = 0; }
        else { padL = pad; padR = pad; }
        spans.push_back({pos, padL, padR});
        pos += tile - padL - padR;
        if (pos >= size)
            break;
    }
    return spans;
}

// 向右/下复制边缘像素补到至少 w×h：固定尺寸模型（HAT 192²）装不下小图，
// 左上 srcW×srcH 原样保留，出图后按原尺寸裁回。
QImage padRightBottom(const QImage &src, int w, int h)
{
    const int srcW = src.width(), srcH = src.height();
    if (srcW <= 0 || srcH <= 0 || w < srcW || h < srcH)
        return QImage();
    QImage out(w, h, src.format());
    if (out.isNull())
        return out;
    const int bpp = src.depth() / 8;
    for (int y = 0; y < srcH; ++y) {
        uchar *dst = out.scanLine(y);
        const uchar *line = src.constScanLine(y);
        memcpy(dst, line, size_t(srcW) * bpp);
        const uchar *last = line + size_t(srcW - 1) * bpp;
        for (int x = srcW; x < w; ++x)
            memcpy(dst + size_t(x) * bpp, last, size_t(bpp));
    }
    for (int y = srcH; y < h; ++y)
        memcpy(out.scanLine(y), out.constScanLine(srcH - 1), size_t(w) * bpp);
    return out;
}

// 把 [0,rows) 预分块丢 QtConcurrent 全局池并行执行 fn(row0,row1)。用常驻池而不是每片
// std::thread：Windows 建线程 ~1ms，88 片 × 打包/写回两轮 × 16 线程就是 ~3s 纯白付
// （srtilebench 实测过的坑）；池 dispatch µs 级。行数不足核数按行数，1 行退化直接调用。
// A/B 交替实测（srtilebench，串行/并行同进程外交替排热漂移）：并行 4 组里 3 组胜出
// 1 组持平，无回退。IMTOOL_SR_ROWPAR=0 可关，留诊断口径。
void runRows(int rows, const std::function<void(int, int)> &fn)
{
    const bool disabled = qEnvironmentVariableIntValue("IMTOOL_SR_ROWPAR") == 0;
    const int chunks = disabled
        ? 1
        : std::min(std::max(QThread::idealThreadCount(), 1), rows);
    if (chunks <= 1) {
        if (rows > 0)
            fn(0, rows);
        return;
    }
    QVector<std::pair<int, int>> spans;
    spans.reserve(chunks);
    for (int k = 0; k < chunks; ++k)
        spans.append({rows * k / chunks, rows * (k + 1) / chunks});
    QtConcurrent::blockingMap(spans, [&fn](const std::pair<int, int> &s) { fn(s.first, s.second); });
}

} // namespace

// tile 打包（c,yy 展平行间零依赖）：2000² 输入 88 片各 ~2ms，单线程累计 ~0.2s，摊到多核。
// 行分块丢 QtConcurrent 池。32bpp 三态直接按 uint32 取 R/G/B（内存序同为 B,G,R,A），RGB888 走 3 字节步长。
void Upscaler::packTile(const QImage &rgb, bool src32, int stride,
                        int ty0, int tx0, int th, int tw, std::vector<float> &tileArr) const
{
    const int packRows = 3 * th;
    auto packRow = [&](int row0, int row1) {
        for (int row = row0; row < row1; ++row) {
            const int c = row / th, yy = row % th;
            float *dstRow = &tileArr[(size_t(c) * th + yy) * tw];
            if (src32) {
                const uint32_t *line = reinterpret_cast<const uint32_t *>(
                    rgb.constBits() + size_t(ty0 + yy) * stride);
                const int shift = 16 - c * 8;   // c=0/1/2 → R/G/B（0xAARRGGBB）
                for (int xx = 0; xx < tw; ++xx) {
                    const uint32_t px = line[tx0 + xx];
                    dstRow[xx] = float((px >> shift) & 0xff) / 255.0f;
                }
            } else {
                const uchar *line = rgb.constBits() + size_t(ty0 + yy) * stride;
                for (int xx = 0; xx < tw; ++xx)
                    dstRow[xx] = line[size_t(tx0 + xx) * 3 + c] / 255.0f;
            }
        }
    };
    runRows(packRows, packRow);
}

// tile 写回（有效区就地转 uchar，行间零依赖 + 各片有效区互不重叠）：2000² @4x
// 单线程 ~2s，曾是 general 模型大图的主导项，摊到多核。数值逐位不变。
void Upscaler::writeTile(const std::vector<float> &pred, QImage &result, int sh,
                         int x, int y, int padT, int padB, int padL, int padR, int th, int tw) const
{
    const int oy = y * scale_, ox = x * scale_;
    const int rows = (th - padT - padB) * scale_;
    const int tws = tw * scale_, oxs = ox * 3;
    const int outStride = result.bytesPerLine();
    uchar *resultBits = result.bits();
    const float *predData = pred.data();
    auto writeRow = [&](int row0, int row1) {
        for (int c = 0; c < 3; ++c)
            for (int yy = row0; yy < row1; ++yy) {
                uchar *line = resultBits + size_t(oy + yy) * outStride;
                const float *srcRow = predData + (size_t(c) * sh + padT * scale_ + yy) * tws
                                      + padL * scale_;
                for (int xx = 0; xx < (tw - padL - padR) * scale_; ++xx)
                    line[oxs + xx * 3 + c] =
                        uchar(std::clamp(srcRow[xx], 0.0f, 1.0f) * 255.0f + 0.5f);
            }
    };
    runRows(rows, writeRow);
}

bool Upscaler::run(const QImage &input, QImage &output, const Progress &progress, int &tiles)
{
    if (!ok_) {
        error_ = session_->error();
        return false;
    }
    // 32bpp 三态（RGB32/ARGB32/Premultiplied）内存序同为 B,G,R,A：打包循环直接按
    // uint32 取 R/G/B，省掉一次整图 RGB888 转换拷贝（4000² ≈ 50ms + 一份全图内存）。
    // 罕见格式（索引/16bpp/灰度等）才兜底 convertToFormat。
    const QImage::Format fmt = input.format();
    const bool src32 = fmt == QImage::Format_RGB32 || fmt == QImage::Format_ARGB32
                       || fmt == QImage::Format_ARGB32_Premultiplied;
    QImage rgb = src32 ? input : input.convertToFormat(QImage::Format_RGB888);

    // 固定输入尺寸模型（HAT 192²）只认它声明的那一档：切片边长由会话口径覆盖，
    // 小于一档的图补边缘凑够，出图后裁回原尺寸（用户改「切片」对它无效）。
    const int fixedW = session_->inputW(), fixedH = session_->inputH();
    const int tileW = fixedW > 0 ? fixedW : tile_;
    const int tileH = fixedH > 0 ? fixedH : tile_;
    // 固定档的重叠也按会话边长收口：用户设 128 在 192 上只剩 2px 步进，等于停摆
    const int padW = fixedW > 0 ? std::min(padding_, tileW / 4) : padding_;
    const int padH = fixedH > 0 ? std::min(padding_, tileH / 4) : padding_;
    const int srcW = rgb.width(), srcH = rgb.height();
    // ⚠️ 只有固定档才补边：动态档把图撑到 tile 边长等于白烧内存（tile=4096 时 180² 会撑成 16384²）
    const int workW = fixedW > 0 ? std::max(srcW, tileW) : srcW;
    const int workH = fixedH > 0 ? std::max(srcH, tileH) : srcH;
    if (workW != srcW || workH != srcH) {
        rgb = padRightBottom(rgb, workW, workH);
        if (rgb.isNull()) {
            error_ = QStringLiteral("内存不足：输入补齐失败");
            return false;
        }
    }
    const int width = workW, height = workH;
    const int stride = rgb.bytesPerLine();
    const int ow = width * scale_, oh = height * scale_;

    // ⚠️ 中间态全砍：原先 tile 结果先 memcpy 进一份**整幅输出尺寸**的 float 缓冲
    //    （2000² @4x = 3×8000×8000×4B ≈ 768MB！），最后再全图 float→uchar 转一遍。
    //    现在每个 tile 推理完就地 clamp 写进输出 QImage 的字节行，数值逐位一致
    //    （同一 clamp(v,0,1)*255+0.5，只是不再绕道浮点整幅缓冲），大图上少写少读
    //    上 GB 的浮点数据，速度与内存双赢。输入侧同理：不再先建整图 3·W·H float
    //    平面（2000² ≈ 48MB）再按 tile 抄，直接从 QImage 行打包进 tile 缓冲
    //    （32bpp 源整图转换拷贝也已砍掉，见上方 src32）。
    QImage result(ow, oh, QImage::Format_RGB888);
    if (result.isNull()) {
        error_ = QStringLiteral("内存不足：输出图像过大");
        return false;
    }

    const auto ys = axisSpans(height, tileH, padH);
    const auto xs = axisSpans(width, tileW, padW);
    tiles = int(ys.size()) * int(xs.size());
    int done = 0;

    // tile 缓冲跨切片复用（最大形状 = tile_²；整图 ≤ tile 时即整图自身），原先每
    // tile 两个 vector 分配，几百个 tile 就是几百对 malloc/free + 拷贝。
    const int maxTh = std::min(tileH, height);
    const int maxTw = std::min(tileW, width);
    std::vector<float> tileArr(size_t(3) * maxTh * maxTw);
    std::vector<float> pred;
    pred.reserve(size_t(3) * maxTh * scale_ * maxTw * scale_);

    for (const auto &[y, padT, padB] : ys) {
        for (const auto &[x, padL, padR] : xs) {
            if (progress.tile && progress.tile(done, tiles))
                return false;
            const int ty0 = y - padT, tx0 = x - padL;
            const int th = std::min(tileH, height - ty0);
            const int tw = std::min(tileW, width - tx0);

            // 打包 → 推理 → 写回：打包/写回两个并行内层已拆成成员函数（packTile/writeTile），
            // 输出缓冲容量经 move 往返贯穿复用（runMulti 的 assign 复用 outs[0] 已有容量，
            // 不再每片对输出平面 tile512 单层 50MB float 做一次大块 malloc/free）。
            packTile(rgb, src32, stride, ty0, tx0, th, tw, tileArr);

            std::vector<std::vector<float>> outs(1);
            outs[0] = std::move(pred);
            // GPU 中途掉线 / 显存不足 → 会话自己按候选序列降到下一档重建再跑（最多降到 CPU）
            if (!session_->runMultiWithFallback(tileArr, {1, 3, th, tw}, outs)) {
                error_ = session_->error();
                return false;
            }
            pred = std::move(outs[0]);
            const int sh = int(pred.size() / 3 / (tw * scale_));
            writeTile(pred, result, sh, x, y, padT, padB, padL, padR, th, tw);
            ++done;
        }
    }

    output = (workW != srcW || workH != srcH)
                 ? result.copy(0, 0, srcW * scale_, srcH * scale_)
                 : result;
    return true;
}


bool removeBackground(const QString &modelPath, const MattingKind kind, const QImage &input,
                      QImage &output, int threshold, const QString &device, QString &error,
                      const Progress &progress)
{
    // 进度 0..100 只按可分割的段落报：预处理 / 推理 / 回贴。推理是一次不可切的 Run，
    // 段内不插值（假插值会在卡顿时倒着走），返回 true = 用户已取消。
    const auto report = [&progress](int done) {
        return progress.tile && progress.tile(done, 100);
    };
    // 设备串原样透传：多显卡机器上用户点名的可能是**某一块**（"dml:<显卡名>"），
    // 早先这里把非 cpu 一律改写成 "auto"，等于把「选哪块卡」的选择权丢了。
    std::shared_ptr<infer::OnnxSession> sess = acquireSession(modelPath, device,
                                       {sessionKey(modelPath, device)}, &error);
    if (!sess)
        return false;
    if (report(10))
        return false;
    infer::OnnxSession &session = *sess;
    const bool modnet = kind == MattingKind::Modnet;
    const int S = kind == MattingKind::U2Net ? 320 : 1024;
    QImage rgba = input.convertToFormat(QImage::Format_ARGB32);
    const int width = rgba.width(), height = rgba.height();
    int H = S, W = S;
    if (modnet) {
        if (std::max(width, height) < 512 || std::min(width, height) > 512) {
            if (width >= height) {
                H = 512;
                W = int(width / double(height) * 512);
            } else {
                W = 512;
                H = int(height / double(width) * 512);
            }
        }
        W = std::max(32, W - W % 32);
        H = std::max(32, H - H % 32);
    }

    QImage small = rgba.scaled(W, H, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                       .convertToFormat(QImage::Format_RGB888);
    std::vector<float> x(size_t(3) * H * W);
    const int stride = small.bytesPerLine();
    // 归一化口径（与 rembg 各 session 的 predict 一一对应）：
    //   ImageNet 均值方差 —— U2Net（320²）、BiRefNet（1024²）、RMBG-2.0（1024²）、ToonOut（1024²）、BEN2（1024²）
    //   仅 /255           —— isnet-anime（anime-seg 官方推理口径）
    //   (x-0.5)/1         —— isnet-general-use（rembg dis_general_use 的 normalize 口径）
    if (modnet) {
        for (int y = 0; y < H; ++y) {
            const uchar *line = small.constBits() + size_t(y) * stride;
            for (int px = 0; px < W; ++px)
                for (int c = 0; c < 3; ++c)
                    x[(size_t(c) * H + y) * W + px] = line[px * 3 + c] / 127.5f - 1.0f;
        }
    } else if (kind == MattingKind::U2Net || kind == MattingKind::BiRefNet
               || kind == MattingKind::Rmbg2
               || kind == MattingKind::Toonout || kind == MattingKind::Ben2) {
        static const float mean[3] = {0.485f, 0.456f, 0.406f};
        static const float stdv[3] = {0.229f, 0.224f, 0.225f};
        for (int y = 0; y < H; ++y) {
            const uchar *line = small.constBits() + size_t(y) * stride;
            for (int px = 0; px < W; ++px)
                for (int c = 0; c < 3; ++c)
                    x[(size_t(c) * H + y) * W + px] =
                        (line[px * 3 + c] / 255.0f - mean[c]) / stdv[c];
        }
    } else {
        const bool half = kind == MattingKind::IsnetGeneral;
        for (int y = 0; y < H; ++y) {
            const uchar *line = small.constBits() + size_t(y) * stride;
            for (int px = 0; px < W; ++px)
                for (int c = 0; c < 3; ++c)
                    x[(size_t(c) * H + y) * W + px] =
                        line[px * 3 + c] / 255.0f - (half ? 0.5f : 0.0f);
        }
    }
    std::vector<float> pred;
    if (report(25))   // 预处理完，进推理（一段不可切，段尾再报）
        return false;
    if (!session.run(x, {1, 3, H, W}, pred)) {
        // 大档 FP32 在 DML 上会建会话成功但 Run 中途 OOM（实测 0x8007000E）：
        // 与 colorize 同款兜底 —— 实际跑在 DML 时换 CPU 会话重试一次；本来就是 CPU 的失败原样透出。
        if (!session.dmlActive()) {
            error = session.error();
            return false;
        }
        std::shared_ptr<infer::OnnxSession> cpuSess = acquireSession(modelPath, QStringLiteral("cpu"),
                                              {sessionKey(modelPath, QStringLiteral("cpu"))}, &error);
        if (!cpuSess)
            return false;
        error.clear();
        if (!cpuSess->run(x, {1, 3, H, W}, pred)) {
            error = cpuSess->error();
            return false;
        }
    }
    // BiRefNet：rembg 各 birefnet session 在 min-max 前先过 sigmoid —— 该模型原始 logit 带
    // 数百量级的正离群值（实测一张人像 max=+401），不过 sigmoid 直接 min-max 会把整幅主体
    // 压到阈值以下，只剩离群点（u2net/isnet 系无此步骤，min-max 直出）。
    // RMBG-2.0 图内末节点已是 Sigmoid、输出直接落在 [0,1]，此处不可再过一次（否则整幅
    // 被压成全前景）；它只需与 u2net/isnet 一样直接 min-max。ToonOut 导出同理（fp16 权重、
    // fp32 输入输出，末节点 Sigmoid）。BEN2 同理（fp16 权重混合图、输出 fp16，末节点 Sigmoid）。
    if (kind == MattingKind::BiRefNet) {
        for (float &v : pred)
            v = 1.0f / (1.0f + std::exp(-v));
    }
    if (report(70))   // 推理完，剩下 alpha 回贴
        return false;
    // MODNet 输出图内已 Sigmoid 且就是最终 alpha，不能再 min-max（否则低置信度前景被拉满）。
    const float mn = modnet ? 0.0f : *std::min_element(pred.begin(), pred.end());
    const float mx = modnet ? 1.0f : *std::max_element(pred.begin(), pred.end());
    QImage alphaImg(W, H, QImage::Format_Grayscale8);
    for (int y = 0; y < H; ++y)
        for (int px = 0; px < W; ++px) {
            float v = (pred[size_t(y) * W + px] - mn) / (mx - mn + 1e-8f);
            v = std::clamp(v, 0.f, 1.f);
            alphaImg.scanLine(y)[px] = uchar(v * 255.f + 0.5f);
        }
    QImage alphaFull = alphaImg.scaled(width, height, Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation);
    if (threshold > 0) {
        for (int y = 0; y < height; ++y) {
            uchar *line = alphaFull.scanLine(y);
            for (int px = 0; px < width; ++px)
                line[px] = line[px] >= threshold ? 255 : 0;
        }
    }

    // alpha 直接写回 rgba：rgba 此后不再使用，原先 `QImage out = rgba` 触发隐式共享
    // 深拷贝，白抄一份整图 ARGB32（大图 4 B/px）。
    for (int y = 0; y < height; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(rgba.scanLine(y));
        const uchar *alpha = alphaFull.constScanLine(y);
        for (int px = 0; px < width; ++px)
            line[px] = qRgba(qRed(line[px]), qGreen(line[px]), qBlue(line[px]), alpha[px]);
        if ((y & 63) == 0 && report(70 + y * 25 / height))
            return false;
    }
    output = rgba;
    return true;
}


namespace {

// DDColor / DeOldify 共用：512² 3 通道灰度 RGB 直喂（灰度=L 通道置零 ab 经 labToRgb 折回）。
// runMulti 对 fp16 常驻图自动转码；输出按口径折算回 ab 两平面。
bool inferGray(infer::OnnxSession &session, ColorizeKind kind, const QImage &rgb,
               int width, int height, Plane &a, Plane &b, QString &error)
{
    // 推理边长按会话输入定（DDColor 自家导出 512²、Qualcomm 官方导出 256²；动态尺寸回落 512²）
    const int S = session.inputH() > 0 && session.inputW() > 0
                      ? std::min(session.inputH(), session.inputW()) : 512;
    QImage small = rgb.scaled(S, S, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    std::vector<float> gray(S * S * 3);
    const int sstride = small.bytesPerLine();
    for (int y = 0; y < S; ++y) {
        const uchar *line = small.constBits() + size_t(y) * sstride;
        for (int px = 0; px < S; ++px) {
            // ⚠️ 保持原 {B,G,R} 喂入顺序不变（历史口径，结果依赖它）——只把
            //    srgb→linear 的逐像素 std::pow 换成 rgbToLabU8 查表，数值逐位一致。
            const uchar bgr[3] = {line[px * 3 + 2], line[px * 3 + 1], line[px * 3]};
            float lab[3];
            rgbToLabU8(bgr, lab);
            float g[3] = {lab[0], 0.f, 0.f};
            float gr[3];
            labToRgb(g, gr);
            gray[(size_t(0) * S + y) * S + px] = gr[0];
            gray[(size_t(1) * S + y) * S + px] = gr[1];
            gray[(size_t(2) * S + y) * S + px] = gr[2];
        }
    }
    std::vector<float> pred;
    if (!session.run(gray, {1, 3, S, S}, pred)) {
        error = session.error();
        return false;
    }
    if (kind == ColorizeKind::Ddcolor) {
        // DDColor 输出已是 ab 两平面
        a = resizeBilinear(Plane(pred.begin(), pred.begin() + S * S), QSize(S, S), QSize(width, height));
        b = resizeBilinear(Plane(pred.begin() + S * S, pred.end()), QSize(S, S), QSize(width, height));
    } else {
        // DeOldify 输出 1×3×S² RGB [0,1]，逐像素转 Lab 取 ab
        Plane aS(size_t(S) * S), bS(size_t(S) * S);
        const size_t s2 = size_t(S) * S;
        for (size_t i = 0; i < s2; ++i) {
            float lab[3];
            const float c[3] = {pred[i], pred[s2 + i], pred[2 * s2 + i]};
            rgbToLab(c, lab);
            aS[i] = lab[1];
            bS[i] = lab[2];
        }
        a = resizeBilinear(aS, QSize(S, S), QSize(width, height));
        b = resizeBilinear(bS, QSize(S, S), QSize(width, height));
    }
    return true;
}

} // namespace

bool colorize(const QString &modelPath, ColorizeKind kind, const QImage &input, QImage &output,
              const QString &device, QString &error, const Progress &progress)
{
    // 进度 0..100：预处理 / 推理 / L+ab 合成三段，推理一段不可切（段内不插值）。
    const auto report = [&progress](int done) {
        return progress.tile && progress.tile(done, 100);
    };
    std::shared_ptr<infer::OnnxSession> sess = acquireSession(modelPath, device,
                                       {sessionKey(modelPath, device)}, &error);
    if (!sess)
        return false;
    if (report(5))
        return false;
    QImage rgb = input.convertToFormat(QImage::Format_RGB888);
    const int width = rgb.width(), height = rgb.height();
    const int stride = rgb.bytesPerLine();

    // 原图 L 通道（float Lab, L∈[0,100]）：一遍循环直出 —— 原先 rgbPix 中转缓冲
    // （12 B/px，4000×3000 就 144MB）+ 两遍全图循环，且逐像素 rgbToLab 里
    // srgb→linear 是 std::pow；uchar 输入只有 256 种取值，走 rgbToLabU8 查表版，
    // 结果与原链路逐位一致（建表中间值同源），预处理热点消失。
    Plane origL(size_t(width) * height);
    for (int y = 0; y < height; ++y) {
        const uchar *line = rgb.constBits() + size_t(y) * stride;
        for (int px = 0; px < width; ++px)
            rgbToLabU8(&line[px * 3], &origL[size_t(y) * width + px]);
        if ((y & 63) == 0 && report(5 + y * 10 / height))
            return false;
    }

    Plane a, bch;   // 工作分辨率下的 ab，按口径推出后统一放大回原尺寸
    bool inferred = false;
    if (report(15))
        return false;
    for (int attempt = 0; !inferred; ++attempt) {
        inferred = inferGray(*sess, kind, rgb, width, height, a, bch, error);
        if (inferred)
            break;
        // DML 上个别图建会话成功但 Run 中途才炸（DeOldify 动态 UNet 的 Reshape 节点即如此）：
        // 实际跑在 DML 时换 CPU 会话重试一次；本来就是 CPU 或点名 CPU 的失败原样透出。
        // 重试取 cpu 键的缓存会话（keep 只留它，把刚炸掉的 dml 会话一并回收）。
        if (!(attempt == 0 && sess->dmlActive())) {
            if (error.isEmpty())
                error = QStringLiteral("上色推理失败");
            return false;
        }
        sess = acquireSession(modelPath, QStringLiteral("cpu"),
                              {sessionKey(modelPath, QStringLiteral("cpu"))}, &error);
        if (!sess)
            return false;
        error.clear();
    }

    QImage out(width, height, QImage::Format_RGB888);
    const int ostr = out.bytesPerLine();
    if (report(70))
        return false;
    for (int y = 0; y < height; ++y) {
        uchar *line = out.bits() + size_t(y) * ostr;
        for (int px = 0; px < width; ++px) {
            float lab[3] = {origL[size_t(y) * width + px],
                            a[size_t(y) * width + px],
                            bch[size_t(y) * width + px]};
            float res[3];
            labToRgb(lab, res);
            line[px * 3] = uchar(std::clamp(res[0], 0.f, 1.f) * 255.f + 0.5f);
            line[px * 3 + 1] = uchar(std::clamp(res[1], 0.f, 1.f) * 255.f + 0.5f);
            line[px * 3 + 2] = uchar(std::clamp(res[2], 0.f, 1.f) * 255.f + 0.5f);
        }
        if ((y & 63) == 0 && report(70 + y * 28 / height))
            return false;
    }
    output = out;
    return true;
}


namespace {

struct FaceDet {
    std::array<float, 5> box;
    std::vector<std::array<float, 2>> landmarks;
};

void decodeDetections(const float *bbox, const float *cls, const float *landm,
                      int anchors, int inputW, int inputH,
                      float confThreshold, float nmsThreshold,
                      std::vector<FaceDet> &out)
{
    struct Prior { float cx, cy, sx, sy; };
    std::vector<Prior> priors;
    const int steps[3] = {8, 16, 32};
    const int mins[3][2] = {{16, 32}, {64, 128}, {256, 512}};
    size_t expect = 0;
    for (int k = 0; k < 3; ++k)
        expect += size_t((inputH + steps[k] - 1) / steps[k]) * ((inputW + steps[k] - 1) / steps[k]) * 2;
    priors.reserve(expect);
    for (int k = 0; k < 3; ++k) {
        const int fh = (inputH + steps[k] - 1) / steps[k];
        const int fw = (inputW + steps[k] - 1) / steps[k];
        for (int i = 0; i < fh; ++i)
            for (int j = 0; j < fw; ++j)
                for (int m = 0; m < 2; ++m)
                    priors.push_back({(j + 0.5f) * steps[k] / inputW,
                                      (i + 0.5f) * steps[k] / inputH,
                                      mins[k][m] / float(inputW),
                                      mins[k][m] / float(inputH)});
    }
    if (priors.size() != size_t(anchors))
        return;

    std::vector<std::array<float, 5>> dets;
    std::vector<std::vector<std::array<float, 2>>> landms;
    const float varC = 0.1f, varS = 0.2f;
    for (int a = 0; a < anchors; ++a) {
        const float score = cls[size_t(a) * 2 + 1];
        if (score < confThreshold)
            continue;
        const Prior &p = priors[size_t(a)];
        const float *lb = &bbox[size_t(a) * 4];
        const float cx = p.cx + lb[0] * varC * p.sx;
        const float cy = p.cy + lb[1] * varC * p.sy;
        const float sx = p.sx * std::exp(lb[2] * varS);
        const float sy = p.sy * std::exp(lb[3] * varS);
        std::vector<std::array<float, 2>> lm(5);
        for (int k = 0; k < 5; ++k)
            lm[k] = {(p.cx + landm[size_t(a) * 10 + k * 2] * varC * p.sx) * inputW,
                     (p.cy + landm[size_t(a) * 10 + k * 2 + 1] * varC * p.sy) * inputH};
        dets.push_back({(cx - sx / 2) * inputW, (cy - sy / 2) * inputH,
                        (cx + sx / 2) * inputW, (cy + sy / 2) * inputH, score});
        landms.push_back(std::move(lm));
    }
    for (int idx : nms(dets, nmsThreshold))
        out.push_back({dets[idx], landms[idx]});
}

std::vector<std::array<double, 2>> faceTemplate()
{
    return {{192.98138, 239.94708}, {318.90277, 240.1936}, {256.63416, 314.01935},
            {201.26117, 371.41043}, {313.08905, 371.15118}};
}

// RetinaFace 检测段（letterbox 到 640x640（pad 均值色；减均值后 pad 区为 0）+ 三层解码 + NMS）：
// enhanceFaces 与 detectFaceLandmarks 共用。landmarks 在 640 空间，调用方按 scale 回原图。
bool runRetinaFace(infer::OnnxSession &det, int width, int height, const std::vector<Plane> &img,
                   std::vector<FaceDet> &faces, QString &error)
{
    const int D = 640;
    const double scale = std::min(double(D) / width, double(D) / height);
    const int sw = std::max(1, int(std::round(width * scale)));
    const int sh = std::max(1, int(std::round(height * scale)));
    std::vector<float> detIn(size_t(3) * D * D);
    for (int c = 0; c < 3; ++c) {
        const float pad = (c == 0 ? 104.f : c == 1 ? 117.f : 123.f);
        std::fill(detIn.begin() + size_t(c) * D * D,
                  detIn.begin() + size_t(c + 1) * D * D, pad);
        Plane r = resizeBilinear(img[c], QSize(width, height), QSize(sw, sh));
        for (int y = 0; y < sh; ++y)
            for (int x = 0; x < sw; ++x)
                detIn[(size_t(c) * D + y) * D + x] = r[size_t(y) * sw + x] - pad;
    }
    std::vector<std::vector<float>> detOut;
    if (!det.runMulti(detIn, {1, 3, D, D}, detOut) || detOut.size() != 3) {
        error = det.error();
        return false;
    }
    decodeDetections(detOut[0].data(), detOut[1].data(), detOut[2].data(),
                     int(detOut[0].size() / 4), D, D, 0.97f, 0.4f, faces);
    return true;
}

} // namespace

bool enhanceFaces(const QString &modelsDir, const QImage &input, FaceResult &result,
                  bool bgUpscale2x, const QString &device, const QString &upscaleModelFile,
                  const Progress &progress, QString &error)
{
    const int upscaleFactor = bgUpscale2x ? 2 : 1;

    // ⚠️ 人脸三件套强制 CPU：部分模型（FP16 注意力/图融合）在 DirectML 上会
    // 静默产出错误分数（不抛异常），CPU 上验证正确且 512 裁剪推理很快。
    // 三件套一起缓存复用（keep 集合同给三个键；170MB 的 GFPGAN 别每轮重载）。
    const QString detPath = modelsDir + QStringLiteral("/face/detection_Resnet50_Final.onnx");
    const QString parsePath = modelsDir + QStringLiteral("/face/parsing_parsenet.onnx");
    const QString gfpPath = modelsDir + QStringLiteral("/face/GFPGANv1.4.onnx");
    const QStringList keep = {sessionKey(detPath, QStringLiteral("cpu")),
                              sessionKey(parsePath, QStringLiteral("cpu")),
                              sessionKey(gfpPath, QStringLiteral("cpu"))};
    QString why;
    std::shared_ptr<infer::OnnxSession> det = acquireSession(detPath, QStringLiteral("cpu"), keep, &why);
    if (!det) {
        error = why;
        return false;
    }
    std::shared_ptr<infer::OnnxSession> parse = acquireSession(parsePath, QStringLiteral("cpu"), keep, &why);
    if (!parse) {
        error = why;
        return false;
    }
    std::shared_ptr<infer::OnnxSession> gfpgan = acquireSession(gfpPath, QStringLiteral("cpu"), keep, &why);
    if (!gfpgan) {
        error = why;
        return false;
    }
    // 进度 0..100：背景放大 / 人脸检测 / 逐脸修复（每张脸两段：GFPGAN 出图 + 解析掩膜）。
    const auto report = [&progress](int done) {
        return progress.tile && progress.tile(done, 100);
    };
    if (report(5))
        return false;

    std::vector<Plane> img = imageToPlanes(input, /*bgr=*/true, 1.0);
    const int width = input.width(), height = input.height();

    int wUp = width * upscaleFactor, hUp = height * upscaleFactor;
    std::vector<Plane> outPlanes = img;
    if (bgUpscale2x) {
        QString why;
        std::shared_ptr<Upscaler> up = acquireUpscaler(upscaleModelFile, 2, 256, 32, device,
                                                       nullptr, &why);
        if (!up) { error = why; return false; }
        QImage upImg;
        int tiles = 0;
        if (!up->run(input, upImg, subProgress(progress, 5, 55), tiles)) {
            error = up->error();
            return false;
        }
        outPlanes = imageToPlanes(upImg, /*bgr=*/true, 1.0);
        wUp = upImg.width(); hUp = upImg.height();
    }

    std::vector<FaceDet> faces;
    if (!runRetinaFace(*det, width, height, img, faces, error))
        return false;
    if (report(60))
        return false;
    const double scale = std::min(double(640) / width, double(640) / height);

    const auto tpl = faceTemplate();
    int faceIdx = 0;
    const int faceTotal = std::max(1, int(faces.size()));
    for (auto &f : faces) {
        // 每张脸一段 [60,98]：段首查一次取消，GFPGAN 出图后再报半段。
        const int lo = 60 + faceIdx * 38 / faceTotal;
        const int hi = 60 + (faceIdx + 1) * 38 / faceTotal;
        if (report(lo))
            return false;
        const float ex = (f.landmarks[1][0] - f.landmarks[0][0]) / scale;
        const float ey = (f.landmarks[1][1] - f.landmarks[0][1]) / scale;
        if (std::hypot(ex, ey) < 5)
            continue;

        Affine m;
        std::vector<std::array<double, 2>> lmDouble(f.landmarks.size());
        for (size_t i = 0; i < f.landmarks.size(); ++i)
            lmDouble[i] = {double(f.landmarks[i][0]), double(f.landmarks[i][1])};
        if (!estimateAffinePartial2D(lmDouble, tpl, m))
            continue;

        // 裁剪 512x512 对齐人脸（cv2.warpAffine(img, m, 512)：采样 m⁻¹·p）
        auto cropped = warpAffine3(img, width, height, m, 512, 512, /*inverse=*/true,
                                   {135.f, 133.f, 132.f});

        const size_t px512 = size_t(512) * 512;
        std::vector<float> gIn(size_t(3) * px512);
        for (int c = 0; c < 3; ++c)
            for (size_t i = 0; i < px512; ++i)
                gIn[size_t(c) * px512 + i] = (cropped[2 - c][i] / 255.0f - 0.5f) / 0.5f;
        std::vector<float> gOut;
        if (!gfpgan->run(gIn, {1, 3, 512, 512}, gOut)) {
            error = gfpgan->error();
            return false;
        }
        std::vector<Plane> restored(3, Plane(px512));
        for (int c = 0; c < 3; ++c)
            for (size_t i = 0; i < px512; ++i)
                restored[2 - c][i] = std::clamp(gOut[size_t(c) * px512 + i] * 127.5f + 127.5f,
                                                0.0f, 255.0f);

        std::vector<float> pIn(size_t(3) * px512);
        for (int c = 0; c < 3; ++c)
            for (size_t i = 0; i < px512; ++i)
                pIn[size_t(c) * px512 + i] = (restored[2 - c][i] / 255.0f - 0.5f) / 0.5f;
        std::vector<float> pOut;
        if (!parse->run(pIn, {1, 3, 512, 512}, pOut)) {
            error = parse->error();
            return false;
        }
        Plane mask(px512, 0.f);
        for (size_t i = 0; i < px512; ++i) {
            int best = 0;
            float bestV = -1e30f;
            for (int k = 0; k < 19; ++k)
                if (pOut[size_t(k) * px512 + i] > bestV) {
                    bestV = pOut[size_t(k) * px512 + i];
                    best = k;
                }
            static const bool foreground[19] = {false, true, true, true, true, true, true, true,
                                                true, true, true, true, true, true, false,
                                                true, false, false, false};
            mask[i] = foreground[best] ? 255.f : 0.f;
        }
        mask = gaussianBlur(mask, 512, 512, 101, 11.0);
        mask = gaussianBlur(mask, 512, 512, 101, 11.0);
        for (int t = 0; t < 10; ++t) {
            for (int x = 0; x < 512; ++x) {
                mask[size_t(t) * 512 + x] = 0;
                mask[size_t(511 - t) * 512 + x] = 0;
            }
            for (int y = 0; y < 512; ++y) {
                mask[size_t(y) * 512 + t] = 0;
                mask[size_t(y) * 512 + 511 - t] = 0;
            }
        }
        for (auto &v : mask)
            v /= 255.f;

        Affine inv = invertAffine(m);
        for (double &v : inv.m)
            v *= upscaleFactor;
        inv.tx() += 0.5 * upscaleFactor;
        inv.ty() += 0.5 * upscaleFactor;

        // ⚠️ 贴回只发生在「512 裁剪（含双线性边界）经 inv 映射出的四边形」附近：
        //    目标子矩形取 src 方块 [-2,513]² 四角经 inv 的 bbox 外扩 1px 并钳到画布。
        //    矩形外 soft 恒为边界值 0，blend `0*p + 1*o = o` 是**精确**恒等（浮点乘
        //    0/1 无舍入），跳过它们与全图 warp+blend 逐位一致 —— 大图小脸时 4 遍
        //    全图 warp/blend（128MB 级中间平面 × 4）缩到只跟脸走。
        //    src 余量取 2px：采样窗口 floor∈[-1,511] 对应 src∈[-1,512)，外扩 2px
        //    覆盖 mm⁻¹ 与 inv 的浮点往返误差；dst 侧再 ±1px。
        double bbMinX = 1e300, bbMinY = 1e300, bbMaxX = -1e300, bbMaxY = -1e300;
        for (const std::array<double, 2> &cv : {std::array<double, 2>{-2, -2},
                                                std::array<double, 2>{513, -2},
                                                std::array<double, 2>{-2, 513},
                                                std::array<double, 2>{513, 513}}) {
            const double X = inv.a() * cv[0] + inv.b() * cv[1] + inv.tx();
            const double Y = inv.c() * cv[0] + inv.d() * cv[1] + inv.ty();
            bbMinX = std::min(bbMinX, X); bbMaxX = std::max(bbMaxX, X);
            bbMinY = std::min(bbMinY, Y); bbMaxY = std::max(bbMaxY, Y);
        }
        const int rx0 = std::clamp(int(std::floor(bbMinX)) - 1, 0, wUp - 1);
        const int ry0 = std::clamp(int(std::floor(bbMinY)) - 1, 0, hUp - 1);
        const int rx1 = std::clamp(int(std::ceil(bbMaxX)) + 1, 0, wUp - 1);
        const int ry1 = std::clamp(int(std::ceil(bbMaxY)) + 1, 0, hUp - 1);
        const QRect pasteRect(rx0, ry0, rx1 - rx0 + 1, ry1 - ry0 + 1);

        // inv_restored：cv2.warpAffine(restored, inv, size) → 采样 inv⁻¹·p（限 pasteRect）
        auto pasted = warpAffine3Rect(restored, 512, 512, inv, wUp, hUp, /*inverse=*/true,
                                      {0.f, 0.f, 0.f}, pasteRect);
        // 掩膜：与贴回同采样坐标（crop→image 逐点对齐），只取人脸椭圆区域
        auto soft = warpAffineRect(mask, 512, 512, inv, wUp, hUp, /*inverse=*/true, 0.f,
                                   pasteRect);

        const int rw = pasteRect.width(), rh = pasteRect.height();
        for (int yy = 0; yy < rh; ++yy) {
            const size_t base = size_t(pasteRect.y() + yy) * wUp + rx0;
            const size_t off = size_t(yy) * rw;
            for (int xx = 0; xx < rw; ++xx) {
                const float s = soft[off + xx];
                for (int c = 0; c < 3; ++c)
                    outPlanes[c][base + xx] =
                        s * pasted[c][off + xx] + (1.f - s) * outPlanes[c][base + xx];
            }
        }
        ++faceIdx;
        if (report(hi))
            return false;
    }

    result.faces = faceIdx;
    result.image = planesToImage255(outPlanes, wUp, hUp, /*bgr=*/true);
    return true;
}

bool detectFaceLandmarks(const QString &modelsDir, const QImage &input,
                         FaceLandmarks &result, QString &error)
{
    if (input.isNull()) {
        error = QStringLiteral("empty image");
        return false;
    }
    // 人脸三件套强制 CPU 口径（见 enhanceFaces 内注）：本检测只取 det 一个会话。
    const QString detPath = modelsDir + QStringLiteral("/face/detection_Resnet50_Final.onnx");
    std::shared_ptr<infer::OnnxSession> det = acquireSession(detPath, QStringLiteral("cpu"),
                                      {sessionKey(detPath, QStringLiteral("cpu"))}, &error);
    if (!det)
        return false;
    std::vector<Plane> img = imageToPlanes(input, /*bgr=*/true, 1.0);
    std::vector<FaceDet> faces;
    if (!runRetinaFace(*det, input.width(), input.height(), img, faces, error))
        return false;
    const FaceDet *best = nullptr;
    double bestArea = 0.0;
    const double scale = std::min(double(640) / input.width(), double(640) / input.height());
    for (const auto &f : faces) {
        if (f.landmarks.size() < 2)
            continue;
        const double area = (f.box[2] - f.box[0]) * double(f.box[3] - f.box[1]);
        if (!best || area > bestArea) {
            best = &f;
            bestArea = area;
        }
    }
    if (!best)
        return true;   // 没检到脸：result.points 空、无错误（调用方按失败口径处理）
    result.points.clear();
    for (const auto &p : best->landmarks)
        result.points.push_back({double(p[0]) / scale, double(p[1]) / scale});
    return true;
}

} // namespace superres
