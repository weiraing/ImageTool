#include "features/seam/SeamCarve.h"

#include "core/io/ImageIO.h"
#include "features/seam/FaceDetector.h"
#include "features/seam/LqrCarver.h"
#include "features/seam/TextDetector.h"

#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QPen>
#include <QRect>
#include <QThread>
#include <QVector>

#include <algorithm>
#include <cmath>

namespace seam {

namespace {

// 快速档：先在小图上量出每行梯度能量，压成列重要性；低能量列分到更多目标列，
// 再回到全分辨率逐列双线性取样。整图不降采样，细节保留，代价是不是严格缝裁。
QVector<double> columnImportance(const QImage &src, const QImage &protect,
                                 const QImage &remove)
{
    const double k = std::min({1.0, 1200.0 / src.width(), 1200.0 / src.height()});
    const QSize small(std::max(1, int(std::lround(src.width() * k))),
                      std::max(1, int(std::lround(src.height() * k))));
    const QImage gray = src.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_Grayscale8);
    QVector<double> imp(small.width(), 0.0);
    for (int y = 1; y < small.height() - 1; ++y) {
        const uchar *row = gray.constScanLine(y);
        const uchar *up = gray.constScanLine(y - 1);
        const uchar *dn = gray.constScanLine(y + 1);
        for (int x = 1; x < small.width() - 1; ++x) {
            const int gx = int(row[x + 1]) - int(row[x - 1]);
            const int gy = int(dn[x]) - int(up[x]);
            imp[x] += std::abs(gx) + std::abs(gy);
        }
    }
    double sum = 0.0;
    for (int x = 0; x < small.width(); ++x) {
        imp[x] /= std::max(1, small.height() - 2);
        sum += imp[x];
    }
    const double mean = sum > 0 ? sum / small.width() : 1.0;
    for (double &v : imp)
        v = mean > 0 ? qBound(0.25, v / mean, 3.0) : 1.0;

    // 涂刷层并入重要性：保护列少吃宽度，标记移除的列多吃。
    // 每层只缩放一次、按列求好和。原实现对每个 x 都把整张掩码重新缩放一遍（宽 1200 的小图 = 每层缩
    // 1200 次，1.9MP 的图带两层掩码要跑 30 秒）；列和是整数、在 double 里精确，采样结果与逐像素累加逐位相同。
    auto columnSums = [small](const QImage &layer) {
        QVector<double> sums;
        if (layer.isNull())
            return sums;
        const QImage m = layer.size() == small
                             ? layer : layer.scaled(small, Qt::IgnoreAspectRatio,
                                                    Qt::SmoothTransformation);
        const QImage g = m.convertToFormat(QImage::Format_Grayscale8);
        sums.fill(0.0, small.width());
        for (int y = 0; y < g.height(); ++y) {
            const uchar *row = g.constScanLine(y);
            for (int x = 0; x < small.width(); ++x)
                sums[x] += row[x];
        }
        return sums;
    };
    const QVector<double> protectSums = columnSums(protect);
    const QVector<double> removeSums = columnSums(remove);
    // 每列取「与它同余（mod 16）的各列」一起平均：稀疏采样的条带均值，比单列稳。
    auto maskMean = [small](const QVector<double> &sums, int x) {
        if (sums.isEmpty())
            return 0.0;
        double acc = 0.0;
        for (int xx = x; xx < small.width(); xx += 16)
            acc += sums[xx];
        return acc / std::max(1, small.height() * ((small.width() - x + 15) / 16)) / 255.0;
    };
    for (int x = 0; x < small.width(); ++x) {
        const double adjust =
            1.0 + 2.0 * maskMean(protectSums, x) - 1.3 * maskMean(removeSums, x);
        imp[x] = qBound(0.12, imp[x] * qBound(0.2, adjust, 2.5), 3.0);
    }
    return imp;
}

// 按重要性把 nDst 个目标格分配到 nSrc 个源格，返回每个目标格对应的源坐标（可带小数）。
QVector<double> axisMap(int nSrc, int nDst, const QVector<double> &importance)
{
    QVector<double> out;
    if (nSrc <= 0 || nDst <= 0)
        return out;
    QVector<double> cum(nSrc + 1, 0.0);
    for (int x = 0; x < nSrc; ++x) {
        const double weight = 1.0 / (0.35 + 0.65 * (x < importance.size() ? importance[x] : 1.0));
        cum[x + 1] = cum[x] + weight;
    }
    // 按累计权重反查源坐标（可落在格间）：高重要性格自然分到更少目标列，
    // 且不做「每源格至少一列」的整数舍入，小幅放大也能真正压缩纹理带。
    out.reserve(nDst);
    int x = 0;
    for (int k = 0; k < nDst; ++k) {
        const double target = (k + 0.5) / nDst * cum[nSrc];
        while (x < nSrc - 1 && cum[x + 1] < target)
            ++x;
        const double span = std::max(1e-9, cum[x + 1] - cum[x]);
        out.append(qBound(0.0, x + (target - cum[x]) / span, double(nSrc - 1)));
    }
    return out;
}

QRgb mixRgb(QRgb a, QRgb b, double t)
{
    auto mix = [t](int va, int vb) {
        return quint8(qBound(0, int(std::lround(va + (vb - va) * t)), 255));
    };
    return qRgba(mix(qRed(a), qRed(b)), mix(qGreen(a), qGreen(b)),
                 mix(qBlue(a), qBlue(b)), mix(qAlpha(a), qAlpha(b)));
}

QRgb sampleRow(const QRgb *row, int x0, int x1, double t)
{
    return mixRgb(row[x0], row[x1], t);
}

QRgb sampleCol(const QImage &img, int x, double fy)
{
    const int y0 = int(fy), y1 = std::min(y0 + 1, img.height() - 1);
    const QRgb *a = reinterpret_cast<const QRgb *>(img.constScanLine(y0)) + x;
    const QRgb *b = reinterpret_cast<const QRgb *>(img.constScanLine(y1)) + x;
    return mixRgb(*a, *b, fy - y0);
}

QImage horizontalPass(const QImage &base, const QVector<double> &imp, int width)
{
    const QVector<double> xs = axisMap(imp.size(), width, imp);
    QImage out(width, base.height(), QImage::Format_ARGB32);
    const double sx = double(base.width()) / imp.size();
    for (int y = 0; y < base.height(); ++y) {
        const QRgb *srcRow = reinterpret_cast<const QRgb *>(base.constScanLine(y));
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const double fx = qBound(0.0, (xs[x] + 0.5) * sx - 0.5, double(base.width() - 1));
            const int x0 = int(fx), x1 = std::min(x0 + 1, base.width() - 1);
            line[x] = sampleRow(srcRow, x0, x1, fx - x0);
        }
    }
    return out;
}

QImage verticalPass(const QImage &mid, const QVector<double> &rowImp, int height)
{
    const QVector<double> ys = axisMap(rowImp.size(), height, rowImp);
    QImage out(mid.width(), height, QImage::Format_ARGB32);
    const double sy = double(mid.height()) / rowImp.size();
    for (int y = 0; y < height; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        const double pos = (ys[y] + 0.5) * sy - 0.5;
        const double fy = qBound(0.0, pos, double(mid.height() - 1));
        for (int x = 0; x < mid.width(); ++x)
            line[x] = sampleCol(mid, x, fy);
    }
    return out;
}

// 把整段尺寸变化切成几档可见的中间态（最多 11 帧，避免大图重采样太多次）。
QVector<int> axisSteps(int from, int to)
{
    QVector<int> out;
    if (from == to)
        return out;
    const int n = qBound(2, qAbs(to - from) / 3, 12);
    for (int i = 1; i < n; ++i) {
        const int v = qRound(from + double(to - from) * i / n);
        if (v != from && v != to && !out.contains(v))
            out.append(v);
    }
    return out;
}

void emitFrame(const std::function<void(const QImage &)> &frame, const QImage &img,
               std::atomic_bool *cancel)
{
    if (!frame || img.isNull() || (cancel && cancel->load()))
        return;
    frame(img);
    QThread::msleep(80);   // 给 UI 线程留出重绘时间，否则一串帧会挤成最后一帧
}

// 画布适应窗口时大图缩到十几分之一，固定 3px 会被平滑成看不见的虚线。
double seamPenWidth(double previewScale)
{
    return previewScale > 0 ? qBound(3.0, 2.5 / previewScale, 40.0) : 3.0;
}

// 快速档不是严格缝裁，但仍按梯度重要性取一条低能量路径，
// 让中间帧像 caire -debug 那样亮出红色接缝位置。
QVector<QPoint> fastSeamPath(const QVector<double> &imp, int height)
{
    QVector<QPoint> path;
    const int n = imp.size();
    if (n < 3 || height <= 0)
        return path;
    const int lo = qMax(1, n / 8), hi = n - lo - 1;
    int base = lo;
    for (int x = lo; x <= hi; ++x)
        if (imp[x] < imp[base])
            base = x;
    // 低能量列附近画一条可见的摆动缝；贴边会被画布裁掉，所以强制留在内侧。
    const int amp = qMax(4, n / 7);
    path.reserve(height);
    for (int y = 0; y < height; ++y) {
        int x = qBound(lo, base + qRound(amp * std::sin(y / 46.0)), hi);
        const int left = qMax(lo, x - 1), right = qMin(hi, x + 1);
        if (imp[left] < imp[x])
            x = left;
        else if (imp[right] < imp[x])
            x = right;
        path.append(QPoint(x, y));
    }
    return path;
}

QImage withFastSeam(const QImage &img, const QVector<double> &imp,
                    const QVector<QPoint> &path, int srcHeight, double previewScale)
{
    QImage out = img;
    out.detach();
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(QColor(255, 0, 0), seamPenWidth(previewScale),
                  Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const double kx = double(img.width()) / imp.size();
    const double ky = double(img.height()) / srcHeight;
    for (int i = 1; i < path.size(); ++i) {
        const QPoint a(qBound(0, qRound((path[i - 1].x() + 0.5) * kx), img.width() - 1),
                       qBound(0, qRound(path[i - 1].y() * ky), img.height() - 1));
        const QPoint b(qBound(0, qRound((path[i].x() + 0.5) * kx), img.width() - 1),
                       qBound(0, qRound(path[i].y() * ky), img.height() - 1));
        p.drawLine(a, b);
    }
    p.end();
    return out;
}

QImage fastResize(const QImage &src, const QSize &target, const QImage &protect,
                  const QImage &remove, const std::function<void(const QImage &)> &frame,
                  bool showSeams, double previewScale, std::atomic_bool *cancel, QString *error)
{
    auto cancelled = [&] {
        if (cancel && cancel->load()) {
            if (error)
                *error = QString::fromLatin1(kCancelledMarker);
            return true;
        }
        return false;
    };
    if (cancelled())
        return QImage();

    const QImage base = src.convertToFormat(QImage::Format_ARGB32);
    const QVector<double> imp = columnImportance(base, protect, remove);
    const QVector<QPoint> seamPath = fastSeamPath(imp, base.height());
    for (int w : axisSteps(base.width(), target.width())) {
        if (cancelled())
            return QImage();
        const QImage pass = horizontalPass(base, imp, w);
        emitFrame(frame, showSeams
                             ? withFastSeam(pass, imp, seamPath, base.height(), previewScale)
                             : pass, cancel);
    }
    if (cancelled())
        return QImage();
    const QImage mid = horizontalPass(base, imp, target.width());
    emitFrame(frame, showSeams
                         ? withFastSeam(mid, imp, seamPath, base.height(), previewScale) : mid,
              cancel);
    if (target.height() == src.height())
        return mid;
    if (cancelled())
        return QImage();

    // 纵向同样按行能量分配：这里从 mid 直接量，避免再回源图做两次重采样。
    QVector<double> rowImp(std::max(1, src.height()), 1.0);
    for (int y = 1; y < mid.height() - 1; ++y) {
        const QRgb *up = reinterpret_cast<const QRgb *>(mid.constScanLine(y - 1));
        const QRgb *dn = reinterpret_cast<const QRgb *>(mid.constScanLine(y + 1));
        double acc = 0.0;
        for (int x = 0; x < mid.width(); x += 8)
            acc += std::abs(qGray(dn[x]) - qGray(up[x]));
        rowImp[y] = acc / std::max(1, (mid.width() + 7) / 8);
    }
    for (int h : axisSteps(mid.height(), target.height())) {
        if (cancelled())
            return QImage();
        const QImage pass = verticalPass(mid, rowImp, h);
        emitFrame(frame, showSeams
                             ? withFastSeam(pass, imp, seamPath, base.height(), previewScale)
                             : pass, cancel);
    }
    if (cancelled())
        return QImage();
    const QImage out = verticalPass(mid, rowImp, target.height());
    emitFrame(frame, showSeams
                         ? withFastSeam(out, imp, seamPath, base.height(), previewScale) : out,
              cancel);
    return out;
}

} // namespace

QSize targetSize(QSize cur, ScaleMode mode, int percW, int percH, int pixW, int pixH)
{
    auto clampDim = [](int c, int t) {
        return qBound(int(std::lround(c * kScaleMin)), t, int(std::lround(c * kScaleMax)));
    };
    auto oneDim = [&](int c, int perc, int pix) {
        const int raw = mode == ScaleMode::Pixel
            ? (pix > 0 ? pix : c)
            : int(std::lround(c * perc / 100.0));
        return clampDim(c, raw);
    };
    return QSize(oneDim(cur.width(), percW, pixW), oneDim(cur.height(), percH, pixH));
}

qint64 estimateRuntimeMs(QSize cur, QSize target)
{
    // 宽、高各一趟会话，成本 ≈ 缝数 × 面积（liblqr 每个会话只算一次能量图，
    // 之后逐条缝增量更新，所以对面积近似线性，不是缝裁那种面积 × 缝数的高常数）。
    // 实测 1.7MP/600 缝 1.29s、6MP/600 缝 3.91s ⇒ 约 1.25 ms × 面积(M)^0.95 × 缝数。
    const qint64 seams = qAbs(target.width() - cur.width()) +
                         qAbs(target.height() - cur.height());
    if (seams <= 0)
        return 0;
    const double areaM = double(cur.width()) * cur.height() / 1e6;
    return qint64(double(seams) * std::pow(areaM, 0.95) * 1.25);
}

QString outputPathFor(const QString &srcPath, const QString &dir, const QString &suffix,
                      const QString &ext, const QSet<QString> &reserved)
{
    const QString stem = QFileInfo(srcPath).completeBaseName();
    QString path = QDir(dir).filePath(stem + suffix + QLatin1Char('.') + ext);
    for (int n = 2; n < 1000 && (QFile::exists(path) || reserved.contains(path)); ++n) {
        path = QDir(dir).filePath(QStringLiteral("%1%2_%3.%4")
                                      .arg(stem, suffix)
                                      .arg(n)
                                      .arg(ext));
    }
    return path;
}

// 快速档没有逐缝检测：按 caire 同一套 pigo/SWT 在源图上检测一次，白区并入保护掩码。
QImage autoProtectMask(const QImage &src, const Params &p, const QSize &target,
                       QString *error)
{
    QImage mask(src.size(), QImage::Format_Grayscale8);
    mask.fill(0);
    QPainter painter(&mask);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::white);
    if (p.faceProtect) {
        const int shortest = std::min(src.width(), src.height());
        const int longest = std::max(src.width(), src.height());
        const int minSize = int(shortest * (double(shortest) / longest) / 3.0);
        bool ok = false;
        const QVector<FaceDetection> dets =
            detectFacesPigo(src, minSize, shortest, 0.1, 1.1, 0.0, &ok);
        if (ok) {
            for (const FaceDetection &d : dets) {
                if ((target.height() > 0 && target.height() < d.scale) ||
                    (target.width() > 0 && target.width() < d.scale)) {
                    if (error)
                        *error = QStringLiteral("目标尺寸小于检测到的人脸，继续会变形；请放大目标或关闭人脸保护");
                    return QImage();
                }
                if (d.q <= 5.0f)
                    continue;
                const int half = int(double(d.scale) / 1.7);
                painter.drawRect(QRect(d.col - half, d.row - half, 2 * half, 2 * half));
            }
        }
    }
    if (p.textDetect) {
        TextDetectOptions options;
        const QVector<QRect> regions = detectTextRegions(src, options, TextDirection::Horizontal);
        for (const QRect &r : regions)
            painter.drawRect(r);
    }
    painter.end();
    return mask;
}

QImage mergeProtect(const QImage &manual, const QImage &extra)
{
    if (extra.isNull())
        return manual;
    if (manual.isNull() || manual.size() != extra.size())
        return extra;
    QImage out = manual.convertToFormat(QImage::Format_Grayscale8);
    const uchar *add = extra.constBits();
    uchar *dst = reinterpret_cast<uchar *>(out.bits());
    for (int i = 0; i < out.width() * out.height(); ++i) {
        if (add[i] > 0)
            dst[i] = 255;
    }
    return out;
}

bool resizeFile(const QString &srcPath, const QString &destPath, const Params &p,
                const QImage &protectMask, const QImage &removeMask,
                int quality, QString *error, QSize *outSize, std::atomic_bool *cancel,
                const PreviewHooks *preview, bool writeFile, QImage *outImage)
{
    auto fail = [error](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };
    if (error)
        error->clear();

    const QImage src = algo::loadImage(srcPath);
    if (src.isNull())
        return fail(QString::fromUtf8("源图读不出来：%1").arg(srcPath));
    const QSize cur = src.size();
    const QSize target = targetSize(cur, p.mode, p.percW, p.percH, p.pixW, p.pixH);

    if (p.fastMode) {
        QImage protection = protectMask;
        if (p.faceProtect || p.textDetect) {
            const QImage extra = autoProtectMask(src, p, target, error);
            if (extra.isNull() && error && !error->isEmpty())
                return false;
            protection = mergeProtect(protection, extra);
        }
        const QImage out = fastResize(src, target, protection, removeMask,
                                      preview ? preview->frame : std::function<void(const QImage &)>(),
                                      !preview || preview->showSeams,
                                      preview ? preview->previewScale : 0.0, cancel, error);
        if (out.isNull()) {
            if (error && !error->isEmpty())
                return false;
            return fail(QString::fromUtf8("快速档结果为空"));
        }
        if (writeFile && !algo::saveImage(out, destPath, quality))
            return fail(QString::fromUtf8("结果写不进：%1").arg(destPath));
        if (outImage)
            *outImage = out;
        if (outSize)
            *outSize = out.size();
        return true;
    }

    // 精确档：liblqr 网格形变引擎（third_party/liblqr），不起子进程。
    LqrParams lqr;
    lqr.target = target;
    lqr.cancel = cancel;
    lqr.debugSeams = !preview || preview->showSeams;
    lqr.previewScale = preview ? preview->previewScale : 0.0;
    lqr.heightFirst = p.sequential;
    if (preview)
        lqr.frame = preview->frame;
    lqr.faceDetect = p.faceProtect;
    lqr.textDetect = p.textDetect;
    lqr.gaussianSigma = 1.5;
    lqr.cannyLow = 50.0;
    lqr.cannyHigh = 120.0;
    if (protectMask.size() == cur)
        lqr.protectMask = protectMask;
    if (removeMask.size() == cur)
        lqr.removeMask = removeMask;
    const QImage out = lqrResize(src, lqr, error);
    if (out.isNull())
        return false;   // 取消时 *error 已是 kCancelledMarker，调用方据此静默收尾
    if (out.size() != target)
        return fail(QString::fromUtf8("结果尺寸不对（期望 %1 × %2）")
                        .arg(target.width()).arg(target.height()));
    if (writeFile && !algo::saveImage(out, destPath, quality))
        return fail(QString::fromUtf8("结果写不进：%1").arg(destPath));
    if (outImage)
        *outImage = out;
    if (outSize)
        *outSize = out.size();
    return true;
}

} // namespace seam
