#include "ui/widgets/CompareCanvas.h"

#include "ui/Theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// Upscayl lens-view 的三个固定量：光标圆圈 48px、放大镜面板 192px、放大倍数 4×。
constexpr double kLensCircle = 48.0;
constexpr double kLensPanel = 192.0;
constexpr double kLensZoom = 4.0;
// 分屏视图：左右两半各自铺满画布的一半（不留边距，与透镜/滑块的贴边口径一致），
// 中缝不设空档 —— 两半贴住，只叠一条 1px 浅灰线（见 paintEvent 的 Side 分支）。

// 角标样式（Upscayl：bg-black opacity-60 白字小圆角）
const QColor kTagBg(0, 0, 0, 153);

// 棋盘格瓦片（抠图产物带 alpha 的底衬，同 ImageCanvas 口径）。深/浅两套只换明暗。
QBrush checkerBrush(bool dark = false)
{
    static const QPixmap light = [] {
        QPixmap pm(20, 20);
        pm.fill(QColor(theme::kCheckerLight));
        QPainter t(&pm);
        t.fillRect(0, 0, 10, 10, QColor(theme::kCheckerDark));
        t.fillRect(10, 10, 10, 10, QColor(theme::kCheckerDark));
        t.end();
        return pm;
    }();
    static const QPixmap deep = [] {
        QPixmap pm(20, 20);
        pm.fill(QColor(theme::kCheckerDeepLight));
        QPainter t(&pm);
        t.fillRect(0, 0, 10, 10, QColor(theme::kCheckerDeepDark));
        t.fillRect(10, 10, 10, 10, QColor(theme::kCheckerDeepDark));
        t.end();
        return pm;
    }();
    return QBrush(dark ? deep : light);
}

// 两点是否同一落点（判「同一笔的延续」用；鼠标坐标带小数，容差取 1e-6 足够）。
bool samePoint(const QPointF &a, const QPointF &b)
{
    return std::abs(a.x() - b.x()) < 1e-6 && std::abs(a.y() - b.y()) < 1e-6;
}

} // namespace

CompareCanvas::CompareCanvas(QWidget *parent)
    : ImageCanvas(parent)
{
    // 缩放变了 ⇒ 屏幕半径对应的图像半径跟着变（笔刷是屏幕像素口径）。
    connect(this, &ImageCanvas::zoomChanged, this, [this] {
        if (editMode_)
            applyScreenRadius();
    });
}

void CompareCanvas::showSingle(const QImage &img)
{
    original_ = QImage();
    upscaled_ = QImage();
    viewZoom_ = 1.0;
    sidePan_ = QPointF();
    panning_ = false;
    unsetCursor();
    setImage(img);
    update();
}

void CompareCanvas::showCompare(const QImage &original, const QImage &upscaled)
{
    original_ = original;
    upscaled_ = upscaled;
    viewZoom_ = 1.0;
    sidePan_ = QPointF();
    panning_ = false;
    // 基类状态（空态显隐 / 缩放下限）跟产物保持一致；对比态的绘制不用它。
    setImage(upscaled);
    updatePanCursor();
    update();
}

// 切视图 = 换一套取景基准，同步平移跟着归零（否则从分屏切回滑块会带着看不出出处的偏移）。
void CompareCanvas::setView(View view)
{
    if (view_ == view)
        return;
    view_ = view;
    sidePan_ = QPointF();
    panning_ = false;
    updatePanCursor();
    update();
}

// ---- 编辑态（bgsub 网站同款：擦除 / 复原 / 掩膜 / 撤销重做）--------------------

void CompareCanvas::enterEdit(const QImage &result, const QImage &source)
{
    editBase_ = result.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    // 原图 = 复原的像素源，也是掩膜红色叠加的底图（bgsub 的 srcImage）；
    // 没给原图时退回产物自身 —— 复原仍可用，只是像素来自产物而非原图。
    const QImage src = source.isNull() ? editBase_ : source;
    editSrc_ = src.convertToFormat(QImage::Format_ARGB32);
    if (!editBase_.isNull() && editSrc_.size() != editBase_.size())
        editSrc_ = editSrc_.scaled(editBase_.size(), Qt::IgnoreAspectRatio,
                                    Qt::SmoothTransformation);
    setImage(editBase_);
    editMode_ = true;
    editOps_.clear();
    editOpIndex_ = 0;
    smartPending_ = SmartPrompt();
    unsetCursor();          // 分屏视图的抓手光标不许带进编辑态（syncEditCursor 会按形状重设）
    applyScreenRadius();
    update();
    emit editHistoryChanged();
}

void CompareCanvas::exitEdit()
{
    editMode_ = false;
    editMask_ = false;
    editBase_ = QImage();
    editSrc_ = QImage();
    editOps_.clear();
    editOpIndex_ = 0;
    smartPending_ = SmartPrompt();
    updatePanCursor();
    update();
    emit editHistoryChanged();
}

void CompareCanvas::setEditMaskView(bool on)
{
    editMask_ = on;
    update();
}

void CompareCanvas::setEditShape(EditShape s)
{
    const bool changed = editShape_ != s;
    editShape_ = s;
    // 光标每次都同步：进编辑时页面会按当前形状再调一次（上次编辑停在智能笔的话，
    // setBrushMode 已经把光标打回空白）。
    syncEditCursor();
    if (changed)
        update();
}

void CompareCanvas::setEditMaskTransparency(double t)
{
    const double v = std::clamp(t, 0.0, 1.0);
    if (std::abs(v - editMaskAlpha_) < 1e-9)
        return;
    editMaskAlpha_ = v;
    update();
}

void CompareCanvas::setEditBrushRadius(int screenPx)
{
    const int s = std::clamp(screenPx, kEditRadiusMin, kEditRadiusMax);
    if (s == editScreenRadius_)
        return;
    editScreenRadius_ = s;
    applyScreenRadius();
    emit editScreenRadiusChanged(s);
}

// 屏幕半径 → 图像半径（按当前 zoom 换算；图像半径另受基类 [2,300] 约束）。
void CompareCanvas::applyScreenRadius()
{
    const double z = std::max(1e-6, zoom());
    const int imgR = int(std::lround(editScreenRadius_ / z));
    ImageCanvas::setBrushRadius(
        std::clamp(imgR, ImageCanvas::kBrushRadiusMin, ImageCanvas::kBrushRadiusMax));
}

bool CompareCanvas::canUndoEdit() const
{
    return editMode_ && editOpIndex_ > 0;
}

bool CompareCanvas::canRedoEdit() const
{
    return editMode_ && editOpIndex_ < editOps_.size();
}

void CompareCanvas::undoEdit()
{
    if (!canUndoEdit())
        return;
    --editOpIndex_;
    rebuildFromOps();
    emit editHistoryChanged();
}

void CompareCanvas::redoEdit()
{
    if (!canRedoEdit())
        return;
    ++editOpIndex_;
    rebuildFromOps();
    emit editHistoryChanged();
}

void CompareCanvas::applyEditStroke(const QPointF &from, const QPointF &to)
{
    if (!editMode_ || editBase_.isNull())
        return;
    QImage &cur = imageRef();   // 就地改：scanLine 触发 detach 时也要落在成员上
    const int r = brushRadius();
    const double step = std::max(1.0, r / 4.0);
    const QLineF seg(from, to);
    const int n = int(std::ceil(seg.length() / step));
    for (int i = 0; i <= n; ++i)
        stampEdit(cur, seg.pointAt(double(i) / std::max(n, 1)), r,
                  editShape_ == EditShape::Circle, editMethod_);

    // 换方法/形状/半径后的同点续笔不许并进上一步：重放按旧方法画，那一笔等于白画。
    bool merged = false;
    if (editOpIndex_ == editOps_.size() && !editOps_.isEmpty()) {
        EditOp &last = editOps_.last();
        if (!last.smart && samePoint(last.to, from) && last.method == editMethod_
            && last.circle == (editShape_ == EditShape::Circle) && last.radius == r) {
            last.to = to;
            merged = true;
        }
    }
    if (!merged) {
        if (editOpIndex_ < editOps_.size())
            editOps_.resize(editOpIndex_);   // 撤销后落新笔：丢掉重做尾巴
        EditOp op;
        op.from = from;
        op.to = to;
        op.radius = r;
        op.circle = editShape_ == EditShape::Circle;
        op.method = editMethod_;
        editOps_.append(op);
        while (editOps_.size() > kEditHistoryMax)
            editOps_.remove(0);
        editOpIndex_ = editOps_.size();
    }
    emit editHistoryChanged();
    update();
}

// 撤销/重做：从进编辑时的产物重放到当前撤销指针。
void CompareCanvas::rebuildFromOps()
{
    if (editBase_.isNull())
        return;
    QImage &cur = imageRef();
    cur = editBase_;
    for (int i = 0; i < editOpIndex_; ++i)
        paintOp(cur, editOps_.at(i));
    update();
}

void CompareCanvas::paintOp(QImage &target, const EditOp &op)
{
    if (op.smart) {
        paintRegion(target, op);
        return;
    }
    const double step = std::max(1.0, op.radius / 4.0);
    const QLineF seg(op.from, op.to);
    const int n = int(std::ceil(seg.length() / step));
    for (int i = 0; i <= n; ++i)
        stampEdit(target, seg.pointAt(double(i) / std::max(n, 1)), op.radius, op.circle,
                  op.method);
}

// 落笔：擦除 = 该处蒙版挖空；复原 = 从原图取像素铺回（全不透明，bgsub 的 setDestinationOver 口径）。
void CompareCanvas::stampEdit(QImage &target, const QPointF &imgPt, int radius, bool circle,
                              EditMethod method)
{
    if (target.isNull() || radius <= 0)
        return;
    const QImage &srcImg = editSrc_.isNull() ? editBase_ : editSrc_;
    const int x0 = std::max(0, int(imgPt.x()) - radius);
    const int y0 = std::max(0, int(imgPt.y()) - radius);
    const int x1 = std::min(target.width() - 1, int(imgPt.x()) + radius);
    const int y1 = std::min(target.height() - 1, int(imgPt.y()) + radius);
    const double rr = double(radius) * radius;
    for (int y = y0; y <= y1; ++y) {
        QRgb *dst = reinterpret_cast<QRgb *>(target.scanLine(y));
        const QRgb *sp = srcImg.isNull()
                             ? nullptr
                             : reinterpret_cast<const QRgb *>(srcImg.constScanLine(y));
        for (int x = x0; x <= x1; ++x) {
            const double dx = x - imgPt.x();
            const double dy = y - imgPt.y();
            const bool hit = circle ? dx * dx + dy * dy <= rr
                                    : std::fabs(dx) <= radius && std::fabs(dy) <= radius;
            if (!hit)
                continue;
            if (method == EditMethod::Erase)
                dst[x] = 0;                       // 擦除 = alpha 清零（premultiplied 下 RGB 一并归零）
            else if (sp)
                dst[x] = qRgba(qRed(sp[x]), qGreen(sp[x]), qBlue(sp[x]), 255);   // 复原 = 原图像素
        }
    }
}

// ---- 智能笔（形状第三档）：点一下按主体整块处理 --------------------------------
// 画布只管落点和落图；分割（SAM）由页面在后台跑，结果交 applyEditRegion。

// 智能笔落点：左键 = 正点（新开一步）；右键 / Ctrl+左键 = 负点（追加到栈顶那次智能笔结果上重算）。
// 只认按下、不拖涂；等上一次结果期间不接新点。
void CompareCanvas::pressSmartPen(QMouseEvent *event)
{
    const bool right = event->button() == Qt::RightButton;
    const bool left = event->button() == Qt::LeftButton;
    if (!left && !right)
        return;
    event->accept();
    if (smartPenBusy() || image().isNull())
        return;
    const QPointF ip = viewToImage(event->position());
    if (ip.x() < 0 || ip.y() < 0 || ip.x() >= image().width() || ip.y() >= image().height())
        return;   // 点在图外（贴边取景的留白）不算
    const QPoint pt(int(std::lround(ip.x())), int(std::lround(ip.y())));
    const bool negative = right || (event->modifiers() & Qt::ControlModifier);

    SmartPrompt pr;
    pr.index = editOpIndex_;
    pr.method = editMethod_;
    const bool topSmart = editOpIndex_ == editOps_.size() && !editOps_.isEmpty()
                          && editOps_.last().smart;
    if (negative) {
        if (!topSmart) {
            emit smartPenOrphanNegative();
            return;
        }
        // 负点 = 把栈顶那次智能笔结果带着原来的点重算一遍，结果原地替换那一步。
        pr.pts = editOps_.last().pts;
        pr.labels = editOps_.last().labels;
        pr.target = editOpIndex_ - 1;
    }
    pr.pts << pt;
    pr.labels << (negative ? 0 : 1);
    smartPending_ = pr;
    syncEditCursor();
    update();
    emit smartPenTriggered(pr.pts, pr.labels);
}

CompareCanvas::RegionResult CompareCanvas::applyEditRegion(const QImage &mask)
{
    const SmartPrompt pr = smartPending_;
    smartPending_ = SmartPrompt();
    syncEditCursor();

    // 等结果期间历史栈动过（撤销 / 重做 / 涂了一笔）⇒ 结果对不上号，丢弃。
    // 只看撤销指针有没有变：落点时指针不在顶（有重做尾巴）不算过期，照普通笔刷的规矩丢掉尾巴再追加。
    RegionResult res = RegionResult::Stale;
    if (editMode_ && !pr.pts.isEmpty() && editOpIndex_ == pr.index
        && mask.size() == editBase_.size()) {
        EditOp op;
        op.smart = true;
        op.method = pr.method;
        op.pts = pr.pts;
        op.labels = pr.labels;
        bool usable = true;
        if (pr.target >= 0) {
            usable = pr.target == editOps_.size() - 1 && editOps_.at(pr.target).smart;
            if (usable)
                op.method = editOps_.at(pr.target).method;   // 重算的是那一步，方法也跟着它
        }
        if (usable && !packRegion(mask, &op)) {
            // 负点把那一步减得一点不剩 = 那一步作废（效果同撤销它）；正点没圈到东西则什么都不记。
            if (pr.target >= 0) {
                editOps_.removeLast();
                editOpIndex_ = editOps_.size();
                rebuildFromOps();
                emit editHistoryChanged();
                res = RegionResult::Applied;
            } else {
                res = RegionResult::Empty;
            }
            usable = false;
        }
        if (usable) {
            if (pr.target >= 0) {
                editOps_.last() = op;
                rebuildFromOps();
            } else {
                if (editOpIndex_ < editOps_.size())
                    editOps_.resize(editOpIndex_);   // 撤销后落新步：丢掉重做尾巴
                editOps_.append(op);
                while (editOps_.size() > kEditHistoryMax)
                    editOps_.remove(0);
                editOpIndex_ = editOps_.size();
                paintRegion(imageRef(), op);
            }
            emit editHistoryChanged();
            res = RegionResult::Applied;
        }
    }
    update();
    return res;
}

void CompareCanvas::cancelSmartPrompt()
{
    if (!smartPenBusy())
        return;
    smartPending_ = SmartPrompt();
    syncEditCursor();
    update();
}

// 智能笔区域落图：命中处按方法处理，口径与 stampEdit 一致（擦除 = alpha 清零 / 复原 = 原图像素铺回）。
void CompareCanvas::paintRegion(QImage &target, const EditOp &op)
{
    if (op.maskRect.isEmpty() || editSrc_.isNull())
        return;
    const QRect r = op.maskRect & target.rect();
    for (int y = r.top(); y <= r.bottom(); ++y) {
        QRgb *dst = reinterpret_cast<QRgb *>(target.scanLine(y));
        const QRgb *sp = reinterpret_cast<const QRgb *>(editSrc_.constScanLine(y));
        const uchar *bits = op.mask.constScanLine(y - op.maskRect.top());
        for (int x = r.left(); x <= r.right(); ++x) {
            const int lx = x - op.maskRect.left();
            if (!((bits[lx >> 3] >> (7 - (lx & 7))) & 1))
                continue;
            if (op.method == EditMethod::Erase)
                dst[x] = 0;
            else
                dst[x] = qRgba(qRed(sp[x]), qGreen(sp[x]), qBlue(sp[x]), 255);
        }
    }
}

// 掩膜压进操作记录：撤销栈靠重放，整幅掩码太占地方（12MP 的图一步就是 12MB）——
// 只留命中部分的包围盒 + 盒内 1bpp 位图，一步通常只有几十 KB。Format_Mono 的位序 = 行内高位在前。
bool CompareCanvas::packRegion(const QImage &mask, EditOp *op)
{
    const QImage gray = mask.format() == QImage::Format_Grayscale8
                            ? mask : mask.convertToFormat(QImage::Format_Grayscale8);
    const int w = gray.width(), h = gray.height();
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y) {
        const uchar *line = gray.constScanLine(y);
        int first = -1;
        for (int x = 0; x < w; ++x) {
            if (line[x]) {
                first = x;
                break;
            }
        }
        if (first < 0)
            continue;
        int last = w - 1;
        while (last > first && !line[last])
            --last;
        x0 = std::min(x0, first);
        x1 = std::max(x1, last);
        if (y0 == h)
            y0 = y;
        y1 = y;
    }
    if (x1 < 0)
        return false;
    const int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
    QImage bits(bw, bh, QImage::Format_Mono);
    for (int y = 0; y < bh; ++y) {
        const uchar *src = gray.constScanLine(y0 + y) + x0;
        uchar *row = bits.scanLine(y);
        std::memset(row, 0, size_t(bits.bytesPerLine()));
        for (int x = 0; x < bw; ++x)
            if (src[x])
                row[x >> 3] |= uchar(0x80 >> (x & 7));
    }
    op->mask = bits;
    op->maskRect = QRect(x0, y0, bw, bh);
    return true;
}

// 智能笔提示点（编辑页同款视觉）：正点 = 绿圈 + 十字，负点 = 蓝圈 + 横杠；圈是屏幕 7px，不随缩放变。
// 画的是「还能接着减的那一步」的点：等结果时连新落的点一起画，否则只画栈顶那步智能笔操作的点。
void CompareCanvas::drawSmartPoints(QPainter &p) const
{
    QVector<QPoint> pts;
    QVector<int> labels;
    if (smartPenBusy()) {
        pts = smartPending_.pts;
        labels = smartPending_.labels;
    } else if (editOpIndex_ == editOps_.size() && !editOps_.isEmpty() && editOps_.last().smart) {
        pts = editOps_.last().pts;
        labels = editOps_.last().labels;
    }
    if (pts.isEmpty())
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (int i = 0; i < pts.size(); ++i) {
        const QPointF c = imageToView(pts.at(i));
        const bool pos = i >= labels.size() || labels.at(i) != 0;
        p.setPen(QPen(QColor(255, 255, 255, 230), 2.0));
        p.setBrush(pos ? QColor(18, 161, 80) : QColor(47, 111, 235));
        p.drawEllipse(c, 7.0, 7.0);
        p.setPen(QPen(Qt::white, 1.6, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(c.x() - 3.2, c.y()), QPointF(c.x() + 3.2, c.y()));
        if (pos)
            p.drawLine(QPointF(c.x(), c.y() - 3.2), QPointF(c.x(), c.y() + 3.2));
    }
    p.restore();
}

void CompareCanvas::syncEditCursor()
{
    if (!editMode_ || !brushMode())
        return;
    setCursor(editShape_ == EditShape::SmartPen
                  ? (smartPenBusy() ? Qt::WaitCursor : Qt::ArrowCursor)
                  : Qt::BlankCursor);
}

// contain 取景：fitMargin = 0 的口径 —— 整图放进画布、四边贴住。
QRectF CompareCanvas::displayRect(const QImage &img) const
{
    if (img.isNull() || width() < 1 || height() < 1)
        return QRectF();
    // 对比态走自己的相对缩放（基类 zoom_ 只管单图态）；缩放后保持居中，
    // 视口外由 painter 裁掉。放大时不按光标锚点，避免拖动分割线时整图跟着偏。
    const double s = std::min(double(width()) / img.width(),
                              double(height()) / img.height()) * viewZoom_;
    return QRectF((width() - img.width() * s) / 2.0, (height() - img.height() * s) / 2.0,
                  img.width() * s, img.height() * s);
}

QRectF CompareCanvas::sideHalfArea(bool right) const
{
    const double halfW = width() / 2.0;
    return right ? QRectF(halfW, 0, width() - halfW, height()) : QRectF(0, 0, halfW, height());
}

// 分屏取景：两个半区各自 contain 同一倍率的图，再叠同一份屏幕偏移 —— 两半看的永远是同一块内容。
QRectF CompareCanvas::sideRect(const QImage &img, const QRectF &area) const
{
    if (img.isNull() || area.width() < 2 || area.height() < 2)
        return QRectF();
    const double s = std::min(area.width() / img.width(), area.height() / img.height()) * viewZoom_;
    const double w = img.width() * s, h = img.height() * s;
    return QRectF(area.center().x() - w / 2.0 + sidePan_.x(),
                  area.center().y() - h / 2.0 + sidePan_.y(), w, h);
}

bool CompareCanvas::canSidePan() const
{
    const QImage &ref = upscaled_.isNull() ? original_ : upscaled_;
    const QRectF area = sideHalfArea();
    if (ref.isNull() || area.width() < 2 || area.height() < 2)
        return false;
    const QRectF r = sideRect(ref, area);
    return r.width() > area.width() + 0.5 || r.height() > area.height() + 0.5;
}

void CompareCanvas::clampSidePan()
{
    const QImage &ref = upscaled_.isNull() ? original_ : upscaled_;
    const QRectF area = sideHalfArea();
    if (ref.isNull() || area.width() < 2 || area.height() < 2) {
        sidePan_ = QPointF();
        return;
    }
    const QRectF r = sideRect(ref, area);
    const double slackX = (r.width() - area.width()) / 2.0;
    const double slackY = (r.height() - area.height()) / 2.0;
    sidePan_.setX(slackX <= 0.0 ? 0.0 : std::clamp(sidePan_.x(), -slackX, slackX));
    sidePan_.setY(slackY <= 0.0 ? 0.0 : std::clamp(sidePan_.y(), -slackY, slackY));
}

// 分屏放大后给抓手光标；其余视图（滑块拖分界、透镜跟光标）保持原光标。
void CompareCanvas::updatePanCursor()
{
    if (editMode_)
        return;
    if (comparing() && view_ == View::Side && canSidePan())
        setCursor(panning_ ? Qt::ClosedHandCursor : Qt::OpenHandCursor);
    else
        unsetCursor();
}

void CompareCanvas::resizeEvent(QResizeEvent *event)
{
    ImageCanvas::resizeEvent(event);
    if (comparing() && !editMode_) {
        clampSidePan();
        updatePanCursor();
    }
}

// 抠图背景：设置好的纯色优先，否则棋盘格（深/浅）。对比态三视图与编辑态共用。
void CompareCanvas::fillMattingBackdrop(QPainter &p, const QRectF &rect) const
{
    if (rect.isEmpty())
        return;
    if (backdrop_.isValid())
        p.fillRect(rect, backdrop_);
    else
        p.fillRect(rect, checkerBrush(darkChecker_));
}

void CompareCanvas::paintEvent(QPaintEvent *event)
{
    // 编辑态全权接管：画布只显示产物（背景色垫 alpha 下），鼠标专供笔刷——
    // 对比态的绘制与滑块/透镜事件都不许抢（enterEdit 不清 original_/upscaled_）。
    if (editMode_) {
        QPainter p(this);
        p.fillRect(rect(), QColor(theme::kCanvasBg));
        const QImage cur = image();
        const QRectF disp = displayRect(cur);
        if (!disp.isEmpty()) {
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            if (editMask_) {
                // 掩膜视图（bgsub 同款）：原图铺底 + 红色半透明叠加，产物压在上面 ——
                // 被抠掉的背景区透出泛红的原图，一眼看清擦除范围。
                if (!editSrc_.isNull()) {
                    p.drawImage(disp, editSrc_);
                    const int a = int(std::lround(std::clamp(editMaskAlpha_, 0.0, 1.0) * 255.0));
                    p.fillRect(disp, QColor(255, 0, 0, a));
                }
                p.drawImage(disp, cur);
            } else {
                if (backdrop_.isValid() || cur.hasAlphaChannel())
                    fillMattingBackdrop(p, disp);
                p.drawImage(disp, cur);
            }
            // 智能笔形状：提示点压在产物之上（点要一直看得见）。
            if (editShape_ == EditShape::SmartPen)
                drawSmartPoints(p);
            p.setPen(QPen(QColor(theme::kBorderStrong), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(disp);
            drawEditCursor(p, disp);
        }
        return;
    }
    if (!comparing()) {
        ImageCanvas::paintEvent(event);
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(theme::kCanvasBg));
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // 分屏视图：左半 contain 原图、右半 contain 产物，中缝一条分界线，各贴角标。
    if (view_ == View::Side) {
        const int halfW = width() / 2;
        auto drawHalf = [&](const QImage &img, const QRectF &area,
                            Qt::Alignment align, const QString &label) {
            if (img.isNull() || area.width() < 2 || area.height() < 2)
                return;
            const QRectF disp = sideRect(img, area);
            // 放大后图会超出半区：按半区裁掉，否则左图直接画到右半区上、两图叠在一起。
            p.save();
            p.setClipRect(area);
            if (img.hasAlphaChannel())
                fillMattingBackdrop(p, disp);
            p.drawImage(disp, img);
            p.restore();
            drawTag(p, disp, align, label, area);
        };
        drawHalf(original_, sideHalfArea(false), Qt::AlignLeft, tr("原图"));
        drawHalf(upscaled_, sideHalfArea(true), Qt::AlignRight, tr("处理结果"));
        // 中缝：两半贴住，只叠 1px 浅灰线。关抗锯齿 + fillRect —— 带抗锯齿的 1px 直线
        // 会被摊成两像素灰带，正好是「一条极窄的浅灰线」想避免的效果。
        p.setRenderHint(QPainter::Antialiasing, false);
        p.fillRect(QRectF(halfW, 0, 1, height()), QColor(theme::kBorderStrong));
        return;
    }

    // 透镜视图主图 = 原图、滑块视图基准 = 产物（后者左右两段里各画一张）。
    const QImage &baseImg = (view_ == View::Lens) ? original_ : upscaled_;
    const QRectF rect = displayRect(baseImg);
    if (rect.isEmpty())
        return;

    // 抠图产物带 alpha：先铺当前背景（默认浅棋盘格，可切深色格或纯色）。
    if (original_.hasAlphaChannel() || upscaled_.hasAlphaChannel())
        fillMattingBackdrop(p, rect);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (view_ == View::Slider) {
        p.drawImage(rect, upscaled_);
        p.save();
        p.setClipRect(QRectF(rect.left(), rect.top(), rect.width() * divider_, rect.height()));
        p.drawImage(rect, original_);
        p.restore();

        // 分割线 + 手柄（白圈双箭头，react-compare-slider 的默认手柄口径）。
        const double dx = rect.left() + rect.width() * divider_;
        const QPointF c(dx, rect.center().y());
        p.setPen(QPen(Qt::white, 2));
        p.drawLine(QPointF(dx, rect.top()), QPointF(dx, rect.bottom()));
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        p.drawEllipse(c, 13, 13);
        p.setBrush(QColor(theme::kText));
        p.drawPolygon(QPolygonF({c + QPointF(-6, 0), c + QPointF(-2, -4), c + QPointF(-2, 4)}));
        p.drawPolygon(QPolygonF({c + QPointF(6, 0), c + QPointF(2, -4), c + QPointF(2, 4)}));

        drawTag(p, QRectF(rect.left(), rect.bottom() - 26, rect.width() / 2, 26), Qt::AlignLeft,
                tr("原图"));
        drawTag(p, QRectF(rect.right() - rect.width() / 2, rect.bottom() - 26,
                          rect.width() / 2, 26), Qt::AlignRight, tr("处理结果"));
    } else {
        p.drawImage(rect, original_);
        p.setPen(QPen(QColor(theme::kBorderStrong), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect);

        if (lensInside_) {
            // 光标定位框：48×48 方框（Upscayl 原版是无圆角的 div：border-primary + bg-black/10）。
            p.setPen(QPen(QColor(theme::kAccent), 1));
            p.setBrush(QColor(0, 0, 0, 26));
            p.drawRect(QRectF(lensPos_.x() - kLensCircle / 2, lensPos_.y() - kLensCircle / 2,
                              kLensCircle, kLensCircle));

            // 两块面板：光标下方 25px、水平居中于光标、左右并排（lens-view.tsx 的摆法）。
            // 画布装不下时钳回来，别让面板一半悬到画布外。
            double px = lensPos_.x() - kLensPanel;
            double py = lensPos_.y() + 25.0;
            px = std::clamp(px, 4.0, std::max(4.0, double(width()) - 2 * kLensPanel - 4.0));
            py = std::clamp(py, 4.0, std::max(4.0, double(height()) - kLensPanel - 4.0));

            // 光标在原图显示矩形里的比例 → 原图/产物的自然坐标（两块面板同看 48 个原始像素）。
            const QRectF oRect = displayRect(original_);
            const QPointF frac((lensPos_.x() - oRect.left()) / oRect.width(),
                               (lensPos_.y() - oRect.top()) / oRect.height());
            const double scale = upscaled_.width() / double(original_.width());

            const QRectF srcPanel(px, py, kLensPanel, kLensPanel);
            if (original_.hasAlphaChannel())   // 原图也带 alpha 时与主图同垫背景
                fillMattingBackdrop(p, srcPanel);
            drawLensPanel(p, srcPanel, original_,
                          QPointF(frac.x() * original_.width(),
                                  frac.y() * original_.height()),
                          kLensPanel / (2 * kLensZoom), tr("原图"));
            const QRectF resultPanel(px + kLensPanel, py, kLensPanel, kLensPanel);
            if (upscaled_.hasAlphaChannel())
                fillMattingBackdrop(p, resultPanel);
            drawLensPanel(p, resultPanel, upscaled_,
                          QPointF(frac.x() * upscaled_.width(),
                                  frac.y() * upscaled_.height()),
                          kLensPanel * scale / (2 * kLensZoom), tr("处理结果"));
        }
    }
}

// 编辑态笔刷光标：半径按 zoom 投影成屏幕尺寸，圆/方两档（基类光标只画圆）。
// 智能笔没有笔刷半径：光标走系统箭头（syncEditCursor），不画圈。
void CompareCanvas::drawEditCursor(QPainter &p, const QRectF &disp) const
{
    if (editShape_ == EditShape::SmartPen)
        return;
    if (!brushMode() || !brushInside_ || image().isNull() || disp.isEmpty())
        return;
    const double r = brushRadius() * zoom();
    p.setPen(QPen(QColor(theme::kAccent), 1));
    p.setBrush(Qt::NoBrush);
    if (editShape_ == EditShape::Circle)
        p.drawEllipse(brushPos_, r, r);
    else
        p.drawRect(QRectF(brushPos_.x() - r, brushPos_.y() - r, r * 2, r * 2));
}

// 角标：黑底白字小圆角条，贴 anchor 底边（Upscayl 的左下/右下与面板底部标签同款）。
// clampTo 非空时把角标钳在这块区域内（分屏放大后 anchor 会滑出半区，标签得留住）。
void CompareCanvas::drawTag(QPainter &p, const QRectF &anchor, Qt::Alignment align,
                            const QString &text, const QRectF &clampTo) const
{
    QFont f = font();
    f.setPixelSize(11);
    const QFontMetrics fm(f);
    const int w = fm.horizontalAdvance(text) + 12;
    const int h = 18;
    const QRectF box = clampTo.isEmpty() ? QRectF(0, 0, width(), height()) : clampTo;
    double x = align == Qt::AlignLeft ? anchor.left()
                                      : (align == Qt::AlignRight ? anchor.right() - w
                                                                 : anchor.center().x() - w / 2.0);
    x = std::clamp(x, box.left() + 2.0, std::max(box.left() + 2.0, box.right() - w - 2.0));
    const double y = std::clamp(anchor.bottom() - h, box.top() + 2.0,
                                std::max(box.top() + 2.0, box.bottom() - h - 2.0));
    const QRectF tag(x, y, w, h);
    p.setPen(Qt::NoPen);
    p.setBrush(kTagBg);
    p.drawRoundedRect(tag, 4, 4);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(tag, Qt::AlignCenter, text);
}

// 放大镜面板：把 img 的 srcCenter ± srcHalf（自然像素）那块画进 panel。
// 源矩形越界时只画相交部分（同 Upscayl background-no-repeat 的空白边缘）。
void CompareCanvas::drawLensPanel(QPainter &p, const QRectF &panel, const QImage &img,
                                  const QPointF &srcCenter, double srcHalf,
                                  const QString &label) const
{
    const QRectF src(srcCenter.x() - srcHalf, srcCenter.y() - srcHalf, srcHalf * 2, srcHalf * 2);
    p.drawImage(panel, img, src);
    p.setPen(QPen(QColor(theme::kBorderStrong), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(panel);
    drawTag(p, panel.adjusted(0, 0, 0, -6), Qt::AlignHCenter, label);
}

void CompareCanvas::mousePressEvent(QMouseEvent *event)
{
    if (editMode_) {
        // 编辑态：笔刷全权（分割线/透镜不抢）；智能笔形状只认按下、不拖涂，落点自己处理。
        if (editShape_ == EditShape::SmartPen)
            pressSmartPen(event);
        else
            ImageCanvas::mousePressEvent(event);
        return;
    }
    if (!comparing()) {
        ImageCanvas::mousePressEvent(event);
        return;
    }
    if (view_ == View::Slider) {
        draggingDivider_ = true;
        const QRectF rect = displayRect(upscaled_);
        if (rect.width() > 0) {
            divider_ = std::clamp((event->position().x() - rect.left()) / rect.width(), 0.0, 1.0);
            update();
        }
        return;
    }
    // 分屏视图放大后：左键拖图 = 两半同步平移。
    if (view_ == View::Side && event->button() == Qt::LeftButton && canSidePan()) {
        panning_ = true;
        panPressView_ = event->position();
        panPressOrigin_ = sidePan_;
        updatePanCursor();
        event->accept();
    }
}

void CompareCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (editMode_) {
        ImageCanvas::mouseMoveEvent(event);
        return;
    }
    if (!comparing()) {
        ImageCanvas::mouseMoveEvent(event);
        return;
    }
    if (view_ == View::Slider) {
        if (draggingDivider_) {
            const QRectF rect = displayRect(upscaled_);
            if (rect.width() > 0) {
                divider_ = std::clamp((event->position().x() - rect.left()) / rect.width(), 0.0, 1.0);
                update();
            }
        }
        return;
    }
    if (view_ == View::Side) {
        if (panning_) {
            sidePan_ = panPressOrigin_ + (event->position() - panPressView_);
            clampSidePan();
            update();
        }
        return;
    }
    // 透镜视图：圆圈与放大镜跟光标走；出显示矩形即隐（lens-view.tsx 的 isWithinImage 口径）。
    if (view_ != View::Lens)
        return;
    lensPos_ = event->position();
    lensInside_ = displayRect(original_).contains(lensPos_);
    update();
}

void CompareCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (editMode_) {
        ImageCanvas::mouseReleaseEvent(event);
        return;
    }
    if (!comparing()) {
        ImageCanvas::mouseReleaseEvent(event);
        return;
    }
    draggingDivider_ = false;
    if (panning_) {
        panning_ = false;
        updatePanCursor();
    }
}

// 编辑态滚轮 = 调笔刷半径（屏幕像素口径，与尺寸滑杆同一个量）；智能笔没有笔刷半径，滚轮吃掉不传给基类。
void CompareCanvas::wheelEvent(QWheelEvent *event)
{
    if (editMode_ && brushMode()) {
        event->accept();
        if (editShape_ == EditShape::SmartPen)
            return;
        const int notches = int(std::lround(event->angleDelta().y() / 120.0));
        if (notches != 0)
            setEditBrushRadius(editScreenRadius_ + notches * std::max(1, editScreenRadius_ / 8));
        return;
    }
    // 对比态滚轮：缩放当前对比图（相对倍率，1 = 适应窗口）。基类 zoom_ 只服务单图态，
    // 这里不能交给它 —— 否则倍率变了、displayRect() 不认，用户看着像没反应。
    if (comparing() && zoomEnabled()) {
        event->accept();
        const double degrees = event->angleDelta().y() / 8.0 / 15.0;
        if (degrees == 0.0)
            return;
        const double next = std::clamp(viewZoom_ * std::pow(1.25, degrees), 0.25, 8.0);
        if (!qFuzzyCompare(next, viewZoom_)) {
            viewZoom_ = next;
            clampSidePan();     // 缩回适应窗口时平移自动归零
            updatePanCursor();
            update();
        }
        return;
    }
    ImageCanvas::wheelEvent(event);
}

void CompareCanvas::leaveEvent(QEvent *event)
{
    lensInside_ = false;
    update();
    ImageCanvas::leaveEvent(event);
}

