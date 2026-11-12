// 形状拼图 · 渲染：drawSilhouette（照片轮廓，只被 drawPhoto 调）/ drawPhoto（阴影+边框+本体，
// 成品与回放共用）/ renderFrame（回放一帧，阴影 1 层）/ renderCollage（成品，阴影 3 层 + 整页背景）
// ⚠️ 搬迁为**逐字**，行为不变由 shapedrawgate / animgate / silhouettegate / previewgate 逐字节证明。
#include "features/shape/ShapeRender.h"

#include "core/image/Resample.h"
#include "core/io/ImageIO.h"

#include <QPainter>
#include <QTransform>

namespace shapecollage {
namespace {

void drawSilhouette(QPainter &pt, const QRectF &r, const QColor &color)
{
    pt.setPen(Qt::NoPen);
    pt.setBrush(color);
    pt.drawRect(r);
}

} // namespace

// 照片本体 + 阴影 + 边框 —— 成品与动画回放共用这一份（口径一致由编译器保证，见 ShapeRender.h）。
void drawPhoto(QPainter &pt, const QPointF &center, double angle, const QSizeF &bodySize,
               const QImage &image, double photoPx, const Params &params, int shadowLayers)
{
    const double border = photoPx * params.borderPct / 100.0;
    const QPointF shadowOff(photoPx * params.shadowX / 100.0, photoPx * params.shadowY / 100.0);

    const QRectF body(-bodySize.width() / 2.0, -bodySize.height() / 2.0,
                      bodySize.width(), bodySize.height());
    const QRectF outer = body.adjusted(-border, -border, border, border);

    QTransform t;
    t.translate(center.x(), center.y());
    t.rotate(angle);
    pt.setTransform(t);

    if (!params.noShadow) {
        static const int kShadowAlpha[3] = {46, 22, 12};
        const int layers = qBound(1, shadowLayers, 3);
        pt.translate(shadowOff);
        for (int i = 0; i < layers; ++i)
            drawSilhouette(pt, outer.adjusted(-i, -i, i, i), QColor(0, 0, 0, kShadowAlpha[i]));
        pt.translate(-shadowOff);
    }

    if (border > 0.0)
        drawSilhouette(pt, outer, params.borderColor);

    if (!image.isNull())
        pt.drawImage(body, image);

    pt.setTransform(QTransform());
}

QImage renderFrame(const QImage &base, const QVector<Placement> &placements,
                   const QVector<QImage> &thumbs, const Params &params,
                   double photoPx, double scale)
{
    QImage out = base;   // 写时复制：下面必然真画，所以每帧都是一份独立的帧
    if (out.isNull())
        return out;

    QPainter pt(&out);
    pt.setRenderHint(QPainter::Antialiasing, true);
    pt.setRenderHint(QPainter::SmoothPixmapTransform, true);

    for (const Placement &p : placements) {
        const QSizeF body(p.size.width() * scale, p.size.height() * scale);
        if (body.width() < 0.5 || body.height() < 0.5)
            continue;
        drawPhoto(pt, p.center * scale, p.angle, body, thumbs.value(p.imageIndex),
                  photoPx * scale, params, 1);
    }

    // ⚠️ 这里**不做** DestinationIn 裁切：逐帧回放与成品必须同一套口径（见 renderCollage 的说明）。
    pt.end();
    return out;
}

//      旧实现 !jagged 时的 DestinationIn 裁剪正是用户反馈「明显不如原版」的根因。
QImage renderCollage(const QVector<Placement> &placements, const QVector<QImage> &thumbs,
                     const Params &p, const QSize &canvas, int photoPx)
{
    QImage out(canvas, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);

    {
        QPainter pt(&out);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setRenderHint(QPainter::SmoothPixmapTransform, true);

        // 每张照片 = 阴影(3 层) + 边框 + 本体，口径与动画回放共用 drawPhoto（见其注释）。
        for (const Placement &it : placements)
            drawPhoto(pt, it.center, it.angle, it.size, thumbs.value(it.imageIndex), photoPx, p, 3);

        // 会抹掉已画好的照片；⚠️ 也别在 QPainter 活着时调 out.fill()，Qt 不允许）。
        if (p.bg == BgKind::Color) {
            pt.setCompositionMode(QPainter::CompositionMode_DestinationOver);
            pt.fillRect(QRect(QPoint(0, 0), canvas), p.bgColor);
            pt.setCompositionMode(QPainter::CompositionMode_SourceOver);
        } else if (p.bg == BgKind::Photo && !p.bgPhotoPath.isEmpty()) {
            pt.setCompositionMode(QPainter::CompositionMode_DestinationOver);
            // 照片底图铺满（与回放备底 / 剪影判据层共用同一实现，见 paintBackgroundPhoto）
            paintBackgroundPhoto(pt, canvas, p.bgPhotoPath);
            pt.setCompositionMode(QPainter::CompositionMode_SourceOver);
        }
    }
    return out.convertToFormat(QImage::Format_ARGB32);
}

// 「照片底图铺满」的唯一实现（来龙去脉见 ShapeRender.h 头注）；由 shapedrawgate 的 bg-photo/* 锁住。
bool paintBackgroundPhoto(QPainter &pt, const QSize &canvas, const QString &path)
{
    if (path.isEmpty())
        return false;
    const QImage bg = algo::loadImage(path);
    if (bg.isNull()) {
        // 加载失败 ⇒ 兜底纯白（与成品既有口径一致：预览/剪影判据层必须和真背景同色）。
        pt.fillRect(QRect(QPoint(0, 0), canvas), Qt::white);
        return true;
    }
    // 铺满（按比例放大到盖住整张画布，再居中裁）—— QRectF 源矩形 = 子像素精度
    const double k = qMax(double(canvas.width()) / bg.width(),
                          double(canvas.height()) / bg.height());
    const QSize target(qMax(1, qRound(bg.width() * k)),
                       qMax(1, qRound(bg.height() * k)));
    const QImage scaled = algo::resampleImage(bg, target, algo::ScaleAlgo::Auto);
    pt.drawImage(QRectF(0, 0, canvas.width(), canvas.height()), scaled,
                 QRectF((scaled.width() - canvas.width()) / 2.0,
                        (scaled.height() - canvas.height()) / 2.0,
                        canvas.width(), canvas.height()));
    return true;
}

} // namespace shapecollage
