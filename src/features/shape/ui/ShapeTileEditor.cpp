#include "features/shape/ui/ShapeTileEditor.h"

#include "features/shape/ShapeRender.h"
#include "ui/Theme.h"

#include <QPainter>
#include <QtMath>

namespace shapeui {

namespace {

// 旋转一个点（角度为度，与 Placement::angle 同向：正 = 逆时针，Qt 的 y 向下坐标系里
QPointF rot(const QPointF &p, double angleDeg)
{
    const double a = qDegreesToRadians(angleDeg);
    const double c = std::cos(a), s = std::sin(a);
    return QPointF(c * p.x() - s * p.y(), s * p.x() + c * p.y());
}

// 手柄的「屏幕像素」基准（编辑器按 viewScale 折算成图像像素，任何缩放级别下手柄
constexpr qreal kHandleRadius = 5.5;
constexpr qreal kHandleSquare = 9.0;
constexpr qreal kHandleStem = 16.0;

} // namespace

void ShapeTileEditor::setCollage(const QVector<shapecollage::Placement> &placements,
                                 const QVector<QImage> &thumbs,
                                 const shapecollage::Params &resolved,
                                 const QSize &canvas, int photoPx)
{
    placements_ = placements;
    thumbs_ = thumbs;
    resolved_ = resolved;
    canvas_ = canvas;
    photoPx_ = photoPx;
    selected_ = -1;
    dragging_ = false;
    editMode_ = false;
    cleanDirty_ = true;
}

void ShapeTileEditor::clear()
{
    setCollage({}, {}, shapecollage::Params(), QSize(), 0);
}

void ShapeTileEditor::setEditMode(bool on)
{
    editMode_ = on;
    if (!on)
        clearSelection();
}

void ShapeTileEditor::clearSelection()
{
    selected_ = -1;
    dragging_ = false;
}

void ShapeTileEditor::select(int index)
{
    selected_ = (index >= 0 && index < placements_.size()) ? index : -1;
}

QPolygonF ShapeTileEditor::tilePolygon(int index) const
{
    QPolygonF poly;
    const shapecollage::Placement &pl = placements_.at(index);
    const qreal hw = pl.size.width() / 2.0, hh = pl.size.height() / 2.0;
    poly << pl.center + rot(QPointF(-hw, -hh), pl.angle)
         << pl.center + rot(QPointF(hw, -hh), pl.angle)
         << pl.center + rot(QPointF(hw, hh), pl.angle)
         << pl.center + rot(QPointF(-hw, hh), pl.angle);
    return poly;
}

QPointF ShapeTileEditor::rotateHandleCenter(int index, qreal viewScale) const
{
    const shapecollage::Placement &pl = placements_.at(index);
    const QPointF top = pl.center + rot(QPointF(0, -pl.size.height() / 2.0), pl.angle);
    return top + rot(QPointF(0, -kHandleStem / viewScale), pl.angle);
}

QPointF ShapeTileEditor::resizeHandleCenter(int index) const
{
    const shapecollage::Placement &pl = placements_.at(index);
    return pl.center + rot(QPointF(pl.size.width() / 2.0, pl.size.height() / 2.0), pl.angle);
}

int ShapeTileEditor::hitTest(const QPointF &imgPos, qreal viewScale, Handle *handle) const
{
    auto setHandle = [&](Handle h) {
        if (handle)
            *handle = h;
    };
    if (editMode_ && selected_ >= 0) {
        const qreal rR = kHandleRadius / qMax(0.05, viewScale);
        if ((imgPos - rotateHandleCenter(selected_, viewScale)).manhattanLength() <= rR * 1.6) {
            setHandle(Handle::Rotate);
            return selected_;
        }
        const qreal rS = kHandleSquare / qMax(0.05, viewScale) * 0.8;
        if ((imgPos - resizeHandleCenter(selected_)).manhattanLength() <= rS * 1.6) {
            setHandle(Handle::Resize);
            return selected_;
        }
    }
    for (int i = placements_.size() - 1; i >= 0; --i) {
        const shapecollage::Placement &pl = placements_.at(i);
        const QPointF local = rot(imgPos - pl.center, -pl.angle);
        if (qAbs(local.x()) <= pl.size.width() / 2.0
            && qAbs(local.y()) <= pl.size.height() / 2.0) {
            setHandle(Handle::Body);
            return i;
        }
    }
    setHandle(Handle::None);
    return -1;
}

void ShapeTileEditor::beginDrag(const QPointF &imgPos, Handle handle)
{
    if (selected_ < 0 || selected_ >= placements_.size())
        return;
    shapecollage::Placement &pl = placements_[selected_];
    dragging_ = true;
    dragHandle_ = handle;
    switch (handle) {
    case Handle::Body:
        grabOffset_ = rot(imgPos - pl.center, -pl.angle);
        break;
    case Handle::Rotate:
        rotateStart_ = pl.angle;
        rotateCursor0_ = qRadiansToDegrees(
            std::atan2(imgPos.y() - pl.center.y(), imgPos.x() - pl.center.x()));
        break;
    case Handle::Resize:
        resizeStart_ = pl.size;
        resizeDist0_ = qMax(1.0, QLineF(pl.center, imgPos).length());
        break;
    default:
        break;
    }
    QVector<shapecollage::Placement> rest = placements_;
    rest.remove(selected_);
    dragBase_ = shapecollage::renderCollage(rest, thumbs_, resolved_, canvas_, photoPx_);
}

void ShapeTileEditor::dragTo(const QPointF &imgPos)
{
    if (!dragging_ || selected_ < 0 || selected_ >= placements_.size())
        return;
    shapecollage::Placement &pl = placements_[selected_];
    switch (dragHandle_) {
    case Handle::Body:
        pl.center = imgPos - rot(grabOffset_, pl.angle);
        break;
    case Handle::Rotate: {
        const double now = qRadiansToDegrees(
            std::atan2(imgPos.y() - pl.center.y(), imgPos.x() - pl.center.x()));
        double a = rotateStart_ + (now - rotateCursor0_);
        a = std::fmod(a + 180.0, 360.0) - 180.0;
        pl.angle = a;
        break;
    }
    case Handle::Resize: {
        const double f = QLineF(pl.center, imgPos).length() / resizeDist0_;
        QSizeF ns = resizeStart_ * f;
        const double maxSide = qMax<qreal>(ns.width(), ns.height());
        if (maxSide < 12.0) {
            const double k = 12.0 / maxSide;
            ns *= k;
        }
        const double cap = qMax<qreal>(canvas_.width(), canvas_.height()) * 2.0;
        if (maxSide > cap) {
            const double k = cap / maxSide;
            ns *= k;
        }
        pl.size = ns;
        break;
    }
    default:
        break;
    }
    cleanDirty_ = true;
}

void ShapeTileEditor::endDrag()
{
    dragging_ = false;
}

QImage ShapeTileEditor::cleanImage() const
{
    if (cleanDirty_) {
        clean_ = shapecollage::renderCollage(placements_, thumbs_, resolved_, canvas_, photoPx_);
        cleanDirty_ = false;
    }
    return clean_;
}

void ShapeTileEditor::drawDecoration(QPainter &p, qreal viewScale) const
{
    if (selected_ < 0 || selected_ >= placements_.size())
        return;
    const shapecollage::Placement &pl = placements_.at(selected_);
    const qreal k = 1.0 / qMax(0.05, viewScale);

    p.setRenderHint(QPainter::Antialiasing);
    const QColor accent(Theme::kAccent);
    QPen pen(accent);
    pen.setWidthF(qMax(1.0, 1.5 * k));
    p.setPen(pen);

    p.setBrush(Qt::NoBrush);
    p.drawPolygon(tilePolygon(selected_));

    const QPointF top = pl.center + rot(QPointF(0, -pl.size.height() / 2.0), pl.angle);
    const QPointF rc = rotateHandleCenter(selected_, viewScale);
    p.drawLine(top, rc);
    p.setBrush(Qt::white);
    p.drawEllipse(rc, kHandleRadius * k, kHandleRadius * k);

    const QPointF corner = resizeHandleCenter(selected_);
    const qreal hs = kHandleSquare * k / 2.0;
    p.drawRect(QRectF(corner.x() - hs, corner.y() - hs, hs * 2, hs * 2));
}

QImage ShapeTileEditor::displayImage(qreal viewScale) const
{
    if (selected_ < 0 || selected_ >= placements_.size() || !editMode_)
        return cleanImage();

    QImage img;
    if (dragging_) {
        img = dragBase_;
        if (img.isNull())
            return cleanImage();
        QPainter p(&img);
        const shapecollage::Placement &pl = placements_.at(selected_);
        const QImage thumb = thumbs_.value(pl.imageIndex);
        if (!thumb.isNull())
            shapecollage::drawPhoto(p, pl.center, pl.angle, pl.size, thumb, photoPx_,
                                    resolved_, 1);
    } else {
        img = cleanImage();
    }
    if (img.isNull())
        return img;
    QPainter p(&img);
    drawDecoration(p, viewScale);
    p.end();
    return img;
}

} // namespace shapeui
