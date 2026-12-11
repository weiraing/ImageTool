// 抹除算法之十一：目标软件默认档复刻（modelInpaint / 标准 ONNX + 512² ROI 管线）。
// 目标 DLL 的调用链：ImgProc.modelInpaint -> FUN_180028990 -> FUN_180027d70 -> ORT Run。
// 模型输入 [1,4,512,512]：通道 0 = 非洞 +0.5 / 洞 -0.5，通道 1..3 = BGR/127.5-1 且洞内置 0；
// 输出 [1,3,512,512] CHW BGR，按 out*127.5+127.5 还原并裁到 0..255。融合掩码由原掩码
// 3×3 腐蚀 + 5×5 高斯（目标 DLL 显式传 sigma=1.0）得到，写回 ROI 而非整幅图。

#include "features/edit/InpaintInternal.h"

#include "infer/OnnxSession.h"
#include "features/superres/SuperRes.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QMutex>
#include <QMutexLocker>
#include <QRect>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace algo {
namespace detail {
namespace {

constexpr int kNet = 512;

struct SessionSlot {
    QMutex mutex;
    // 工作线程推理期间攥着一份，空闲释放只清缓存引用，不会把在途会话拆掉
    std::shared_ptr<infer::OnnxSession> session;
};

SessionSlot &sessionSlot()
{
    // 进程退出不析构：DML 会话在静态析构期释放会卡住退出（见 Pipelines.cpp 的 upscalerCache）
    static SessionSlot *slot = new SessionSlot;
    return *slot;
}

QString findModelFile()
{
    const QString name = QStringLiteral("photoretouch_default.onnx");
    for (const QString &root : superres::defaultModelRoots()) {
        const QString path = QDir(root).filePath(QStringLiteral("inpaint/%1").arg(name));
        if (QFileInfo::exists(path))
            return path;
    }
    return QString();
}

bool ensureSession(std::shared_ptr<infer::OnnxSession> *out, QString *error)
{
    SessionSlot &slot = sessionSlot();
    QMutexLocker lock(&slot.mutex);
    if (slot.session && slot.session->ok()) {
        *out = slot.session;
        return true;
    }
    const QString path = findModelFile();
    if (path.isEmpty()) {
        *error = QStringLiteral("找不到模型 models/inpaint/photoretouch_default.onnx");
        return false;
    }
    if (!infer::OnnxSession::loadRuntime(QCoreApplication::applicationDirPath())) {
        *error = infer::OnnxSession::lastError();
        return false;
    }
    auto session = std::make_shared<infer::OnnxSession>();
    if (!session->create(path, QStringLiteral("cpu"))) {
        *error = session->error();
        return false;
    }
    slot.session = std::move(session);
    *out = slot.session;
    return true;
}

uchar toByte(float v)
{
    if (v <= 0.0f)
        return 0;
    if (v >= 255.0f)
        return 255;
    return uchar(std::nearbyint(v));
}

int reflect101(int x, int n)
{
    if (n <= 1)
        return 0;
    if (x < 0)
        return -x;
    if (x >= n)
        return 2 * n - 2 - x;
    return x;
}

struct ResizeCoeff {
    std::vector<int> ofs;
    std::vector<short> w0, w1;
    int min = 0, max = 0;
};

// OpenCV hal::resize 8U/INTER_LINEAR 口径：11 位定点权重 + 22 位Accum，
// 与单纯浮点双线性在高频图上会差 1 个灰阶，模型对这点差异极敏感。
ResizeCoeff resizeCoeff(int srcSize, int dstSize)
{
    constexpr int kScale = 1 << 11;
    ResizeCoeff c;
    c.ofs.resize(size_t(dstSize));
    c.w0.resize(size_t(dstSize));
    c.w1.resize(size_t(dstSize));
    const double scale = double(srcSize) / double(dstSize);
    int xmin = 0, xmax = dstSize;
    for (int i = 0; i < dstSize; ++i) {
        double f = (double(i) + 0.5) * scale - 0.5;
        int s = int(std::floor(f));
        f -= double(s);
        if (s < 0) {
            xmin = i + 1;
            f = 0.0;
            s = 0;
        }
        if (s + 1 >= srcSize) {
            xmax = std::min(xmax, i);
            if (s >= srcSize - 1) {
                f = 0.0;
                s = srcSize - 1;
            }
        }
        c.ofs[size_t(i)] = s;
        const int a0 = int(std::nearbyint((1.0 - f) * kScale));
        c.w0[size_t(i)] = short(std::clamp(a0, -32768, 32767));
        const int a1 = int(std::nearbyint(f * kScale));
        c.w1[size_t(i)] = short(std::clamp(a1, -32768, 32767));
    }
    c.min = xmin;
    c.max = xmax;
    return c;
}

void resizeBilinear(const uchar *src, int sstride, int sw, int sh, int channels,
                    std::vector<uchar> &dst, int dw, int dh)
{
    dst.assign(size_t(dw) * size_t(dh) * size_t(channels), 0);
    if (sw < 1 || sh < 1 || dw < 1 || dh < 1 || channels < 1)
        return;

    const ResizeCoeff cx = resizeCoeff(sw, dw);
    const ResizeCoeff cy = resizeCoeff(sh, dh);
    for (int y = 0; y < dh; ++y) {
        const int sy = cy.ofs[size_t(y)];
        const int y0 = std::clamp(sy, 0, sh - 1);
        const int y1 = std::clamp(sy + 1, 0, sh - 1);
        const uchar *line0 = src + size_t(y0) * size_t(sstride);
        const uchar *line1 = src + size_t(y1) * size_t(sstride);
        uchar *out = dst.data() + size_t(y) * size_t(dw) * size_t(channels);
        for (int x = 0; x < dw; ++x) {
            const int sx = cx.ofs[size_t(x)];
            const bool edge = x < cx.min || x >= cx.max;
            const int a0 = cx.w0[size_t(x)], a1 = cx.w1[size_t(x)];
            const int b0 = cy.w0[size_t(y)], b1 = cy.w1[size_t(y)];
            for (int c = 0; c < channels; ++c) {
                const int p00 = line0[size_t(sx) * size_t(channels) + size_t(c)];
                const int p10 = line1[size_t(sx) * size_t(channels) + size_t(c)];
                const int t0 = edge ? p00 * 2048
                                    : p00 * a0 + line0[size_t(sx + 1) * size_t(channels)
                                                      + size_t(c)] * a1;
                const int t1 = edge ? p10 * 2048
                                    : p10 * a0 + line1[size_t(sx + 1) * size_t(channels)
                                                      + size_t(c)] * a1;
                const int v = (((b0 * (t0 >> 4)) >> 16) + ((b1 * (t1 >> 4)) >> 16) + 2) >> 2;
                out[size_t(x) * size_t(channels) + size_t(c)] = uchar(std::clamp(v, 0, 255));
            }
        }
    }
}

void resizeNearest(const uchar *src, int sstride, int sw, int sh,
                   std::vector<uchar> &dst, int dw, int dh)
{
    dst.assign(size_t(dw) * size_t(dh), 0);
    if (sw < 1 || sh < 1 || dw < 1 || dh < 1)
        return;
    for (int y = 0; y < dh; ++y) {
        const int sy = std::clamp(int(std::floor(double(y) * double(sh) / double(dh))), 0, sh - 1);
        const uchar *line = src + size_t(sy) * size_t(sstride);
        uchar *out = dst.data() + size_t(y) * size_t(dw);
        for (int x = 0; x < dw; ++x) {
            const int sx = std::clamp(int(std::floor(double(x) * double(sw) / double(dw))), 0, sw - 1);
            out[x] = line[sx];
        }
    }
}

std::vector<uchar> erode3x3(const std::vector<uchar> &mask, int w, int h)
{
    std::vector<uchar> dst(mask.size(), 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t at = size_t(y) * size_t(w) + size_t(x);
            if (!mask[at])
                continue;
            bool keep = true;
            for (int dy = -1; dy <= 1 && keep; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                        continue;
                    if (!mask[size_t(ny) * size_t(w) + size_t(nx)]) {
                        keep = false;
                        break;
                    }
                }
            }
            dst[at] = keep ? 255 : 0;
        }
    }
    return dst;
}

std::vector<float> blendAlpha(const std::vector<uchar> &mask, int w, int h)
{
    constexpr double kSigma = 1.0;   // 目标 DLL 显式传 sigmaX=1.0
    double kernel[5];
    double sum = 0.0;
    for (int i = -2; i <= 2; ++i) {
        kernel[i + 2] = std::exp(-(double(i) * i) / (2.0 * kSigma * kSigma));
        sum += kernel[i + 2];
    }
    for (double &k : kernel)
        k /= sum;

    std::vector<float> temp(size_t(w) * size_t(h), 0.0f);
    std::vector<float> alpha(temp.size(), 0.0f);
    for (int y = 0; y < h; ++y) {
        const uchar *line = mask.data() + size_t(y) * size_t(w);
        float *out = temp.data() + size_t(y) * size_t(w);
        for (int x = 0; x < w; ++x) {
            double v = 0.0;
            for (int i = -2; i <= 2; ++i)
                v += double(line[reflect101(x + i, w)]) * kernel[i + 2];
            out[x] = float(v);
        }
    }
    for (int y = 0; y < h; ++y) {
        float *out = alpha.data() + size_t(y) * size_t(w);
        for (int x = 0; x < w; ++x) {
            double v = 0.0;
            for (int i = -2; i <= 2; ++i)
                v += double(temp[size_t(reflect101(y + i, h)) * size_t(w) + size_t(x)])
                     * kernel[i + 2];
            out[x] = float(std::clamp(v / 255.0, 0.0, 1.0));
        }
    }
    return alpha;
}

// 目标 FUN_180027d70：以洞 bbox 中心为中心，开边长 = max(洞宽,洞高)+512 的方窗；
// 贴边时把被裁掉的宽度补到另一边，保持方窗形状。
QRect computeRoi(const std::vector<quint8> &bits, int w, int h)
{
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
        return {};
    const int holeW = maxX - minX + 1, holeH = maxY - minY + 1;
    const int cx = minX + holeW / 2, cy = minY + holeH / 2;
    const int side = std::max(std::max(holeW, holeH) + kNet, kNet);
    const int half = side / 2;

    int x0 = std::clamp(cx - half, 0, w);
    int x1 = std::clamp(cx + half, 0, w);
    int y0 = std::clamp(cy - half, 0, h);
    int y1 = std::clamp(cy + half, 0, h);
    const int shiftX = std::max(0, side - (x1 - x0));
    x0 = std::max(0, x0 - shiftX);
    x1 = std::min(w, x1 + shiftX);
    const int shiftY = std::max(0, side - (y1 - y0));
    y0 = std::max(0, y0 - shiftY);
    y1 = std::min(h, y1 + shiftY);
    return QRect(x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0));
}

} // namespace

bool fillPhotoRetouch(QImage &img, const std::vector<quint8> &bits, int w, int h)
{
    setInpaintModelError(QString());
    if (int(bits.size()) < w * h) {
        setInpaintModelError(QStringLiteral("抹除掩码尺寸不匹配"));
        return false;
    }
    const QRect roi = computeRoi(bits, w, h);
    if (roi.isEmpty())
        return true;

    std::shared_ptr<infer::OnnxSession> session;
    QString why;
    if (!ensureSession(&session, &why)) {
        setInpaintModelError(why);
        return false;
    }

    const QImage roiArgb = img.copy(roi);
    const QImage roiRgb = roiArgb.convertToFormat(QImage::Format_RGB888);
    const int rw = roi.width(), rh = roi.height();
    if (roiRgb.isNull() || rw < 1 || rh < 1) {
        setInpaintModelError(QStringLiteral("抹除 ROI 为空"));
        return false;
    }

    std::vector<uchar> srcBgr(size_t(rw) * size_t(rh) * 3);
    for (int y = 0; y < rh; ++y) {
        const uchar *line = roiRgb.constScanLine(y);
        uchar *dst = srcBgr.data() + size_t(y) * size_t(rw) * 3;
        for (int x = 0; x < rw; ++x) {
            dst[size_t(x) * 3] = line[size_t(x) * 3 + 2];
            dst[size_t(x) * 3 + 1] = line[size_t(x) * 3 + 1];
            dst[size_t(x) * 3 + 2] = line[size_t(x) * 3];
        }
    }
    std::vector<uchar> srcMask(size_t(rw) * size_t(rh));
    for (int y = 0; y < rh; ++y) {
        const quint8 *line = bits.data() + size_t(roi.y() + y) * size_t(w) + size_t(roi.x());
        uchar *dst = srcMask.data() + size_t(y) * size_t(rw);
        for (int x = 0; x < rw; ++x)
            dst[x] = line[x] ? 255 : 0;
    }

    std::vector<uchar> netBgr, netMask;
    resizeBilinear(srcBgr.data(), rw * 3, rw, rh, 3, netBgr, kNet, kNet);
    resizeNearest(srcMask.data(), rw, rw, rh, netMask, kNet, kNet);

    constexpr size_t kPlane = size_t(kNet) * size_t(kNet);
    std::vector<float> input(kPlane * 4, 0.0f);
    for (size_t i = 0; i < kPlane; ++i) {
        const bool hole = netMask[i] >= 128;
        input[i] = hole ? -0.5f : 0.5f;
        if (hole)
            continue;
        for (int c = 0; c < 3; ++c)
            input[kPlane * size_t(c + 1) + i] = float(netBgr[i * 3 + size_t(c)]) / 127.5f - 1.0f;
    }

    std::vector<float> raw;
    if (!session->run(input, {1, 4, kNet, kNet}, raw) || raw.size() < kPlane * 3) {
        setInpaintModelError(session->error().isEmpty()
                                 ? QStringLiteral("模型推理输出异常")
                                 : session->error());
        return false;
    }
    std::vector<uchar> netOut(kPlane * 3);
    for (size_t i = 0; i < kPlane; ++i) {
        const size_t pixel = i * 3;
        for (int c = 0; c < 3; ++c)
            netOut[pixel + size_t(c)] = toByte(raw[size_t(c) * kPlane + i] * 127.5f + 127.5f);
    }

    std::vector<uchar> roiOut;
    resizeBilinear(netOut.data(), kNet * 3, kNet, kNet, 3, roiOut, rw, rh);
    const std::vector<float> alpha = blendAlpha(erode3x3(srcMask, rw, rh), rw, rh);

    for (int y = 0; y < rh; ++y) {
        QRgb *dst = reinterpret_cast<QRgb *>(img.scanLine(roi.y() + y));
        const QRgb *src = reinterpret_cast<const QRgb *>(roiArgb.constScanLine(y));
        for (int x = 0; x < rw; ++x) {
            const float a = alpha[size_t(y) * size_t(rw) + size_t(x)];
            if (a <= 0.0f)
                continue;
            const size_t p = (size_t(y) * size_t(rw) + size_t(x)) * 3;
            int b = int(roiOut[p]), g = int(roiOut[p + 1]), r = int(roiOut[p + 2]);
            if (a < 1.0f) {
                const float ia = 1.0f - a;
                b = int(float(qBlue(src[x])) * ia + float(b) * a);
                g = int(float(qGreen(src[x])) * ia + float(g) * a);
                r = int(float(qRed(src[x])) * ia + float(r) * a);
            }
            dst[roi.x() + x] = qRgba(r, g, b, qAlpha(src[x]));
        }
    }
    return true;
}

} // namespace detail

void detail::releasePhotoRetouchSession()
{
    SessionSlot &slot = sessionSlot();
    QMutexLocker lock(&slot.mutex);
    slot.session.reset();
}

int detail::photoRetouchSessionCount()
{
    SessionSlot &slot = sessionSlot();
    QMutexLocker lock(&slot.mutex);
    return (slot.session && slot.session->ok()) ? 1 : 0;
}

} // namespace algo
