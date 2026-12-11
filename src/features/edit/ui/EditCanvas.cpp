// EditCanvas 的实现分片 ① —— 构造 / 状态设置 / 视图数学（其余分片见 Paint/Input/Drop.cpp）。
// ⚠️ 视图数学（viewToImage / imageToView / imageRectView）是唯一的坐标换算口径，别各自写一遍。

#include "features/edit/ui/EditCanvasInternal.h"

#include <QGuiApplication>


using namespace editcanvas;



EditCanvas::EditCanvas(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::ClickFocus);
    setMinimumSize(240, 180);
    setIdleCursor(Qt::CrossCursor);
    // 选区叠加缓存的失效约定：画笔/套索/多边形等「局部改动」在变异点调 patchMaskOverlay(bbox)
    // ⚠️ 新增掩码变异点必须走这两条路之一，否则叠加层会画旧内容。
}
void EditCanvas::setIdleCursor(const QCursor &c)
{
    idleCursor_ = c;
    if (!spacePan_)
        setCursor(c);
}
void EditCanvas::setMaskEditing(bool on)
{
    if (maskEditing_ == on)
        return;
    maskEditing_ = on;
    if (!on) {
        painting_ = false;
        selectingRect_ = false;
        lassoActive_ = false;
        polygonActive_ = false;
        update();
    }
}
// 「按住空格临时平移」。按下 → 抓手；松开 → 退出拖动并回到当前工具的光标。
// ⚠️ 松手要顺手结束进行中的拖动：只退光标的话，鼠标松了画布还在跟着动。
void EditCanvas::setSpacePan(bool on)
{
    if (spacePan_ == on)
        return;
    spacePan_ = on;
    if (on) {
        if (!image_.isNull())
            setCursor(Qt::OpenHandCursor);
    } else {
        if (panning_)
            panning_ = false;
        setCursor(idleCursor_);
    }
    update();
}
void EditCanvas::setImage(const QImage &img)
{
    const bool first = image_.isNull() && !img.isNull();
    const bool sizeChanged = img.isNull() != image_.isNull()
        || (!img.isNull() && img.size() != image_.size());
    image_ = img;
    cursorLastRect_ = QRect();
    if (mask_.size() != image_.size()) {
        mask_ = algo::makeMask(image_.size());
        maskOverlayDirty_ = true;
        // 尺寸一变，智能笔提示点的图像坐标就全部失效，留着会标错位置 —— 一并丢掉。
        smartPts_.clear();
        smartLabels_.clear();
    }
    if (first || (sizeChanged && !userZoomed_))
        fitView();
    syncDropZone();   // 有图就把空态那块收起来（口径同 ImageCanvas::setImage）
    update();
}
void EditCanvas::setMask(const QImage &mask)
{
    mask_ = mask;
    maskOverlayDirty_ = true;   // 整张掩码被替换（不走 maskChanged 的路径）
    cursorLastRect_ = QRect();
    update();
}
void EditCanvas::clearMask()
{
    if (image_.isNull())
        return;
    mask_ = algo::makeMask(image_.size());
    maskOverlayDirty_ = true;
    cursorLastRect_ = QRect();
    // 选区没了，提示点也就失去意义。收口在 clearMask 一处（各条清选区的路都经过这里），
    // 比散在各调用点更不容易漏。
    clearSmartPoints();
    emit maskChanged();
    update();
}

void EditCanvas::setSmartPoints(const QVector<QPoint> &pts, const QVector<int> &labels)
{
    smartPts_ = pts;
    smartLabels_ = labels;
    smartLabels_.resize(smartPts_.size());
    update();
}
void EditCanvas::clearSmartPoints()
{
    if (smartPts_.isEmpty())
        return;
    smartPts_.clear();
    smartLabels_.clear();
    update();
}
bool EditCanvas::maskEmpty() const
{
    return algo::maskIsEmpty(mask_);
}
void EditCanvas::setMaskVisible(bool on)
{
    if (maskVisible_ == on)
        return;
    maskVisible_ = on;
    update();
}
void EditCanvas::setMaskTint(const QColor &c)
{
    if (!c.isValid() || c == maskTint_)
        return;
    maskTint_ = c;
    maskOverlayDirty_ = true;   // 整张叠加缓存按新色重铺
    update();
}
void EditCanvas::setSelectTool(SelectTool t)
{
    selectTool_ = t;
    drawTool_ = DrawTool::None;
    polygonActive_ = false;
    polyPts_.clear();
    lassoActive_ = false;
    lassoPts_.clear();
    brushHoverSeen_ = false;
    cursorLastRect_ = QRect();
    if (t != SelectTool::SmartPen)
        clearSmartPoints();
    setIdleCursor(selectCursorFor(t));
    update();
}
void EditCanvas::setDrawTool(DrawTool t)
{
    drawTool_ = t;
    polygonActive_ = false;
    polyPts_.clear();
    lassoActive_ = false;
    lassoPts_.clear();
    setIdleCursor(t == DrawTool::None ? Qt::ArrowCursor : Qt::CrossCursor);
    update();
}
void EditCanvas::setNavTool(NavTool t)
{
    navTool_ = t;
    setIdleCursor(t == NavTool::Pan ? Qt::OpenHandCursor : Qt::CrossCursor);
    update();
}
void EditCanvas::setCropping(bool on)
{
    cropping_ = on;
    if (!on)
        crop_.setRect(0, 0, 0, 0);
    if (on)
        textBoxMode_ = false;
    update();
}
void EditCanvas::setTextBoxMode(bool on)
{
    textBoxMode_ = on;
    if (!on) {
        textDragging_ = false;
    } else {
        cropping_ = false;
    }
    setIdleCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
}
void EditCanvas::clearTextBox()
{
    textBox_.setRect(0, 0, 0, 0);
    textDragging_ = false;
    update();
    emit textBoxChanged(textBox_);
}
void EditCanvas::setBrushRadius(int r)
{
    // 屏幕像素口径的页面按 zoom 放大半径，最小 zoom 0.02 时 50px 屏半径需 2500 图像像素。
    brushRadius_ = std::clamp(r, 1, 10000);
    update();
}
void EditCanvas::setDrawColor(const QColor &c)
{
    drawColor_ = c;
    update();
}
void EditCanvas::setDrawWidth(int w)
{
    drawWidth_ = std::clamp(w, 1, 60);
    update();
}
void EditCanvas::setCropRect(const QRectF &r)
{
    crop_ = r;
    update();
}

void EditCanvas::fitView()
{
    if (image_.isNull())
        return;
    const double sx = double(width() - 32) / image_.width();
    const double sy = double(height() - 32) / image_.height();
    zoom_ = std::clamp(std::min(sx, sy), kMinZoom, kMaxZoom);
    userZoomed_ = false;
    offset_ = QPointF((width() - image_.width() * zoom_) / 2.0,
                      (height() - image_.height() * zoom_) / 2.0);
    emit zoomChanged(zoom_);
    update();
}
void EditCanvas::actualSize()
{
    if (image_.isNull())
        return;
    zoom_ = 1.0;
    userZoomed_ = true;
    offset_ = QPointF((width() - image_.width()) / 2.0, (height() - image_.height()) / 2.0);
    emit zoomChanged(zoom_);
    update();
}
void EditCanvas::setZoom(double z)
{
    if (image_.isNull())
        return;
    const QPointF center(width() / 2.0, height() / 2.0);
    const QPointF imgCenter = viewToImage(center);
    zoom_ = std::clamp(z, kMinZoom, kMaxZoom);
    userZoomed_ = true;
    offset_ = center - imgCenter * zoom_;
    emit zoomChanged(zoom_);
    update();
}
QPointF EditCanvas::viewToImage(const QPointF &p) const
{
    return (p - offset_) / zoom_;
}
QPointF EditCanvas::imageToView(const QPointF &p) const
{
    return offset_ + p * zoom_;
}
QRectF EditCanvas::imageRectView() const
{
    return QRectF(offset_, QSizeF(image_.width() * zoom_, image_.height() * zoom_));
}
QPoint EditCanvas::clampImagePt(const QPointF &p) const
{
    return QPoint(std::clamp(int(std::lround(p.x())), 0, std::max(0, image_.width() - 1)),
                  std::clamp(int(std::lround(p.y())), 0, std::max(0, image_.height() - 1)));
}
bool EditCanvas::hitImage(const QPointF &viewPos) const
{
    return !image_.isNull() && imageRectView().contains(viewPos);
}
EditCanvas::Shape EditCanvas::finishedShape() const
{
    Shape s;
    s.tool = drawTool_;
    s.a = drawStart_;
    s.b = drawCur_;
    s.points = freePts_;
    s.color = drawColor_;
    s.width = drawWidth_;
    return s;
}
