#include "features/idphoto/IdBackEditor.h"

#include "core/io/ImageIO.h"
#include "features/idphoto/IdMatting.h"

#include <QDir>
#include <QFileInfo>

#include <cmath>

namespace algo {

namespace {

// 蒙版值的三档（口径归口到 IdBackEditor.h 的 kEraser*，对话框增量绘制共用）
constexpr int kMaskBg = kEraserBg;
constexpr int kMaskSoft = kEraserSoft;
constexpr int kMaskFg = kEraserFg;

QImage makeGrayscale(const QSize &size)
{
    QImage m(size, QImage::Format_Grayscale8);
    m.fill(kMaskFg);
    return m;
}

} // namespace

void stampDisc(QImage &img, const QPointF &c, double r, int value)
{
    const int x0 = int(std::floor(c.x() - r));
    const int x1 = int(std::ceil(c.x() + r));
    const int y0 = int(std::floor(c.y() - r));
    const int y1 = int(std::ceil(c.y() + r));
    const double r2 = r * r;
    for (int y = y0; y <= y1; ++y) {
        if (y < 0 || y >= img.height())
            continue;
        uchar *row = img.scanLine(y);
        for (int x = x0; x <= x1; ++x) {
            if (x < 0 || x >= img.width())
                continue;
            const double dx = double(x) + 0.5 - c.x();
            const double dy = double(y) + 0.5 - c.y();
            if (dx * dx + dy * dy > r2)
                continue;
            row[x] = uchar(value);
        }
    }
}

void composeEraserMaskInto(QImage &out, const QImage &paintLayer, const QImage &clearLayer,
                           const QRect &region)
{
    const QRect rc = region.isEmpty() ? out.rect() : region.intersected(out.rect());
    for (int y = rc.top(); y <= rc.bottom(); ++y) {
        const uchar *pr = paintLayer.constScanLine(y);
        const uchar *cr = clearLayer.constScanLine(y);
        uchar *orow = out.scanLine(y);
        for (int x = rc.left(); x <= rc.right(); ++x) {
            if (pr[x] != 0)
                orow[x] = uchar(kMaskBg);
            else if (cr[x] != 0)
                orow[x] = uchar(kMaskSoft);
            else
                orow[x] = uchar(kMaskFg);
        }
    }
}

int stepRubberRadius(int radius, int delta)
{
    if (delta == 0)
        return radius;
    const int r = radius + delta;
    if (r < 2 || r > 100)
        return radius;   // 到边界原地不动（原码 Min/Max 夹取到边界值 = 同样不越界）
    return r;
}

QImage paintEraserMask(const QSize &size, const QVector<BackEraserStroke> &strokes)
{
    if (size.isEmpty())
        return {};
    QImage mask = makeGrayscale(size);
    // 两级**分开**累积：先各自成层，最后按 0xFF 优先合并 —— 这样「同像素被两种笔画
    // 都涂过」的结果与笔画先后无关（复刻原码的 if/else-if 优先级）。
    QImage paintLayer = makeGrayscale(size);
    QImage clearLayer = makeGrayscale(size);
    for (const BackEraserStroke &s : strokes) {
        const double r = s.radius < 1 ? 1 : double(s.radius);
        if (s.clear)
            stampDisc(clearLayer, s.pos, r, kMaskSoft);
        else
            stampDisc(paintLayer, s.pos, r, kMaskBg);
    }
    composeEraserMaskInto(mask, paintLayer, clearLayer);
    return mask;
}

QImage processMask(const QImage &mask)
{
    if (mask.isNull())
        return {};
    const QImage in = mask.format() == QImage::Format_Grayscale8
                          ? mask
                          : mask.convertToFormat(QImage::Format_Grayscale8);
    QImage out = in.copy();
    const int w = in.width();
    const int h = in.height();
    for (int y = 0; y < h; ++y) {
        const uchar *up = y > 0 ? in.constScanLine(y - 1) : nullptr;
        const uchar *mid = in.constScanLine(y);
        const uchar *dn = y + 1 < h ? in.constScanLine(y + 1) : nullptr;
        uchar *dst = out.scanLine(y);
        for (int x = 0; x < w; ++x) {
            if (mid[x] == 0)
                continue;
            int n = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                const uchar *row = dy < 0 ? up : (dy == 0 ? mid : dn);
                if (!row)
                    continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0)
                        continue;
                    const int xx = x + dx;
                    if (xx < 0 || xx >= w)
                        continue;
                    if (row[xx] != 0)
                        ++n;
                }
            }
            if (n == 0)
                dst[x] = 0;
        }
    }
    return out;
}

QImage cutoutFromMask(const QImage &src, const QImage &mask)
{
    if (src.isNull() || mask.isNull() || src.size() != mask.size())
        return {};
    const QImage s = src.convertToFormat(QImage::Format_ARGB32);
    const QImage m = mask.format() == QImage::Format_Grayscale8
                         ? mask
                         : mask.convertToFormat(QImage::Format_Grayscale8);
    QImage out(s.size(), QImage::Format_ARGB32);
    for (int y = 0; y < s.height(); ++y) {
        const QRgb *srow = reinterpret_cast<const QRgb *>(s.constScanLine(y));
        const uchar *mrow = m.constScanLine(y);
        QRgb *orow = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < s.width(); ++x) {
            const int a = 255 - int(mrow[x]);
            orow[x] = qRgba(qRed(srow[x]), qGreen(srow[x]), qBlue(srow[x]), a);
        }
    }
    return out;
}

QImage zoomNearest(const QImage &src, int zoom)
{
    if (src.isNull())
        return {};
    const int z = zoom < 1 ? 1 : (zoom > 4 ? 4 : zoom);
    if (z == 1)
        return src;
    const QImage s = src.convertToFormat(QImage::Format_ARGB32);
    QImage out(s.width() * z, s.height() * z, QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        const QRgb *srow = reinterpret_cast<const QRgb *>(s.constScanLine(y / z));
        QRgb *orow = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x)
            orow[x] = srow[x / z];
    }
    return out;
}

BackEditResult presetToBackEditResult(const BackgroundPreset &p, const QString &specsDir)
{
    BackEditResult r;
    if (p.kind == 1) {
        r.kind = IdBgKind::Image;
        r.imagePath = resolveBackgroundImage(specsDir, p.imageName);
    } else {
        r.kind = IdBgKind::Color;
        r.color = p.color;
    }
    return r;
}

QImage composeBackEdit(const QImage &cutout, const BackEditResult &r)
{
    if (cutout.isNull())
        return {};
    if (r.kind != IdBgKind::Image)
        return compositeOnColor(cutout, r.color);
    if (r.imagePath.isEmpty())
        return {};
    const QImage bg = loadImage(r.imagePath);
    if (bg.isNull())
        return {};
    return compositeOnImage(cutout, bg);
}

} // namespace algo
