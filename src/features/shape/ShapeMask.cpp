// 形状掩膜与形状原图：从 ShapeCollage.cpp **逐字**拆出，职责边界见 ShapeMask.h 头注释。
// 行为不变由 shapegate 引擎层「形状原图（ShapeMask 直调）」段（13 个非文字键）逐字节证明。

#include "features/shape/ShapeMask.h"

#include "core/io/ImageIO.h"

#include <QFont>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cmath>

namespace shapecollage {
namespace {


// 心形轮廓 = 三段圆弧 + 一条 45° 直边。⚠️ 不是随手画的参数曲线：原版心形是 qrc 里一张 513×457 PNG，
// 重建后墨点 153836（原版 154064，差 0.15%），逐行轮廓 ±1px，1200×1200 下掩膜几何逐点 ±0。
QPainterPath heartMaskPath(const QRectF &r)
{
    struct Arc { double cx, cy, r; };
    const Arc c1{124.5823, 123.6729, 122.3543};
    const Arc c2{185.5237, 122.9875, 184.2177};
    const Arc c3{122.5906, 186.0768, 185.6785};
    constexpr double kTipY = 455.5;
    constexpr double kLineOff = 199.5;
    constexpr double kAxis = 256.0;
    constexpr int kSeg = 600;

    const double tanY = c2.cy + (c2.cx - c2.cy + kLineOff) * 0.5;
    const double topY = c1.cy - c1.r;
    const double valY = c3.cy - std::sqrt(c3.r * c3.r - (kAxis - c3.cx) * (kAxis - c3.cx));

    QVector<QPointF> pts;
    pts.reserve(4 * kSeg + 8);
    auto leftArc = [&pts](const Arc &a, double y0, double y1, int n) {
        for (int i = 0; i <= n; ++i) {
            const double y = y0 + (y1 - y0) * double(i) / double(n);
            const double v = a.r * a.r - (y - a.cy) * (y - a.cy);
            pts.append(QPointF(a.cx - std::sqrt(qMax(0.0, v)), y));
        }
    };
    for (int i = 0; i <= kSeg; ++i) {
        const double y = kTipY + (tanY - kTipY) * double(i) / double(kSeg);
        pts.append(QPointF(y - kLineOff, y));
    }
    leftArc(c2, tanY, c2.cy, kSeg);
    leftArc(c1, c1.cy, topY, kSeg);
    for (int i = 0; i <= kSeg; ++i) {
        const double y = topY + (valY - topY) * double(i) / double(kSeg);
        const double v = c3.r * c3.r - (y - c3.cy) * (y - c3.cy);
        pts.append(QPointF(c3.cx + std::sqrt(qMax(0.0, v)), y));
    }
    for (int i = pts.size() - 2; i >= 0; --i)
        pts.append(QPointF(512.0 - pts.at(i).x(), pts.at(i).y()));

    QPainterPath path;
    for (int i = 0; i < pts.size(); ++i) {
        const QPointF p(r.left() + pts.at(i).x() / 513.0 * r.width(),
                        r.top() + pts.at(i).y() / 457.0 * r.height());
        if (i == 0)
            path.moveTo(p);
        else
            path.lineTo(p);
    }
    path.closeSubpath();
    return path;
}

void paintTextMask(QImage &img, const Params &p)
{
    const QString text = p.shapeText.trimmed().isEmpty() ? QStringLiteral("K") : p.shapeText;
    const int W = img.width();
    const int H = img.height();

    QFont base;
    if (!p.textFontFamily.isEmpty())
        base.setFamily(p.textFontFamily);
    base.setBold(p.textBold);
    base.setItalic(p.textItalic);

    const bool vertical = p.textVertical && text.size() > 1;
    // 字间距 0..300（原版出厂 100，量程见 limits::kTextSpacingMax）。横排 → Qt 的 PercentageSpacing；
    const double spacingK = 1.0 + p.textSpacing / 500.0;
    if (!vertical)
        base.setLetterSpacing(QFont::PercentageSpacing, 100.0 + p.textSpacing * 0.25);

    QImage canvas(W, H, QImage::Format_Grayscale8);
    canvas.fill(0);

    if (vertical) {
        QStringList chars;
        for (const QChar &c : text) {
            if (!c.isSpace())
                chars << QString(c);
        }
        auto fitsV = [&](int px) {
            QFont f = base;
            f.setPixelSize(px);
            const QFontMetricsF fm(f);
            double wMax = 0.0;
            for (const QString &c : chars)
                wMax = qMax(wMax, fm.boundingRect(c).width());
            const double totalH = chars.size() * fm.height() * spacingK;
            return wMax <= W * 0.94 && totalH <= H * 0.94;
        };
        int lo = 1;
        int hi = qMax(8, qMax(W, H));
        while (lo < hi) {
            const int mid = (lo + hi + 1) / 2;
            if (fitsV(mid))
                lo = mid;
            else
                hi = mid - 1;
        }
        QFont f = base;
        f.setPixelSize(qMax(1, lo));
        const QFontMetricsF fm(f);
        const double step = fm.height() * spacingK;
        const double totalH = chars.size() * step;
        QPainter pt(&canvas);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setPen(Qt::white);
        pt.setFont(f);
        double y = (H - totalH) / 2.0;
        for (const QString &c : chars) {
            const QRectF br = fm.boundingRect(c);
            // 水平居中（按字形外框中心，而不是按 advance）
            pt.drawText(QPointF((W - br.width()) / 2.0 - br.left(), y + (step - fm.height()) / 2.0 - br.top()),
                        c);
            y += step;
        }
        pt.end();
    } else {
        auto fits = [&](int px) {
            QFont f = base;
            f.setPixelSize(px);
            QFontMetricsF fm(f);
            const QRectF br = fm.boundingRect(text);
            return br.width() <= W * 0.94 && br.height() <= H * 0.94;
        };

        int lo = 1;
        int hi = qMax(8, qMax(W, H));
        while (lo < hi) {
            const int mid = (lo + hi + 1) / 2;
            if (fits(mid))
                lo = mid;
            else
                hi = mid - 1;
        }

        QFont f = base;
        f.setPixelSize(qMax(1, lo));
        QPainter pt(&canvas);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setPen(Qt::white);
        pt.setFont(f);
        pt.drawText(QRectF(0, 0, W, H), Qt::AlignCenter, text);
        pt.end();
    }

    for (int y = 0; y < H; ++y) {
        const uchar *src = canvas.constScanLine(y);
        uchar *dst = img.scanLine(y);
        for (int x = 0; x < W; ++x)
            dst[x] = src[x] >= 128 ? 255 : 0;
    }
}

// 定制形状：载入一张 PNG，暗色区域 = 形状内（手绘是黑笔画、原版 mask 是黑形白底）。按「装得下」缩放到画布，居中。
bool paintCustomMask(QImage &img, const Params &p)
{
    if (p.customShapePath.isEmpty())
        return false;
    QImage src = algo::loadImage(p.customShapePath);
    if (src.isNull())
        return false;
    src = src.scaled(img.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    src = src.convertToFormat(QImage::Format_ARGB32);
    const int ox = (img.width() - src.width()) / 2;
    const int oy = (img.height() - src.height()) / 2;
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        uchar *dst = img.scanLine(y + oy);
        for (int x = 0; x < src.width(); ++x) {
            const QRgb c = row[x];
            if (qAlpha(c) < 96)
                continue;
            // 暗色区域视为形状内：手绘黑笔画、原版 mask「黑形白底」统一按「暗 = 形状内」，二值化后收敛成 255。
            const int lum = qGray(c);
            dst[x + ox] = lum < 128 ? 255 : 0;
        }
    }
    return true;
}

} // namespace


// 心形规范几何（唯一真源，见 ShapeMask.h 声明注释）；本体在匿名 ns 的 heartMaskPath，这里暴露归一化版本给编辑器兜底。
QPainterPath heartShapePath(const QRectF &r)
{
    return heartMaskPath(r);
}

QImage buildShapeMask(const Params &p, const QSize &size)
{
    if (size.width() < 2 || size.height() < 2)
        return {};

    QImage img(size, QImage::Format_Grayscale8);
    img.fill(0);
    const QRectF full(0, 0, size.width(), size.height());

    switch (p.shape) {
    case ShapeKind::Rect:
    case ShapeKind::Grid:
        img.fill(255);
        return img;
    case ShapeKind::Circle: {
        QPainter pt(&img);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setPen(Qt::NoPen);
        pt.setBrush(Qt::white);
        const double r = qMin(size.width(), size.height()) * 0.5;
        pt.drawEllipse(QPointF(size.width() / 2.0, size.height() / 2.0), r * 0.995, r * 0.995);
        break;
    }
    case ShapeKind::Heart: {
        QPainter pt(&img);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setPen(Qt::NoPen);
        pt.setBrush(Qt::white);
        const double scale = qMin(size.width() / 513.0, size.height() / 457.0);
        const double w = 513.0 * scale;
        const double h = 457.0 * scale;
        pt.drawPath(heartMaskPath(QRectF((size.width() - w) / 2.0, (size.height() - h) / 2.0, w, h)));
        break;
    }
    case ShapeKind::Text:
        paintTextMask(img, p);
        break;
    case ShapeKind::Custom:
        if (!paintCustomMask(img, p))
            return {};
        break;
    }

    for (int y = 0; y < img.height(); ++y) {
        uchar *row = img.scanLine(y);
        for (int x = 0; x < img.width(); ++x)
            row[x] = row[x] >= 128 ? 255 : 0;
    }
    return img;
}

// 文字 base 图的字号。原版把字号**硬编码**成 pointSize 400（形状对象 +0x58 = 400.0，
// 经 QFont::setPointSize 写入），且**量字框与落墨用同一个 QFont** ⇒ 字形永远在自己的紧包围盒里。
constexpr int kShapeTextPixelSize = 789;

constexpr int kShapeTextRectXOff = 8;

// 文字 base 图（原版 FUN_0046ca24 的**横排分支**，逐句复刻）：step = trunc(0.25·averageCharWidth·spacing/100)；
// acc += r.width()（**横排不加 step**）。⚠️ 第 3/4 参是 QRect 的**宽/高**不是右/下坐标（实测「文字被裁在 x=413」即此口径）。
QImage textBaseImage(const Params &p)
{
    const QString text = p.shapeText.trimmed().isEmpty() ? QStringLiteral("K") : p.shapeText;

    // ⚠️ 量字框与落墨**同一个字体**（原版就是一个 QFont，见上面 🔴 段）；拆成两个像素字号会把字形裁成半个字。
    QFont textFont;
    if (!p.textFontFamily.isEmpty())
        textFont.setFamily(p.textFontFamily);
    textFont.setBold(p.textBold);
    textFont.setItalic(p.textItalic);
    textFont.setPixelSize(kShapeTextPixelSize);

    const QFontMetrics fm(textFont);
    const int step = int(0.25 * double(fm.averageCharWidth()) * double(p.textSpacing) / 100.0);

    QVector<QRect> boxes;
    boxes.reserve(text.size());
    int width = 0;
    int cc = 0;
    int d4 = 0;
    for (const QChar &c : text) {
        const QRect r = fm.tightBoundingRect(QString(c));
        boxes.append(r);
        width += r.width();
        cc = qMax(cc, r.bottom() + 1);
        d4 = qMax(d4, -r.top());
    }
    width += (text.size() - 1) * step;
    const int height = cc + d4;
    if (width < 1 || height < 1)
        return {};

    // ⚠️ 必须画在 ARGB32 上：QPainter 在 Format_Grayscale8 上不做反锯齿（同心形/圆形）。
    QImage img(width, height, QImage::Format_ARGB32);
    img.fill(Qt::white);
    {
        QPainter pt(&img);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setPen(Qt::black);
        pt.setFont(textFont);          // ← 与量字框同一个字体（同字号）
        int acc = 0;
        for (int i = 0; i < boxes.size(); ++i) {
            const QRect &r = boxes[i];
            const int x = acc - r.left() + kShapeTextRectXOff;
            pt.drawText(QRect(x, 0, r.right() + r.left(),
                              (height - cc - 1) + fm.descent()),
                        Qt::AlignBottom, QString(text.at(i)));
            acc += r.width();
        }
    }
    return img;
}

// 形状原图（原版在 qrc 里：心形 513×457、圆形 512×512）；文字按原版 FUN_0046ca24 渲染成
// ⚠️ 明暗方向与 buildShapeMask() **相反**：原版掩膜取**暗区**，这里一律「白底 + 黑形状」。
QImage baseShapeImage(const Params &p, const QSize &canvas)
{
    switch (p.shape) {
    case ShapeKind::Heart: {
        // ⚠️ 必须画在 ARGB32 上：QPainter 在 Format_Grayscale8 上**不做反锯齿**，
        QImage img(QSize(513, 457), QImage::Format_ARGB32);
        img.fill(Qt::white);
        QPainter pt(&img);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setPen(Qt::NoPen);
        pt.setBrush(Qt::black);
        pt.drawPath(heartMaskPath(QRectF(0, 0, 513, 457)));
        pt.end();
        return img;
    }
    case ShapeKind::Circle: {
        QImage img(QSize(512, 512), QImage::Format_ARGB32);
        img.fill(Qt::white);
        QPainter pt(&img);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setPen(Qt::NoPen);
        pt.setBrush(Qt::black);
        // 原版的圆形位图是**整盒内切**的圆（墨点 205996 ≈ π·256² = 205887）
        pt.drawEllipse(QRectF(0, 0, 512, 512));
        pt.end();
        return img;
    }
    case ShapeKind::Text: {
        // 横排：原版口径 —— 字形**紧包围盒**尺寸的 base 图（见 textBaseImage）。⚠️ 以前「按画布尺寸」
        //    的兜底是 shapeprobe 唯一失败项（照片圆心落形状外）：原版 base 图 467×566，给了 1200×1200
        const QString txt = p.shapeText.trimmed().isEmpty() ? QStringLiteral("K") : p.shapeText;
        if (!(p.textVertical && txt.size() > 1))
            return textBaseImage(p);
        QImage img(canvas, QImage::Format_Grayscale8);
        img.fill(0);
        paintTextMask(img, p);
        for (int y = 0; y < img.height(); ++y) {
            uchar *row = img.scanLine(y);
            for (int x = 0; x < img.width(); ++x)
                row[x] = uchar(255 - row[x]);
        }
        return img;
    }
    case ShapeKind::Custom:
        return algo::loadImage(p.customShapePath);
    case ShapeKind::Rect:
    case ShapeKind::Grid:
        break;
    }
    return {};
}
} // namespace shapecollage
