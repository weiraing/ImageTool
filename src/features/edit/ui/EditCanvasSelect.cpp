// EditCanvas 的实现分片 ④ —— 选区工具（画笔/橡皮/矩形/多边形/套索/智能笔）。
// 分层：事件骨架在 Input.cpp 只做「模式判定 + 分发」，本文件承接全部选区交互
//（press/move/release/key 五个入口）与选区渲染（提示点/进行中预览/圆环光标），
// 以及各工具的工作区光标工厂。
// ⚠️ 掩码变异点必须走 patchMaskOverlay(bbox)（增量）或置脏 maskOverlayDirty_（全量），
//    否则叠加层会画旧内容；「提交」一律经 commitMaskPolygon 收口。

#include "features/edit/ui/EditCanvasInternal.h"

#include <QGuiApplication>

#include <cmath>


using namespace editcanvas;

namespace {

// 各选区工具的工作区光标（用户定稿）：
//   画笔/橡皮 = 隐藏系统光标，画布内画「选区同色圆环」预览笔刷半径（见 paintBrushCursor）；
//   套索/多边形 = 深灰**指针**主体 + 右下角工具小徽标，较宽白描边 + 纤细箭头，热点=箭头尖；
//   矩形 = 精密十字；智能笔 = 黑色箭头。每个光标只造一次。
QCursor selectCursorForImpl(EditCanvas::SelectTool tool)
{
    static QCursor cache[6];
    const int idx = int(tool);
    if (idx < 0 || idx >= 6)
        return Qt::CrossCursor;
    if (!cache[idx].pixmap().isNull())
        return cache[idx];

    if (tool == EditCanvas::SelectTool::Brush || tool == EditCanvas::SelectTool::Eraser)
        return cache[idx] = QCursor(Qt::BlankCursor);

    const qreal dpr = qGuiApp ? qGuiApp->devicePixelRatio() : 1.0;
    constexpr int S = 24;   // 逻辑像素（缩小）
    QPixmap pm(int(S * dpr), int(S * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);

    // 套索/多边形/智能笔 = 指针主体（经典箭头形），热点 = 箭头尖 (3,3)。
    //   套索/多边形 = 深灰 + 右下角工具小徽标；智能笔 = 纯黑色无徽标（用户定稿）。
    //   外圈宽白描边（亮暗底都能看清）+ 纤细箭头主体。
    if (tool == EditCanvas::SelectTool::Lasso || tool == EditCanvas::SelectTool::Polygon
        || tool == EditCanvas::SelectTool::SmartPen) {
        // 箭头围绕尖端 (3,3) 收窄 ~12%，只缩主体、保留白边视觉宽度，热点不动。
        static const QPolygonF kArrow = {
            QPointF(3, 3), QPointF(3, 15.4), QPointF(6.9, 12.4), QPointF(9.3, 17.6),
            QPointF(11.7, 16.5), QPointF(9.1, 11.4), QPointF(14.1, 11.4)
        };
        const QColor body = tool == EditCanvas::SelectTool::SmartPen
            ? QColor(0, 0, 0)               // 智能笔 = 黑色箭头
            : QColor(70, 70, 70);           // 套索/多边形 = 深灰
        // 宽白描边打底（2.8），再细主体色描边(0.6)+填充 —— 白边宽、箭头细
        p.setPen(QPen(Qt::white, 2.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(kArrow);
        p.setPen(QPen(body, 0.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(body);
        p.drawPolygon(kArrow);

        // 右下角徽标：宽白描边打底 + 细主体色勾形（智能笔无徽标）
        auto glyph = [&](const QPen &pen) {
            if (tool == EditCanvas::SelectTool::SmartPen)
                return;   // 黑色箭头无徽标
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            if (tool == EditCanvas::SelectTool::Lasso) {
                p.drawEllipse(QPointF(18.5, 17.0), 3.2, 2.6);   // 绳圈
                p.drawLine(QPointF(16.5, 19.5), QPointF(15.4, 21.5));   // 甩尾
            } else {
                p.drawLine(QPointF(17.5, 14.0), QPointF(17.5, 21.0));   // 旗杆
                p.drawPolygon(QPolygonF({ QPointF(17.5, 14.5), QPointF(22.5, 16.5),
                                          QPointF(17.5, 18.5) }));   // 三角旗
            }
        };
        glyph(QPen(Qt::white, 2.8));
        glyph(QPen(QColor(70, 70, 70), 1.0));
        p.end();

        cache[idx] = QCursor(pm, 3, 3);
        return cache[idx];
    }

    // 矩形 = 精密十字：先描白边再描深灰线，任何底色都看得清。
    // 热点 (8,8)。
    p.setPen(QPen(Qt::white, 3));
    p.drawLine(1, 8, 14, 8);
    p.drawLine(8, 1, 8, 14);
    p.setPen(QPen(QColor(70, 70, 70), 1));
    p.drawLine(1, 8, 14, 8);
    p.drawLine(8, 1, 8, 14);
    p.end();

    cache[idx] = QCursor(pm, 8, 8);
    return cache[idx];
}

// 选区虚线描边的统一笔（黑衬 + 白虚线两遍描）：进行中预览与提交后选区同一套视觉。
// cosmetic 笔 —— 虚线规格恒为屏幕像素，不随缩放变化。静态（不闪不动画）。
void antsStroke(QPainter &p, const QPainterPath &path)
{
    QPen black(QColor(0, 0, 0, 150), 1.0);
    black.setCosmetic(true);
    p.setPen(black);
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    QPen white(Qt::white, 1.0, Qt::CustomDashLine);
    white.setCosmetic(true);
    white.setDashPattern({ 3.0, 3.0 });
    p.setPen(white);
    p.drawPath(path);
}

// 多边形/套索共用的起点圆盘（浅灰填充）：圈内 = 光标再移动即自动确认 / 单击确认。
void drawStartDisc(QPainter &p, const QPointF &c)
{
    p.setPen(QPen(QColor(90, 90, 90, 160), 1.0));
    p.setBrush(QColor(214, 214, 214, 150));   // 浅灰
    p.drawEllipse(c, kSnapClosePx, kSnapClosePx);
}

// 起点圆盘是圆，闭合判定必须同样用欧氏距离。用曼哈顿距离会变成内接菱形（45° 方向
// 半径缩到 kSnapClosePx/√2），光标看着在圆盘里却不闭合 —— 斜着绕回起点时最明显。
bool inStartDisc(const QPointF &a, const QPointF &b)
{
    return std::hypot(a.x() - b.x(), a.y() - b.y()) <= kSnapClosePx;
}

} // namespace

QCursor EditCanvas::selectCursorFor(SelectTool tool)
{
    return selectCursorForImpl(tool);
}

// ═══════════ 按下：六工具分发（骨架在 Input.cpp，只做模式判定后调到这里） ═══════════

bool EditCanvas::pressSelectTool(QMouseEvent *event)
{
    // 模式互斥：裁剪取景 / 文字框选 / 绘制工具激活时，选区工具不接管。
    if (cropping_ || textBoxMode_ || drawTool_ != DrawTool::None)
        return false;

    // 图片外的灰色工作区不产生选区：不起框、不落笔、不记提示点（点在图外却夹到图边起框）。
    if (!hitImage(event->position()))
        return true;

    // 智能笔：左键 = 正点、右键/Ctrl+左键 = 负点。⚠️ 必须在「非左键就 return」之前处理
    //（负点走右键），所以智能笔要先于其余工具的左键判定。
    if (selectTool_ == SelectTool::SmartPen) {
        const bool right = event->button() == Qt::RightButton;
        const bool left = event->button() == Qt::LeftButton;
        if (!left && !right)
            return false;
        const bool negative = right || (event->modifiers() & Qt::ControlModifier);
        smartPts_ << clampImagePt(viewToImage(event->position()));
        smartLabels_ << (negative ? 0 : 1);
        update();
        emit smartPromptChanged();
        return true;
    }

    if (event->button() != Qt::LeftButton)
        return false;

    const QPointF ip = viewToImage(event->position());
    const QPoint pt = clampImagePt(ip);

    switch (selectTool_) {
    case SelectTool::Brush:
    case SelectTool::Eraser:
        painting_ = true;
        lastImgPt_ = pt;
        if (selectTool_ == SelectTool::Brush)
            algo::maskDrawCircle(mask_, pt, brushRadius_);
        else
            algo::maskEraseCircle(mask_, pt, brushRadius_);
        patchMaskOverlay(QRect(pt.x() - brushRadius_, pt.y() - brushRadius_,
                               brushRadius_ * 2 + 1, brushRadius_ * 2 + 1));
        brushHoverSeen_ = true;
        brushHoverPt_ = ip;   // 圆环光标跟着笔走（未夹取：出图仍跟随）
        emit maskChanged();
        update();
        break;
    case SelectTool::Rect:
        selectingRect_ = true;
        selectStart_ = pt;
        selectCur_ = pt;
        update();
        break;
    case SelectTool::Lasso:
        // 三段式：第一次单击 = 定起点；再次单击 = 确认选区（闭合）。
        // 中间不用按住鼠标，移动即轨迹；回起点圈内自动确认（见 maybeSnapClose）。
        if (lassoActive_) {
            finishLasso();
            break;
        }
        lassoActive_ = true;
        lassoLeftStart_ = false;
        lassoPts_.clear();
        lassoPts_ << pt;
        selectCur_ = pt;
        update();
        break;
    case SelectTool::Polygon:
        // 点回起点闭合（悬停入圈会自动确认，这里是兜底）；双击/Enter 同效。
        if (polygonActive_ && !polyPts_.isEmpty()
            && inStartDisc(imageToView(polyPts_.first()), event->position())) {
            finishPolygon();
            break;
        }
        if (!polygonActive_) {
            polygonActive_ = true;
            polygonLeftStart_ = false;
            polyPts_.clear();
        }
        polyPts_ << pt;
        selectCur_ = pt;
        update();
        break;
    case SelectTool::SmartPen:
        // 智能笔在上方分支已 return。⚠️ 仍必须显式列出：本 switch 没有 default，
        // 漏一个枚举值就是 -Wswitch 警告（0 警告是验收线）。
        break;
    }
    return true;
}

// ═══════════ 移动：涂抹 / 矩形拖拽 / 套索轨迹 / 多边形橡皮筋 / 圆环悬停 ═══════════

bool EditCanvas::moveSelectTool(QMouseEvent *event, const QPointF &ip, const QPoint &pt)
{
    if (painting_) {
        // 落笔坐标不夹取：拖出图片再拖回来只画真实轨迹，不会沿图边刷出一条。
        const QPoint raw(int(std::lround(ip.x())), int(std::lround(ip.y())));
        const QPoint from = lastImgPt_;
        lastImgPt_ = raw;
        // 笔画线段的包围盒（含半径）—— 增量重铺这一块的叠加缓存
        const QRect strokeImg = QRect(from, raw).normalized().adjusted(
            -brushRadius_, -brushRadius_, brushRadius_, brushRadius_);
        brushHoverSeen_ = true;
        brushHoverPt_ = ip;   // 圆环光标跟着笔走（未夹取：出图仍跟随）
        if (!strokeImg.intersects(QRect(QPoint(0, 0), mask_.size()))) {
            // 整段在图外：不落笔也不发信号（否则会沿图边刷出一条）
            updateCursorRect(brushRingRect(ip));
            return true;
        }
        if (selectTool_ == SelectTool::Brush)
            algo::maskDrawLine(mask_, from, raw, brushRadius_);
        else
            algo::maskEraseLine(mask_, from, raw, brushRadius_);
        patchMaskOverlay(strokeImg);
        emit maskChanged();
        // 局部重铺：笔画区 ∪ 圆环区（旧区由 updateCursorRect 自动并入）
        updateCursorRect(brushRingRect(ip).united(
            QRectF(imageToView(strokeImg.topLeft()), imageToView(strokeImg.bottomRight()))
                .normalized().toAlignedRect()));
        return true;
    }
    if (selectingRect_) {
        selectCur_ = pt;
        if (event->modifiers() & Qt::ShiftModifier) {
            // 主流（Photoshop）约定：Shift = 正方形（取较长边，方向随拖拽象限）。
            const QPoint d = selectCur_ - selectStart_;
            const int side = std::max(std::abs(d.x()), std::abs(d.y()));
            const QPoint dir(d.x() < 0 ? -1 : 1, d.y() < 0 ? -1 : 1);
            selectCur_ = clampImagePt(QPointF(selectStart_ + QPoint(dir.x() * side, dir.y() * side)));
        }
        updateCursorRect(livePreviewRect());
        return true;
    }
    if (lassoActive_) {
        // 轨迹跟随（不用按住鼠标）：采样抽稀每 2 像素记一个点；回起点圈内自动确认。
        if (lassoPts_.isEmpty()
            || (QPoint(pt - lassoPts_.last()).manhattanLength() > 2))
            lassoPts_ << pt;
        selectCur_ = pt;
        if (!inStartDisc(imageToView(lassoPts_.first()), imageToView(pt)))
            lassoLeftStart_ = true;
        maybeSnapClose();
        if (lassoActive_)   // 确认过就走 finishLasso 的整幅刷新了
            updateCursorRect(livePreviewRect());
        return true;
    }
    if (polygonActive_) {
        selectCur_ = pt;
        if (!polyPts_.isEmpty()
            && !inStartDisc(imageToView(polyPts_.first()), imageToView(pt)))
            polygonLeftStart_ = true;
        if (!polyPts_.isEmpty() && (event->modifiers() & Qt::ShiftModifier)) {
            // 主流（Photoshop）约定：Shift = 45° 角度吸附（从上一个顶点出发）。
            const QPointF d = selectCur_ - polyPts_.last();
            constexpr double kStep = 3.1415926535897932346 / 4.0;
            const double ang = std::round(std::atan2(d.y(), d.x()) / kStep) * kStep;
            const double len = std::hypot(d.x(), d.y());
            selectCur_ = clampImagePt(polyPts_.last()
                + QPointF(std::cos(ang) * len, std::sin(ang) * len));
        }
        maybeSnapClose();   // 光标入起点圆盘（浅灰）→ 自动确认
        if (polygonActive_)
            updateCursorRect(livePreviewRect());
        return true;
    }
    if ((selectTool_ == SelectTool::Brush || selectTool_ == SelectTool::Eraser)
        && !spacePan_) {
        // 圆环光标的悬停位（隐藏系统光标，画布内画与选区同色的细线圆预览笔刷半径）
        brushHoverSeen_ = true;
        brushHoverPt_ = ip;   // 未夹取：出图片区仍在工作区内时圆环继续跟随
        updateCursorRect(brushRingRect(ip));
        return true;
    }
    return false;
}

// ═══════════ 松开 ═══════════

bool EditCanvas::releaseSelectTool(QMouseEvent *event)
{
    Q_UNUSED(event);
    if (painting_) {
        painting_ = false;
        emit maskChanged();
        emit maskCommitted();
        return true;
    }
    if (selectingRect_) {
        selectingRect_ = false;
        const QRect r = QRect(selectStart_, selectCur_).normalized();
        if (r.width() > 0 && r.height() > 0) {
            const QRect clipped = r.intersected(QRect(0, 0, image_.width(), image_.height()));
            algo::maskFillRect(mask_, clipped);
            patchMaskOverlay(clipped);
            cursorLastRect_ = QRect();   // 预览消失，全幅刷新后重置局部重铺记录
            emit maskChanged();
            emit maskCommitted();
        }
        update();
        return true;
    }
    if (lassoActive_) {
        // 三段式：松手**不**做任何事 —— 轨迹继续跟随鼠标，靠「回起点入圈 / 再击」确认。
        update();
        return true;
    }
    return false;
}

// ═══════════ 双击 / 悬停离开 ═══════════

void EditCanvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (polygonActive_) {
        finishPolygon();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}
// 鼠标离开画布：圆环光标消失（悬停态只在鼠标真正在画布上时成立）。
// 只重铺圆环那一小块 —— 整幅刷的话边界出入会带出可感的滞后。
void EditCanvas::leaveEvent(QEvent *event)
{
    if (brushHoverSeen_) {
        brushHoverSeen_ = false;
        update(brushRingRect(brushHoverPt_));
        cursorLastRect_ = QRect();
    }
    QWidget::leaveEvent(event);
}

// ═══════════ 键盘：退点 / 确认 / 取消 ═══════════

bool EditCanvas::keySelectTool(QKeyEvent *event)
{
    if (polygonActive_
        && (event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete)) {
        // 退一步：撤掉最后一个顶点；全退光自动退出进行态（与 Esc 不同的温和后悔键）。
        polyPts_.removeLast();
        if (polyPts_.isEmpty())
            polygonActive_ = false;
        update();
        return true;
    }
    if (polygonActive_
        && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        finishPolygon();
        return true;
    }
    if (event->key() == Qt::Key_Escape) {
        if (polygonActive_) {
            polygonActive_ = false;
            polygonLeftStart_ = false;
            polyPts_.clear();
            cursorLastRect_ = QRect();
            update();
            return true;
        }
        if (selectingRect_) {
            selectingRect_ = false;
            update();
            return true;
        }
        if (lassoActive_) {
            lassoActive_ = false;
            lassoLeftStart_ = false;
            lassoPts_.clear();
            cursorLastRect_ = QRect();
            update();
            return true;
        }
    }
    return false;
}

// ═══════════ 提交收口 ═══════════

// 套索/多边形共用的落掩码收口：≥3 点填掩码 + 局部重铺 + 双信号。返回是否真的提交。
bool EditCanvas::commitMaskPolygon(const QVector<QPoint> &pts)
{
    if (pts.size() < 3)
        return false;
    algo::maskFillPolygon(mask_, pts);
    patchMaskOverlay(QPolygon(pts).boundingRect());
    cursorLastRect_ = QRect();   // 预览已消失，全幅刷新后重置局部重铺记录
    emit maskChanged();
    emit maskCommitted();
    return true;
}
void EditCanvas::finishPolygon()
{
    if (!commitMaskPolygon(polyPts_)) {
        polygonActive_ = false;
        polyPts_.clear();
        update();
        return;
    }
    polygonActive_ = false;
    polyPts_.clear();
    update();
}
void EditCanvas::finishLasso()
{
    // 不足 3 点（例如刚定起点就误双击）：忽略这次确认，轨迹继续
    if (!commitMaskPolygon(lassoPts_))
        return;
    lassoActive_ = false;
    lassoPts_.clear();
    update();
}
void EditCanvas::maybeSnapClose()
{
    // 光标进入起点圆盘（浅灰，半径 kSnapClosePx）即自动确认 —— 多边形与套索共用判定。
    // ⚠️ ≥3 点才生效：刚定完起点时光标就在圈内，不能立刻把退化路径提交掉。
    const QPointF cur = imageToView(selectCur_);
    if (lassoActive_ && lassoLeftStart_ && lassoPts_.size() >= 3
        && inStartDisc(imageToView(lassoPts_.first()), cur))
        finishLasso();
    else if (polygonActive_ && polygonLeftStart_ && polyPts_.size() >= 3
             && inStartDisc(imageToView(polyPts_.first()), cur))
        finishPolygon();
}

// ═══════════ 光标贴身绘制的局部重铺 ═══════════

// 刷「上次区域 ∪ 本次区域」并记录。r 传无效矩形 = 只清记录（调用方刚做过整幅刷新）。
void EditCanvas::updateCursorRect(const QRect &r)
{
    if (cursorLastRect_.isValid())
        update(cursorLastRect_.united(r));
    else if (r.isValid())
        update(r);
    cursorLastRect_ = r;
}
// 圆环光标的绘制区域：圆环半径（含描边）+ 中心记号的包围盒，再留抗锯齿余量。
QRect EditCanvas::brushRingRect(const QPointF &imgPt) const
{
    const QPointF c = imageToView(imgPt);
    const qreal m = qMax(3.0, brushRadius_ * zoom_) + 6.0;
    return QRect(int(c.x() - m), int(c.y() - m), int(2 * m) + 2, int(2 * m) + 2);
}
// 进行中预览（套索轨迹/多边形折线/矩形框 + 起点盘 + 橡皮筋）的包围盒（控件坐标）。
QRect EditCanvas::livePreviewRect() const
{
    QRectF box;
    auto add = [&box](const QPointF &v) {
        box = box.isNull() ? QRectF(v, QSizeF(1, 1)) : box.united(QRectF(v, QSizeF(1, 1)));
    };
    if (lassoActive_) {
        for (const QPoint &pt : lassoPts_)
            add(imageToView(pt));
    } else if (polygonActive_) {
        for (const QPoint &pt : polyPts_)
            add(imageToView(pt));
        add(imageToView(selectCur_));
    } else if (selectingRect_) {
        add(imageToView(selectStart_));
        add(imageToView(selectCur_));
    }
    if (box.isNull())
        return QRect();
    constexpr qreal kPad = kSnapClosePx + 8.0;   // 起点盘半径 + 虚线/抗锯齿余量
    box.adjust(-kPad, -kPad, kPad, kPad);
    return QRect(int(box.left()), int(box.top()), int(box.width()) + 1, int(box.height()) + 1);
}

// ═══════════ 选区渲染（paintEvent 按叠放次序调用） ═══════════

// 智能笔的提示点：正点 = 绿圈 + 十字（「要这个」），负点 = 蓝圈 + 横杠（「不要这个」）。
// ⚠️ 画在选区叠加**之上**（点必须一直看得见）。圈半径固定 7 逻辑像素不随缩放变。
void EditCanvas::paintSmartPoints(QPainter &p, const QRectF &ir)
{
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
// 进行中的选区预览：矩形框 / 套索轨迹 / 多边形折线（含橡皮筋），套索与多边形另画
// 浅灰起点圆盘。虚线描边与提交后选区同一套视觉语言。
void EditCanvas::paintLiveSelection(QPainter &p)
{
    p.save();
    QPainterPath path;
    if (selectingRect_) {
        path.addRect(QRectF(QPointF(imageToView(selectStart_)),
                            QPointF(imageToView(selectCur_))).normalized());
        antsStroke(p, path);
    } else if (lassoActive_ && lassoPts_.size() > 1) {
        QPolygonF poly;
        for (const QPoint &pt : lassoPts_)
            poly << imageToView(pt);
        path.addPolygon(poly);
        antsStroke(p, path);
        drawStartDisc(p, poly.first());
    } else if (polygonActive_ && !polyPts_.isEmpty()) {
        QPolygonF poly;
        for (const QPoint &pt : polyPts_)
            poly << imageToView(pt);
        path.addPolygon(poly);
        path.lineTo(imageToView(selectCur_));   // 橡皮筋：最后顶点 → 光标
        antsStroke(p, path);
        if (polyPts_.size() >= 3)
            drawStartDisc(p, poly.first());
    }
    p.restore();
}
// 画笔/橡皮的圆环光标：细线圆 = 笔刷半径预览，颜色与选区叠加一致（掩码红），深色衬底
// 保证亮底清晰；中心记号定位（画笔 = 加号，橡皮 = 减号）。系统光标已被 selectCursorFor 藏掉。
void EditCanvas::paintBrushCursor(QPainter &p)
{
    if (!brushHoverSeen_ || panning_ || spacePan_ || image_.isNull())
        return;
    if (selectTool_ != SelectTool::Brush && selectTool_ != SelectTool::Eraser)
        return;
    if (cropping_ || textBoxMode_ || drawTool_ != DrawTool::None)
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPointF c = imageToView(brushHoverPt_);
    const qreal r = qMax(3.0, brushRadius_ * zoom_);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 150), 2.6));
    p.drawEllipse(c, r + 0.5, r + 0.5);
    p.setPen(QPen(QColor(maskTint_.red(), maskTint_.green(), maskTint_.blue(), 235), 1.4));   // 与选区叠加同色
    p.drawEllipse(c, r + 0.5, r + 0.5);
    // 中心记号：画笔 = 加号，橡皮 = 减号（「去掉」的语义）
    const bool plus = selectTool_ != SelectTool::Eraser;
    p.setPen(QPen(QColor(0, 0, 0, 150), 2.2));
    p.drawLine(c + QPointF(-4.0, 0), c + QPointF(4.0, 0));
    if (plus)
        p.drawLine(c + QPointF(0, -4.0), c + QPointF(0, 4.0));
    p.setPen(QPen(QColor(maskTint_.red(), maskTint_.green(), maskTint_.blue(), 235), 1.1));
    p.drawLine(c + QPointF(-4.0, 0), c + QPointF(4.0, 0));
    if (plus)
        p.drawLine(c + QPointF(0, -4.0), c + QPointF(0, 4.0));
    p.restore();
}
