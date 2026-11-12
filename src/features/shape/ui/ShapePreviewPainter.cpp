#include "features/shape/ui/ShapePreviewPainter.h"

#include <QPainter>
#include <QPainterPath>
#include <QRectF>

namespace shapeui {

using shapecollage::BgKind;

namespace {

// 「外观 · 预览」小样的**原版物理基准尺寸**（小画布 134×109、照片 100×75、留白 14）。
// ⚠️ 与 QSS #ShapePreviewSwatch、卡片宽度**耦合** —— 改这里要连 QSS 一起看。
constexpr double kPreviewBaseCanvasW = 134.0;
constexpr double kPreviewBaseCanvasH = 109.0;
constexpr double kPreviewBasePhotoW = 100.0;
constexpr double kPreviewBasePhotoH = 75.0;
constexpr double kPreviewBaseMargin = 14.0;

} // namespace

// 逐字搬迁自 ShapePage::refreshPreviewCard，只把「读控件」换成「读 spec」（borderFrac / bg /
// 绘制语句、顺序、取整口径一字未改 ⇒ 由 previewgate 的 equiv 逐字节证明。
QPixmap renderAppearancePreview(const AppearancePreviewSpec &spec)
{
    const qreal dpr = spec.dpr;
    const int w = qMax(1, qRound(spec.logicalSize.width() * dpr));
    const int h = qMax(1, qRound(spec.logicalSize.height() * dpr));
    if (w <= 4 || h <= 4)
        return QPixmap();

    QPixmap pm(w, h);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    // 原版小样是硬边（照片、边框、小画布全是直角，没有抗锯齿的灰边），这里也关掉。
    p.setRenderHint(QPainter::Antialiasing, false);

    double canvasH = qMin<double>(h, kPreviewBaseCanvasH);
    double canvasW = canvasH * (kPreviewBaseCanvasW / kPreviewBaseCanvasH);
    if (canvasW > w) {
        canvasW = w;
        canvasH = canvasW * (kPreviewBaseCanvasH / kPreviewBaseCanvasW);
    }
    const double s = canvasW / kPreviewBaseCanvasW;   // 原版物理像素 → 本控件设备像素（正常 = 1.0）
    const QRectF canvas(qRound((w - canvasW) / 2.0), qRound((h - canvasH) / 2.0), canvasW, canvasH);

    const double k = qMax(0.0, spec.borderFrac);   // 边界尺寸（小数）
    double photoW = kPreviewBasePhotoW * s;
    double margin = kPreviewBaseMargin * s;
    double border = photoW * k;
    auto fits = [&](double pw, double b, double m) {
        return pw + 2 * b + 2 * m <= canvasW + 0.5
            && pw * (kPreviewBasePhotoH / kPreviewBasePhotoW) + 2 * b + 2 * m <= canvasH + 0.5;
    };
    if (!fits(photoW, border, margin)) {
        margin = qMax(4.0, 6.0 * s);
        border = photoW * k;
        if (!fits(photoW, border, margin)) {
            photoW = qMax(6.0, qMin((canvasW - 2 * margin) / (1.0 + 2.0 * k),
                                    (canvasH - 2 * margin) / (kPreviewBasePhotoH / kPreviewBasePhotoW + 2.0 * k)));
            border = photoW * k;
        }
    }
    // ⚠️ 照片 / 边框一律对齐到**整数像素**：小样是硬边，边界落在半像素上时 4 档里会有 1 档
    const int photoPxW = qMax(4, qRound(photoW));
    const int photoPxH = qMax(3, qRound(photoPxW * (kPreviewBasePhotoH / kPreviewBasePhotoW)));
    const int borderPx = qMax(0, qRound(photoPxW * k));
    const QRectF body(qRound(canvas.center().x() - photoPxW / 2.0),
                      qRound(canvas.center().y() - photoPxH / 2.0), photoPxW, photoPxH);
    const QRectF outer = body.adjusted(-borderPx, -borderPx, borderPx, borderPx);

    if (spec.bg == BgKind::Color) {
        p.fillRect(canvas, spec.bgColor);
    } else if (spec.bg == BgKind::Photo) {
        if (spec.bgPhoto.isNull()) {
            // 原版在「照片」但还没装载底图时，小画布是白的（不是灰的）——实测 _sc_ap_photo_preview.png
            p.fillRect(canvas, Qt::white);
        } else {
            // 等比放大到盖住小画布再居中裁（同 algo 层的铺满口径）—— 所以必须先裁剪到小画布
            const double cover = qMax(canvas.width() / spec.bgPhoto.width(),
                                      canvas.height() / spec.bgPhoto.height());
            const QSizeF target(spec.bgPhoto.width() * cover, spec.bgPhoto.height() * cover);
            p.setClipRect(canvas);
            p.drawImage(QRectF(canvas.center().x() - target.width() / 2.0,
                               canvas.center().y() - target.height() / 2.0,
                               target.width(), target.height()),
                        spec.bgPhoto);
            p.setClipping(false);
        }
    }
    // BgKind::Transparent：小画布不涂色（透出卡片底色），与原版一致

    // ⚠️ 必须是「环」不能是 4 个实心矩形叠上去：SourceOver 一累加就成一条硬黑边，而原版是四档
    if (!spec.noShadow) {
        // 偏移与半径都取整：原版 1% 时正好 1 物理像素，四档各占 1 像素（实测 136/183/219/243）。
        const QPointF off(qRound(photoPxW * spec.shadowXFrac),
                          qRound(photoPxH * spec.shadowYFrac));
        const double band = qMax(1.0, photoPxW * 0.01);
        const int kShadowAlpha[4] = {120, 72, 36, 12};
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 4; ++i) {
            // 用「累计取整」而不是 band*(i+1)：band 是小数时逐档取整会让某一档宽度变 0。
            const double r0 = qRound(band * i);
            const double r1 = qRound(band * (i + 1));
            QPainterPath ring;
            ring.setFillRule(Qt::OddEvenFill);
            ring.addRect(outer.adjusted(-r1, -r1, r1, r1).translated(off));
            ring.addRect(outer.adjusted(-r0, -r0, r0, r0).translated(off));
            p.fillPath(ring, QColor(0, 0, 0, kShadowAlpha[i]));
        }
    }

    p.setPen(Qt::NoPen);
    if (borderPx > 0) {
        p.setBrush(spec.borderColor);
        p.drawRect(outer);
    }
    if (!spec.photo.isNull()) {
        // 原版预览里就是**列表第一张照片本身**；按 4:3 框铺满（等比放大居中裁），与左栏缩略图同口径。
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setClipRect(body);
        const double cover = qMax(body.width() / spec.photo.width(),
                                  body.height() / spec.photo.height());
        const QSizeF target(spec.photo.width() * cover, spec.photo.height() * cover);
        p.drawImage(QRectF(body.center().x() - target.width() / 2.0,
                           body.center().y() - target.height() / 2.0,
                           target.width(), target.height()),
                    spec.photo);
        p.setClipping(false);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    } else {
        // 列表里一张照片都没有：退回原版那块 4:3 的 #CCCCCC 灰占位块。
        p.setBrush(QColor(0xCC, 0xCC, 0xCC));
        p.drawRect(body);
    }
    p.end();

    // 画的时候用的是设备像素坐标系，这里把 DPR 补回去，QLabel 才会按逻辑尺寸摆放。
    pm.setDevicePixelRatio(dpr);
    return pm;
}

} // namespace shapeui
