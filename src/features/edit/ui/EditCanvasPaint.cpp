// EditCanvas 的实现分片 ② —— 绘制。paintEvent 只做骨架，按叠放次序调用 8 个分层方法。
// ⚠️ 选区叠加的 qRgba() 必须过 qPremultiply()；空态交给 CanvasDropZone（paintEvent 里建子控件会重入）。

#include "features/edit/ui/EditCanvasInternal.h"
#include "features/edit/ui/ShapeDraw.h"


using namespace editcanvas;


void EditCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.fillRect(frame, QColor(Theme::kCanvasBg));

    if (image_.isNull()) {
        // 空态只留画布边框，投放区交给 CanvasDropZone 子控件（显隐在 setImage/showEvent/resize 同步）。
        // ⚠️ 别在这里 new 子控件 ——「绘制中改控件树」会重入。
        p.setPen(QColor(Theme::kBorderStrong));
        p.setBrush(Qt::NoBrush);
        p.drawRect(frame);
        return;
    }

    const QRectF ir = imageRectView();

    // 叠放次序（下 → 上）就是下面这一串调用的次序，别调换。
    paintImage(p, ir);
    paintMaskOverlay(p, ir);
    paintSmartPoints(p, ir);
    paintLiveSelection(p);
    paintLiveShape(p);
    paintCropFrame(p, ir);
    paintTextBox(p);

    p.setBrush(Qt::NoBrush);
    p.setPen(QColor(Theme::kBorderStrong));
    p.drawRect(frame);
}
void EditCanvas::paintImage(QPainter &p, const QRectF &ir)
{
    if (image_.hasAlphaChannel()) {
        static const QPixmap checkerTile = [] {
            QPixmap pm(20, 20);
            pm.fill(QColor(Theme::kCheckerLight));
            QPainter t(&pm);
            t.fillRect(0, 0, 10, 10, QColor(Theme::kCheckerDark));
            t.fillRect(10, 10, 10, 10, QColor(Theme::kCheckerDark));
            t.end();
            return pm;
        }();
        p.fillRect(ir, QBrush(checkerTile));
    }

    p.setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 3.0);
    p.drawImage(ir, image_);
    p.setPen(QColor(Theme::kBorderStrong));
    p.setBrush(Qt::NoBrush);
    p.drawRect(ir);
}
void EditCanvas::paintMaskOverlay(QPainter &p, const QRectF &ir)
{
    // ⚠️ qRgba() 是未预乘 ARGB，直接写进 Format_ARGB32_Premultiplied 合成颜色全错，
    //    必须补 qPremultiply（数值合法了，观感不变）。
    if (!maskVisible_ || mask_.isNull() || maskEmpty())
        return;

    p.save();
    p.setClipRect(ir);
    const QImage m = mask_.format() == QImage::Format_Grayscale8
        ? mask_ : mask_.convertToFormat(QImage::Format_Grayscale8);
    // 把掩码灰度当覆盖度：白 → 半透明红，黑 → 透明。
    // ⚠️ 12MP 图全量重建 = 每帧 48MB 分配 + 逐像素 qPremultiply，平移/缩放的重绘不能
    //    跟着陪跑 —— 缓存成成员，只在掩码内容变了（maskChanged → 置脏）时重建一次。
    if (maskOverlayDirty_ || maskOverlay_.size() != m.size()) {
        maskOverlay_ = QImage(m.size(), QImage::Format_ARGB32_Premultiplied);
        maskOverlay_.fill(Qt::transparent);
        for (int y = 0; y < m.height(); ++y) {
            const uchar *src = m.constScanLine(y);
            QRgb *dst = reinterpret_cast<QRgb *>(maskOverlay_.scanLine(y));
            for (int x = 0; x < m.width(); ++x)
                dst[x] = qPremultiply(qRgba(255, 60, 60, int(src[x] * kMaskOverlayAlpha)));
        }
        maskOverlayDirty_ = false;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 2.0);
    p.drawImage(ir, maskOverlay_);
    p.restore();
}
// 画笔/套索/多边形改掩码后的增量维护：只重铺 bbox 覆盖的行列段（12MP 图上一次笔画
// 约 60 行 × 局部列，比整帧 12M 像素重建便宜两个数量级）。非灰度掩码或缓存未就绪时
void EditCanvas::patchMaskOverlay(const QRect &imgRect)
{
    if (maskOverlayDirty_ || maskOverlay_.size() != mask_.size())
        return;
    if (mask_.format() != QImage::Format_Grayscale8) {
        maskOverlayDirty_ = true;
        return;
    }
    const QRect cl = imgRect.intersected(QRect(0, 0, mask_.width(), mask_.height()));
    if (cl.isEmpty())
        return;
    for (int y = cl.top(); y <= cl.bottom(); ++y) {
        const uchar *src = mask_.constScanLine(y);
        QRgb *dst = reinterpret_cast<QRgb *>(maskOverlay_.scanLine(y));
        for (int x = cl.left(); x <= cl.right(); ++x)
            dst[x] = qPremultiply(qRgba(255, 60, 60, int(src[x] * kMaskOverlayAlpha)));
    }
}
// 智能笔的提示点：正点 = 绿圈 + 十字（「要这个」），负点 = 蓝圈 + 横杠（「不要这个」）。
void EditCanvas::paintSmartPoints(QPainter &p, const QRectF &ir)
{
    // ⚠️ 画在选区叠加**之上**（点必须一直看得见）。圈半径固定 7 逻辑像素不随缩放变 ——
    if (smartPts_.isEmpty())
        return;

    p.save();
    p.setClipRect(ir.adjusted(-12, -12, 12, 12));
    for (int i = 0; i < smartPts_.size(); ++i) {
        const QPointF c = imageToView(smartPts_[i]);
        const bool pos = i >= smartLabels_.size() || smartLabels_[i] != 0;
        const QColor fill = pos ? QColor(18, 161, 80) : QColor(47, 111, 235);
        p.setPen(QPen(QColor(255, 255, 255, 230), 2.0));
        p.setBrush(fill);
        p.drawEllipse(c, 7.0, 7.0);
        p.setPen(QPen(Qt::white, 1.6, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(c.x() - 3.2, c.y()), QPointF(c.x() + 3.2, c.y()));
        if (pos)
            p.drawLine(QPointF(c.x(), c.y() - 3.2), QPointF(c.x(), c.y() + 3.2));
    }
    p.restore();
}
void EditCanvas::paintLiveSelection(QPainter &p)
{
    p.save();
    QPen accent(QColor(Theme::kAccent), 1.5);
    p.setPen(accent);
    p.setBrush(QColor(47, 111, 235, 40));
    if (selectingRect_) {
        const QRectF r(imageToView(selectStart_), imageToView(selectCur_));
        p.drawRect(r.normalized());
    }
    if (lassoActive_ && lassoPts_.size() > 1) {
        QPolygonF poly;
        for (const QPoint &pt : lassoPts_)
            poly << imageToView(pt);
        p.drawPolyline(poly);
    }
    if (polygonActive_ && !polyPts_.isEmpty()) {
        QPolygonF poly;
        for (const QPoint &pt : polyPts_)
            poly << imageToView(pt);
        p.drawPolyline(poly);
        p.setBrush(Qt::white);
        for (const QPoint &pt : polyPts_)
            p.drawEllipse(imageToView(pt), 3.0, 3.0);
        if (!polyPts_.isEmpty())
            p.drawLine(imageToView(polyPts_.last()),
                       imageToView(QPointF(selectCur_)));
        p.setBrush(QColor(47, 111, 235, 40));
    }
    p.restore();
}
void EditCanvas::paintLiveShape(QPainter &p)
{
    if (!drawing_ && drawTool_ == DrawTool::None)
        return;

    p.save();
    QPen pen(drawColor_, drawWidth_, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    if (drawing_) {
        const QPointF a = imageToView(drawStart_);
        const QPointF b = imageToView(drawCur_);
        switch (drawTool_) {
        case DrawTool::Line:
            p.drawLine(a, b);
            break;
        case DrawTool::FreeLine: {
            QPolygonF poly;
            poly.reserve(freePts_.size());
            for (const QPoint &pt : freePts_)
                poly << imageToView(pt);
            if (!poly.isEmpty())
                p.drawPolyline(poly);
            break;
        }
        case DrawTool::Rect:
            p.drawRect(QRectF(a, b).normalized());
            break;
        case DrawTool::Ellipse:
            p.drawEllipse(QRectF(a, b).normalized());
            break;
        case DrawTool::Arrow:
            editshape::drawArrow(p, a, b);
            break;
        default:
            break;
        }
    }
    p.restore();
}
void EditCanvas::paintCropFrame(QPainter &p, const QRectF &ir)
{
    if (!cropping_ || crop_.isEmpty())
        return;

    const QRectF cr(imageToView(crop_.topLeft()), imageToView(crop_.bottomRight()));
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::kCropShade);
    // ⚠️ 压暗必须用「外矩形挖掉内矩形的单路径奇偶填充」：分两条带拼会在浮点相接处
    //    产生恒定暗线（半透明刷重叠压暗两次），奇偶填充没有内部边，接缝整类消失。
    QPainterPath shade;
    shade.setFillRule(Qt::OddEvenFill);
    shade.addRect(ir);
    shade.addRect(cr);
    p.drawPath(shade);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 120), 1.0));
    for (int i = 1; i <= 2; ++i) {
        const double fx = cr.left() + cr.width() * i / 3.0;
        const double fy = cr.top() + cr.height() * i / 3.0;
        p.drawLine(QPointF(fx, cr.top()), QPointF(fx, cr.bottom()));
        p.drawLine(QPointF(cr.left(), fy), QPointF(cr.right(), fy));
    }
    p.setPen(QPen(QColor(Theme::kAccent), 1.5));
    p.drawRect(cr);
    const QPointF pts[8] = {
        cr.topLeft(), QPointF(cr.center().x(), cr.top()), cr.topRight(),
        QPointF(cr.right(), cr.center().y()), cr.bottomRight(),
        QPointF(cr.center().x(), cr.bottom()), cr.bottomLeft(),
        QPointF(cr.left(), cr.center().y()),
    };
    for (const QPointF &pt : pts) {
        p.setBrush(Qt::white);
        p.setPen(QPen(QColor(Theme::kAccent), 1.5));
        p.drawRect(QRectF(pt - QPointF(4, 4), QSizeF(8, 8)));
    }
}
void EditCanvas::paintTextBox(QPainter &p)
{
    if (!textBoxMode_ || textBox_.isEmpty())
        return;

    const QRectF tr(imageToView(textBox_.topLeft()), imageToView(textBox_.bottomRight()));
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);
    QPen dash(QColor(Theme::kAccent), 1.5, Qt::DashLine);
    dash.setDashPattern({5, 4});
    p.setPen(dash);
    p.drawRect(tr);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(Theme::kAccent));
    const QPointF corners[4] = {tr.topLeft(), tr.topRight(), tr.bottomRight(), tr.bottomLeft()};
    for (const QPointF &pt : corners)
        p.drawRect(QRectF(pt - QPointF(3, 3), QSizeF(6, 6)));
}
