// 抹除算法之六/七：AI 模型修补（LaMa / MI-GAN，本地 ONNX 推理）。
// 两份模型接口不同，各自实测对齐（见 models/checksums.sha256 与 download_models.sh 注释）：
//   lama_fp32.onnx (Carve 移植 big-lama, Apache-2.0) —— 定死 512×512 输入，
//       image = RGB/255 float32 CHW，mask = {0,1} float32（1 = 修补区），
//       output [1,3,512,512] 0..255 float，洞外逐字节等于输入。
//   migan512.onnx (imagingforgood, Apache-2.0) —— UINT8 进出、HWC 之外的 CHW 排布、
//       尺寸任意（实测 300×200 也通），掩码约定**反着**：0 = 修补区，255 = 保留。
//   mat_places512_single.onnx (HF Acly/MAT 镜像官方 MAT Places512 权重, ⚠️ CC BY-NC 非商用)
//       —— IO 与 lama_fp32 完全同口径（定死 512×512、float 进出、mask {0,1}、洞外=输入），
//       DML init 实测 E_INVALIDARG ⇒ 先试 DirectML，失败落 CPU。
//   biglama_sf.onnx (HF smile-forge/big-lama-onnx 固定副本 Craftimon/big-lama-onnx,
//       Apache-2.0)：动态 H/W（8 倍数）、float 进出，输入 rgb/mask、输出 inpainted
//       （0..1，图内已合成洞外像素），mask 1=洞。Fourier 的 FFT 改写成 matmul ⇒ CPU/GPU
//       都能跑；引擎沿用 512² 窗口喂图，输出 ×255 后只写洞内。DML 在 Reshape 节点实测失败，
//       先试 DirectML、失败落 CPU；IMTOOL_FILLMODEL_DEVICE 可强制指定设备。
//   ⚠️ lama/manga/mat 三件常驻为 weight-fp16 dequant 版（tools/superres/inpaint_dequant.py：
//       大权重张量存 fp16 + Cast 回 fp32，计算图不动；体积约减半，实测洞内 PSNR
//       manga 116dB / lama 62dB / mat 168dB，CPU 速度不变；超 fp16 上限的 BN 统计与
//       <16384 元素的小张量保持 fp32——溢出与 eps 舍零是两个已踩过的坑）。
// 六档 AI 模型都只把洞内像素写回（洞外一字节不动，与 Texture2 同口径），alpha 通道原样保留。
// 设备与运行时统一由 infer::DevicePlan 决定（见 aiDevicePreference），
// 会话一律是 infer::OnnxSession —— 本文件不再自管任何 OrtApi / dll 句柄。

#include "features/edit/Inpaint.h"
#include "features/edit/InpaintInternal.h"

#include "infer/DevicePlan.h"
#include "infer/OnnxSession.h"
#include "features/superres/SuperRes.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QRect>
#include <QString>

#include <algorithm>
#include <cstring>
#include <memory>
#include <random>

#include "onnxruntime_c_api.h"

namespace algo {
namespace detail {

namespace {

// 模型修补失败原因（单一静态 + 互斥锁）。写：fillModel（工作线程）；读：UI 落地段。
QString g_modelErr;
QMutex g_errMutex;

void setModelError(const QString &e)
{
    QMutexLocker lock(&g_errMutex);
    g_modelErr = e;
}

// 8 邻接统计掩码里的独立选区数，找到 2 个即返回（辅助洞只在恰好 1 个时启用）。
int countRegions(const std::vector<quint8> &bits, int w, int h)
{
    std::vector<quint8> seen(size_t(w) * size_t(h), 0);
    int regions = 0;
    for (int y = 0; y < h && regions < 2; ++y) {
        for (int x = 0; x < w && regions < 2; ++x) {
            const size_t start = size_t(y) * size_t(w) + size_t(x);
            if (!bits[start] || seen[start])
                continue;
            ++regions;
            std::vector<size_t> queue;
            queue.push_back(start);
            seen[start] = 1;
            for (size_t head = 0; head < queue.size(); ++head) {
                const int cy = int(queue[head] / size_t(w));
                const int cx = int(queue[head] % size_t(w));
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!dx && !dy)
                            continue;
                        const int nx = cx + dx, ny = cy + dy;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                            continue;
                        const size_t ni = size_t(ny) * size_t(w) + size_t(nx);
                        if (!bits[ni] || seen[ni])
                            continue;
                        seen[ni] = 1;
                        queue.push_back(ni);
                    }
                }
            }
        }
    }
    return regions;
}

// AI 模型修补单一选区时规划远处辅助洞：以图幅 + 选区位置为准，把辅助洞推向
// 选区对侧最空旷方向、尽量靠近图边；辅助洞很小，主洞缩放留下限。
// dimCap = 各档模型窗口缩放上限（LaMa/AOT 460、漫画 928、MI-GAN 512），约束辅助洞
// 距离：并集缩放后主洞尺寸不低于洞尺寸的 dimCap/100 倍。四档 AI 模式共用。
QRect planAuxHole(const QRect &main, int w, int h, int dimCap)
{
    const int shortSide = std::min(w, h);
    const QPoint c = main.center();
    // 种子只由输入几何决定：随机化只让结果与门禁日志不可复现，位置分布并不需要随机。
    std::mt19937 rng(quint32(main.x()) * 73856093u ^ quint32(main.y()) * 19349663u
                     ^ quint32(w) * 83492791u ^ quint32(h) * 2654435761u
                     ^ quint32(dimCap) * 40503u);

    const int aw = std::clamp(int(shortSide * 0.02), 24, std::max(24, main.width() / 3));
    const int ah = std::clamp(int(shortSide * 0.02), 24, std::max(24, main.height() / 3));
    // 四方向可用空间：中心到边界 - 辅助洞半尺寸 - 边距
    const int room[4] = {
        c.x() - aw / 2 - 8,
        w - c.x() - aw / 2 - 8,
        c.y() - ah / 2 - 8,
        h - c.y() - ah / 2 - 8
    };
    // 主洞缩放下限：并集 ≤ dimCap*(主洞尺寸/100) ⇒ 距离上限
    const int mainS = std::max(main.width(), main.height());
    const int dCap = std::max(0, int(double(dimCap) * mainS / 100.0) - mainS / 2 - aw / 2);
    // 选最空旷方向，推进到近图边（room 的 78%~92%），并受 dCap 约束。
    int best = 0;
    for (int i = 1; i < 4; ++i)
        if (room[i] > room[best])
            best = i;
    if (room[best] < mainS)
        return {};
    const int d = int(room[best] * std::uniform_real_distribution<double>(0.78, 0.92)(rng));
    const int dd = std::max(mainS, std::min(d, std::min(room[best], dCap)));
    const QPoint ac = best == 0 ? QPoint(c.x() - dd, c.y())
                     : best == 1 ? QPoint(c.x() + dd, c.y())
                     : best == 2 ? QPoint(c.x(), c.y() - dd)
                                 : QPoint(c.x(), c.y() + dd);
    return QRect(ac.x() - aw / 2, ac.y() - ah / 2, aw, ah);
}

// 8U 3 通道双线性缩放（HWC 交错，源 = RGB888 即每像素 3 字节），半像素中心映射
// —— 同 FillSample.cpp resizeBilinearU8 的口径。⚠️ 步长是 3：源是 convertToFormat(RGB888) 的产物。
// ⚠️ 逐输出行做水平+垂直插值（旧版先把整幅源的水平插值结果存进 sh×dw×3 的 float 中间
// 缓冲，大图上这一块瞬时就是几百 MB）。单行缓存让上采样时共享同一源行的输出行不重复
// 插值。与旧版逐字节同值：水平插值公式、垂直混合的运算顺序都没变，只是改了先后次序。
// ⚠️ 行缓冲用 (数量, 0.0f) 两参构造：单参圆括号会被读成函数声明（most-vexing-parse），
//    单值花括号会被读成 initializer_list（只有一个 float → horizRow 越界写堆，踩过）。
void resizeU8Hwc3(const uchar *src, int sstride, int sw, int sh,
                  std::vector<uchar> &dst, int dw, int dh)
{
    dst.assign(size_t(dw) * size_t(dh) * 3, 0);
    std::vector<float> row0(size_t(dw) * 3, 0.0f), row1(size_t(dw) * 3, 0.0f);
    int cached0 = -1, cached1 = -1;
    const float fx = float(sw) / float(dw);
    auto horizRow = [&](int sy, std::vector<float> &out) {
        const uchar *srow = src + size_t(sy) * size_t(sstride);
        for (int x = 0; x < dw; ++x) {
            float sx = (float(x) + 0.5f) * fx - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            int x0 = int(sx);
            if (x0 > sw - 1) x0 = sw - 1;
            const int x1 = (x0 + 1 < sw) ? x0 + 1 : x0;
            const float wx = sx - float(x0);
            const uchar *p0 = srow + size_t(x0) * 3;
            const uchar *p1 = srow + size_t(x1) * 3;
            float *h = out.data() + size_t(x) * 3;
            for (int c = 0; c < 3; ++c) {
                const float v0 = float(p0[c]);
                h[c] = v0 + (float(p1[c]) - v0) * wx;
            }
        }
    };
    const float fy = float(sh) / float(dh);
    for (int y = 0; y < dh; ++y) {
        float sy = (float(y) + 0.5f) * fy - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        int y0 = int(sy);
        if (y0 > sh - 1) y0 = sh - 1;
        const int y1 = (y0 + 1 < sh) ? y0 + 1 : y0;
        const float wy = sy - float(y0);
        if (cached0 != y0) { horizRow(y0, row0); cached0 = y0; }
        if (cached1 != y1) { horizRow(y1, row1); cached1 = y1; }
        uchar *out = dst.data() + size_t(y) * size_t(dw) * 3;
        for (int i = 0; i < dw * 3; ++i) {
            const float v = row0[size_t(i)] + (row1[size_t(i)] - row0[size_t(i)]) * wy;
            int iv = int(v + 0.5f);
            if (iv < 0) iv = 0;
            else if (iv > 255) iv = 255;
            out[i] = uchar(iv);
        }
    }
}

// 8U 单通道（掩码）双线性 + 阈值二值化，与上面同映射（同样逐输出行 + 单行缓存，无整幅中间缓冲）。
void resizeMaskU8(const uchar *src, int sstride, int sw, int sh,
                  std::vector<uchar> &dst, int dw, int dh)
{
    dst.assign(size_t(dw) * size_t(dh), 0);
    std::vector<float> row0(size_t(dw), 0.0f), row1(size_t(dw), 0.0f);
    int cached0 = -1, cached1 = -1;
    const float fx = float(sw) / float(dw);
    auto horizRow = [&](int sy, std::vector<float> &out) {
        const uchar *srow = src + size_t(sy) * size_t(sstride);
        for (int x = 0; x < dw; ++x) {
            float sx = (float(x) + 0.5f) * fx - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            int x0 = int(sx);
            if (x0 > sw - 1) x0 = sw - 1;
            const int x1 = (x0 + 1 < sw) ? x0 + 1 : x0;
            const float wx = sx - float(x0);
            out[x] = float(srow[x0]) + (float(srow[x1]) - float(srow[x0])) * wx;
        }
    };
    const float fy = float(sh) / float(dh);
    for (int y = 0; y < dh; ++y) {
        float sy = (float(y) + 0.5f) * fy - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        int y0 = int(sy);
        if (y0 > sh - 1) y0 = sh - 1;
        const int y1 = (y0 + 1 < sh) ? y0 + 1 : y0;
        const float wy = sy - float(y0);
        if (cached0 != y0) { horizRow(y0, row0); cached0 = y0; }
        if (cached1 != y1) { horizRow(y1, row1); cached1 = y1; }
        uchar *out = dst.data() + size_t(y) * size_t(dw);
        for (int x = 0; x < dw; ++x) {
            const float v = row0[size_t(x)] + (row1[size_t(x)] - row0[size_t(x)]) * wy;
            out[x] = (v >= 127.5f) ? uchar(255) : uchar(0);
        }
    }
}

// 会话缓存：模型只在首次用到时加载；removeRegion 都在同一个 QtConcurrent 工作线程里
// 顺序执行，锁只为「万一并发」兜底，不追求读并行。
// ⚠️ 驻留上限（内存优化）：六档模型权重都不小（lama/漫画 ~210MB、mat ~280MB fp32），
//    以前一经使用就常驻到进程退出，六档都试一遍 ≈ 1GB+。现在进程内**最多驻留一个
//    模型的会话**（换档即释放）+ 同档闲置超时释放（见 evictStale）+ 界面空闲定时/切页
//    调 releaseModelSessions() 清空。换档/闲置后重建多花一次模型加载（1~2s，相对一次
//    推理本身秒级～几十秒可接受）。
// ⚠️ 槽里放 shared_ptr：工作线程推理期间攥着一份，空闲释放只清缓存引用，不会把在途
//    会话拆掉（与 superres 的 SessionCache 同口径）。
constexpr qint64 kSessionIdleMs = 10 * 60 * 1000;

struct ModelSlot
{
    std::shared_ptr<infer::OnnxSession> s;
    bool gpu = false;          // 会话最终是否跑在 DML 上（OnnxSession::dmlActive）
    bool gpuDisabled = false;  // LaMa：DML 建会话成功但 Run 失败 → 本进程后续只用 CPU
                               //（进程级事实，evictStale 释放会话也不清它）
    qint64 lastUseMs = 0;
};

struct ModelSessions
{
    QMutex mutex;
    ModelSlot lama;
    ModelSlot bigLama;
    ModelSlot migan;
    ModelSlot aot;     // aot 恒走 CPU；anime / big-lama / mat 独显优先（见 ensureSession）
    ModelSlot anime;
    ModelSlot mat;
};

ModelSessions &sessions()
{
    // 进程退出不析构：DML 会话在静态析构期释放会卡住退出（见 Pipelines.cpp 的 upscalerCache）
    static ModelSessions *s = new ModelSessions;
    return *s;
}

// 在 models 根候选（superres::defaultModelRoots）下找 <root>/inpaint/<file>。
QString findModelFile(const QString &file)
{
    const QStringList roots = superres::defaultModelRoots();
    for (const QString &r : roots) {
        const QString p = r + QStringLiteral("/inpaint/") + file;
        if (QFileInfo::exists(p))
            return p;
    }
    return QString();
}

// 各档 AI 抹除的设备偏好（统一由 DevicePlan 的档位表达）：
//   LaMa / MI-GAN —— Auto：独显 → 核显 → CPU，Run 中途失败由会话自己降到下一档；
//   big-lama —— Discrete：DML 的 Reshape 节点实测失败，先试 DML 再落 CPU；
//   AOT      —— Cpu；
//   动漫     —— Discrete：独显优先，失败落 CPU；
//   MAT      —— Discrete：DML init 报 E_INVALIDARG，先试 DML 再落 CPU。
// 全项目只有一套 DML 版运行时；CPU EP 与旧 pypi 版逐字节一致（samplebench 6 组 sha256 实测）。
infer::DevicePreference aiDevicePreference(RemoveMode mode)
{
    switch (mode) {
    case RemoveMode::AiAot:     return infer::DevicePreference::Cpu;
    case RemoveMode::AiAnime:   return infer::DevicePreference::Discrete;
    case RemoveMode::AiBigLama: return infer::DevicePreference::Discrete;
    case RemoveMode::AiMat:     return infer::DevicePreference::Discrete;
    default:                    return infer::DevicePreference::Auto;
    }
}

// 各档模型的输入/输出名（模型级口径，集中一处；改档只动这张表）。
struct ModelIo
{
    const char *image;
    const char *mask;
    const char *out;
};

ModelIo modelIo(RemoveMode mode)
{
    switch (mode) {
    case RemoveMode::AiBigLama: return {"rgb", "mask", "inpainted"};
    case RemoveMode::AiMigan:   return {"image", "mask", "result"};
    case RemoveMode::AiAot:     return {"image", "mask", "painted_image"};
    case RemoveMode::AiAnime:   return {"image", "mask", "inpainted"};
    default:                    return {"image", "mask", "output"};   // LaMa / MAT
    }
}

// 确保对应会话就绪。失败时 error 给出原因（模型缺失 / 运行时缺失 / 会话创建失败）。
bool ensureSession(RemoveMode mode, std::shared_ptr<infer::OnnxSession> *out,
                   bool *gpuOut, QString *error)
{
    ModelSessions &s = sessions();
    QMutexLocker lock(&s.mutex);
    ModelSlot *slot = nullptr;
    const char *file = nullptr;
    switch (mode) {
    case RemoveMode::AiLama:
        slot = &s.lama;
        file = "lama_fp32.onnx";
        break;
    case RemoveMode::AiBigLama:
        slot = &s.bigLama;
        file = "biglama_sf.onnx";
        break;
    case RemoveMode::AiMigan:
        slot = &s.migan;
        file = "migan512.onnx";
        break;
    case RemoveMode::AiAot:
        slot = &s.aot;
        file = "aotgan.onnx";
        break;
    case RemoveMode::AiAnime:
        slot = &s.anime;
        file = "lama_manga.onnx";
        break;
    case RemoveMode::AiMat:
        slot = &s.mat;
        file = "mat_places512_single.onnx";
        break;
    default:
        *error = QStringLiteral("非模型修补模式");
        return false;
    }
    if (slot->s && slot->s->ok()) {
        slot->lastUseMs = QDateTime::currentMSecsSinceEpoch();
        *out = slot->s;
        *gpuOut = slot->gpu;
        return true;
    }
    const QString path = findModelFile(QString::fromUtf8(file));
    if (path.isEmpty()) {
        *error = QStringLiteral("找不到模型 %1（放进 models/inpaint/ 再试，"
                                "或跑 tools/superres/download_models.sh）").arg(file);
        return false;
    }
    // 设备口径：IMTOOL_FILLMODEL_DEVICE 覆盖一切；否则一律按 aiDevicePreference 表，
    // 参数页关掉 GPU 时 LaMa / big-lama / 动漫落 CPU（AOT 本就 CPU，MAT / MI-GAN 保留原口径）。
    const QString appDir = QCoreApplication::applicationDirPath();
    QString device;
    if (const QString env = qEnvironmentVariable("IMTOOL_FILLMODEL_DEVICE"); !env.isEmpty())
        device = env;
    else if (slot->gpuDisabled && (mode == RemoveMode::AiLama || mode == RemoveMode::AiBigLama
                                   || mode == RemoveMode::AiAnime))
        device = QStringLiteral("cpu");
    else
        device = infer::preferenceKey(aiDevicePreference(mode));
    if (!infer::OnnxSession::prepareRuntime(appDir)) {
        *error = infer::OnnxSession::lastError();
        return false;
    }
    slot->s = std::make_shared<infer::OnnxSession>();
    if (!slot->s->create(path, device)) {
        *error = slot->s->error();
        slot->s.reset();
        return false;
    }
    slot->gpu = slot->s->dmlActive();
    slot->lastUseMs = QDateTime::currentMSecsSinceEpoch();
    *out = slot->s;
    *gpuOut = slot->gpu;
    return true;
}

// LaMa / big-lama / 动漫的 GPU 会话 Run 失败（设备丢失 / 显存不足 / 个别驱动差异）后，
// 会话已按候选序列自己降到 CPU —— 把「本进程这档不再试 GPU」记到槽上，下次建会话直接走 CPU。
// 同档 CPU/GPU 输出实测最大差 1/255，回退不必换模型文件。
void markGpuDisabled(RemoveMode mode)
{
    ModelSessions &s = sessions();
    QMutexLocker lock(&s.mutex);
    ModelSlot *slot = nullptr;
    switch (mode) {
    case RemoveMode::AiBigLama: slot = &s.bigLama; break;
    case RemoveMode::AiLama:    slot = &s.lama;    break;
    case RemoveMode::AiMigan:   slot = &s.migan;   break;
    case RemoveMode::AiAnime:   slot = &s.anime;   break;
    default: return;
    }
    slot->gpu = false;
    slot->gpuDisabled = true;
}

// ---- 会话驻留回收（evictStale） ----
// 释放「非本次模式」的全部会话槽，以及本次模式闲置超过 kSessionIdleMs 的会话。
// ⚠️ 这里只在下一次 fillModel 进入时跑；「跑完一次就再不碰」的情况由界面空闲定时 /
//    切页调 releaseModelSessions() 兜底（见 EditPage::scheduleModelRelease）。
void evictStale(RemoveMode mode)
{
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    ModelSessions &s = sessions();
    QMutexLocker lock(&s.mutex);
    struct SlotRef
    {
        ModelSlot *slot;
        RemoveMode mode;
    };
    const SlotRef refs[] = {
        {&s.lama, RemoveMode::AiLama},   {&s.bigLama, RemoveMode::AiBigLama},
        {&s.migan, RemoveMode::AiMigan}, {&s.aot, RemoveMode::AiAot},
        {&s.anime, RemoveMode::AiAnime}, {&s.mat, RemoveMode::AiMat},
    };
    for (const SlotRef &r : refs) {
        if (!r.slot->s)
            continue;
        if (r.mode == mode && nowMs - r.slot->lastUseMs < kSessionIdleMs)
            continue;
        r.slot->s.reset();
    }
}

} // namespace（查找/会话/缩放助手到此为止）

} // namespace detail

// 清空全部模型会话。界面空闲定时 / 切走编辑页时调 —— evictStale 只在下一次 fillModel
// 进入时才回收，用户跑完一次就不管的话那几百 MB 会一直留着。
// ⚠️ 在途推理安全：工作线程手里的 shared_ptr 会把会话活到本次推理结束。
void detail::releaseModelSessions()
{
    ModelSessions &s = sessions();
    QMutexLocker lock(&s.mutex);
    for (ModelSlot *slot : {&s.lama, &s.bigLama, &s.migan, &s.aot, &s.anime, &s.mat})
        slot->s.reset();
}

int detail::modelSessionCount()
{
    ModelSessions &s = sessions();
    QMutexLocker lock(&s.mutex);
    int n = 0;
    for (ModelSlot *slot : {&s.lama, &s.bigLama, &s.migan, &s.aot, &s.anime, &s.mat})
        n += (slot->s && slot->s->ok()) ? 1 : 0;
    return n;
}

// ---- algo 层公开接口（Inpaint.h 声明） ----

QString lastInpaintModelError()
{
    QMutexLocker lock(&detail::g_errMutex);
    return detail::g_modelErr;
}

namespace detail {

void setInpaintModelError(const QString &e)
{
    setModelError(e);
}

void resetInpaintModelError()
{
    setModelError(QString());
}

// 模型修补主入口。bits = 洞掩码（0/1，已按 opt.dilate 外扩）。auxHole = 修补时添加
// 辅助选区开关。失败时把 lastInpaintModelError 置为原因并返回 false（img 保持不变）。
bool fillModel(QImage &img, const std::vector<quint8> &bits, int w, int h, RemoveMode mode,
               bool auxHole)
{
    setModelError(QString());
    auto setError = [](const QString &e) { setModelError(e); };
    // 会话驻留回收：非本档会话立刻释放，本档闲置超时也释放（见 evictStale 注释）。
    evictStale(mode);

    if (int(bits.size()) < w * h)
        return false;

    // 洞包围盒
    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        const quint8 *row = bits.data() + size_t(y) * size_t(w);
        for (int x = 0; x < w; ++x) {
            if (!row[x])
                continue;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    if (maxX < 0)
        return true;   // 空洞：无事可做，不算失败
    const bool singleRegion = countRegions(bits, w, h) == 1;

    // 辅助洞规划（AI 五档共用）：单一选区时在远处添一个只进模型、不写回的小洞（AOT
    // 实测提升明显，其余四档同样适用）。多选区不启用——多洞本身就是分布。距离上限按
    // 各档窗口缩放上限折算，保证并集缩放后主洞不过分变小。
    // ⚠️ LaMa/AOT/MAT 定死 512² 画布（460）、漫画动态 1024（928）、MI-GAN 512 名义（512）。
    const int auxDimCap = (mode == RemoveMode::AiAnime) ? 928
                        : (mode == RemoveMode::AiMigan) ? 512 : 460;
    const QRect aux = (singleRegion && auxHole)
        ? planAuxHole(QRect(minX, minY, maxX - minX + 1, maxY - minY + 1), w, h, auxDimCap)
        : QRect();
    const bool hasAux = !aux.isEmpty();
    const int ux0 = hasAux ? std::min(minX, aux.left()) : minX;
    const int uy0 = hasAux ? std::min(minY, aux.top()) : minY;
    const int ux1 = hasAux ? std::max(maxX, aux.right()) : maxX;
    const int uy1 = hasAux ? std::max(maxY, aux.bottom()) : maxY;

    // 裁剪框 = 洞∪辅助洞 bbox + 邻域 margin（上下文越多修复越有据可依），夹到图界。
    const int bw = ux1 - ux0 + 1;
    const int bh = uy1 - uy0 + 1;
    const int margin = std::clamp(std::max(bw, bh), 64, 256);
    const QRect crop(std::max(0, ux0 - margin), std::max(0, uy0 - margin),
                     std::min(w, ux1 + margin + 1) - std::max(0, ux0 - margin),
                     std::min(h, uy1 + margin + 1) - std::max(0, uy0 - margin));

    std::shared_ptr<infer::OnnxSession> sess;
    bool sessGpu = false;              // 会话是否真跑在 GPU EP（DirectML）上
    QString why;
    // 六档统一：设备偏好与运行时由 ensureSession 按 DevicePlan 的档位决定，
    // 不再有「主 dll 失败再换 CPU 版 dll」的二次兜底。
    if (!ensureSession(mode, &sess, &sessGpu, &why)) {
        setError(why);
        return false;
    }

    // 裁剪区像素（RGB）与掩码。源图是 ARGB32（removeRegion 已转）。
    QImage cropImg = img.copy(crop).convertToFormat(QImage::Format_RGB888);
    const int cw = cropImg.width(), ch = cropImg.height();
    // bits 是 0/1 位图；这里抬成 0/255 —— LaMa 路径要对它做双线性 + ≥127.5 二值化，
    // 0/1 直喂会被阈值卡成全 0（空掩码 → LaMa 原样返回 → 洞「没有效果」），MI-GAN 只判非零不受影响。
    std::vector<uchar> cropMask(size_t(cw) * size_t(ch), 0);
    for (int y = 0; y < ch; ++y) {
        const quint8 *src = bits.data() + size_t(crop.y() + y) * size_t(w) + size_t(crop.x());
        uchar *dst = cropMask.data() + size_t(y) * size_t(cw);
        for (int x = 0; x < cw; ++x)
            dst[x] = src[x] ? 255 : 0;
    }

    const int kFloat = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
    const int kUint8 = ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8;
    std::vector<std::vector<float>> outs;

    // 调试落盘（设了 IMTOOL_FILLMODEL_DEBUG 才落，不影响功能路径）：把模型实际吃到的输入 / 原始输出
    // 存成 PNG，落在环境变量值指定的目录（空值 = 系统临时目录），用来对齐接口 —— tools/usercase.cpp
    // 会回读其中的 CHW 张量。⚠️ 两个 lambda 对应两种真实数据排布：把 uchar 缓冲转 (const float*)
    // 来喂会越界读段错误（首版踩过）；通道平面优先（CHW）的数据按交错（HWC）读会把三个平面
    // 混采成灰噪 —— 平面优先的先转成交错再喂。
    const bool dbg = qEnvironmentVariableIsSet("IMTOOL_FILLMODEL_DEBUG");
    QString dbgDir = qEnvironmentVariable("IMTOOL_FILLMODEL_DEBUG");
    if (dbgDir.isEmpty())
        dbgDir = QDir::tempPath();
    auto dbgFile = [&dbgDir](const QString &name, const char *ext) {
        return QDir(dbgDir).filePath(QStringLiteral("dbg_%1.%2").arg(name, QLatin1String(ext)));
    };
    auto dbgSaveU8 = [&](const QString &name, const uchar *data, int w, int h, int ch, int stride) {
        if (!dbg)
            return;
        QImage im(w, h, QImage::Format_Grayscale8);
        for (int y = 0; y < h; ++y) {
            uchar *line = im.scanLine(y);
            for (int x = 0; x < w; ++x)
                line[x] = data[size_t(y) * size_t(stride) + size_t(x) * size_t(ch)];
        }
        im.save(dbgFile(name, "png"));
    };
    auto dbgSaveRgb = [&](const QString &name, const uchar *data, int w, int h, int stride) {
        if (!dbg)
            return;
        QImage im(data, w, h, stride, QImage::Format_RGB888);
        im.save(dbgFile(name, "png"));
    };
    // 通道平面优先（CHW，每平面 w×h 连排）的 u8 → 交错（HWC）后落盘。
    auto dbgSavePlanes = [&](const QString &name, const uchar *data, int w, int h) {
        if (!dbg)
            return;
        const size_t plane = size_t(w) * size_t(h);
        std::vector<uchar> hwc(plane * 3);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < w * h; ++i)
                hwc[size_t(i) * 3 + size_t(c)] = data[size_t(c) * plane + size_t(i)];
        dbgSaveRgb(name, hwc.data(), w, h, w * 3);
    };

    if (mode == RemoveMode::AiLama || mode == RemoveMode::AiAnime || mode == RemoveMode::AiAot
        || mode == RemoveMode::AiMat || mode == RemoveMode::AiBigLama) {
        // LaMa/AOT/MAT 定死 512²；smile-forge big-lama 的图支持动态尺寸（8 倍数），这里
        // 仍按 512² 窗口喂以对齐既有上下文/辅助洞口径；漫画版是动态尺寸（8 倍数）。
        // ⚠️⚠️ 实测结论：洞内容必须保持**原生分辨率**——任何重缩放（等比缩小或双向拉伸）
        // 都会让 LaMa 半保留洞内容（蓝占位洞只清掉一小条，python/C++ 双侧一致复现）；
        // 原生 512 窗口 + 补边则洞内完全重生成（蓝残留 0.000）。
        // 所以：优先取「洞 bbox + 上下文」的**原生分辨率**窗口，洞本身超过上限才等比缩小。
        // image/255，mask 二值 {0,1}（1 = 修补），模型视野外补边掩码为 0（= 保留）。
        // 窗口以「洞∪辅助洞」并集为准（辅助洞在外层已规划，hasAux/ux0..uy1 直接用）。
        const bool fixed512 = (mode != RemoveMode::AiAnime);   // LaMa/AOT/MAT 定死 512²，漫画动态
        const int dimCap = fixed512 ? 460 : 928;               // 洞超过上限才缩（动态版窗口≤1024）
        const double scale = std::min({1.0, double(dimCap) / bw, double(dimCap) / bh});
        const int uwS = std::max(1, int(std::lround(bw * scale)));
        const int uhS = std::max(1, int(std::lround(bh * scale)));
        int marginS = fixed512
            ? std::min({48, (512 - uwS) / 2, (512 - uhS) / 2})
            : 48;
        marginS = std::max(marginS, 8);
        // ⚠️ 窗口上限：fixed512 的画布就是 512；动态版（漫画）画布可达 1024，上限照抄 512
        // 会把并集 bbox 宽/高 >416 的洞截出窗外（两个独立选区的并集轻松超），窗外掩码
        // 永不写回 → 表现为「多选区不起作用」。uwS ≤ dimCap=928 ⇒ uwS+96 ≤ 1024 恰好装下。
        const int winCap = fixed512 ? 512 : 1024;
        int wwS = std::min(winCap, uwS + 2 * marginS);
        int whS = std::min(winCap, uhS + 2 * marginS);
        if (!fixed512) {
            // 动态版：窗口原生分辨率直喂，宽高向上取整到 8 的倍数（图内位置编码对齐要求）
            wwS = std::min(((wwS + 7) / 8) * 8, 1024);
            whS = std::min(((whS + 7) / 8) * 8, 1024);
        }
        // 窗口（原图坐标）：以并集中心为中心，尺寸按 scale 折算回原生分辨率
        const int wwO = std::clamp(int(std::lround(wwS / scale)), 1, w);
        const int whO = std::clamp(int(std::lround(whS / scale)), 1, h);
        const int bcx = (ux0 + ux1) / 2;
        const int bcy = (uy0 + uy1) / 2;
        const int wx0 = std::clamp(bcx - wwO / 2, 0, w - wwO);
        const int wy0 = std::clamp(bcy - whO / 2, 0, h - whO);

        QImage winImg = img.copy(wx0, wy0, wwO, whO).convertToFormat(QImage::Format_RGB888);
        std::vector<uchar> winMask(size_t(wwO) * size_t(whO), 0);
        for (int y = 0; y < whO; ++y) {
            const quint8 *src = bits.data() + size_t(wy0 + y) * size_t(w) + size_t(wx0);
            uchar *dst = winMask.data() + size_t(y) * size_t(wwO);
            for (int x = 0; x < wwO; ++x)
                dst[x] = src[x] ? 255 : 0;
        }
        // 辅助洞只进模型不写回：在窗口掩码里点亮，后面照常 resize 进画布。
        if (hasAux) {
            const int ax = aux.left() - wx0, ay = aux.top() - wy0;
            for (int y = std::max(0, ay); y < std::min(whO, ay + aux.height()); ++y) {
                const int x0 = std::max(0, ax), x1 = std::min(wwO, ax + aux.width());
                if (x1 > x0)
                    std::memset(winMask.data() + size_t(y) * size_t(wwO) + x0, 255,
                                size_t(x1 - x0));
            }
        }

        // 内容 = 窗口缩放到 wwS×whS（scale=1 且无取整差时直拷）。AOT/漫画/smile-forge
        // big-lama 输出 0..1 → ×255，其余模型输出 0..255。
        const float outScale = (mode == RemoveMode::AiAot || mode == RemoveMode::AiAnime
                                || mode == RemoveMode::AiBigLama) ? 255.0f : 1.0f;
        std::vector<uchar> small(size_t(wwS) * size_t(whS) * 3, 0);
        std::vector<uchar> smallMask(size_t(wwS) * size_t(whS), 0);
        if (wwO == wwS && whO == whS) {
            for (int y = 0; y < whO; ++y)
                std::memcpy(small.data() + size_t(y) * size_t(wwS) * 3,
                            winImg.constBits() + size_t(y) * size_t(winImg.bytesPerLine()),
                            size_t(wwS) * 3);
            smallMask = std::move(winMask);
        } else {
            resizeU8Hwc3(winImg.constBits(), int(winImg.bytesPerLine()), wwO, whO,
                         small, wwS, whS);
            resizeMaskU8(winMask.data(), wwO, wwO, whO, smallMask, wwS, whS);
        }

        // 画布：fixed512 = 512×512 居中放置 + 边缘复制补边（补边掩码 0 = 保留）；
        // 动态版（漫画）画布就是内容本身（尺寸已是 8 的倍数），无需补边。
        const int cvW = fixed512 ? 512 : wwS;
        const int cvH = fixed512 ? 512 : whS;
        const int offX = (cvW - wwS) / 2;
        const int offY = (cvH - whS) / 2;
        std::vector<uchar> pad(size_t(3) * size_t(cvW) * size_t(cvH), 0);
        std::vector<uchar> padMask(size_t(cvW) * size_t(cvH), 0);
        for (int y = 0; y < whS; ++y) {
            const uchar *srow = small.data() + size_t(y) * size_t(wwS) * 3;
            uchar *prow = pad.data() + size_t(offY + y) * cvW * 3 + size_t(offX) * 3;
            std::memcpy(prow, srow, size_t(wwS) * 3);
            for (int x = wwS; x < cvW - offX; ++x)
                std::memcpy(prow + size_t(x) * 3, srow + size_t(wwS - 1) * 3, 3);
            std::memcpy(padMask.data() + size_t(offY + y) * cvW + size_t(offX),
                        smallMask.data() + size_t(y) * size_t(wwS), size_t(wwS));
        }
        for (int y = offY + whS; y < cvH; ++y)
            std::memcpy(pad.data() + size_t(y) * cvW * 3,
                        pad.data() + size_t(offY + whS - 1) * cvW * 3, size_t(cvW) * 3);
        const QByteArray tag = (mode == RemoveMode::AiAnime) ? "anime"
            : (mode == RemoveMode::AiAot) ? "aot"
            : (mode == RemoveMode::AiMat) ? "mat"
            : (mode == RemoveMode::AiBigLama) ? "biglama" : "lama";
        dbgSaveRgb(QStringLiteral("lama_rgb_") + tag, pad.data(), cvW, cvH, cvW * 3);
        dbgSaveU8(QStringLiteral("lama_in_mask_") + tag, padMask.data(), cvW, cvH, 1, cvW);

        std::vector<float> imgChw(size_t(3) * cvW * cvH);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < cvW * cvH; ++i)
                imgChw[size_t(c) * cvW * cvH + size_t(i)]
                    = float(pad[size_t(i) * 3 + size_t(c)]) / 255.0f;
        std::vector<float> maskChw(size_t(cvW) * size_t(cvH));
        for (int i = 0; i < cvW * cvH; ++i)
            maskChw[size_t(i)] = padMask[size_t(i)] ? 1.0f : 0.0f;

        if (dbg) {   // 调试：把实际喂给模型的 CHW 浮点张量原样落盘（python / usercase 可逐字节复跑）
            QFile f(dbgFile(QStringLiteral("chw_") + tag, "bin"));
            if (f.open(QIODevice::WriteOnly)) {
                f.write(reinterpret_cast<const char *>(imgChw.data()),
                        qsizetype(imgChw.size() * sizeof(float)));
                f.write(reinterpret_cast<const char *>(maskChw.data()),
                        qsizetype(maskChw.size() * sizeof(float)));
            }
        }
        const ModelIo io = modelIo(mode);
        std::vector<infer::OnnxSession::TensorDesc> feeds;
        feeds.push_back({io.image, {1, 3, cvH, cvW}, kFloat, imgChw.data()});
        feeds.push_back({io.mask, {1, 1, cvH, cvW}, kFloat, maskChw.data()});
        // GPU 建成但 Run 中途失败（设备丢失 / 显存不足）→ 会话自己按候选序列降到下一档
        // 重建再跑一次；降到 CPU 的事实回写到槽上，本进程这档不再反复试 GPU。
        const bool ran = sess->runGenericWithFallback(feeds, {io.out}, outs) && !outs.empty()
                         && outs[0].size() >= size_t(3) * size_t(cvW) * size_t(cvH);
        if (!ran) {
            // 会话已把候选序列试到底了（GPU → CPU / 专用运行时单档），再跑一遍没有意义
            outs.clear();
            setError(sess->error().isEmpty() ? QStringLiteral("模型推理输出异常") : sess->error());
            return false;
        }
        if (sessGpu && !sess->gpuActive())
            markGpuDisabled(mode);
        // CHW float → HWC u8 → 取内容区 →（必要时）放回原生分辨率（除 MI-GAN 外五档共用）
        std::vector<uchar> filled(size_t(cvW) * size_t(cvH) * 3);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < cvW * cvH; ++i) {
                float v = outs[0][size_t(c) * cvW * cvH + size_t(i)] * outScale;
                v = std::clamp(v, 0.0f, 255.0f);
                filled[size_t(i) * 3 + size_t(c)] = uchar(int(v + 0.5f));
            }
        std::vector<uchar> back;
        if (offX || offY || wwO != wwS || whO != whS) {
            std::vector<uchar> content(size_t(wwS) * size_t(whS) * 3);
            for (int y = 0; y < whS; ++y)
                std::memcpy(content.data() + size_t(y) * size_t(wwS) * 3,
                            filled.data() + size_t(offY + y) * cvW * 3 + size_t(offX) * 3,
                            size_t(wwS) * 3);
            resizeU8Hwc3(content.data(), wwS * 3, wwS, whS, back, wwO, whO);
        } else {
            back = std::move(filled);
        }
        dbgSaveRgb(QStringLiteral("lama_out_") + tag, back.data(), wwO, whO, wwO * 3);

        // 只写洞内像素（洞外一字节不动），alpha 原样保留。
        // ⚠️ QRgb 是 0xAARRGGBB：qRgb(R,G,B) 才能对上——手写位或会 R/B 反（首版踩过）。
        for (int y = 0; y < whO; ++y) {
            QRgb *dst = reinterpret_cast<QRgb *>(img.scanLine(wy0 + y)) + wx0;
            const quint8 *mrow = bits.data() + size_t(wy0 + y) * size_t(w) + size_t(wx0);
            const uchar *frow = back.data() + size_t(y) * size_t(wwO) * 3;
            for (int x = 0; x < wwO; ++x) {
                if (!mrow[x])
                    continue;
                dst[x] = (dst[x] & 0xFF000000u)
                         | (QRgb(qRgb(frow[size_t(x) * 3], frow[size_t(x) * 3 + 1],
                                      frow[size_t(x) * 3 + 2])) & 0x00FFFFFFu);
            }
        }
        return true;
    }

    // MI-GAN：UINT8 CHW 直接吃裁剪区原尺寸；掩码约定反着：0 = 修补区，255 = 保留。
    std::vector<uchar> imgChw(size_t(3) * size_t(cw) * size_t(ch));
    for (int c = 0; c < 3; ++c) {
        uchar *dst = imgChw.data() + size_t(c) * size_t(cw) * size_t(ch);
        for (int y = 0; y < ch; ++y) {
            const uchar *line = cropImg.constBits() + size_t(y) * size_t(cropImg.bytesPerLine());
            uchar *drow = dst + size_t(y) * size_t(cw);
            for (int x = 0; x < cw; ++x)
                drow[x] = line[size_t(x) * 3 + size_t(c)];
        }
    }
    std::vector<uchar> mChw(size_t(size_t(cw) * size_t(ch)));
    for (int i = 0; i < cw * ch; ++i)
        mChw[size_t(i)] = cropMask[size_t(i)] ? uchar(0) : uchar(255);
    // 辅助洞只进模型不写回：只点亮模型输入掩码（MI-GAN 极性反：0 = 修补区）。
    // ⚠️ cropMask 保持只含真洞 = 写回权威，别把辅助洞画进去（会把辅助区一起重写）。
    if (hasAux) {
        const int ax0 = std::max(0, aux.left() - crop.x());
        const int ay0 = std::max(0, aux.top() - crop.y());
        const int ax1 = std::min(cw - 1, aux.right() - crop.x());
        const int ay1 = std::min(ch - 1, aux.bottom() - crop.y());
        for (int y = ay0; y <= ay1; ++y)
            for (int x = ax0; x <= ax1; ++x)
                mChw[size_t(y) * size_t(cw) + size_t(x)] = 0;
    }
    dbgSavePlanes(QStringLiteral("migan_in_image"), imgChw.data(), cw, ch);
    dbgSaveU8(QStringLiteral("migan_in_mask"), mChw.data(), cw, ch, 1, cw);

    if (dbg) {
        QFile f(dbgFile(QStringLiteral("chw_migan"), "bin"));
        if (f.open(QIODevice::WriteOnly)) {
            f.write(reinterpret_cast<const char *>(imgChw.data()), qsizetype(imgChw.size()));
            f.write(reinterpret_cast<const char *>(mChw.data()), qsizetype(mChw.size()));
        }
    }
    std::vector<infer::OnnxSession::TensorDesc> feeds;
    feeds.push_back({"image", {1, 3, ch, cw}, kUint8, imgChw.data()});
    feeds.push_back({"mask", {1, 1, ch, cw}, kUint8, mChw.data()});
    if (!sess->runGenericWithFallback(feeds, {"result"}, outs) || outs.empty()
        || outs[0].size() < size_t(3) * size_t(cw) * size_t(ch)) {
        setError(sess->error().isEmpty()
                     ? QStringLiteral("MI-GAN 推理输出异常") : sess->error());
        return false;
    }
    if (sessGpu && !sess->gpuActive())
        markGpuDisabled(mode);
    if (dbg) {   // 输出是 0..255 浮点、通道平面优先：按下面写回的同一口径转成 u8 平面再落盘
        std::vector<uchar> u8(outs[0].size());
        for (size_t i = 0; i < u8.size(); ++i)
            u8[i] = uchar(std::clamp(int(outs[0][i] + 0.5f), 0, 255));
        dbgSavePlanes(QStringLiteral("migan_out"), u8.data(), cw, ch);
    }
    // UINT8 输出经 runGeneric 转成了 float，写回时还原（qRgb 对齐 0xAARRGGBB，同 LaMa 路径）。
    // ⚠️ 输出与输入同排布：CHW（通道平面优先）——按 HWC 读会把三个平面混采成灰噪（首版踩过）。
    const size_t plane = size_t(cw) * size_t(ch);
    for (int y = 0; y < ch; ++y) {
        QRgb *dst = reinterpret_cast<QRgb *>(img.scanLine(crop.y() + y)) + crop.x();
        const uchar *mrow = cropMask.data() + size_t(y) * size_t(cw);
        const float *row = outs[0].data() + size_t(y) * size_t(cw);
        for (int x = 0; x < cw; ++x) {
            if (!mrow[x])
                continue;
            auto cl = [](float v) {
                int iv = int(v + 0.5f);
                return std::clamp(iv, 0, 255);
            };
            dst[x] = (dst[x] & 0xFF000000u)
                     | (QRgb(qRgb(uchar(cl(row[size_t(x)])),
                                  uchar(cl(row[size_t(plane) + size_t(x)])),
                                  uchar(cl(row[size_t(plane) * 2 + size_t(x)]))))
                         & 0x00FFFFFFu);
        }
    }
    return true;
}

} // namespace detail
} // namespace algo
