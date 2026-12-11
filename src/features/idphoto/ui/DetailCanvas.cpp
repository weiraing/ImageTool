#include "features/idphoto/ui/DetailCanvas.h"

#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

namespace idui {

BrushCanvas::BrushCanvas(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);
    setMinimumSize(320, 240);
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(32, 34, 38));
    setPalette(pal);
}

void BrushCanvas::setImage(const QImage &img)
{
    img_ = img;
    update();
}

void BrushCanvas::setRadius(int r)
{
    radius_ = r < 2 ? 2 : (r > radiusMax_ ? radiusMax_ : r);
    update();
}

void BrushCanvas::setRadiusMax(int r)
{
    radiusMax_ = r < 2 ? 2 : r;
    setRadius(radius_);
}

QSize BrushCanvas::sizeHint() const
{
    return QSize(604, 604);
}

void BrushCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), palette().window());
    if (img_.isNull()) {
        p.setPen(Qt::white);
        p.drawText(rect(), Qt::AlignCenter, tr("没有图像"));
        return;
    }
    const double s = std::min(double(width()) / img_.width(), double(height()) / img_.height());
    const double dw = img_.width() * s;
    const double dh = img_.height() * s;
    dst_ = QRectF((width() - dw) / 2.0, (height() - dh) / 2.0, dw, dh);
    // 像素风（BackEdit）：放大（s>1）用最近邻块状感；缩小时平滑，避免大图贴合窗口出锯齿。
    p.setRenderHint(QPainter::SmoothPixmapTransform, !pixelated_ || s < 1.0);
    p.drawImage(dst_, img_);
    if (imageFrame_) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QColor(210, 212, 217));
        p.drawRect(QRectF(dst_).adjusted(0.5, 0.5, -0.5, -0.5));
    }
    if (hover_) {
        p.setPen(QPen(QColor(255, 64, 64, 220), 1.5));
        p.setBrush(Qt::NoBrush);
        const QPointF c(dst_.left() + lastImgPos_.x() / img_.width() * dst_.width(),
                        dst_.top() + lastImgPos_.y() / img_.height() * dst_.height());
        const double rr = radius_ / double(img_.width()) * dst_.width();
        p.drawEllipse(c, rr, rr);
    }
}

QPointF BrushCanvas::toImage(const QPointF &widgetPos) const
{
    if (img_.isNull() || dst_.isEmpty())
        return {};
    return QPointF((widgetPos.x() - dst_.left()) / dst_.width() * img_.width(),
                   (widgetPos.y() - dst_.top()) / dst_.height() * img_.height());
}

void BrushCanvas::finishDrag()
{
    if (!dragging_)
        return;
    dragging_ = false;
    if (onRelease)
        onRelease();
}

void BrushCanvas::mousePressEvent(QMouseEvent *e)
{
    if (img_.isNull())
        return;
    // 中键 / 空格+左键 = 平移（高倍缩放时抓图移动，不再只靠滚动条）。
    if (onPanRequest
        && (e->button() == Qt::MiddleButton
            || (e->button() == Qt::LeftButton && spaceDown && spaceDown()))) {
        finishDrag();   // 左键正拖着笔时按中键：先收笔，别让平移和涂抹叠在一起
        panning_ = true;
        panLastGlobal_ = e->globalPosition();
        updateCursor();
        e->accept();
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    // 极端情况下上一次的 release 丢了（切窗口 / 拖出再回来）⇒ 先收掉旧笔，
    // 免得两个按下被并成一组。
    finishDrag();
    dragging_ = true;
    lastImgPos_ = toImage(e->position());
    if (onPick)
        onPick(lastImgPos_);
}

void BrushCanvas::mouseMoveEvent(QMouseEvent *e)
{
    if (panning_) {
        const QPointF g = e->globalPosition();
        const QPointF d = panLastGlobal_ - g;
        panLastGlobal_ = g;
        if (onPanRequest && !d.isNull())
            onPanRequest(d);
        e->accept();
        return;
    }
    updateCursor();
    const QPointF ip = toImage(e->position());
    const bool inside = dst_.contains(e->position());
    if (inside != hover_) {
        hover_ = inside;
        update();
    }
    if (!hover_)
        return;
    lastImgPos_ = ip;
    if (dragging_ && !(e->buttons() & Qt::LeftButton)) {
        finishDrag();
        update();
        return;
    }
    if (dragging_ && onDrag)
        onDrag(ip);
    else
        update();
}

void BrushCanvas::mouseReleaseEvent(QMouseEvent *e)
{
    if (panning_ && (e->button() == Qt::MiddleButton || e->button() == Qt::LeftButton)) {
        panning_ = false;
        updateCursor();
        update();
        e->accept();
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    finishDrag();   // 「松开关闭」：收笔，之后移动不再涂抹
    update();
    e->accept();
}

void BrushCanvas::enterEvent(QEnterEvent *)
{
    hover_ = true;
    updateCursor();
    update();
}

void BrushCanvas::leaveEvent(QEvent *)
{
    hover_ = false;
    panning_ = false;
    finishDrag();   // 拖出画布也算收笔，别把状态卡住
    updateCursor();
    update();
}

void BrushCanvas::updateCursor()
{
    if (panning_)
        setCursor(Qt::ClosedHandCursor);
    else if (spaceDown && spaceDown())
        setCursor(Qt::OpenHandCursor);
    else
        setCursor(Qt::CrossCursor);
}

void BrushCanvas::wheelEvent(QWheelEvent *e)
{
    if (img_.isNull())
        return;
    // 滚轮+空格（原版口径）或 Ctrl+滚轮（通用习惯）= 缩放档 ±1（Down=放大）；
    // 事件就地吞掉 —— 半径不再受影响，外层滚动区也不跟着滚。光标画布坐标随回调上交，
    // 供对话框做「以指针为锚」的缩放。
    if ((spaceDown && spaceDown()) || (e->modifiers() & Qt::ControlModifier)) {
        if (onZoomRequest)
            onZoomRequest(e->angleDelta().y() < 0 ? 1 : -1, e->position());
        e->accept();
        return;
    }
    const int delta = e->angleDelta().y() > 0 ? 1 : -1;
    const int r = radius_ + delta;
    if (r < 2 || r > radiusMax_)
        return;
    radius_ = r;
    if (onRadiusChanged)
        onRadiusChanged(delta);
    update();
    e->accept();
}

} // namespace idui
