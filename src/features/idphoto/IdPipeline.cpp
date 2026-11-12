#include "features/idphoto/IdPipeline.h"

#include "core/io/ImageIO.h"

#include <algorithm>

namespace algo {

QImage runIdPipeline(const QImage &cropped, const IdPhotoParams &p, bool *mattingApplied)
{
    if (mattingApplied)
        *mattingApplied = false;
    if (cropped.isNull() || !p.outPx.isValid() || p.outPx.isEmpty())
        return {};
    const QSize px = p.outPx;

    QImage base = cropped.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    // regions 空 = 没圈过测量区 ⇒ 整段跳过（applySkinCorrect 恒等返回）。Sharpen 放在合成后：只锐人像意义不大且放大背景噪点影响泛洪 ⇒ 并入 LUT 段。
    if (p.adjust.autoWb)
        base = autoWhiteBalance(base);
    if (!p.skinRegions.isEmpty()) {
        const double sx = cropped.width() > 0 ? double(px.width()) / cropped.width() : 1.0;
        const double sy = cropped.height() > 0 ? double(px.height()) / cropped.height() : 1.0;
        QVector<QPolygonF> regs;
        regs.reserve(p.skinRegions.size());
        for (const QPolygonF &poly : p.skinRegions) {
            QPolygonF s;
            s.reserve(poly.size());
            for (const QPointF &pt : poly)
                s << QPointF(pt.x() * sx, pt.y() * sy);
            regs << s;
        }
        QImage face = base.format() == QImage::Format_ARGB32
                          ? base
                          : base.convertToFormat(QImage::Format_ARGB32);
        face = applySkinCorrect(face, p.skinTarget, regs);
        base = face.convertToFormat(base.format());
    }
    if (p.adjust.smooth > 0)
        base = skinSmooth(base, p.adjust.smooth);

    //    AI 抠图（原版 ComBack 口径）：从 matte 层提取 alpha（⚠️ 必须 qAlpha 逐像素提取 ——
    //    RGB 必须用调过色的；matte 是纯几何量，与调色无关）。
    bool matted = false;
    QImage person = base;
    if (p.mattingOn && p.aiMatting && !p.aiMatte.isNull()) {
        QImage alphaSrc(p.aiMatte.size(), QImage::Format_Grayscale8);
        for (int y = 0; y < p.aiMatte.height(); ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(p.aiMatte.constScanLine(y));
            uchar *out = alphaSrc.scanLine(y);
            for (int x = 0; x < p.aiMatte.width(); ++x)
                out[x] = uchar(qAlpha(row[x]));
        }
        const QImage alpha = alphaSrc.scaled(base.size(), Qt::IgnoreAspectRatio,
                                             Qt::SmoothTransformation);
        person = base.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < base.height(); ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(person.scanLine(y));
            const uchar *a = reinterpret_cast<const uchar *>(alpha.constScanLine(y));
            for (int x = 0; x < base.width(); ++x)
                line[x] = qRgba(qRed(line[x]), qGreen(line[x]), qBlue(line[x]), a[x]);
        }
    } else if (p.mattingOn) {
        person = cutoutColorKey(base, p.matting);
    }
    if (person.hasAlphaChannel() && person.format() == QImage::Format_ARGB32) {
        const int step = std::max(1, std::min(person.width(), person.height()) / 48);
        for (int y = 0; y < person.height() && !matted; y += step) {
            const QRgb *row = reinterpret_cast<const QRgb *>(person.constScanLine(y));
            for (int x = 0; x < person.width(); x += step) {
                if (qAlpha(row[x]) < 200) {
                    matted = true;
                    break;
                }
            }
        }
    }
    if (mattingApplied)
        *mattingApplied = matted;

    if (p.adjust.sharpen > 0 || p.adjust.brightness != 0 || p.adjust.contrast != 0
        || p.adjust.saturation != 0 || p.adjust.temperature != 0) {
        AdjustParams lutP = p.adjust;
        lutP.autoWb = false;
        lutP.smooth = 0;
        QImage adjusted = runIdAdjust(person, lutP);
        if (!p.mattingOn) {
            person = adjusted;
        } else {
            // 锐化是卷积，会越过透明边界采样 —— 只在 alpha>0 处用调整值，边缘羽化带保持原值
            for (int y = 0; y < person.height(); ++y) {
                QRgb *dst = reinterpret_cast<QRgb *>(person.scanLine(y));
                const QRgb *srcRow = reinterpret_cast<const QRgb *>(adjusted.constScanLine(y));
                for (int x = 0; x < person.width(); ++x) {
                    if (qAlpha(dst[x]) == 255)
                        dst[x] = srcRow[x];
                }
            }
        }
    }

    QImage bg;
    switch (p.bg.kind) {
    case IdBgKind::Gradient:
        bg = gradientBackground(px, p.bg.color, p.bg.color2, p.bg.horizontal);
        break;
    case IdBgKind::Image: {
        const QImage img = loadImage(p.bg.imagePath);
        if (img.isNull()) {
            bg = gradientBackground(px, p.bg.color, p.bg.color, false);
        } else {
            bg = img.convertToFormat(QImage::Format_ARGB32);
        }
        break;
    }
    case IdBgKind::Color:
    default:
        bg = gradientBackground(px, p.bg.color, p.bg.color, false);
        break;
    }
    if (p.mattingOn)
        return compositeOnImage(person, bg);

    if (p.bg.kind == IdBgKind::Image)
        return compositeOnImage(base, bg);
    return base;
}

} // namespace algo
