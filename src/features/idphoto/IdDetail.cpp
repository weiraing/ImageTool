#include "features/idphoto/IdDetail.h"

#include "features/idphoto/IdSkin.h"   // isSkinLike（与 IdMatting 同一条 YCbCr 判据）

#include <algorithm>
#include <cmath>

namespace algo {

namespace {

QImage asArgb(const QImage &src)
{
    return src.format() == QImage::Format_ARGB32 ? src : src.convertToFormat(QImage::Format_ARGB32);
}

QImage localMean(const QImage &src)
{
    const int w = src.width();
    const int h = src.height();
    return src.scaled(std::max(1, w / 2), std::max(1, h / 2),
                      Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

int luma(QRgb c)
{
    return (299 * qRed(c) + 587 * qGreen(c) + 114 * qBlue(c)) / 1000;
}

// 高光判据阈值：比局部均值亮出这么多才算高光（自定，detailgate 冻结行为）。
constexpr int kHighlightMargin = 24;
// 超出量再多个这个值就拉满权重。
constexpr int kHighlightFull = 48;

} // namespace

QImage removeHighlight(const QImage &src, int strength)
{
    if (strength <= 0 || src.isNull())
        return src;
    QImage img = asArgb(src);
    const QImage mean = localMean(img);
    const double s = std::clamp(strength, 0, 100) / 100.0;
    const int w = img.width();
    const int h = img.height();
    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        const QRgb *mrow = reinterpret_cast<const QRgb *>(mean.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb c = row[x];
            if (qAlpha(c) == 0 || !isSkinLike(c))
                continue;
            const int excess = luma(c) - luma(mrow[x]) - kHighlightMargin;
            if (excess <= 0)
                continue;
            const double wgt = s * std::min(1.0, excess / double(kHighlightFull));
            const QRgb m = mrow[x];
            row[x] = qRgba(int(qRed(c) + (qRed(m) - qRed(c)) * wgt + 0.5),
                           int(qGreen(c) + (qGreen(m) - qGreen(c)) * wgt + 0.5),
                           int(qBlue(c) + (qBlue(m) - qBlue(c)) * wgt + 0.5),
                           qAlpha(c));
        }
    }
    return img;
}

QImage removeStain(const QImage &src, const QVector<StainSpot> &spots)
{
    if (spots.isEmpty() || src.isNull())
        return src;
    QImage img = asArgb(src);
    const int w = img.width();
    const int h = img.height();
    for (const StainSpot &sp : spots) {
        const int r = std::clamp(sp.radius, 2, 50);
        const int cx = int(sp.pos.x() + 0.5);
        const int cy = int(sp.pos.y() + 0.5);
        // 环带采样：半径 r..r+2 的像素均值 = 「无斑皮肤」近似
        qint64 sr = 0, sg = 0, sb = 0;
        int n = 0;
        for (int y = std::max(0, cy - r - 2); y <= std::min(h - 1, cy + r + 2); ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = std::max(0, cx - r - 2); x <= std::min(w - 1, cx + r + 2); ++x) {
                const double d = std::hypot(x - double(cx), y - double(cy));
                if (d < r || d > r + 2)
                    continue;
                sr += qRed(row[x]);
                sg += qGreen(row[x]);
                sb += qBlue(row[x]);
                ++n;
            }
        }
        if (n == 0)
            continue;
        const QRgb fill = qRgb(int(sr / n), int(sg / n), int(sb / n));
        for (int y = std::max(0, cy - r - 2); y <= std::min(h - 1, cy + r + 2); ++y) {
            QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = std::max(0, cx - r - 2); x <= std::min(w - 1, cx + r + 2); ++x) {
                const double d = std::hypot(x - double(cx), y - double(cy));
                if (d > r)
                    continue;
                const double a = d >= r - 2 ? (r - d) / 2.0 : 1.0;
                const QRgb c = row[x];
                row[x] = qRgba(int(qRed(c) + (qRed(fill) - qRed(c)) * a + 0.5),
                               int(qGreen(c) + (qGreen(fill) - qGreen(c)) * a + 0.5),
                               int(qBlue(c) + (qBlue(fill) - qBlue(c)) * a + 0.5),
                               qAlpha(c));
            }
        }
    }
    return img;
}

QImage eraserPaint(const QImage &src, const QVector<EraserStroke> &strokes)
{
    if (strokes.isEmpty() || src.isNull())
        return src;
    QImage img = asArgb(src);
    const int w = img.width();
    const int h = img.height();
    for (const EraserStroke &st : strokes) {
        const int r = std::clamp(st.radius, 2, 50);
        const int cx = int(st.pos.x() + 0.5);
        const int cy = int(st.pos.y() + 0.5);
        for (int y = std::max(0, cy - r); y <= std::min(h - 1, cy + r); ++y) {
            QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = std::max(0, cx - r); x <= std::min(w - 1, cx + r); ++x) {
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > r * r)
                    continue;
                row[x] = qRgba(qRed(st.color), qGreen(st.color), qBlue(st.color), qAlpha(row[x]));
            }
        }
    }
    return img;
}

} // namespace algo
