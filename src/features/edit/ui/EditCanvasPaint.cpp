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
    p.fillRect(frame, QColor(theme::kCanvasBg));

    if (image_.isNull()) {
        // 空态只留画布边框，投放区交给 CanvasDropZone 子控件（显隐在 setImage/showEvent/resize 同步）。
        // ⚠️ 别在这里 new 子控件 ——「绘制中改控件树」会重入。
        p.setPen(QColor(theme::kBorderStrong));
        p.setBrush(Qt::NoBrush);
        p.drawRect(frame);
        return;
    }

    const QRectF ir = imageRectView();

    // 叠放次序（下 → 上）就是下面这一串调用的次序，别调换。
    paintImage(p, ir);
    paintMaskOverlay(p, ir);   // 选区指示 = 红色叠加（无边界线）
    paintSmartPoints(p, ir);
    paintLiveSelection(p);
    paintLiveShape(p);
    paintCropFrame(p, ir);
    paintTextBox(p);
    paintBrushCursor(p);   // 画笔/橡皮的圆环光标最顶层

    p.setBrush(Qt::NoBrush);
    p.setPen(QColor(theme::kBorderStrong));
    p.drawRect(frame);
}
void EditCanvas::paintImage(QPainter &p, const QRectF &ir)
{
    if (image_.hasAlphaChannel()) {
        static const QPixmap checkerTile = [] {
            QPixmap pm(20, 20);
            pm.fill(QColor(theme::kCheckerLight));
            QPainter t(&pm);
            t.fillRect(0, 0, 10, 10, QColor(theme::kCheckerDark));
            t.fillRect(10, 10, 10, 10, QColor(theme::kCheckerDark));
            t.end();
            return pm;
        }();
        p.fillRect(ir, QBrush(checkerTile));
    }

    p.setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 3.0);
    p.drawImage(ir, image_);
    p.setPen(QColor(theme::kBorderStrong));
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
    // 把掩码灰度当覆盖度：白 → 半透明着色（setMaskTint 可换色），黑 → 透明。
    // ⚠️ 12MP 图全量重建 = 每帧 48MB 分配 + 逐像素 qPremultiply，平移/缩放的重绘不能
    //    跟着陪跑 —— 缓存成成员，只在掩码内容变了（maskChanged → 置脏）时重建一次。
    if (maskOverlayDirty_ || maskOverlay_.size() != m.size()) {
        maskOverlay_ = QImage(m.size(), QImage::Format_ARGB32_Premultiplied);
        maskOverlay_.fill(Qt::transparent);
        for (int y = 0; y < m.height(); ++y) {
            const uchar *src = m.constScanLine(y);
            QRgb *dst = reinterpret_cast<QRgb *>(maskOverlay_.scanLine(y));
            for (int x = 0; x < m.width(); ++x)
                dst[x] = qPremultiply(qRgba(maskTint_.red(), maskTint_.green(),
                                            maskTint_.blue(), int(src[x] * kMaskOverlayAlpha)));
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
            dst[x] = qPremultiply(qRgba(maskTint_.red(), maskTint_.green(),
                                        maskTint_.blue(), int(src[x] * kMaskOverlayAlpha)));
    }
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
    p.setBrush(theme::kCropShade);
    // ⚠️ 压暗必须用「外矩形挖掉内矩形的单路径奇偶填充」：分两条带拼会在浮点相接处
    //    产生恒定暗线（半透明刷重叠压暗两次），奇偶填充没有内部边，接缝整类消失。
    QPainterPath shade;
    shade.setFillRule(Qt::OddEvenFill);
    shade.addRect(ir);
    shade.addRect(cr);
    p.drawPath(shade);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);
    // 内部三分线：白色细虚线（与四边框粗细分明）。
    QPen grid(QColor(255, 255, 255, 150), 1.0, Qt::DashLine);
    grid.setDashPattern({3, 3});
    p.setPen(grid);
    for (int i = 1; i <= 2; ++i) {
        const double fx = cr.left() + cr.width() * i / 3.0;
        const double fy = cr.top() + cr.height() * i / 3.0;
        p.drawLine(QPointF(fx, cr.top()), QPointF(fx, cr.bottom()));
        p.drawLine(QPointF(cr.left(), fy), QPointF(cr.right(), fy));
    }
    // 四边框：白色细虚线（比三分线仍粗一档）。短划短、间距大——留白出节奏感。
    QPen frame(Qt::white, 1.5, Qt::DashLine);
    frame.setDashPattern({3, 6});
    p.setPen(frame);
    p.drawRect(cr);
    // 四角实线角标：比虚线框更粗、沿两条边向内伸一段（取代旧「边中点白点」手柄）。
    // 拖动抓手 = 角 + 整条边任意位置（见 hitCropTarget），角标只是视觉锚点。
    const double arm = qMin(14.0, qMin(cr.width(), cr.height()) / 3.0);
    const QPointF corners[4] = { cr.topLeft(), cr.topRight(), cr.bottomRight(), cr.bottomLeft() };
    const QPointF dirs[4][2] = {
        {QPointF(1, 0), QPointF(0, 1)},
        {QPointF(-1, 0), QPointF(0, 1)},
        {QPointF(-1, 0), QPointF(0, -1)},
        {QPointF(1, 0), QPointF(0, -1)},
    };
    p.setPen(QPen(Qt::white, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (int i = 0; i < 4; ++i) {
        p.drawLine(corners[i], corners[i] + dirs[i][0] * arm);
        p.drawLine(corners[i], corners[i] + dirs[i][1] * arm);
    }
}
void EditCanvas::paintTextBox(QPainter &p)
{
    if (!textBoxMode_ || textBox_.isEmpty())
        return;

    const QRectF tr(imageToView(textBox_.topLeft()), imageToView(textBox_.bottomRight()));
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);
    QPen dash(QColor(theme::kAccent), 1.5, Qt::DashLine);
    dash.setDashPattern({5, 4});
    p.setPen(dash);
    p.drawRect(tr);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(theme::kAccent));
    const QPointF corners[4] = {tr.topLeft(), tr.topRight(), tr.bottomRight(), tr.bottomLeft()};
    for (const QPointF &pt : corners)
        p.drawRect(QRectF(pt - QPointF(3, 3), QSizeF(6, 6)));
}
