#include "features/idphoto/IdBackEditor.h"

#include "core/io/ImageIO.h"
#include "features/idphoto/IdMatting.h"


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

QImage paintEraserMask(const QSize &size, const QVector<BackEraserStroke> &strokes,
                       const QImage &seedPaint)
{
    if (size.isEmpty())
        return {};
    // 单标记层、按时间顺序盖章、后到优先（复刻 TBackRubber 0x540C84：涂抹写 1、清除写 0）：
    // 涂抹 ⇒ 0xFF（背景）、清除 ⇒ 0x80（已擦除/恢复人像）。清除只擦涂抹过多的部分。
    QImage mask = seedPaint.isNull() || seedPaint.size() != size
                      ? makeGrayscale(size)
                      : seedPaint.convertToFormat(QImage::Format_Grayscale8);
    for (const BackEraserStroke &s : strokes) {
        const double r = s.radius < 1 ? 1 : double(s.radius);
        stampDisc(mask, s.pos, r, s.clear ? kMaskSoft : kMaskBg);
    }
    return mask;
}

// 预置涂抹带 = 「AI 已移除的背景」里贴着内容边缘的一圈（原版打开「智能背景替换」时
// 人像轮廓外已就绪的绿圈 —— 带宽 ≈ 出厂笔刷半径 12）：
//   内容 = alpha ≥ 8（AI 仍要渲染的像素，含半透明发丝 —— 用户口径：不占 AI 抠图后的内容）；
//   band = 背景像素（alpha < 8）且距内容 ≤ radius，即从内容边缘向外推进，绝不盖住内容。
QImage matteEdgeBand(const QImage &matte, int radius)
{
    if (matte.isNull() || radius < 1)
        return {};
    const QImage a32 = matte.convertToFormat(QImage::Format_ARGB32);
    const int w = a32.width(), h = a32.height();
    // 内容标记一次算成位图：边界判定每像素最多查 5 次，走 pixel() 的边界检查开销是 O(5·w·h)
    QImage content(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        const QRgb *arow = reinterpret_cast<const QRgb *>(a32.constScanLine(y));
        uchar *crow = content.scanLine(y);
        for (int x = 0; x < w; ++x)
            crow[x] = qAlpha(arow[x]) >= 8;
    }
    auto isContent = [&content](int x, int y) {
        return content.constScanLine(y)[x] != 0;
    };
    QImage band(w, h, QImage::Format_Grayscale8);
    band.fill(0);
    const int r = qBound(1, radius, 100);
    // 内容边界像素（alpha≥8 且 4 邻域有背景）向外盖 r 圆盘
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!isContent(x, y))
                continue;
            const bool boundary = (x > 0 && !isContent(x - 1, y)) || (x + 1 < w && !isContent(x + 1, y))
                               || (y > 0 && !isContent(x, y - 1)) || (y + 1 < h && !isContent(x, y + 1));
            if (boundary)
                stampDisc(band, QPointF(x + 0.5, y + 0.5), r, 255);
        }
    // 兜底：内容像素一律不标记（圆盘内侧溢出清 0）
    for (int y = 0; y < h; ++y) {
        uchar *brow = band.scanLine(y);
        const uchar *crow = content.constScanLine(y);
        for (int x = 0; x < w; ++x)
            if (crow[x])
                brow[x] = 0;
    }
    return band;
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

QImage composeAdjustedCutout(const QImage &src, const QImage &baseMatte, const QImage &strokeMask)
{
    if (src.isNull())
        return {};
    const QImage s = src.convertToFormat(QImage::Format_ARGB32);
    const bool hasBase = !baseMatte.isNull() && baseMatte.size() == s.size();
    const bool hasStroke = !strokeMask.isNull() && strokeMask.size() == s.size();

    // 背景色估计：既有抠图 alpha<8 的像素就是被移除的原背景（0x541958 的背景色估计口径）。
    float br = 0, bgc = 0, bb = 0;
    int cnt = 0;
    if (hasBase) {
        for (int y = 0; y < s.height(); ++y) {
            const QRgb *srow = reinterpret_cast<const QRgb *>(s.constScanLine(y));
            const QRgb *mrow = reinterpret_cast<const QRgb *>(baseMatte.constScanLine(y));
            for (int x = 0; x < s.width(); ++x) {
                if (qAlpha(mrow[x]) < 8) {
                    br += qRed(srow[x]);
                    bgc += qGreen(srow[x]);
                    bb += qBlue(srow[x]);
                    ++cnt;
                }
            }
        }
        if (cnt > 0) {
            br /= cnt; bgc /= cnt; bb /= cnt;
        }
    }

    QImage out(s.size(), QImage::Format_ARGB32);
    for (int y = 0; y < s.height(); ++y) {
        const QRgb *srow = reinterpret_cast<const QRgb *>(s.constScanLine(y));
        const uchar *sm = hasStroke ? strokeMask.constScanLine(y) : nullptr;   // Grayscale8
        const QRgb *bm = hasBase ? reinterpret_cast<const QRgb *>(baseMatte.constScanLine(y))
                                 : nullptr;                                    // ARGB32
        QRgb *orow = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < s.width(); ++x) {
            // 优先级：涂抹标记(0xFF→0) > 已擦除标记(0x80→255) > 既有抠图 alpha（无 matte = 不透明）
            int a = bm ? qAlpha(bm[x]) : 255;
            if (sm) {
                if (sm[x] == 0xFF)
                    a = 0;        // 涂抹 = 补抠背景（修「抠图不完全」）
                else if (sm[x] == 0x80)
                    a = 255;      // 清除 = 恢复人像（修「抠图不完美」）
            }
            int r = qRed(srow[x]), g = qGreen(srow[x]), b = qBlue(srow[x]);
            // 边缘去污染：半透明像素按估计背景色还原前景（原版 FUN_00540fc8 同法）
            if (cnt > 0 && a > 0 && a < 255) {
                const float af = a / 255.0f;
                const float nf = 1.0f - af;
                r = int((qRed(srow[x]) - nf * br) / af + 0.5f);
                g = int((qGreen(srow[x]) - nf * bgc) / af + 0.5f);
                b = int((qBlue(srow[x]) - nf * bb) / af + 0.5f);
                r = std::clamp(r, 0, 255);
                g = std::clamp(g, 0, 255);
                b = std::clamp(b, 0, 255);
            }
            orow[x] = qRgba(r, g, b, a);
        }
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
