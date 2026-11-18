#include "features/superres/Pipelines.h"

#include "features/superres/Onnx.h"
#include "features/superres/SuperResImg.h"

#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <thread>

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
// 一次加载（反序列化 + 图优化）要数秒，连续处理多张图每次都白等；不缓存则内存归零
// 但速度差。现在按「模型路径 + 设备串」缓存会话：复用零加载；每次 acquire 把不在
// keep 集合里的缓存条目立刻释放、keep 集合里闲置超时的也释放（与 FillModel 的
// LRU-1 + 闲置回收同口径）。换模型/换功能时旧会话当场归零，峰值驻留 ≈ 单个最大模型。
// ⚠️ 两个 feature 并发共用同一会话（如证件照与超分页都用 isnet-general）是允许的：
//    ORT 的 Run 线程安全；acquire/evict 用互斥锁串行。加载在锁内进行（本来就该串行）。
constexpr qint64 kSessionIdleMs = 10 * 60 * 1000;

struct CachedSession
{
    std::unique_ptr<OnnxSession> s;
    qint64 lastUseMs = 0;
};

// ⚠️ QHash 的值类型必须可拷贝（Qt6 重哈希按值拷节点，unique_ptr 间接也不行），
//    条目走 shared_ptr。
struct SessionCache
{
    QMutex mutex;
    QHash<QString, std::shared_ptr<CachedSession>> map;   // 键 = 模型路径 + '\n' + 设备串
};

SessionCache &sessionCache()
{
    static SessionCache c;
    return c;
}

QString sessionKey(const QString &modelPath, const QString &device)
{
    return modelPath + QLatin1Char('\n') + device;
}

// 取会话：命中复用并刷新时间戳；未命中新建（失败置 *error 返回 nullptr）。
// keepKeys 之外的缓存条目当场释放，keepKeys 里闲置超时的也释放。
OnnxSession *acquireSession(const QString &modelPath, const QString &device,
                            const QStringList &keepKeys, QString *error)
{
    SessionCache &c = sessionCache();
    QMutexLocker lock(&c.mutex);
    const QSet<QString> keep(keepKeys.cbegin(), keepKeys.cend());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = c.map.begin(); it != c.map.end();) {
        if (it.value() && keep.contains(it.key())
            && now - it.value()->lastUseMs <= kSessionIdleMs) {
            ++it;
            continue;
        }
        it = c.map.erase(it);
    }
    const QString key = sessionKey(modelPath, device);
    std::shared_ptr<CachedSession> &slot = c.map[key];
    if (slot && slot->s && slot->s->ok()) {
        slot->lastUseMs = now;
        return slot->s.get();
    }
    auto entry = std::make_unique<OnnxSession>();
    if (!entry->create(modelPath, device)) {
        if (error)
            *error = entry->error();
        c.map.remove(key);
        return nullptr;
    }
    slot = std::make_shared<CachedSession>();
    slot->s = std::move(entry);
    slot->lastUseMs = now;
    return slot->s.get();
}

} // namespace

std::vector<Plane> imageToPlanes(const QImage &image, bool bgr, double scale)
{
    QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    if (bgr)
        rgb.rgbSwap();
    const int width = rgb.width(), height = rgb.height();
    std::vector<Plane> p(3, Plane(size_t(width) * height));
    const int stride = rgb.bytesPerLine();
    for (int y = 0; y < height; ++y) {
        const uchar *line = rgb.constBits() + size_t(y) * stride;
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < 3; ++c)
                p[size_t(c)][(size_t(y) * width + x)] = float(line[x * 3 + c] * scale);
    }
    return p;
}


Upscaler::Upscaler(const QString &modelFile, int scale, int tile, int padding,
                   const QString &device)
    : session_(new OnnxSession)
{
    scale_ = scale;
    tile_ = tile;
    padding_ = padding;
    ok_ = session_->create(modelFile, device);
    if (!ok_)
        error_ = session_->error();
}

Upscaler::~Upscaler() = default;

namespace {

std::vector<std::array<int, 3>> axisSpans(int size, int tile, int pad)
{
    if (size <= tile)
        return {{0, 0, 0}};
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

} // namespace

bool Upscaler::run(const QImage &input, QImage &output, const Progress &progress, int &tiles)
{
    if (!ok_) {
        error_ = session_->error();
        return false;
    }
    QImage rgb = input.convertToFormat(QImage::Format_RGB888);
    const int width = rgb.width(), height = rgb.height();
    const int stride = rgb.bytesPerLine();

    std::vector<float> arr(size_t(3) * width * height);
    for (int y = 0; y < height; ++y) {
        const uchar *line = rgb.constBits() + size_t(y) * stride;
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < 3; ++c)
                arr[(size_t(c) * height + y) * width + x] = line[x * 3 + c] / 255.0f;
    }

    std::vector<float> out(size_t(3) * width * scale_ * height * scale_, 0.f);
    const auto ys = axisSpans(height, tile_, padding_);
    const auto xs = axisSpans(width, tile_, padding_);
    tiles = int(ys.size()) * int(xs.size());
    int done = 0;

    for (const auto &[y, padT, padB] : ys) {
        for (const auto &[x, padL, padR] : xs) {
            if (progress.tile && progress.tile(done, tiles))
                return false;
            const int ty0 = y - padT, tx0 = x - padL;
            const int th = std::min(tile_, height - ty0);
            const int tw = std::min(tile_, width - tx0);
            std::vector<float> tileArr(size_t(3) * th * tw);
            for (int c = 0; c < 3; ++c)
                for (int yy = 0; yy < th; ++yy)
                    memcpy(&tileArr[(size_t(c) * th + yy) * tw],
                           &arr[(size_t(c) * height + ty0 + yy) * width + tx0],
                           sizeof(float) * tw);

            std::vector<float> pred;
            if (!session_->run(tileArr, {1, 3, th, tw}, pred)) {
                error_ = session_->error();
                return false;
            }
            const int sh = pred.size() / 3 / (tw * scale_);
            const int oy = (y) * scale_, ox = (x) * scale_;
            const int validH = th - padT - padB, validW = tw - padL - padR;
            for (int c = 0; c < 3; ++c)
                for (int yy = 0; yy < validH * scale_; ++yy)
                    memcpy(&out[(size_t(c) * height * scale_ + oy + yy) * width * scale_ + ox],
                           &pred[(size_t(c) * sh + (padT * scale_) + yy) * tw * scale_
                                 + padL * scale_],
                           sizeof(float) * validW * scale_);
            ++done;
        }
    }

    QImage result(width * scale_, height * scale_, QImage::Format_RGB888);
    const int outStride = result.bytesPerLine();
    for (int y = 0; y < result.height(); ++y) {
        uchar *line = result.bits() + size_t(y) * outStride;
        for (int x = 0; x < result.width(); ++x)
            for (int c = 0; c < 3; ++c) {
                const float v = out[(size_t(c) * result.height() + y) * result.width() + x];
                line[x * 3 + c] = uchar(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
    }
    output = result;
    return true;
}


bool removeBackground(const QString &modelPath, const MattingKind kind, const QImage &input,
                      QImage &output, int threshold, const QString &device, QString &error,
                      const Progress &)
{
    // 设备串原样透传：多显卡机器上用户点名的可能是**某一块**（"dml:<显卡名>"），
    // 早先这里把非 cpu 一律改写成 "auto"，等于把「选哪块卡」的选择权丢了。
    OnnxSession *sess = acquireSession(modelPath, device,
                                       {sessionKey(modelPath, device)}, &error);
    if (!sess)
        return false;
    OnnxSession &session = *sess;
    const int S = kind == MattingKind::U2Net ? 320 : 1024;
    QImage rgba = input.convertToFormat(QImage::Format_ARGB32);
    const int width = rgba.width(), height = rgba.height();

    QImage small = rgba.scaled(S, S, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                       .convertToFormat(QImage::Format_RGB888);
    std::vector<float> x(size_t(3) * S * S);
    const int stride = small.bytesPerLine();
    // 归一化口径（与 rembg 各 session 的 predict 一一对应）：
    //   ImageNet 均值方差 —— U2Net（320²）与 BiRefNet / bria（1024²）
    //   仅 /255           —— isnet-anime（anime-seg 官方推理口径）
    //   (x-0.5)/1         —— isnet-general-use（rembg dis_general_use 的 normalize 口径）
    if (kind == MattingKind::U2Net || kind == MattingKind::BiRefNet) {
        static const float mean[3] = {0.485f, 0.456f, 0.406f};
        static const float stdv[3] = {0.229f, 0.224f, 0.225f};
        for (int y = 0; y < S; ++y) {
            const uchar *line = small.constBits() + size_t(y) * stride;
            for (int px = 0; px < S; ++px)
                for (int c = 0; c < 3; ++c)
                    x[(size_t(c) * S + y) * S + px] =
                        (line[px * 3 + c] / 255.0f - mean[c]) / stdv[c];
        }
    } else {
        const bool half = kind == MattingKind::IsnetGeneral;
        for (int y = 0; y < S; ++y) {
            const uchar *line = small.constBits() + size_t(y) * stride;
            for (int px = 0; px < S; ++px)
                for (int c = 0; c < 3; ++c)
                    x[(size_t(c) * S + y) * S + px] =
                        line[px * 3 + c] / 255.0f - (half ? 0.5f : 0.0f);
        }
    }
    std::vector<float> pred;
    if (!session.run(x, {1, 3, S, S}, pred)) {
        error = session.error();
        return false;
    }
    // BiRefNet：rembg 各 birefnet session 在 min-max 前先过 sigmoid —— 该模型原始 logit 带
    // 数百量级的正离群值（实测一张人像 max=+401），不过 sigmoid 直接 min-max 会把整幅主体
    // 压到阈值以下，只剩离群点（u2net/isnet 系无此步骤，min-max 直出）。
    if (kind == MattingKind::BiRefNet) {
        for (float &v : pred)
            v = 1.0f / (1.0f + std::exp(-v));
    }
    const float mn = *std::min_element(pred.begin(), pred.end());
    const float mx = *std::max_element(pred.begin(), pred.end());
    QImage alphaImg(S, S, QImage::Format_Grayscale8);
    for (int y = 0; y < S; ++y)
        for (int px = 0; px < S; ++px) {
            const float v = (pred[size_t(y) * S + px] - mn) / (mx - mn + 1e-8f);
            alphaImg.scanLine(y)[px] = uchar(std::clamp(v, 0.f, 1.f) * 255.f);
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

    QImage out = rgba;
    for (int y = 0; y < height; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        const uchar *alpha = alphaFull.constScanLine(y);
        for (int px = 0; px < width; ++px)
            line[px] = qRgba(qRed(line[px]), qGreen(line[px]), qBlue(line[px]), alpha[px]);
    }
    output = out;
    return true;
}


namespace {

// DDColor / DeOldify 共用：512² 3 通道灰度 RGB 直喂（灰度=L 通道置零 ab 经 labToRgb 折回）。
// runMulti 对 fp16 常驻图自动转码；输出按口径折算回 ab 两平面。
bool inferGray(OnnxSession &session, ColorizeKind kind, const QImage &rgb,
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
            float c[3] = {line[px * 3 + 2] / 255.0f, line[px * 3 + 1] / 255.0f,
                          line[px * 3] / 255.0f};
            float lab[3];
            rgbToLab(c, lab);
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
              const QString &device, QString &error)
{
    OnnxSession *sess = acquireSession(modelPath, device,
                                       {sessionKey(modelPath, device)}, &error);
    if (!sess)
        return false;
    QImage rgb = input.convertToFormat(QImage::Format_RGB888);
    const int width = rgb.width(), height = rgb.height();
    const int stride = rgb.bytesPerLine();

    // 原图 L 通道（float Lab, L∈[0,100]）
    Plane origL(size_t(width) * height);
    std::vector<float> rgbPix(size_t(width) * height * 3);
    for (int y = 0; y < height; ++y) {
        const uchar *line = rgb.constBits() + size_t(y) * stride;
        for (int px = 0; px < width; ++px)
            for (int c = 0; c < 3; ++c)
                rgbPix[(size_t(y) * width + px) * 3 + c] = line[px * 3 + c] / 255.0f;
    }
    for (size_t i = 0; i < size_t(width) * height; ++i) {
        float lab[3];
        rgbToLab(&rgbPix[i * 3], lab);
        origL[i] = lab[0];
    }

    Plane a, bch;   // 工作分辨率下的 ab，按口径推出后统一放大回原尺寸
    bool inferred = false;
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
bool runRetinaFace(OnnxSession &det, int width, int height, const std::vector<Plane> &img,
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
    OnnxSession *det = acquireSession(detPath, QStringLiteral("cpu"), keep, &why);
    if (!det) {
        error = why;
        return false;
    }
    OnnxSession *parse = acquireSession(parsePath, QStringLiteral("cpu"), keep, &why);
    if (!parse) {
        error = why;
        return false;
    }
    OnnxSession *gfpgan = acquireSession(gfpPath, QStringLiteral("cpu"), keep, &why);
    if (!gfpgan) {
        error = why;
        return false;
    }

    std::vector<Plane> img = imageToPlanes(input, /*bgr=*/true, 1.0);
    const int width = input.width(), height = input.height();

    int wUp = width * upscaleFactor, hUp = height * upscaleFactor;
    std::vector<Plane> outPlanes = img;
    if (bgUpscale2x) {
        Upscaler up(upscaleModelFile, 2, 256, 32, device);
        if (!up.ok()) { error = up.error(); return false; }
        QImage upImg;
        int tiles = 0;
        if (!up.run(input, upImg, progress, tiles)) { error = up.error(); return false; }
        outPlanes = imageToPlanes(upImg, /*bgr=*/true, 1.0);
        wUp = upImg.width(); hUp = upImg.height();
    }

    std::vector<FaceDet> faces;
    if (!runRetinaFace(*det, width, height, img, faces, error))
        return false;
    const double scale = std::min(double(640) / width, double(640) / height);

    const auto tpl = faceTemplate();
    int faceIdx = 0;
    for (auto &f : faces) {
        if (progress.tile && progress.tile(faceIdx, int(faces.size()) * 2))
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
        // inv_restored：cv2.warpAffine(restored, inv, size) → 采样 inv⁻¹·p
        auto pasted = warpAffine3(restored, 512, 512, inv, wUp, hUp, /*inverse=*/true,
                                  {0.f, 0.f, 0.f});
        // 掩膜：与贴回同采样坐标（crop→image 逐点对齐），只取人脸椭圆区域
        auto soft = warpAffine(mask, 512, 512, inv, wUp, hUp, /*inverse=*/true, 0.f);

        for (int c = 0; c < 3; ++c)
            for (size_t i = 0; i < size_t(wUp) * hUp; ++i)
                outPlanes[c][i] = soft[i] * pasted[c][i] + (1.f - soft[i]) * outPlanes[c][i];
        ++faceIdx;
        if (progress.tile && progress.tile(int(faces.size()) + faceIdx, int(faces.size()) * 2))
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
    OnnxSession *det = acquireSession(detPath, QStringLiteral("cpu"),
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
