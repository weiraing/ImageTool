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

    // ① 统一到输出分辨率（裁剪比例已锁规格，纵横比基本一致，平滑缩放）
    QImage base = cropped.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    // ② 换底前的人像优化：自动白平衡 + 磨皮（ Sharpen 放在合成后，只对锐度敏感的人像生效意义不大，
    //    且会放大背景噪点，影响泛洪 —— 锐化并入 LUT 段随人像一起调）
    if (p.adjust.autoWb)
        base = autoWhiteBalance(base);
    if (p.adjust.smooth > 0)
        base = skinSmooth(base, p.adjust.smooth);

    // ③ 抠图（关掉时直接整图当人像层，原背景保留）。
    //    cutoutColorKey 触发兜底时会原样返回（全图不透明）→ 稀疏采样判定「没抠上」
    bool matted = false;
    QImage person = base;
    if (p.mattingOn) {
        person = cutoutColorKey(base, p.matting);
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
    }
    if (mattingApplied)
        *mattingApplied = matted;

    // ④ 色彩调整：LUT 段只作用于 alpha>0 的人像，锐化按掩膜近似 —— 先对整图锐化，
    //    再按人像 alpha 回贴（背景像素 alpha=0 的位置保持合成前的底色，见下方合成顺序）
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

    // ⑤ 铺背景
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

    // 不抠图：整图铺满（背景图等比裁切），色彩调整已随整图完成
    if (p.bg.kind == IdBgKind::Image)
        return compositeOnImage(base, bg);
    return base;
}

} // namespace algo
