#include "ui/ImageCanvas.h"

#include "ui/Theme.h"
#include "ui/widgets/CanvasDropZone.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QWheelEvent>
#include <algorithm>

ImageCanvas::ImageCanvas(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAcceptDrops(false);
    // 裁剪模式下吃方向键微调框（证件照对齐模板线用），点一下画布即可获得焦点
    setFocusPolicy(Qt::ClickFocus);
    setMinimumSize(200, 150);
}

// 空态入口。懒建：有图的画布（绝大多数时候）不必白白多一个子控件。
// 做成**子控件**而不是画在 paintEvent 里，是为了让 UIA 能看见它、能 Invoke 它
// （画上去的像素既定位不到也点不了，自动化只能硬编码坐标）。
CanvasDropZone *ImageCanvas::dropZone()
{
    if (dropZone_)
        return dropZone_;

    dropZone_ = new CanvasDropZone(this);
    connect(dropZone_, &QPushButton::clicked, this, &ImageCanvas::openRequested);
    connect(dropZone_, &CanvasDropZone::filesDropped, this, &ImageCanvas::filesDropped);
    syncDropZone();
    return dropZone_;
}

// 居中摆放，并按画布尺寸收缩 —— 文档漂白 / 证件照那两页是左右两个画布并排，
// 每个只有全宽的一半，固定 300 宽会顶到边。
void ImageCanvas::layoutDropZone()
{
    if (!dropZone_)
        return;
    const int w = qMin(300, qMax(120, width() - 40));
    const int h = qMin(180, qMax(90, height() - 40));
    dropZone_->setGeometry((width() - w) / 2, (height() - h) / 2, w, h);
}

void ImageCanvas::setDropZoneEnabled(bool on)
{
    dropZoneEnabled_ = on;
    syncDropZone();
}

void ImageCanvas::syncDropZone()
{
    // 关掉且还没建过 → 干脆不建（结果画布永远不产生这个子控件）
    if (!dropZone_ && (!dropZoneEnabled_ || !image_.isNull()))
        return;
    if (image_.isNull() && dropZoneEnabled_)
        dropZone()->show();   // 空态才需要它
    else if (dropZone_)
        dropZone_->hide();
    layoutDropZone();
}

void ImageCanvas::setImage(const QImage &img)
{
    const bool first = image_.isNull() && !img.isNull();
    const bool sameSize = img.isNull() == image_.isNull()
        && (img.isNull() || (img.size() == image_.size()));
    image_ = img;
    if (first || !sameSize)
        fitView();
    syncDropZone();
    update();
}

void ImageCanvas::setEditMode(EditMode mode)
{
    editMode_ = mode;
    update();
}

void ImageCanvas::setQuad(const QPolygonF &quad)
{
    quad_ = quad;
    update();
}

void ImageCanvas::setCropRect(const QRectF &rect)
{
    crop_ = rect;
    update();
}

void ImageCanvas::setRulerUnit(RulerUnit unit)
{
    ruler_ = unit;
    update();
}

void ImageCanvas::setOverlayLines(const QVector<QLineF> &lines)
{
    overlay_ = lines;
    update();
}

void ImageCanvas::fitView()
{
    if (image_.isNull())
        return;
    const double sx = double(width() - 24) / image_.width();
    const double sy = double(height() - 24) / image_.height();
    zoom_ = std::clamp(std::min(sx, sy), 0.02, 20.0);
    userZoomed_ = false;
    offset_ = QPointF((width() - image_.width() * zoom_) / 2.0,
                      (height() - image_.height() * zoom_) / 2.0);
    update();
}

void ImageCanvas::zoomTo(double factor, const QPointF &anchor)
{
    if (image_.isNull())
        return;
    const QPointF a = anchor.x() < 0 ? QPointF(width() / 2.0, height() / 2.0) : anchor;
    const QPointF imgPos = viewToImage(a);
    zoom_ = std::clamp(zoom_ * factor, 0.02, 40.0);
    offset_ = a - imgPos * zoom_;
    update();
}

QPointF ImageCanvas::viewToImage(const QPointF &p) const
{
    return (p - offset_) / zoom_;
}

QPointF ImageCanvas::imageToView(const QPointF &p) const
{
    return offset_ + p * zoom_;
}

QRectF ImageCanvas::imageRectView() const
{
    return QRectF(offset_, QSizeF(image_.width() * zoom_, image_.height() * zoom_));
}

// 比例锁定的拖动修正。
// · 角点手柄（0/2/4/6）：对角为锚，按拖动点估算宽高、取能套进比例的较小者，
//   再钳回图像范围（钳制时同步收缩另一维，比例不破）。
// · 边中点手柄（1/5 上下、3/7 左右）：主动维来自拖动，被动维 = 主动维 × 比例，
//   沿垂直方向以原矩形中心对称展开，限制不越出图像。
QRectF ImageCanvas::applyCropAspect(const QRectF &raw, int handle, const QPointF &drag) const
{
    if (cropAspect_ <= 0 || image_.isNull())
        return raw.normalized();
    const QRectF r = raw.normalized();
    if (r.isEmpty())
        return r;
    const QRectF img(0, 0, image_.width(), image_.height());

    const bool corner = (handle == 0 || handle == 2 || handle == 4 || handle == 6);
    if (corner) {
        QPointF anchor;
        switch (handle) {
        case 0: anchor = r.bottomRight(); break;
        case 2: anchor = r.bottomLeft(); break;
        case 4: anchor = r.topLeft(); break;
        default: anchor = r.topRight(); break;
        }
        double w = std::abs(drag.x() - anchor.x());
        double h = std::abs(drag.y() - anchor.y());
        if (h * cropAspect_ > w)
            w = h * cropAspect_;
        else
            h = w / cropAspect_;
        const double maxW = drag.x() >= anchor.x()
                                ? img.right() - anchor.x() : anchor.x() - img.left();
        const double maxH = drag.y() >= anchor.y()
                                ? img.bottom() - anchor.y() : anchor.y() - img.top();
        if (w > maxW) {
            w = maxW;
            h = w / cropAspect_;
        }
        if (h > maxH) {
            h = maxH;
            w = h * cropAspect_;
        }
        const double left = drag.x() >= anchor.x() ? anchor.x() : anchor.x() - w;
        const double top = drag.y() >= anchor.y() ? anchor.y() : anchor.y() - h;
        return QRectF(QPointF(left, top), QSizeF(std::max(w, 1.0), std::max(h, 1.0)));
    }

    if (handle == 1 || handle == 5) {   // 上/下边：高度主动，宽度跟随（水平居中）
        const double cx = r.center().x();
        double w = std::min({r.height() * cropAspect_, 2 * cx, 2 * (img.width() - cx)});
        const double h = w / cropAspect_;
        const double top = handle == 1 ? r.bottom() - h : r.top();
        return QRectF(QPointF(cx - w / 2, top), QSizeF(std::max(w, 1.0), std::max(h, 1.0)));
    }
    // 左/右边：宽度主动，高度跟随（垂直居中）
    const double cy = r.center().y();
    double h = std::min({r.width() / cropAspect_, 2 * cy, 2 * (img.height() - cy)});
    const double w = h * cropAspect_;
    const double left = handle == 7 ? r.right() - w : r.left();
    return QRectF(QPointF(left, cy - h / 2), QSizeF(std::max(w, 1.0), std::max(h, 1.0)));
}

int ImageCanvas::hitHandle(const QPointF &viewPos) const
{
    const double tol = 10.0;
    if (editMode_ == EditMode::Corners && quad_.size() == 4) {
        for (int i = 0; i < 4; ++i) {
            if (QLineF(viewPos, imageToView(quad_[i])).length() < tol)
                return i;
        }
    } else if (editMode_ == EditMode::Crop && !crop_.isEmpty()) {
        const QRectF r = crop_;
        const QPointF pts[8] = {
            r.topLeft(),
            QPointF(r.center().x(), r.top()),
            r.topRight(),
            QPointF(r.right(), r.center().y()),
            r.bottomRight(),
            QPointF(r.center().x(), r.bottom()),
            r.bottomLeft(),
            QPointF(r.left(), r.center().y()),
        };
        for (int i = 0; i < 8; ++i) {
            if (QLineF(viewPos, imageToView(pts[i])).length() < tol)
                return i;
        }
    }
    return -1;
}

void ImageCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.fillRect(frame, QColor(Theme::kCanvasBg));

    if (image_.isNull()) {
        // 空态不再画「暂无图片」四个字 —— 那块地方交给 CanvasDropZone 子控件
        // （虚线框 + 图标 + 「点击或拖入图片」，既是提示也是入口）。这里只留画布边框。
        // ⚠️ 子控件的显隐在 setImage / showEvent / resizeEvent 里同步，**别在这里建** ——
        //    在 paintEvent 里 new 子控件会招来「绘制中改控件树」的重入问题。
        p.setPen(QColor(Theme::kBorderStrong));
        p.drawRect(frame);
        return;
    }

    const QRectF ir = imageRectView();

    // 透明图棋盘格：一张 20×20 的小图当贴图刷，Qt 自己平铺，
    // 比按 10 px 逐格 fillRect 少几千次画笔调用（放大时整屏都在重画）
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
        QBrush checker(checkerTile);
        p.fillRect(ir, checker);
    }

    p.setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 4);
    p.drawImage(ir, image_);
    p.setPen(QColor(Theme::kBorderStrong));
    p.drawRect(ir);

    // 叠加层（「布局框架」）：画在图像之上、标尺与橡皮筋之下。
    // 参考软件改参数时就是这么在预览图上直接画出每一块镶元的格子。
    if (!overlay_.isEmpty()) {
        p.save();
        // 裁到图像范围：格线不该越到画布外的灰底上
        p.setClipRect(ir.adjusted(-1, -1, 1, 1));
        // 关掉抗锯齿：1px 的网格线一抗锯齿就变成两条 30% 灰的线，密起来糊成一片
        p.setRenderHint(QPainter::Antialiasing, false);
        QVector<QPointF> pts;
        pts.reserve(overlay_.size() * 2);
        for (const QLineF &l : overlay_)
            pts << imageToView(l.p1()) << imageToView(l.p2());
        // 半透明深灰：压得住亮部，又不会把暗部糊死
        p.setPen(QPen(Theme::kOverlayGrid, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawLines(pts);
        p.restore();
    }

    // 标尺
    if (ruler_ != RulerUnit::None) {
        // 物理单位换算：像素 1:1；毫米/厘米/英寸按 DPI 折算
        const int dpi = std::max(1, dpi_);
        const double unitPerPx = ruler_ == RulerUnit::Mm ? 25.4 / dpi
                               : ruler_ == RulerUnit::Cm ? 2.54 / dpi
                               : ruler_ == RulerUnit::Inch ? 1.0 / dpi
                               : 1.0;
        const double pxPerUnit = zoom_ / unitPerPx;
        // 选择合适刻度间隔：像素/毫米数值大用粗刻度，厘米/英寸数值小用细刻度
        static const double stepsCoarse[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000};
        static const double stepsFine[] = {0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10};
        const bool fine = ruler_ == RulerUnit::Inch || ruler_ == RulerUnit::Cm;
        const double *steps = fine ? stepsFine : stepsCoarse;
        const int stepCount = fine ? int(sizeof(stepsFine) / sizeof(double))
                                   : int(sizeof(stepsCoarse) / sizeof(double));
        double step = steps[0];
        for (int i = 0; i < stepCount; ++i) {
            step = steps[i];
            if (step * pxPerUnit >= 60)
                break;
        }
        const auto label = [step](double v) {
            return step < 1.0 ? QString::number(v, 'f', 2)
                              : QString::number(int(v + 0.5));
        };
        p.setPen(QColor(Theme::kTextSecondary));
        p.fillRect(0, 0, width(), 16, QColor(Theme::kSurface));
        p.fillRect(0, 0, 16, height(), QColor(Theme::kSurface));
        p.drawRect(0, 0, 16, 16);
        QFont f = p.font(); f.setPixelSize(9); p.setFont(f);
        const double imgLeft = viewToImage(QPointF(0, 0)).x();
        for (double u = std::ceil(imgLeft / step) * step; ; u += step) {
            const double x = imageToView(QPointF(u * unitPerPx, 0)).x();
            if (x > width()) break;
            if (x < 16) continue;
            p.drawLine(QPointF(x, 12), QPointF(x, 16));
            p.drawText(QRectF(x + 2, 0, 60, 14), Qt::AlignLeft, label(u));
        }
        const double imgTop = viewToImage(QPointF(0, 0)).y();
        for (double u = std::ceil(imgTop / step) * step; ; u += step) {
            const double y = imageToView(QPointF(0, u * unitPerPx)).y();
            if (y > height()) break;
            if (y < 16) continue;
            p.drawLine(QPointF(12, y), QPointF(16, y));
            p.save();
            p.translate(12, y);
            p.rotate(-90);
            p.drawText(QRectF(2, -7, 60, 14), Qt::AlignLeft, label(u));
            p.restore();
        }
    }

    // 橡皮筋
    auto drawHandle = [&](const QPointF &vp) {
        p.setBrush(Qt::white);
        p.setPen(QPen(QColor(Theme::kAccent), 1.5));
        p.drawRect(QRectF(vp - QPointF(4, 4), QSizeF(8, 8)));
    };
    if (editMode_ == EditMode::Corners && quad_.size() == 4) {
        p.setPen(QPen(QColor(Theme::kAccent), 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        QPolygonF viewQuad;
        for (const QPointF &pt : quad_)
            viewQuad << imageToView(pt);
        p.drawPolygon(viewQuad);
        for (const QPointF &pt : viewQuad)
            drawHandle(pt);
    } else if (editMode_ == EditMode::Crop && !crop_.isEmpty()) {
        const QRectF cr(imageToView(crop_.topLeft()),
                        imageToView(crop_.bottomRight()));
        const QRectF ir = imageRectView();
        // 保留区外压暗（主流裁剪的通用做法），一眼看清裁掉的部分；
        // 之前是框内铺浅蓝 tint，对比度弱得多。
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::kCropShade);
        const double topH = qMax(0.0, cr.top() - ir.top());
        const double leftW = qMax(0.0, cr.left() - ir.left());
        const double rightW = qMax(0.0, ir.right() - cr.right());
        const double bottomH = qMax(0.0, ir.bottom() - cr.bottom());
        if (topH > 0)
            p.drawRect(QRectF(ir.left(), ir.top(), ir.width(), topH));
        if (leftW > 0)
            p.drawRect(QRectF(ir.left(), cr.top(), leftW, cr.height()));
        if (rightW > 0)
            p.drawRect(QRectF(cr.right(), cr.top(), rightW, cr.height()));
        if (bottomH > 0)
            p.drawRect(QRectF(ir.left(), cr.bottom(), ir.width(), bottomH));
        p.setBrush(Qt::NoBrush);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(Theme::kAccent), 1.5));
        p.drawRect(cr);
        const QPointF pts[8] = {
            cr.topLeft(), QPointF(cr.center().x(), cr.top()), cr.topRight(),
            QPointF(cr.right(), cr.center().y()), cr.bottomRight(),
            QPointF(cr.center().x(), cr.bottom()), cr.bottomLeft(),
            QPointF(cr.left(), cr.center().y()),
        };
        for (const QPointF &pt : pts)
            drawHandle(pt);
    }

    // 注意：上面的橡皮筋绘制会把画刷改成白色/半透明色，
    // 若不清空画刷，这里的外框 drawRect 会用残留画刷把整个控件填满，图像被整块盖住。
    p.setBrush(Qt::NoBrush);
    p.setPen(QColor(Theme::kBorderStrong));
    p.drawRect(frame);
}

void ImageCanvas::wheelEvent(QWheelEvent *event)
{
    if (image_.isNull())
        return;
    const double degrees = event->angleDelta().y() / 8.0 / 15.0;
    zoomTo(std::pow(1.25, wheelReversed_ ? -degrees : degrees), event->position());
    userZoomed_ = true;
    event->accept();
}

void ImageCanvas::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || image_.isNull())
        return;
    const int h = hitHandle(event->position());
    if (h >= 0) {
        handleDrag_ = true;
        dragHandle_ = h;
    } else {
        dragging_ = true;
        dragStart_ = event->position();
        setCursor(Qt::ClosedHandCursor);
    }
}

void ImageCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (handleDrag_ && image_.isNull() == false) {
        const QPointF ip = viewToImage(event->position());
        if (editMode_ == EditMode::Corners && quad_.size() == 4) {
            quad_.replace(dragHandle_, QPointF(
                std::clamp(ip.x(), 0.0, image_.width() - 1.0),
                std::clamp(ip.y(), 0.0, image_.height() - 1.0)));
            emit quadChanged(quad_);
        } else if (editMode_ == EditMode::Crop && !crop_.isEmpty()) {
            QRectF r = crop_;
            const double x = std::clamp(ip.x(), 0.0, double(image_.width() - 1));
            const double y = std::clamp(ip.y(), 0.0, double(image_.height() - 1));
            switch (dragHandle_) {
            case 0: r.setTopLeft(QPointF(x, y)); break;
            case 1: r.setTop(y); break;
            case 2: r.setTopRight(QPointF(x, y)); break;
            case 3: r.setRight(x); break;
            case 4: r.setBottomRight(QPointF(x, y)); break;
            case 5: r.setBottom(y); break;
            case 6: r.setBottomLeft(QPointF(x, y)); break;
            case 7: r.setLeft(x); break;
            }
            crop_ = applyCropAspect(r, dragHandle_, QPointF(x, y));
            emit cropChanged(crop_);
        }
        update();
        return;
    }
    if (dragging_) {
        offset_ += event->position() - dragStart_;
        dragStart_ = event->position();
        update();
        return;
    }
    if (!image_.isNull())
        setCursor(hitHandle(event->position()) >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

void ImageCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    dragging_ = false;
    handleDrag_ = false;
    dragHandle_ = -1;
    unsetCursor();
    Q_UNUSED(event);
}

// 裁剪框方向键微调（Shift = 10px）：对齐模板辅助线时比拖手柄 precision 高得多
void ImageCanvas::keyPressEvent(QKeyEvent *event)
{
    if (editMode_ == EditMode::Crop && !crop_.isEmpty() && !image_.isNull()) {
        double dx = 0, dy = 0;
        const double step = event->modifiers() & Qt::ShiftModifier ? 10.0 : 1.0;
        switch (event->key()) {
        case Qt::Key_Left: dx = -step; break;
        case Qt::Key_Right: dx = step; break;
        case Qt::Key_Up: dy = -step; break;
        case Qt::Key_Down: dy = step; break;
        default: QWidget::keyPressEvent(event); return;
        }
        QRectF r = crop_.translated(dx, dy);
        r.moveLeft(std::clamp(r.left(), 0.0, std::max(0.0, image_.width() - r.width())));
        r.moveTop(std::clamp(r.top(), 0.0, std::max(0.0, image_.height() - r.height())));
        crop_ = r;
        emit cropChanged(crop_);
        update();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void ImageCanvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !image_.isNull())
        emit doubleClicked();
    QWidget::mouseDoubleClickEvent(event);
}

void ImageCanvas::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!fittedOnce_ && !image_.isNull()) {
        fittedOnce_ = true;
        fitView();
    }
    syncDropZone();   // 第一次显示时把空态那块建出来（懒建，见 dropZone()）
}

void ImageCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!image_.isNull() && !userZoomed_)
        fitView();
    layoutDropZone();   // 空态那块跟着画布居中 / 收缩
}
