// 抹除算法之六/七：AI 模型修补（LaMa / MI-GAN，本地 ONNX 推理）。
// 两份模型接口不同，各自实测对齐（见 models/checksums.sha256 与 download_models.sh 注释）：
//   lama_fp32.onnx (Carve 移植 big-lama, Apache-2.0) —— 定死 512×512 输入，
//       image = RGB/255 float32 CHW，mask = {0,1} float32（1 = 修补区），
//       output [1,3,512,512] 0..255 float，洞外逐字节等于输入。
//   migan512.onnx (imagingforgood, Apache-2.0) —— UINT8 进出、HWC 之外的 CHW 排布、
//       尺寸任意（实测 300×200 也通），掩码约定**反着**：0 = 修补区，255 = 保留。
// 两档都只把洞内像素写回（洞外一字节不动，与 Texture2 同口径），alpha 通道原样保留。

#include "features/edit/Inpaint.h"

#include "features/superres/Onnx.h"
#include "features/superres/SuperRes.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QRect>
#include <QString>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <memory>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

// 8U 3 通道双线性缩放（HWC 交错，源 = RGB888 即每像素 3 字节），半像素中心映射
// —— 同 FillSample.cpp resizeBilinearU8 的口径。⚠️ 步长是 3：源是 convertToFormat(RGB888) 的产物。
void resizeU8Hwc3(const uchar *src, int sstride, int sw, int sh,
                  std::vector<uchar> &dst, int dw, int dh)
{
    dst.assign(size_t(dw) * size_t(dh) * 3, 0);
    std::vector<float> hbuf(size_t(sh) * size_t(dw) * 3);
    const float fx = float(sw) / float(dw);
    for (int y = 0; y < sh; ++y) {
        const uchar *srow = src + size_t(y) * size_t(sstride);
        float *hrow = hbuf.data() + size_t(y) * size_t(dw) * 3;
        for (int x = 0; x < dw; ++x) {
            float sx = (float(x) + 0.5f) * fx - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            int x0 = int(sx);
            if (x0 > sw - 1) x0 = sw - 1;
            const int x1 = (x0 + 1 < sw) ? x0 + 1 : x0;
            const float wx = sx - float(x0);
            const uchar *p0 = srow + size_t(x0) * 3;
            const uchar *p1 = srow + size_t(x1) * 3;
            float *h = hrow + size_t(x) * 3;
            for (int c = 0; c < 3; ++c) {
                const float v0 = float(p0[c]);
                h[c] = v0 + (float(p1[c]) - v0) * wx;
            }
        }
    }
    const float fy = float(sh) / float(dh);
    const int rowLen = dw * 3;
    for (int y = 0; y < dh; ++y) {
        float sy = (float(y) + 0.5f) * fy - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        int y0 = int(sy);
        if (y0 > sh - 1) y0 = sh - 1;
        const int y1 = (y0 + 1 < sh) ? y0 + 1 : y0;
        const float wy = sy - float(y0);
        const float *r0 = hbuf.data() + size_t(y0) * size_t(rowLen);
        const float *r1 = hbuf.data() + size_t(y1) * size_t(rowLen);
        uchar *out = dst.data() + size_t(y) * size_t(rowLen);
        for (int i = 0; i < rowLen; ++i) {
            const float v = r0[i] + (r1[i] - r0[i]) * wy;
            int iv = int(v + 0.5f);
            if (iv < 0) iv = 0;
            else if (iv > 255) iv = 255;
            out[i] = uchar(iv);
        }
    }
}

// 8U 单通道（掩码）双线性 + 阈值二值化，与上面同映射。
void resizeMaskU8(const uchar *src, int sstride, int sw, int sh,
                  std::vector<uchar> &dst, int dw, int dh)
{
    dst.assign(size_t(dw) * size_t(dh), 0);
    std::vector<float> hbuf(size_t(sh) * size_t(dw));
    const float fx = float(sw) / float(dw);
    for (int y = 0; y < sh; ++y) {
        const uchar *srow = src + size_t(y) * size_t(sstride);
        float *hrow = hbuf.data() + size_t(y) * size_t(dw);
        for (int x = 0; x < dw; ++x) {
            float sx = (float(x) + 0.5f) * fx - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            int x0 = int(sx);
            if (x0 > sw - 1) x0 = sw - 1;
            const int x1 = (x0 + 1 < sw) ? x0 + 1 : x0;
            const float wx = sx - float(x0);
            hrow[x] = float(srow[x0]) + (float(srow[x1]) - float(srow[x0])) * wx;
        }
    }
    const float fy = float(sh) / float(dh);
    for (int y = 0; y < dh; ++y) {
        float sy = (float(y) + 0.5f) * fy - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        int y0 = int(sy);
        if (y0 > sh - 1) y0 = sh - 1;
        const int y1 = (y0 + 1 < sh) ? y0 + 1 : y0;
        const float wy = sy - float(y0);
        const float *r0 = hbuf.data() + size_t(y0) * size_t(dw);
        const float *r1 = hbuf.data() + size_t(y1) * size_t(dw);
        uchar *out = dst.data() + size_t(y) * size_t(dw);
        for (int x = 0; x < dw; ++x) {
            const float v = r0[x] + (r1[x] - r0[x]) * wy;
            out[x] = (v >= 127.5f) ? uchar(255) : uchar(0);
        }
    }
}

// 会话缓存：模型只在首次用到时加载；removeRegion 都在同一个 QtConcurrent 工作线程里
// 顺序执行，锁只为「万一并发」兜底，不追求读并行。
struct ModelSlot
{
    std::unique_ptr<superres::OnnxSession> s;
    bool gpu = false;          // 会话最终是否跑在 DML 上（OnnxSession::dmlActive）
};

struct ModelSessions
{
    QMutex mutex;
    ModelSlot lama;
    ModelSlot migan;
    // aot/anime 的主 dll 会话槽已移除：DML EP 对这两张图段错误/广播错（见 ensureSession 注释）
    // 若将来 ORT 修复，恢复 ModelSlot aot/anime 两槽 + ensureSession 两案即可（git 历史有）。
};

ModelSessions &sessions()
{
    static ModelSessions s;
    return s;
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

// 确保对应会话就绪。失败时 error 给出原因（模型缺失 / 运行时缺失 / 会话创建失败）。
bool ensureSession(RemoveMode mode, superres::OnnxSession **out, bool *gpuOut, QString *error)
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
    case RemoveMode::AiMigan:
        slot = &s.migan;
        file = "migan512.onnx";
        break;
    // ⚠️ AiAot/AiAnime 不建主 dll 会话：这两张图在 DML EP 上直接段错误（AOT 段错误、
    //    漫画广播错，python 复现为算子异常），CPU 版 dll（onnxruntime_cpu.dll）执行正确
    //    → 两档恒走 cpuRun（见 fillModel 统一分支）。MI-GAN 的 DML 已验证一致 → 走 GPU。
    default:
        *error = QStringLiteral("非模型修补模式");
        return false;
    }
    if (slot->s && slot->s->ok()) {
        *out = slot->s.get();
        *gpuOut = slot->gpu;
        return true;
    }
    const QString path = findModelFile(QString::fromUtf8(file));
    if (path.isEmpty()) {
        *error = QStringLiteral("找不到模型 %1（放进 models/inpaint/ 再试，"
                                "或跑 tools/superres/download_models.sh）").arg(file);
        return false;
    }
    if (!superres::OnnxSession::loadRuntime(QCoreApplication::applicationDirPath())) {
        *error = superres::OnnxSession::lastError();
        return false;
    }
    slot->s = std::make_unique<superres::OnnxSession>();
    // 设备优先级（用户口径）：独显/核显（DML）优先，不可用回退纯 CPU。
    // 例外：LaMa 的 FFC(FFT) 算子 DML 不支持（实测 E_INVALIDARG）→ 恒 CPU。
    //    IMTOOL_FILLMODEL_DEVICE 可强制指定（排查用）。
    QString device;
    if (const QString env = qEnvironmentVariable("IMTOOL_FILLMODEL_DEVICE"); !env.isEmpty())
        device = env;
    else
        device = (mode == RemoveMode::AiLama) ? QStringLiteral("cpu") : QStringLiteral("dml");
    if (!slot->s->create(path, device)) {
        *error = slot->s->error();
        slot->s.reset();
        return false;
    }
    slot->gpu = slot->s->dmlActive();
    if (!slot->gpu && (mode == RemoveMode::AiAot || mode == RemoveMode::AiAnime)) {
        // AOT/动漫落到主 dll 的 CPU EP（执行有偏差）→ 弃会话，让 fillModel 回退 CPU 版 dll
        slot->s.reset();
        *error = QStringLiteral("DML 不可用");
        return false;
    }
    *out = slot->s.get();
    *gpuOut = slot->gpu;
    return true;
}

// ---- 漫画模型专用运行时 ----
// ⚠️ NuGet DirectML 版 dll（onnxruntime.dll）对这张漫画图的 CPU/DML 执行都会输出黑洞，
//    而 pypi CPU-only 版构建（onnxruntime_cpu.dll，同版本 1.24.4）执行正确（python 实测）。
//    所以漫画档单独加载 CPU 版 dll，与主 dll 并存（各自 OrtApiBase，互不影响超分 GPU）。
struct CpuRt
{
    QMutex mutex;
    const OrtApi *api = nullptr;
    OrtEnv *env = nullptr;
    OrtSession *sessAot = nullptr;
    OrtSession *sessAnime = nullptr;
    bool tried = false;
    bool ok = false;
    QString error;
};

CpuRt &cpuRt()
{
    static CpuRt s;
    return s;
}

// AOT-GAN 与漫画模型都走这个 CPU-only 运行时（NuGet DirectML 版 dll 的 CPU EP
// 对这两张图的执行有偏差，pypi CPU-only 构建正确——python 逐字节对照实测）。
bool ensureCpu(const OrtApi **apiOut, QString *error)
{
    CpuRt &r = cpuRt();
    QMutexLocker lock(&r.mutex);
    // dll + env 只初始化一次；会话按模式各自懒建（见 ensureCpuSession）。
    // ⚠️ 不能用「tried」拦截后续模式——AOT 先到会把漫画档误拒（首版踩过）。
    if (r.ok && r.api) {
        *apiOut = r.api;
        return true;
    }
    if (r.tried) {
        *error = r.error;
        return false;
    }
    r.tried = true;
#ifdef Q_OS_WIN
    // 全路径加载（裸名走系统搜索顺序，samplebench 等非主程序目录会找不到）
    const QString cpuDll = QCoreApplication::applicationDirPath()
        + QStringLiteral("/onnxruntime_cpu.dll");
    HMODULE hDll = ::LoadLibraryA(cpuDll.toLocal8Bit().constData());
#else
    void *hDll = nullptr;
#endif
    if (!hDll) {
        r.error = QStringLiteral("加载 onnxruntime_cpu.dll 失败（AOT/动漫档专用 CPU 运行时）");
        *error = r.error;
        return false;
    }
    // FARPROC → 函数指针要经过对象指针中转，直转触发 -Wcast-function-type（0 警告门禁）
    const void *sym = reinterpret_cast<const void *>(::GetProcAddress(hDll, "OrtGetApiBase"));
    auto getBase = reinterpret_cast<OrtApiBase *(*)(void)>(const_cast<void *>(sym));
    const OrtApiBase *base = getBase ? getBase() : nullptr;
    const OrtApi *api = base ? base->GetApi(ORT_API_VERSION) : nullptr;
    if (!api) {
        r.error = QStringLiteral("onnxruntime_cpu.dll 缺少 OrtGetApiBase/Api");
        *error = r.error;
        return false;
    }
    OrtStatus *st = api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "inpaint-cpu", &r.env);
    if (st) {
        r.error = QLatin1String(api->GetErrorMessage(st));
        api->ReleaseStatus(st);
        *error = r.error;
        return false;
    }
    r.api = api;
    r.ok = true;
    *apiOut = api;
    return true;
}

// 在已就绪的 CPU 运行时上建指定模型的会话（懒加载，失败置 error）
bool ensureCpuSession(const OrtApi *api, OrtEnv *env, RemoveMode mode,
                      OrtSession **sessOut, QString *error)
{
    CpuRt &r = cpuRt();
    QMutexLocker lock(&r.mutex);
    const bool isAot = (mode == RemoveMode::AiAot);
    OrtSession **slot = isAot ? &r.sessAot : &r.sessAnime;
    if (*slot) {
        *sessOut = *slot;
        return true;
    }
    const QString path = findModelFile(isAot ? QStringLiteral("aotgan.onnx")
                                             : QStringLiteral("lama_manga.onnx"));
    if (path.isEmpty()) {
        *error = QStringLiteral("找不到模型 %1").arg(isAot ? QStringLiteral("aotgan.onnx")
                                                        : QStringLiteral("lama_manga.onnx"));
        return false;
    }
    OrtSessionOptions *opts = nullptr;
    OrtStatus *st = api->CreateSessionOptions(&opts);
    if (st) {
        *error = QLatin1String(api->GetErrorMessage(st));
        api->ReleaseStatus(st);
        return false;
    }
    const std::wstring wide = QDir::toNativeSeparators(path).toStdWString();
    st = api->CreateSession(env, wide.c_str(), opts, slot);
    api->ReleaseSessionOptions(opts);
    if (st) {
        *error = QLatin1String(api->GetErrorMessage(st));
        api->ReleaseStatus(st);
        return false;
    }
    *sessOut = *slot;
    return true;
}

// AOT / 漫画模型推理：CHW 浮点画布（宽高已对齐 8 的倍数）→ inpainted/painted CHW float。
bool cpuRun(RemoveMode mode, int cvW, int cvH, const std::vector<float> &imgChw,
            const std::vector<float> &maskChw, std::vector<std::vector<float>> &outs,
            QString *error)
{
    const OrtApi *api = nullptr;
    OrtSession *sess = nullptr;
    if (!ensureCpu(&api, error))
        return false;
    if (!ensureCpuSession(api, cpuRt().env, mode, &sess, error))
        return false;

    OrtMemoryInfo *mi = nullptr;
    OrtStatus *st = api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &mi);
    if (st) {
        *error = QLatin1String(api->GetErrorMessage(st));
        api->ReleaseStatus(st);
        return false;
    }
    int64_t shpImg[4] = {1, 3, cvH, cvW};
    int64_t shpMsk[4] = {1, 1, cvH, cvW};
    OrtValue *vi = nullptr;
    OrtValue *vm = nullptr;
    OrtValue *vo = nullptr;
    st = api->CreateTensorWithDataAsOrtValue(mi, const_cast<float *>(imgChw.data()),
                                             sizeof(float) * imgChw.size(), shpImg, 4,
                                             ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &vi);
    if (!st)
        st = api->CreateTensorWithDataAsOrtValue(mi, const_cast<float *>(maskChw.data()),
                                                 sizeof(float) * maskChw.size(), shpMsk, 4,
                                                 ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &vm);
    const char *inNames[] = {"image", "mask"};
    const char *outNames[] = {(mode == RemoveMode::AiAot) ? "painted_image" : "inpainted"};
    OrtValue *outVals[1] = {nullptr};
    if (!st)
        st = api->Run(sess, nullptr, inNames, &vi, 2, outNames, 1, outVals);
    if (!st)
        vo = outVals[0];
    if (st) {
        *error = QLatin1String(api->GetErrorMessage(st));
        if (vi) api->ReleaseValue(vi);
        if (vm) api->ReleaseValue(vm);
        api->ReleaseMemoryInfo(mi);
        api->ReleaseStatus(st);
        return false;
    }
    const size_t plane = size_t(cvW) * size_t(cvH);
    outs.assign(1, std::vector<float>(plane * 3));
    float *src = nullptr;
    api->GetTensorMutableData(vo, reinterpret_cast<void **>(&src));
    for (size_t i = 0; i < plane * 3; ++i)
        outs[0][i] = src[i];
    if (vi) api->ReleaseValue(vi);
    if (vm) api->ReleaseValue(vm);
    if (vo) api->ReleaseValue(vo);
    api->ReleaseMemoryInfo(mi);
    return true;
}

} // namespace（查找/会话/缩放助手到此为止）

} // namespace detail

// ---- algo 层公开接口（Inpaint.h 声明） ----

QString lastInpaintModelError()
{
    QMutexLocker lock(&detail::g_errMutex);
    return detail::g_modelErr;
}

namespace detail {

void resetInpaintModelError()
{
    setModelError(QString());
}

// 模型修补主入口。bits = 洞掩码（0/1，已按 opt.dilate 外扩）。
// 失败时把 lastInpaintModelError 置为原因并返回 false（img 保持不变）。
bool fillModel(QImage &img, const std::vector<quint8> &bits, int w, int h, RemoveMode mode)
{
    setModelError(QString());
    auto setError = [](const QString &e) { setModelError(e); };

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

    // 裁剪框 = 洞 bbox + 邻域 margin（上下文越多修复越有据可依），夹到图界。
    const int bw = maxX - minX + 1;
    const int bh = maxY - minY + 1;
    const int margin = std::clamp(std::max(bw, bh), 64, 256);
    const QRect crop(std::max(0, minX - margin), std::max(0, minY - margin),
                     std::min(w, maxX + margin + 1) - std::max(0, minX - margin),
                     std::min(h, maxY + margin + 1) - std::max(0, minY - margin));

    superres::OnnxSession *sess = nullptr;
    bool sessGpu = false;              // 会话是否真跑在 DML 上
    QString why;
    // AOT/动漫：先试主 dll 的 DML（独显/核显优先）；失败（无 DML）不清错误，
    // 由统一分支回退 onnxruntime_cpu.dll（CPU 版，执行正确）。
    if (!ensureSession(mode, &sess, &sessGpu, &why)
        && mode != RemoveMode::AiAot && mode != RemoveMode::AiAnime) {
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

    // 调试落盘（IMTOOL_FILLMODEL_DEBUG=1）：把模型实际吃到的输入/原始输出存成 PNG，
    // 用来对齐接口（调试完可整体删除，不影响功能路径）。⚠️ 两个 lambda 对应两种真实数据
    // 类型——把 uchar 缓冲转 (const float*) 来喂会越界读段错误（首版踩过）。
    const bool dbg = qEnvironmentVariableIsSet("IMTOOL_FILLMODEL_DEBUG");
    auto dbgSaveU8 = [&](const char *name, const uchar *data, int w, int h, int ch, int stride) {
        if (!dbg)
            return;
        QImage im(w, h, QImage::Format_Grayscale8);
        for (int y = 0; y < h; ++y) {
            uchar *line = im.scanLine(y);
            for (int x = 0; x < w; ++x)
                line[x] = data[size_t(y) * size_t(stride) + size_t(x) * size_t(ch)];
        }
        im.save(QString::fromUtf8("C:/Users/rain/AppData/Local/Temp/dbg_%1.png").arg(name));
    };
    auto dbgSaveRgb = [&](const char *name, const uchar *data, int w, int h, int stride) {
        if (!dbg)
            return;
        QImage im(data, w, h, stride, QImage::Format_RGB888);
        im.save(QString::fromUtf8("C:/Users/rain/AppData/Local/Temp/dbg_%1.png").arg(name));
    };
    auto dbgSaveF32 = [&](const char *name, const float *data, int w, int h, int ch, int stride) {
        if (!dbg)
            return;
        QImage im(w, h, QImage::Format_Grayscale8);
        for (int y = 0; y < h; ++y) {
            uchar *line = im.scanLine(y);
            for (int x = 0; x < w; ++x)
                line[x] = uchar(std::clamp(int(data[size_t(y) * size_t(stride)
                                                       + size_t(x) * size_t(ch)] + 0.5f),
                                            0, 255));
        }
        im.save(QString::fromUtf8("C:/Users/rain/AppData/Local/Temp/dbg_%1.png").arg(name));
    };

    if (mode == RemoveMode::AiLama || mode == RemoveMode::AiAnime || mode == RemoveMode::AiAot) {
        // LaMa / LaMa漫画 / AOT-GAN：定死 512×512 输入（漫画版是动态尺寸，宽高需为 8 的倍数）。
        // ⚠️⚠️ 实测结论：洞内容必须保持**原生分辨率**——任何重缩放（等比缩小或双向拉伸）
        // 都会让 LaMa 半保留洞内容（蓝占位洞只清掉一小条，python/C++ 双侧一致复现）；
        // 原生 512 窗口 + 补边则洞内完全重生成（蓝残留 0.000）。
        // 所以：优先取「洞 bbox + 上下文」的**原生分辨率**窗口，洞本身超过上限才等比缩小。
        // image/255，mask 二值 {0,1}（1 = 修补），模型视野外补边掩码为 0（= 保留）。
        const bool fixed512 = (mode != RemoveMode::AiAnime);   // LaMa/AOT 定死 512²，漫画动态
        const int dimCap = fixed512 ? 460 : 928;               // 洞超过上限才缩（动态版窗口≤1024）
        const int bw = maxX - minX + 1;
        const int bh = maxY - minY + 1;
        const double scale = std::min({1.0, double(dimCap) / bw, double(dimCap) / bh});
        const int bwS = std::max(1, int(std::lround(bw * scale)));
        const int bhS = std::max(1, int(std::lround(bh * scale)));
        int marginS = fixed512
            ? std::min({48, (512 - bwS) / 2, (512 - bhS) / 2})
            : 48;
        marginS = std::max(marginS, 8);
        int wwS = std::min(512, bwS + 2 * marginS);
        int whS = std::min(512, bhS + 2 * marginS);
        if (!fixed512) {
            // 动态版：窗口原生分辨率直喂，宽高向上取整到 8 的倍数（图内位置编码对齐要求）
            wwS = std::min(((wwS + 7) / 8) * 8, 1024);
            whS = std::min(((whS + 7) / 8) * 8, 1024);
        }
        // 窗口（原图坐标）：以洞中心为中心，尺寸按 scale 折算回原生分辨率
        const int wwO = std::clamp(int(std::lround(wwS / scale)), 1, w);
        const int whO = std::clamp(int(std::lround(whS / scale)), 1, h);
        const int bcx = (minX + maxX) / 2;
        const int bcy = (minY + maxY) / 2;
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

        // 内容 = 窗口缩放到 wwS×whS（scale=1 且无取整差时直拷）。AOT 输出 0..1 → ×255。
        // AOT 与漫画模型输出都是 0..1（其余 0..255）
        const float outScale = (mode == RemoveMode::AiAot || mode == RemoveMode::AiAnime) ? 255.0f : 1.0f;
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
            : (mode == RemoveMode::AiAot) ? "aot" : "lama";
        dbgSaveRgb(("lama_rgb_" + std::string(tag.constData())).c_str(), pad.data(), cvW, cvH, cvW * 3);
        dbgSaveU8(("lama_in_mask_" + std::string(tag.constData())).c_str(), padMask.data(), cvW, cvH, 1, cvW);

        std::vector<float> imgChw(size_t(3) * cvW * cvH);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < cvW * cvH; ++i)
                imgChw[size_t(c) * cvW * cvH + size_t(i)]
                    = float(pad[size_t(i) * 3 + size_t(c)]) / 255.0f;
        std::vector<float> maskChw(size_t(cvW) * size_t(cvH));
        for (int i = 0; i < cvW * cvH; ++i)
            maskChw[size_t(i)] = padMask[size_t(i)] ? 1.0f : 0.0f;

        if (dbg) {   // 调试：把实际喂给模型的 CHW 浮点张量原样落盘（python 可逐字节复跑）
            std::ofstream f("C:/Users/rain/AppData/Local/Temp/dbg_chw_" + std::string(tag.constData()) + ".bin",
                            std::ios::binary);
            f.write(reinterpret_cast<const char *>(imgChw.data()),
                    std::streamsize(imgChw.size() * sizeof(float)));
            f.write(reinterpret_cast<const char *>(maskChw.data()),
                    std::streamsize(maskChw.size() * sizeof(float)));
        }
        bool ran = false;
        if (sessGpu && sess) {
            // AOT/动漫：主 dll DML 激活（独显/核显）→ GPU 路径（DML/CPU 输出已验证一致）。
            // LaMa 不会进这里（恒 CPU），MI-GAN 在自己的分支里走 DML。
            const std::string outName = (mode == RemoveMode::AiAot) ? "painted_image" : "inpainted";
            std::vector<superres::OnnxSession::TensorDesc> feeds;
            feeds.push_back({"image", {1, 3, cvH, cvW}, kFloat, imgChw.data()});
            feeds.push_back({"mask", {1, 1, cvH, cvW}, kFloat, maskChw.data()});
            if (sess->runGeneric(feeds, {outName}, outs) && !outs.empty()
                && outs[0].size() >= size_t(3) * size_t(cvW) * size_t(cvH))
                ran = true;
            outs.clear();     // DML 路径失败/输出异常 → 清空，走 CPU 兜底
        }
        if (!ran) {
            if (mode == RemoveMode::AiAot || mode == RemoveMode::AiAnime) {
                // 主 dll 的 CPU EP 对这两张图执行有偏差 → CPU 版 dll 兜底（执行正确）
                QString why2;
                if (!cpuRun(mode, cvW, cvH, imgChw, maskChw, outs, &why2)) {
                    setError(why2);
                    return false;
                }
            } else {
                // LaMa：恒 CPU（DML 不支持 FFC/FFT）
                std::vector<superres::OnnxSession::TensorDesc> feeds;
                feeds.push_back({"image", {1, 3, cvH, cvW}, kFloat, imgChw.data()});
                feeds.push_back({"mask", {1, 1, cvH, cvW}, kFloat, maskChw.data()});
                if (!sess->runGeneric(feeds, {"output"}, outs) || outs.empty()
                    || outs[0].size() < size_t(3) * size_t(cvW) * size_t(cvH)) {
                    setError(sess->error().isEmpty()
                                 ? QStringLiteral("模型推理输出异常") : sess->error());
                    return false;
                }
            }
        }
        // CHW float → HWC u8 → 取内容区 →（必要时）放回原生分辨率（三档共用）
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
        dbgSaveU8(("lama_out_" + std::string(tag.constData())).c_str(), back.data(), wwO, whO, 3, wwO * 3);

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
    dbgSaveU8("migan_in_image", imgChw.data(), cw, ch, 3, cw);
    dbgSaveU8("migan_in_mask", mChw.data(), cw, ch, 1, cw);

    if (dbg) {
        std::ofstream f("C:/Users/rain/AppData/Local/Temp/dbg_chw_migan.bin", std::ios::binary);
        f.write(reinterpret_cast<const char *>(imgChw.data()),
                std::streamsize(imgChw.size() * sizeof(float)));
        f.write(reinterpret_cast<const char *>(mChw.data()),
                std::streamsize(mChw.size() * sizeof(float)));
    }
    std::vector<superres::OnnxSession::TensorDesc> feeds;
    feeds.push_back({"image", {1, 3, ch, cw}, kUint8, imgChw.data()});
    feeds.push_back({"mask", {1, 1, ch, cw}, kUint8, mChw.data()});
    if (!sess->runGeneric(feeds, {"result"}, outs) || outs.empty()
        || outs[0].size() < size_t(3) * size_t(cw) * size_t(ch)) {
        setError(sess->error().isEmpty()
                     ? QStringLiteral("MI-GAN 推理输出异常") : sess->error());
        return false;
    }
    dbgSaveF32("migan_out", outs[0].data(), cw, ch, 3, cw);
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
