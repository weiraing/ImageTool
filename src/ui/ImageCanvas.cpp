#include "ui/ImageCanvas.h"

#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasDropZone.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {
// 「适应窗口」四周留白的出厂值见 ImageCanvas::kFitMarginDefault（头文件，证件照页要改成 0）。
// 默认的**绝对**缩放上下限（全站现状，别动 —— 另外 7 个画布靠它）
constexpr double kAbsMinZoom = 0.02;
constexpr double kAbsMaxZoom = 40.0;
// 「适应窗口」自身的倍率上限（只对绝对模式生效）。
// ⚠️ 比 kAbsMaxZoom 小：小图自动适配不要一下顶到 40 倍 —— 既有口径，别顺手统一掉（会改变另外 7 个画布的行为）。
constexpr double kAbsFitMaxZoom = 20.0;

constexpr double kQuadCornerTol = 12.0;
constexpr double kQuadEdgeTol = 8.0;
const QColor kQuadLine(233, 32, 32);
const QColor kQuadGrid(233, 32, 32, 205); // 内网格稍透，别糊住图
constexpr double kQuadCellPx = 36.0;

double distToSegment(const QPointF &p, const QLineF &seg)
{
    const QPointF d = seg.p2() - seg.p1();
    const double len2 = d.x() * d.x() + d.y() * d.y();
    if (len2 < 1e-9)
        return QLineF(p, seg.p1()).length();
    double t = ((p.x() - seg.p1().x()) * d.x() + (p.y() - seg.p1().y()) * d.y()) / len2;
    t = std::clamp(t, 0.0, 1.0);
    return QLineF(p, seg.p1() + d * t).length();
}

// 四边形手柄的光标形状：角点（0..3）自由拖 = 四向移动；边（4..7）按该边的**法向**
// 挑上下/左右箭头 —— 法向偏竖直就是上下箭头，框被拉斜时依然正确（v 必须是视图坐标）。
Qt::CursorShape quadHandleCursor(const QPolygonF &v, int k)
{
    if (k >= 4 && k <= 7) {
        const QLineF e(v[k - 4], v[(k - 3) % 4]);
        const double ny = e.dx(), nx = -e.dy();
        return std::abs(ny) >= std::abs(nx) ? Qt::SizeVerCursor : Qt::SizeHorCursor;
    }
    return Qt::SizeAllCursor;
}
}   // namespace

ImageCanvas::ImageCanvas(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAcceptDrops(false);
    // 裁剪模式下吃方向键微调框（证件照对齐模板线用），点一下画布即可获得焦点
    setFocusPolicy(Qt::ClickFocus);
    setMinimumSize(200, 150);
}

// 空态入口，懒建：有图的画布不必白白多一个子控件。
// 做成子控件而非画在 paintEvent 里，是为了让 UIA 能看见、能 Invoke（画的像素定位不到也点不了）。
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

// 居中摆放并按画布尺寸收缩（并排双画布的页面固定 300 宽会顶到边）。
// ⚠️ 几何唯一真源在 CanvasDropZone::geometryIn()，EditCanvas 同用，两页空态框必须一样大一样居中。
void ImageCanvas::layoutDropZone()
{
    if (!dropZone_)
        return;
    dropZone_->setGeometry(CanvasDropZone::geometryIn(size()));
}

void ImageCanvas::setDropZoneEnabled(bool on)
{
    dropZoneEnabled_ = on;
    syncDropZone();
}

void ImageCanvas::syncDropZone()
{
    if (!dropZone_ && (!dropZoneEnabled_ || !image_.isNull()))
        return;
    if (image_.isNull() && dropZoneEnabled_)
        dropZone()->show();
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

void ImageCanvas::enterRotateMode(double maxAngle)
{
    editMode_ = EditMode::Rotate;
    rotMax_ = maxAngle > 0 ? maxAngle : 45.0;
    rotAngle_ = 0.0;
    rotating_ = false;
    setCursor(Qt::OpenHandCursor);
    update();
}

void ImageCanvas::exitRotateMode(bool commit)
{
    if (editMode_ != EditMode::Rotate)
        return;
    const double deg = commit ? rotAngle_ : 0.0;
    editMode_ = EditMode::None;
    rotAngle_ = 0.0;
    rotating_ = false;
    unsetCursor();
    update();
    emit rotateFinished(deg);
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

void ImageCanvas::setOverlayLines(const QVector<QLineF> &lines, const QColor &color)
{
    overlay_ = lines;
    overlayColor_ = color;
    update();
}

void ImageCanvas::fitView()
{
    if (image_.isNull())
        return;
    // 相对模式（含「取景两端」）下 minZoom() = fitZoom()，这里必然取整张图放进画布的倍率。
    // 绝对模式下上限沿用 20（不是 maxZoom() 的 40），保持另外 7 个画布行为不变。
    const double hi = fitRelative_ ? maxZoom() : kAbsFitMaxZoom;
    const double before = zoom_;
    zoom_ = std::clamp(fitZoom(), minZoom(), hi);
    userZoomed_ = false;
    offset_ = centeredOffset();
    update();
    if (!qFuzzyCompare(before, zoom_))
        emit zoomChanged(zoom_);
}

// 「适应窗口」的倍率。⚠️ 不改任何状态：相对缩放下限要拿它**现算**（窗口一改，
// 适应窗口倍率就变，上下限必须跟着变），所以不能只在 fitView() 里算一遍。
double ImageCanvas::fitZoom() const
{
    if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0)
        return 1.0;
    const double sx = double(width() - fitMargin_) / image_.width();
    const double sy = double(height() - fitMargin_) / image_.height();
    // 画布比留白还小时 sx/sy 会是负数 → 夹一个极小正数，别让上限算出负倍率
    return std::max(1e-6, std::min(sx, sy));
}

// 「填满窗口」的倍率：图像最短边正好贴合预览两边（另一维溢出，可平移）。
// ⚠️ 不扣 fitMargin_：留白是「适应窗口」的口径，「填满」扣了留白反而短边两侧各留一条缝。
double ImageCanvas::coverZoom() const
{
    if (image_.isNull() || image_.width() <= 0 || image_.height() <= 0)
        return 1.0;
    const double sx = double(width()) / image_.width();
    const double sy = double(height()) / image_.height();
    return std::max(1e-6, std::max(sx, sy));
}

void ImageCanvas::setFitMargin(double px)
{
    fitMargin_ = std::max(0.0, px);
}

// fitView() 是自动取景，不走 zoomTo()，不受开关限制。
void ImageCanvas::setZoomEnabled(bool on)
{
    zoomEnabled_ = on;
    if (!on && !image_.isNull()) {
        userZoomed_ = false;
        fitView();
    }
}

QPointF ImageCanvas::centeredOffset() const
{
    return QPointF((width() - image_.width() * zoom_) / 2.0,
                   (height() - image_.height() * zoom_) / 2.0);
}

void ImageCanvas::setFitRelativeZoom(double minFactor, double maxFactor)
{
    fitRelative_ = true;
    fitMinFactor_ = std::max(1e-6, minFactor);
    fitMaxFactor_ = std::max(fitMinFactor_, maxFactor);
    clampZoomIntoRange();
}

// 「取景两端」：下限 = 适应窗口（最长边贴边）、上限 = 填满窗口（最短边贴边）。
// 见头文件里为什么上限不能写成固定因子。
void ImageCanvas::setFitToCoverZoomRange()
{
    fitRelative_ = true;
    fitMinFactor_ = 1.0;
    coverMax_ = true;       // 上限改由 coverZoom() 现算（fitMaxFactor_ 从此不参与取值）
    clampZoomIntoRange();
}

void ImageCanvas::clampZoomIntoRange()
{
    if (image_.isNull())
        return;
    const double z = std::clamp(zoom_, minZoom(), maxZoom());
    if (z != zoom_) {
        zoom_ = z;
        offset_ = centeredOffset();
        update();
    }
}

double ImageCanvas::minZoom() const
{
    if (!fitRelative_)
        return kAbsMinZoom;
    return fitZoom() * fitMinFactor_;
}

double ImageCanvas::maxZoom() const
{
    if (coverMax_)
        return std::max(minZoom(), coverZoom());
    if (!fitRelative_)
        return kAbsMaxZoom;
    return std::max(minZoom(), fitZoom() * fitMaxFactor_);
}

void ImageCanvas::zoomTo(double factor, const QPointF &anchor)
{
    if (!zoomEnabled_ || image_.isNull())
        return;
    const QPointF a = anchor.x() < 0 ? QPointF(width() / 2.0, height() / 2.0) : anchor;
    const QPointF imgPos = viewToImage(a);
    const double lo = minZoom();
    const double hi = maxZoom();
    const double wanted = zoom_ * factor;
    const double before = zoom_;
    zoom_ = std::clamp(wanted, lo, hi);
    if (fitRelative_ && wanted < lo)
        offset_ = centeredOffset();
    else
        offset_ = a - imgPos * zoom_;
    update();
    if (!qFuzzyCompare(before, zoom_))
        emit zoomChanged(zoom_);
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

// 比例锁定的拖动修正：角点手柄（0/2/4/6）对角为锚估算宽高再钳回图像（同步收缩另一维保比例）；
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

    if (handle == 1 || handle == 5) {
        const double cx = r.center().x();
        double w = std::min({r.height() * cropAspect_, 2 * cx, 2 * (img.width() - cx)});
        const double h = w / cropAspect_;
        const double top = handle == 1 ? r.bottom() - h : r.top();
        return QRectF(QPointF(cx - w / 2, top), QSizeF(std::max(w, 1.0), std::max(h, 1.0)));
    }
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

// ⚠️ 顺序即优先级：角 > 边 > 框内，贴线的那圈像素才不会被误判成「移框」。
int ImageCanvas::hitQuadHandle(const QPointF &viewPos) const
{
    if (editMode_ != EditMode::QuadCrop || quad_.size() != 4 || image_.isNull())
        return -1;
    QPolygonF v;
    for (const QPointF &pt : quad_)
        v << imageToView(pt);
    for (int i = 0; i < 4; ++i)
        if (QLineF(viewPos, v[i]).length() < kQuadCornerTol)
            return i;
    for (int i = 0; i < 4; ++i) {
        if (distToSegment(viewPos, QLineF(v[i], v[(i + 1) % 4])) < kQuadEdgeTol)
            return 4 + i;
    }
    return v.containsPoint(viewPos, Qt::OddEvenFill) ? 8 : -1;
}

QPolygonF ImageCanvas::quadView() const
{
    QPolygonF v;
    v.reserve(quad_.size());
    for (const QPointF &pt : quad_)
        v << imageToView(pt);
    return v;
}

// 视图点是否落在裁剪框内部。⚠️ 调用方先判 hitHandle —— 按下点挨着框线时应走「拖手柄」而不是「移框」。
bool ImageCanvas::inCropRect(const QPointF &viewPos) const
{
    if (editMode_ != EditMode::Crop || crop_.isEmpty() || image_.isNull())
        return false;
    const QRectF r(imageToView(crop_.topLeft()), imageToView(crop_.bottomRight()));
    return r.contains(viewPos);
}

void ImageCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.fillRect(frame, QColor(Theme::kCanvasBg));

    if (image_.isNull()) {
        // 空态交给 CanvasDropZone 子控件（虚线框 + 图标 + 「点击或拖入图片」），这里只留画布边框。
        // ⚠️ 子控件显隐在 setImage/showEvent/resizeEvent 里同步，别在 paintEvent 里建（绘制中改控件树会重入）。
        p.setPen(QColor(Theme::kBorderStrong));
        p.drawRect(frame);
        return;
    }

    if (editMode_ == EditMode::Rotate && !image_.isNull()) {
        const double rad = qDegreesToRadians(rotAngle_);
        const double cw = std::abs(image_.width() * std::cos(rad)) + std::abs(image_.height() * std::sin(rad));
        const double ch = std::abs(image_.width() * std::sin(rad)) + std::abs(image_.height() * std::cos(rad));
        const double k = std::min(1.0, std::min(double(width() - 8) / cw, double(height() - 8) / ch));
        p.save();
        p.translate(QRectF(rect()).center());
        p.rotate(rotAngle_);
        p.scale(k, k);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(QPointF(-image_.width() / 2.0, -image_.height() / 2.0), image_);
        p.restore();
        // 拖拽中叠「三分构图」网格：转没转平靠它读参照（Lightroom 拉直的同款做法）。
        // ⚠️ 线不跟着图转 —— 水平参照必须是屏幕水平/垂直，转了就失去意义。
        if (rotating_) {
            p.setRenderHint(QPainter::Antialiasing, false);
            QPen gp(QColor(Theme::kOverlayGrid));
            gp.setWidth(1);
            gp.setCosmetic(true);
            p.setPen(gp);
            for (int i = 1; i <= 2; ++i) {
                p.drawLine(QPointF(width() * i / 3.0, 0), QPointF(width() * i / 3.0, height()));
                p.drawLine(QPointF(0, height() * i / 3.0), QPointF(width(), height() * i / 3.0));
            }
        }
        // 角度徽标：拖拽时跟着指针走（指针右下 18/22，避免压在手型光标下；贴边收回画布内），
        const QString badge = QString::number(rotAngle_, 'f', 1) + QStringLiteral("°");
        p.setFont(font());
        QRectF tr = p.boundingRect(QRectF(0, 0, double(width()), 1), Qt::AlignCenter, badge);
        if (rotating_) {
            tr.moveTopLeft(rotCursor_ + QPointF(18, 22));
            const double maxL = std::max(2.0, width() - tr.width() - 2.0);
            const double maxT = std::max(2.0, height() - tr.height() - 2.0);
            tr.moveLeft(std::clamp(tr.left(), 2.0, maxL));
            tr.moveTop(std::clamp(tr.top(), 2.0, maxT));
        }
        p.fillRect(tr.adjusted(-10, -4, 10, 4), QColor(32, 34, 38));
        p.setPen(Qt::white);
        p.drawText(tr, Qt::AlignCenter, badge);
        p.setPen(QColor(Theme::kBorderStrong));
        p.drawRect(frame);
        return;
    }

    const QRectF ir = imageRectView();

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

    if (!overlay_.isEmpty()) {
        p.save();
        // 裁到图像范围：格线不该越到画布外的灰底上
        p.setClipRect(ir.adjusted(-1, -1, 1, 1));
        p.setRenderHint(QPainter::Antialiasing, false);
        // ⚠️⚠️ 坐标取整才是「粗细一致」的关键：小数位置的 1px 笔有时铺 1px 有时 2px，密起来粗细不一；
        //    取整后每条线恰好 1px。⚠️ 线宽必须固定 1 设备像素（cosmetic）：跟着 zoom_ 放大会粗成一片。
        QPen pen(overlayColor_);
        pen.setWidth(1);
        pen.setCosmetic(true);
        pen.setCapStyle(Qt::FlatCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        QVector<QLine> segs;
        segs.reserve(overlay_.size());
        for (const QLineF &l : overlay_) {
            const QPointF a = imageToView(l.p1());
            const QPointF b = imageToView(l.p2());
            segs << QLine(qRound(a.x()), qRound(a.y()), qRound(b.x()), qRound(b.y()));
        }
        p.drawLines(segs);
        p.restore();
    }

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
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::kCropShade);
        // ⚠️ 用 ir 挖掉 cr 的单路径奇偶填充压暗：4 条 rect 拼压暗区在浮点边相接处被半透明刷涂两次
        QPainterPath shade;
        shade.setFillRule(Qt::OddEvenFill);
        shade.addRect(ir);
        shade.addRect(cr);
        p.drawPath(shade);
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
    } else if (editMode_ == EditMode::QuadCrop && quad_.size() == 4) {
        QPolygonF v;
        for (const QPointF &pt : quad_)
            v << imageToView(pt);
        const auto lerp = [](const QPointF &a, const QPointF &b, double t) {
            return a + (b - a) * t;
        };
        const auto bilerp = [&](double u, double t) {
            return lerp(lerp(v[0], v[1], u), lerp(v[3], v[2], u), t);
        };
        const double avgW = (QLineF(v[0], v[1]).length() + QLineF(v[3], v[2]).length()) / 2.0;
        const double avgH = (QLineF(v[0], v[3]).length() + QLineF(v[1], v[2]).length()) / 2.0;
        const int nu = std::clamp(int(std::lround(avgW / kQuadCellPx)), 3, 24);
        const int nv = std::clamp(int(std::lround(avgH / kQuadCellPx)), 3, 24);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);   // 1px 格线别被抗锯齿糊成两道
        QPen grid(kQuadGrid);
        grid.setWidth(1);
        grid.setCosmetic(true);
        p.setPen(grid);
        for (int i = 1; i < nu; ++i) {
            const double u = double(i) / nu;
            p.drawLine(bilerp(u, 0.0), bilerp(u, 1.0));
        }
        for (int j = 1; j < nv; ++j) {
            const double t = double(j) / nv;
            p.drawLine(bilerp(0.0, t), bilerp(1.0, t));
        }
        p.restore();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(kQuadLine, 1.6));
        p.drawPolygon(v);
        p.setBrush(kQuadLine);
        p.setPen(QPen(kQuadLine, 1.0));
        for (const QPointF &pt : v)
            p.drawEllipse(pt, 5.0, 5.0);
    }

    // 注意：上面的橡皮筋绘制会把画刷改成白色/半透明色，
    p.setBrush(Qt::NoBrush);
    p.setPen(QColor(Theme::kBorderStrong));
    p.drawRect(frame);

    // 笔刷光标：半径随图像像素半径 × 当前倍率投影成屏幕圆，深浅双描边保证亮暗底都可见。
    if (brushMode_ && brushInside_ && !image_.isNull()) {
        p.setRenderHint(QPainter::Antialiasing, true);
        const double r = brushRadius_ * zoom_;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 150), 2.0));
        p.drawEllipse(brushPos_, r, r);
        p.setPen(QPen(Qt::white, 1.0));
        p.drawEllipse(brushPos_, r, r);
    }
}


void ImageCanvas::setBrushMode(bool on)
{
    if (brushMode_ == on)
        return;
    brushMode_ = on;
    brushDown_ = false;
    if (on) {
        brushInside_ = false;
        setCursor(Qt::BlankCursor);
        setMouseTracking(true);
    } else {
        unsetCursor();
    }
    update();
}

void ImageCanvas::setBrushRadius(int px)
{
    const int r = std::clamp(px, kBrushRadiusMin, kBrushRadiusMax);
    if (r == brushRadius_)
        return;
    brushRadius_ = r;
    update();
    emit brushRadiusChanged(r);
}

void ImageCanvas::paintBrushSegment(const QPointF &fromImg, const QPointF &toImg)
{
    if (image_.isNull())
        return;
    QPainter p(&image_);
    ui::stampBrushStroke(p, fromImg, toImg, brushRadius_, brushColor_);
    p.end();
    // 局部重绘：只刷笔段外扩半径的包围盒（12MP 拖拽不再整幅重blit）
    const QPointF a = imageToView(fromImg), b = imageToView(toImg);
    const double vr = brushRadius_ * zoom_ + 2.0;
    update(QRectF(QPointF(std::min(a.x(), b.x()) - vr, std::min(a.y(), b.y()) - vr),
                  QPointF(std::max(a.x(), b.x()) + vr, std::max(a.y(), b.y()) + vr))
               .toAlignedRect());
}

void ImageCanvas::leaveEvent(QEvent *event)
{
    if (brushMode_) {
        brushInside_ = false;
        update();
    }
    QWidget::leaveEvent(event);
}

void ImageCanvas::wheelEvent(QWheelEvent *event)
{
    if (brushMode_) {
        const int notches = int(std::lround(event->angleDelta().y() / 120.0));
        if (notches != 0)
            setBrushRadius(brushRadius_ + notches * std::max(1, brushRadius_ / 8));
        event->accept();
        return;
    }
    if (!zoomEnabled_ || image_.isNull()) {
        event->ignore();
        return;
    }
    const double degrees = event->angleDelta().y() / 8.0 / 15.0;
    zoomTo(std::pow(1.25, degrees), event->position());
    userZoomed_ = true;
    event->accept();
}

void ImageCanvas::mousePressEvent(QMouseEvent *event)
{
    if (brushMode_) {
        if (event->button() != Qt::LeftButton || image_.isNull())
            return;
        brushDown_ = true;
        brushLastImg_ = viewToImage(event->position());
        paintBrushSegment(brushLastImg_, brushLastImg_);
        emit brushStroke(brushLastImg_, brushLastImg_);
        event->accept();
        return;
    }
    if (editMode_ == EditMode::Rotate) {
        if (event->button() != Qt::LeftButton)
            return;
        rotating_ = true;
        rotPressAngle_ = rotAngle_;
        const QPointF d = event->position() - QPointF(width() / 2.0, height() / 2.0);
        rotPressTheta_ = qRadiansToDegrees(std::atan2(d.y(), d.x()));
        rotCursor_ = event->position();
        setCursor(Qt::ClosedHandCursor);
        update();
        return;
    }
    if (editMode_ == EditMode::QuadCrop) {
        if (event->button() != Qt::LeftButton || image_.isNull())
            return;
        const int k = hitQuadHandle(event->position());
        if (k < 0)
            return;
        quadDragKind_ = k;
        quadDragStart_ = viewToImage(event->position());
        quadDragOrigin_ = quad_;
        // 按压时沿用悬停光标（边上拖 = 上下/左右箭头），框内 = 抓取手。
        setCursor(k == 8 ? Qt::ClosedHandCursor : quadHandleCursor(quadView(), k));
        return;
    }
    if (event->button() != Qt::LeftButton || image_.isNull())
        return;
    const int h = hitHandle(event->position());
    if (h >= 0) {
        handleDrag_ = true;
        dragHandle_ = h;
    } else if (inCropRect(event->position())) {
        // 框内按下 = 拖动裁剪框（不再平移整图）；手柄优先（见 inCropRect 注释），
        cropDrag_ = true;
        cropDragStart_ = viewToImage(event->position());
        cropDragOrigin_ = crop_;
        setCursor(Qt::ClosedHandCursor);
    } else if (zoomEnabled_) {
        // 裁切框拖动 / 四角手柄拖动仍然照常工作 —— 那是编辑选区，不是取景。
        dragging_ = true;
        dragStart_ = event->position();
        setCursor(Qt::ClosedHandCursor);
    }
}

void ImageCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (brushMode_) {
        brushPos_ = event->position();
        brushInside_ = true;
        const QPointF img = viewToImage(event->position());
        if (brushDown_) {
            paintBrushSegment(brushLastImg_, img);
            emit brushStroke(brushLastImg_, img);
            brushLastImg_ = img;
        }
        update();
        event->accept();
        return;
    }
    if (editMode_ == EditMode::Rotate && rotating_) {
        rotCursor_ = event->position();
        const QPointF d = event->position() - QPointF(width() / 2.0, height() / 2.0);
        if (std::hypot(d.x(), d.y()) >= 12.0) {
            const double theta = qRadiansToDegrees(std::atan2(d.y(), d.x()));
            double delta = theta - rotPressTheta_;
            while (delta > 180.0)
                delta -= 360.0;
            while (delta <= -180.0)
                delta += 360.0;
            double angle = rotPressAngle_ + delta;
            if (event->modifiers() & Qt::ShiftModifier)
                angle = std::round(angle / 15.0) * 15.0;
            rotAngle_ = std::clamp(angle, -rotMax_, rotMax_);
        }
        update();
        return;
    }
    if (editMode_ == EditMode::QuadCrop && quadDragKind_ >= 0 && !image_.isNull()) {
        const QPointF ip = viewToImage(event->position());
        const QPointF d = ip - quadDragStart_;
        const double w = double(image_.width() - 1);
        const double h = double(image_.height() - 1);
        const auto clampPt = [w, h](const QPointF &pt) {
            return QPointF(std::clamp(pt.x(), 0.0, w), std::clamp(pt.y(), 0.0, h));
        };
        // ⚠️ 每帧都从按下时的四边形重算，别拿上一帧 quad_ 累积（逐帧复合会漂移/放大）。
        QPolygonF q = quadDragOrigin_;
        if (quadDragKind_ <= 3) {
            q[quadDragKind_] = clampPt(ip);
        } else if (quadDragKind_ <= 7) {
            const int e = quadDragKind_ - 4;
            const int a = e, b = (e + 1) % 4;
            const QPointF dir = quadDragOrigin_[b] - quadDragOrigin_[a];
            const double len = std::hypot(dir.x(), dir.y());
            QPointF n(0.0, 1.0);
            if (len > 1e-6)
                n = QPointF(-dir.y() / len, dir.x() / len);
            const double proj = d.x() * n.x() + d.y() * n.y();
            const QPointF shift = n * proj;
            q[a] = clampPt(quadDragOrigin_[a] + shift);
            q[b] = clampPt(quadDragOrigin_[b] + shift);
        } else {
            // 框内拖动 = 整体平移，钳回图像范围（与 cropDrag_ 同一套夹法）
            const QRectF bb = quadDragOrigin_.boundingRect();
            const double dx = std::clamp(d.x(), -bb.left(), std::max(0.0, w - bb.right()));
            const double dy = std::clamp(d.y(), -bb.top(), std::max(0.0, h - bb.bottom()));
            for (int i = 0; i < 4; ++i)
                q[i] = quadDragOrigin_[i] + QPointF(dx, dy);
        }
        quad_ = q;
        update();
        return;
    }
    if (handleDrag_ && image_.isNull() == false) {
        const QPointF ip = viewToImage(event->position());
        if (editMode_ == EditMode::Corners && quad_.size() == 4) {
            quad_.replace(dragHandle_, QPointF(
                std::clamp(ip.x(), 0.0, image_.width() - 1.0),
                std::clamp(ip.y(), 0.0, image_.height() - 1.0)));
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
    if (cropDrag_ && image_.isNull() == false) {
        // 平移量 = 按下点与当前点的图像坐标之差（缩放无关）；从按下时的框（cropDragOrigin_）平移。
        // 结果钳回图像范围 —— 与 keyPressEvent 同一套夹法，拖出界只贴边、回来不跳。
        const QPointF d = viewToImage(event->position()) - cropDragStart_;
        QRectF r = cropDragOrigin_.translated(d);
        r.moveLeft(std::clamp(r.left(), 0.0, std::max(0.0, image_.width() - r.width())));
        r.moveTop(std::clamp(r.top(), 0.0, std::max(0.0, image_.height() - r.height())));
        crop_ = r;
        emit cropChanged(crop_);
        update();
        return;
    }
    if (dragging_) {
        // ⚠️ 拖动只在本画布矩形内生效（移出后画面停住）：把光标位置夹进控件矩形，移出期间每帧增量为 0、移回接着算不跳。
        // ⚠️ 不能只判 contains 就 return（回来会整体跳一次）；Qt 隐式鼠标抓取让出界 move 照样送来，夹取必须自己做。
        const QPointF raw = event->position();
        const QPointF pos(std::clamp(raw.x(), 0.0, double(width())),
                          std::clamp(raw.y(), 0.0, double(height())));
        offset_ += pos - dragStart_;
        dragStart_ = pos;
        update();
        return;
    }
    if (editMode_ == EditMode::QuadCrop && !image_.isNull()) {
        // 悬停光标按手柄方向给：上下边 = 上下箭头、左右边 = 左右箭头（按边法向判定），
        // 角点 = 四向、框内 = 手型，其余 = 箭头。
        const int k = hitQuadHandle(event->position());
        setCursor(k < 0 ? Qt::ArrowCursor
                        : (k == 8 ? Qt::OpenHandCursor
                                  : quadHandleCursor(quadView(), k)));
        return;
    }
    if (!image_.isNull()) {
        // 手柄上、裁剪框内都是「可拖动手型」；其余位置恢复箭头。
        // ⚠️ 命中顺序：先手柄（贴着框边的那 10px 归手柄，不是移框）再框内。
        const int h = hitHandle(event->position());
        setCursor(h >= 0 || inCropRect(event->position()) ? Qt::OpenHandCursor
                                                          : Qt::ArrowCursor);
    }
}

void ImageCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (brushMode_) {
        brushDown_ = false;
        event->accept();
        return;
    }
    if (editMode_ == EditMode::Rotate) {
        rotating_ = false;
        setCursor(Qt::OpenHandCursor);
        return;
    }
    dragging_ = false;
    handleDrag_ = false;
    dragHandle_ = -1;
    cropDrag_ = false;
    quadDragKind_ = -1;
    unsetCursor();
    Q_UNUSED(event);
}

// 裁剪框方向键微调（Shift = 10px）：对齐模板辅助线时比拖手柄 precision 高得多
void ImageCanvas::keyPressEvent(QKeyEvent *event)
{
    if (editMode_ == EditMode::Rotate) {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            exitRotateMode(true);
        else if (event->key() == Qt::Key_Escape)
            exitRotateMode(false);
        else if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
            // 方向键微调：拖拽停不准的半度级别差在这里补（Shift = 0.1° 精调）
            const double step = (event->modifiers() & Qt::ShiftModifier) ? 0.1 : 0.5;
            rotAngle_ = std::clamp(rotAngle_ + (event->key() == Qt::Key_Right ? step : -step),
                                   -rotMax_, rotMax_);
            update();
        } else
            event->ignore();
        return;
    }
    if (editMode_ == EditMode::QuadCrop) {
        // Enter = 确认裁剪，与「确认裁剪」按钮同一条管线（页面接 cropConfirmed）；
        // 其余键 ignore 上抛，别吞页面/对话框的快捷键。
        if (quad_.size() == 4
            && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
            emit cropConfirmed();
            event->accept();
        } else {
            event->ignore();
        }
        return;
    }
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
    if (editMode_ == EditMode::Rotate) {
        exitRotateMode(true);
        return;
    }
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
    syncDropZone();
}

void ImageCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!image_.isNull() && !userZoomed_) {
        fitView();
    } else if (!image_.isNull()) {
        // 画布尺寸变了 → 适应窗口倍率变 → 相对上下限也跟着变（cover 上限同理）。
        // 用户已手动缩放所以不重新适配，但当前倍率可能掉到新范围外，须夹回。
        clampZoomIntoRange();
    }
    layoutDropZone();
}
