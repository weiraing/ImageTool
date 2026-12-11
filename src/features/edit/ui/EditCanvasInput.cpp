// EditCanvas 的实现分片 ③ —— 输入事件骨架：每个事件只做「模式判定 + 分发」，
// 具体工具逻辑按工具族分流——选区六工具在 Select.cpp，绘制/裁剪/文字/平移留在本片。
// ⚠️ 平移只在本画布矩形内生效（位置夹进控件矩形）；「整框平移」必须拿 cropStartRect_ 当基准。

#include "features/edit/ui/EditCanvasInternal.h"


using namespace editcanvas;


void EditCanvas::wheelEvent(QWheelEvent *event)
{
    if (image_.isNull())
        return;
    const double degrees = event->angleDelta().y() / 8.0 / 15.0;
    const QPointF anchor = event->position();
    const QPointF imgPos = viewToImage(anchor);
    zoom_ = std::clamp(zoom_ * std::pow(1.18, degrees), kMinZoom, kMaxZoom);
    userZoomed_ = true;
    offset_ = anchor - imgPos * zoom_;
    emit zoomChanged(zoom_);
    update();
    event->accept();
}
void EditCanvas::mousePressEvent(QMouseEvent *event)
{
    if (image_.isNull())
        return;

    if (event->button() == Qt::MiddleButton || navTool_ == NavTool::Pan || spacePan_) {
        panning_ = true;
        dragStart_ = event->position();
        setCursor(Qt::ClosedHandCursor);
        return;
    }

    // 选区六工具（含智能笔的正/负点：右键也要走这里，必须在「非左键就 return」之前）。
    if (maskEditing_ && pressSelectTool(event))
        return;

    if (event->button() != Qt::LeftButton)
        return;

    const QPointF ip = viewToImage(event->position());
    const QPoint pt = clampImagePt(ip);

    if (cropping_) {
        cropHandle_ = hitCropTarget(event->position());
        if (cropHandle_ >= 0) {
            cropDragging_ = true;
            cropDragStartImg_ = ip;
            cropStartRect_ = crop_;
        } else {
            // 框外按下 = 重新框一个：老框立即让位（crop_ 当场被零尺寸新框顶掉）。
            // 拖出来的矩形从按下点算起；松手时点了一下没拖则回退到 cropStartRect_。
            cropDrawingNew_ = true;
            cropDragging_ = true;
            cropHandle_ = kCropHandleNew;
            cropDragStartImg_ = clampImagePt(ip);
            cropStartRect_ = crop_;
            crop_ = QRectF(cropDragStartImg_, cropDragStartImg_);
            emit cropRectChanged(crop_);
            update();
        }
        return;
    }

    if (textBoxMode_) {
        textDragging_ = true;
        textDragStartImg_ = ip;
        textBox_.setRect(ip.x(), ip.y(), 0.0, 0.0);
        update();
        return;
    }

    if (drawTool_ != DrawTool::None) {
        drawing_ = true;
        drawStart_ = pt;
        drawCur_ = pt;
        freePts_.clear();
        freePts_ << pt;
        update();
        return;
    }
}
void EditCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (image_.isNull())
        return;

    if (panning_) {
        // ⚠️ 与 ImageCanvas::mouseMoveEvent 的 dragging_ 分支逐字同构，改一处必须改另一处。
        //    位置夹进控件矩形 ⇒ 移出期间增量恒为 0、回来不跳；不能只判 contains 就 return。
        const QPointF raw = event->position();
        const QPointF pos(std::clamp(raw.x(), 0.0, double(width())),
                          std::clamp(raw.y(), 0.0, double(height())));
        offset_ += pos - dragStart_;
        dragStart_ = pos;
        update();
        return;
    }

    const QPointF ip = viewToImage(event->position());
    const QPoint pt = clampImagePt(ip);

    if (cropping_ && cropDragging_) {
        applyCropDrag(ip);
        return;
    }
    if (textDragging_) {
        const QPointF a = textDragStartImg_;
        textBox_ = QRectF(QPointF(qMin(a.x(), ip.x()), qMin(a.y(), ip.y())),
                          QPointF(qMax(a.x(), ip.x()), qMax(a.y(), ip.y()))).normalized();
        update();
        return;
    }
    if (cropping_ && cropHandle_ < 0 && !spacePan_) {
        const int h = hitCropTarget(event->position());
        static const Qt::CursorShape shapes[8] = {
            Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor, Qt::SizeHorCursor,
            Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor, Qt::SizeHorCursor,
        };
        if (h >= 0 && h < 8)
            setCursor(shapes[h]);
        else if (h == kCropHandleMove)
            setCursor(Qt::SizeAllCursor);
        else
            setCursor(Qt::CrossCursor);
        return;
    }

    // 选区六工具（涂抹/矩形/套索/多边形/圆环悬停）。返回 false 才落到绘制工具。
    if (maskEditing_ && moveSelectTool(event, ip, pt))
        return;

    if (drawing_) {
        drawCur_ = pt;
        if (drawTool_ == DrawTool::FreeLine
            && (freePts_.isEmpty()
                || QPoint(pt - freePts_.last()).manhattanLength() > 2))
            freePts_ << pt;
        update();
    }
}
void EditCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (panning_) {
        panning_ = false;
        // 还在平移态（空格仍按着 / 「移动」开关仍开着）就继续抓手，否则回到当前工具的光标
        setCursor((spacePan_ || navTool_ == NavTool::Pan) ? Qt::OpenHandCursor : idleCursor_);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    if (cropDragging_) {
        cropDragging_ = false;
        if (cropDrawingNew_) {
            cropDrawingNew_ = false;
            cropHandle_ = -1;
            // 点了一下没拖（或拖得太扁）= 误触，恢复按下时的老框，别把裁剪框弄没。
            if (crop_.width() < 8 || crop_.height() < 8)
                crop_ = cropStartRect_;
            else
                emit cropNewDrawFinished();
            emit cropRectChanged(crop_);
            update();
            return;
        }
        cropHandle_ = -1;
        emit cropRectChanged(crop_);
        return;
    }
    if (textDragging_) {
        textDragging_ = false;
        if (textBox_.width() < 8 || textBox_.height() < 8)
            textBox_.setRect(0, 0, 0, 0);
        update();
        emit textBoxChanged(textBox_);
        return;
    }
    // 选区六工具（涂抹提交 / 矩形落定 / 套索待定）。绘制工具在后面。
    if (maskEditing_ && releaseSelectTool(event))
        return;
    if (drawing_) {
        finishDrawing();
        return;
    }
}
void EditCanvas::keyPressEvent(QKeyEvent *event)
{
    // 选区六工具（退点 / 确认 / Esc 取消）。
    if (maskEditing_ && keySelectTool(event))
        return;
    if (event->key() == Qt::Key_Escape) {
        if (drawing_) {
            drawing_ = false;
            update();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}
void EditCanvas::finishDrawing()
{
    drawing_ = false;
    if (drawTool_ == DrawTool::None) {
        update();
        return;
    }
    // 退化的一笔（点了一下没拖）直接丢掉，否则会在图上留一个看不见的点。
    const bool degenerate = drawTool_ == DrawTool::FreeLine
        ? freePts_.size() < 2
        : (drawStart_ - drawCur_).manhattanLength() < 3;
    if (degenerate) {
        freePts_.clear();
        update();
        return;
    }
    emit shapeFinished();
    freePts_.clear();
    update();
}
int EditCanvas::hitCropTarget(const QPointF &viewPos) const
{
    if (crop_.isEmpty())
        return -1;
    const QRectF cr(imageToView(crop_.topLeft()), imageToView(crop_.bottomRight()));
    // 角优先于边（角附近同时落在两条边的容差内，必须先让角赢），边优先于框内。
    const QPointF corners[4] = { cr.topLeft(), cr.topRight(), cr.bottomRight(), cr.bottomLeft() };
    for (int i = 0; i < 4; ++i) {
        if (QLineF(viewPos, corners[i]).length() < kCornerHitTol)
            return i * 2;   // 0/2/4/6 = 左上/右上/右下/左下
    }
    // 点到线段的距离（钳到端点）：边命中必须沿边全长有效。
    const auto segDist = [](const QPointF &a, const QPointF &b, const QPointF &pt) {
        const QPointF ab = b - a;
        const double t = std::clamp(QPointF::dotProduct(pt - a, ab) / QPointF::dotProduct(ab, ab),
                                    0.0, 1.0);
        return QLineF(pt, a + ab * t).length();
    };
    const QPointF edges[4][2] = {
        {cr.topLeft(), cr.topRight()},
        {cr.topRight(), cr.bottomRight()},
        {cr.bottomLeft(), cr.bottomRight()},
        {cr.topLeft(), cr.bottomLeft()},
    };
    for (int i = 0; i < 4; ++i) {
        if (segDist(edges[i][0], edges[i][1], viewPos) < kEdgeHitTol)
            return i * 2 + 1;   // 1/3/5/7 = 上/右/下/左，整条边任意位置都可拖
    }
    // 「框内」（整框平移）。⚠️ 包含判断要用视图坐标矩形 ——
    // 不能用 crop_，那是图像坐标，缩放过就对不上了。
    if (cr.contains(viewPos))
        return kCropHandleMove;
    return -1;
}
void EditCanvas::applyCropDrag(const QPointF &imgPos)
{
    // 框外拖新框：按下点 → 当前点的矩形，四边始终夹在图像内。
    if (cropHandle_ == kCropHandleNew) {
        const double x = std::clamp(imgPos.x(), 0.0, double(image_.width()));
        const double y = std::clamp(imgPos.y(), 0.0, double(image_.height()));
        crop_ = QRectF(cropDragStartImg_, QPointF(x, y)).normalized();
        emit cropRectChanged(crop_);
        update();
        return;
    }

    // 整框平移：尺寸不变，只挪位置（用按下时的框当基准，避免逐帧累积误差）
    if (cropHandle_ == kCropHandleMove) {
        QRectF r = cropStartRect_;
        r.translate(imgPos - cropDragStartImg_);
        // 夹回图像范围 —— 平移过程中框的大小不变，所以直接夹左上角即可
        const double maxX = qMax(0.0, double(image_.width()) - r.width());
        const double maxY = qMax(0.0, double(image_.height()) - r.height());
        r.moveTo(std::clamp(r.x(), 0.0, maxX), std::clamp(r.y(), 0.0, maxY));
        crop_ = r;
        emit cropRectChanged(crop_);
        update();
        return;
    }

    QRectF r = crop_;
    const double x = std::clamp(imgPos.x(), 0.0, double(image_.width() - 1));
    const double y = std::clamp(imgPos.y(), 0.0, double(image_.height() - 1));
    switch (cropHandle_) {
    case 0: r.setTopLeft(QPointF(x, y)); break;
    case 1: r.setTop(y); break;
    case 2: r.setTopRight(QPointF(x, y)); break;
    case 3: r.setRight(x); break;
    case 4: r.setBottomRight(QPointF(x, y)); break;
    case 5: r.setBottom(y); break;
    case 6: r.setBottomLeft(QPointF(x, y)); break;
    case 7: r.setLeft(x); break;
    default: break;
    }
    crop_ = r.normalized();
    emit cropRectChanged(crop_);
    update();
}
