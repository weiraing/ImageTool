#include "features/seam/LqrCarver.h"

#include "features/seam/FaceDetector.h"
#include "features/seam/SeamCarve.h"
#include "features/seam/TextDetector.h"

#include <lqr/lqr_all.h>

#include <QColor>
#include <QElapsedTimer>
#include <QPainter>
#include <QPen>
#include <QRect>
#include <QThread>
#include <QVector>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace seam {

namespace {

// 保护 / 移除都走 liblqr 的 bias（en = 能量 + bias/宽）。能量量级约 1~500，
// 所以保护要压过任何边缘，移除只需压过平坦区、留出真实边缘不被硬吃。
constexpr double kProtectBias = 3000.0;
constexpr double kRemoveBias = 60.0;
constexpr int kFrameIntervalMs = 80;

// 画布适应窗口时大图缩到十几分之一，固定 3px 会被平滑成看不见的虚线。
double seamPenWidth(double previewScale)
{
    return previewScale > 0 ? qBound(3.0, 2.5 / previewScale, 40.0) : 3.0;
}

struct HookCtx {
    const LqrParams *p = nullptr;
    QElapsedTimer clock;
    int seamsSinceFrame = 0;
    int seamStep = 1;      // 缝数节流：总缝数少时靠它保证仍有若干帧可看
    bool cancelled = false;
};

// 每条缝算完、裁剪之前进这里：取消检查 + 节流出帧（当前工作图 + 红缝）。
void seamHook(LqrCarver *r, gpointer data)
{
    HookCtx *ctx = static_cast<HookCtx *>(data);
    if (ctx->p->cancel && ctx->p->cancel->load()) {
        ctx->cancelled = true;
        lqr_carver_abort(r);
        return;
    }
    if (!ctx->p->frame)
        return;
    // 双闸：时间到 或 攒够缝数。小图几十条缝几十毫秒就跑完，只看时间只会出最后一帧。
    ++ctx->seamsSinceFrame;
    const bool byTime = !ctx->clock.isValid() || ctx->clock.elapsed() >= kFrameIntervalMs;
    if (!byTime && ctx->seamsSinceFrame < ctx->seamStep)
        return;
    ctx->seamsSinceFrame = 0;
    ctx->clock.restart();

    // get_width/get_height 给的是逻辑朝向，copy_current 也按逻辑朝向落格。
    const int w = lqr_carver_get_width(r);
    const int h = lqr_carver_get_height(r);
    if (w <= 0 || h <= 0)
        return;
    std::vector<uchar> buf(size_t(w) * size_t(h) * 3);
    if (lqr_carver_copy_current(r, buf.data()) != LQR_OK)
        return;
    QImage out = QImage(buf.data(), w, h, w * 3, QImage::Format_RGB888).copy();

    if (ctx->p->debugSeams) {
        // 缝沿内部行推进；转置那一趟内部行即逻辑列，所以两分支的落点下标互换。
        const bool tr = lqr_carver_get_transposed(r) != 0;
        QPainter painter(&out);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setPen(QPen(QColor(255, 0, 0), seamPenWidth(ctx->p->previewScale),
                            Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const int n = tr ? w : h;
        for (int i = 1; i < n; ++i) {
            const int a = lqr_carver_get_seam_x(r, i - 1);
            const int b = lqr_carver_get_seam_x(r, i);
            if (a < 0 || b < 0)
                continue;
            if (tr)
                painter.drawLine(QPointF(i - 1, a), QPointF(i, b));
            else
                painter.drawLine(QPointF(a, i - 1), QPointF(b, i));
        }
        painter.end();
    }
    ctx->p->frame(out);
    QThread::msleep(15);   // 给 UI 线程留出重绘时间，否则一串帧会挤成最后一帧
}

// 掩码 → bias 缓冲：白 = 1.0，灰阶按比例线性取，边缘过渡带跟着灰度加权。
std::vector<gdouble> maskToBiasBuffer(const QImage &mask)
{
    const QImage gray = mask.convertToFormat(QImage::Format_Grayscale8);
    const int w = gray.width(), h = gray.height();
    std::vector<gdouble> buf(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y) {
        const uchar *row = gray.constScanLine(y);
        gdouble *dst = buf.data() + size_t(y) * size_t(w);
        for (int x = 0; x < w; ++x)
            dst[x] = row[x] / 255.0;
    }
    return buf;
}

// 人脸/文字检测 → 保护矩形。文字按需补一趟竖排方向：纵向那一趟在转置图上跑，
// 横排在原图里就成了竖排，只按横排检测会漏。
QVector<QRect> autoProtectRects(const QImage &img, const LqrParams &p, bool needVertical,
                                QString *error)
{
    QVector<QRect> rects;
    if (p.faceDetect) {
        const int shortest = std::min(img.width(), img.height());
        const int longest = std::max(img.width(), img.height());
        const int minSize = int(shortest * (double(shortest) / longest) / 3.0);
        bool ok = false;
        const QVector<FaceDetection> dets =
            detectFacesPigo(img, minSize, shortest, 0.1, 1.1, 0.0, &ok);
        if (ok) {
            for (const FaceDetection &d : dets) {
                if ((p.target.height() > 0 && p.target.height() < d.scale) ||
                    (p.target.width() > 0 && p.target.width() < d.scale)) {
                    if (error)
                        *error = QStringLiteral("目标尺寸小于检测到的人脸，继续会变形；请放大目标或关闭人脸保护");
                    return {};
                }
                if (d.q <= 5.0f)
                    continue;
                const int half = int(double(d.scale) / 1.7);
                rects.append(QRect(d.col - half, d.row - half, 2 * half, 2 * half));
            }
        }
    }
    if (p.textDetect) {
        TextDetectOptions options;
        options.gaussianSigma = p.gaussianSigma;
        options.cannyLow = p.cannyLow;
        options.cannyHigh = p.cannyHigh;
        rects += detectTextRegions(img, options, TextDirection::Horizontal);
        if (needVertical)
            rects += detectTextRegions(img, options, TextDirection::Vertical);
    }
    return rects;
}

} // namespace

QImage lqrResize(const QImage &src, const LqrParams &p, QString *error)
{
    if (error)
        error->clear();
    auto fail = [error](const QString &msg) {
        if (error)
            *error = msg;
        return QImage();
    };
    if (src.isNull())
        return fail(QStringLiteral("源图为空"));

    const int tw = p.target.width() > 0 ? p.target.width() : src.width();
    const int th = p.target.height() > 0 ? p.target.height() : src.height();
    const int w = src.width(), h = src.height();

    QImage rgb = src.convertToFormat(QImage::Format_RGB888);
    uchar *buf = static_cast<uchar *>(std::malloc(size_t(w) * size_t(h) * 3));
    if (!buf)
        return fail(QString::fromUtf8("内存不足"));
    for (int y = 0; y < h; ++y)
        std::memcpy(buf + size_t(y) * size_t(w) * 3, rgb.constScanLine(y), size_t(w) * 3);

    // 缓冲区交给 liblqr 托管（destroy 时释放），建 carver 失败要自己收回。
    LqrCarver *carver = lqr_carver_new(buf, w, h, 3);
    if (!carver) {
        std::free(buf);
        return fail(QString::fromUtf8("引擎初始化失败"));
    }

    HookCtx ctx;
    ctx.p = &p;
    ctx.seamStep = std::max(1, (std::abs(tw - w) + std::abs(th - h)) / 12);
    lqr_carver_set_seam_hook(carver, seamHook, &ctx);

    if (lqr_carver_init(carver, 1, 0) != LQR_OK) {
        lqr_carver_destroy(carver);
        return fail(QString::fromUtf8("引擎初始化失败"));
    }
    lqr_carver_set_resize_order(carver, p.heightFirst ? LQR_RES_ORDER_VERT : LQR_RES_ORDER_HOR);

    // 偏置按「像素数」摊到能量上：bias_factor 里乘 2 是为了抵消上游的 /2。
    const double biasScale = 2.0 * double(w);
    if (!p.protectMask.isNull() && p.protectMask.size() == src.size()) {
        std::vector<gdouble> m = maskToBiasBuffer(p.protectMask);
        lqr_carver_bias_add_area(carver, m.data(), int(kProtectBias * biasScale), w, h, 0, 0);
    }
    if (!p.removeMask.isNull() && p.removeMask.size() == src.size()) {
        std::vector<gdouble> m = maskToBiasBuffer(p.removeMask);
        lqr_carver_bias_add_area(carver, m.data(), -int(kRemoveBias * biasScale), w, h, 0, 0);
    }

    // 人脸/文字在会话开始时检测一次：liblqr 全程改的是同一张网格，
    // 逐缝重跑检测既无意义又慢，且中途矩形会与已变形的内容错位。
    const QVector<QRect> rects = autoProtectRects(src, p, th != h, error);
    if (error && !error->isEmpty()) {
        lqr_carver_destroy(carver);
        return QImage();
    }
    if (!rects.isEmpty()) {
        std::vector<gdouble> m(size_t(w) * size_t(h), 0.0);
        for (const QRect &r : rects) {
            const QRect c = r.intersected(QRect(0, 0, w, h));
            for (int y = c.top(); y <= c.bottom(); ++y)
                for (int x = c.left(); x <= c.right(); ++x)
                    m[size_t(y) * size_t(w) + size_t(x)] = 1.0;
        }
        lqr_carver_bias_add_area(carver, m.data(), int(kProtectBias * biasScale), w, h, 0, 0);
    }

    const LqrRetVal rv = lqr_carver_resize(carver, tw, th);
    if (rv == LQR_USRCANCEL || ctx.cancelled) {
        lqr_carver_destroy(carver);
        return fail(QString::fromLatin1(kCancelledMarker));
    }
    if (rv != LQR_OK) {
        lqr_carver_destroy(carver);
        return fail(QString::fromUtf8("缩放失败（引擎返回 %1）").arg(int(rv)));
    }

    const int ow = lqr_carver_get_width(carver), oh = lqr_carver_get_height(carver);
    std::vector<uchar> obuf(size_t(ow) * size_t(oh) * 3);
    const LqrRetVal copyRv = lqr_carver_copy_current(carver, obuf.data());
    lqr_carver_destroy(carver);
    if (copyRv != LQR_OK)
        return fail(QString::fromUtf8("结果读取失败"));
    QImage out = QImage(obuf.data(), ow, oh, ow * 3, QImage::Format_RGB888).copy();

    if (out.size() != QSize(tw, th))
        return fail(QString::fromUtf8("结果尺寸不对（期望 %1 × %2）").arg(tw).arg(th));
    if (p.frame)
        p.frame(out);
    return out.convertToFormat(QImage::Format_ARGB32);
}

} // namespace seam
