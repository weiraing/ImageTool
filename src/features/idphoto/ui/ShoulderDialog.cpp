#include "features/idphoto/ui/ShoulderDialog.h"

#include "ui/Theme.h"
#include "ui/widgets/DialogStyle.h"
#include "ui/widgets/DialogSize.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace idui {

namespace {

constexpr int kMarker = 16;   // 绘制尺寸（显示坐标，不随缩放变）
constexpr int kHitPad = 4;    // 命中区外扩 ⇒ 24×24，16px 方块在高分屏上太难点

// 牌子颜色：内侧（1/3）主题蓝、外侧（2/4）琥珀 —— 图例徽章与画布牌子同源，一眼能分开
// 「脖子边上的两块」和「肩膀外侧的两块」（校验规则正是拿外侧比内侧）。
QColor markerColor(int i)
{
    return QColor((i == 1 || i == 3) ? theme::kWarning : theme::kAccent);
}

} // namespace

// **故意不用 Q_OBJECT**（std::function 回调，免 moc），形制同 idui::BrushCanvas。
class ShoulderCanvas : public QWidget
{
public:
    explicit ShoulderCanvas(QWidget *parent = nullptr) : QWidget(parent)
    {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);   // 方向键微调要焦点
    }

    void setImage(const QImage &img)
    {
        img_ = img;
        recomputeDst();
        update();
    }
    void setFlags(const algo::ShoulderFlags &f)
    {
        flags_ = f;
        update();
    }
    const algo::ShoulderFlags &flags() const { return flags_; }

    void setMarkersVisible(bool on)
    {
        markersVisible_ = on;
        if (!on)
            selIdx_ = -1;
        update();
    }
    bool markersVisible() const { return markersVisible_; }

    int selected() const { return selIdx_; }
    void selectMarker(int i)
    {
        if (i < 0 || i > 3 || !markersVisible_)
            return;
        selIdx_ = i;
        setFocus(Qt::OtherFocusReason);
        update();
    }
    void nudgeSelected(int dx, int dy)
    {
        if (selIdx_ < 0 || !markersVisible_)
            return;
        const QPoint a = markerTopLeft(selIdx_);
        setMarkerTopLeft(selIdx_, QPointF(a.x() + dx, a.y() + dy));
        update();
        if (onFlagsChanged)
            onFlagsChanged();
    }

    // 牌子绘制矩形（显示坐标，已夹进控件）；i 越界 ⇒ 空
    QRect markerRect(int i) const
    {
        if (i < 0 || i > 3)
            return {};
        const double s = dispScale();
        if (s <= 0)
            return {};
        const QPoint sp = algo::shoulderPoint(markerTopLeft(i));
        const double cx = dst_.left() + sp.x() * s;
        const double cy = dst_.top() + sp.y() * s;
        QRect r(QPoint(qRound(cx) - kMarker / 2, qRound(cy) - kMarker / 2),
                QSize(kMarker, kMarker));
        // 牌子 2/4 的锚点在图像左右边缘（肩点 x = 0 / W−1），不夹会有一半画到控件外、
        // 数字被切掉、可点区域也跟着缩一半。
        const QRect lim = rect().adjusted(3, 3, -4, -4);
        if (lim.width() >= kMarker && lim.height() >= kMarker) {
            r.moveLeft(qBound(lim.left(), r.left(), lim.right() - kMarker + 1));
            r.moveTop(qBound(lim.top(), r.top(), lim.bottom() - kMarker + 1));
        }
        return r;
    }

    int hitTest(const QPoint &pos) const
    {
        int best = -1;
        double bestD = 0.0;
        for (int i = 0; i < 4; ++i) {
            const QRect r = markerRect(i);
            if (r.isNull() || !r.adjusted(-kHitPad, -kHitPad, kHitPad, kHitPad).contains(pos))
                continue;
            const QPoint c = r.center();
            const double d = std::hypot(double(pos.x() - c.x()), double(pos.y() - c.y()));
            if (best < 0 || d < bestD) {   // 两牌靠近时取最近的，别按序号先到先得
                bestD = d;
                best = i;
            }
        }
        return best;
    }

    std::function<void()> onFlagsChanged;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(theme::kCanvasBg));
        recomputeDst();
        if (img_.isNull())
            return;
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(dst_, img_);
        if (!markersVisible_)
            return;

        const double s = dispScale();
        const bool ok = algo::validateShoulderFlags(flags_) == algo::ShoulderError::None;

        // 每个牌子的水平参考线：颜色跟牌子一致，看得出这块牌子在哪一行、两块差多少
        for (int i = 0; i < 4; ++i) {
            const QRect r = markerRect(i);
            if (r.isNull())
                continue;
            QColor c = markerColor(i);
            c.setAlpha(170);
            p.setPen(QPen(c, 1, Qt::DotLine));
            p.drawLine(QPointF(dst_.left(), r.center().y()), QPointF(dst_.right(), r.center().y()));
        }
        // 目标线：两侧肩膀会被拉到这条水平线（= 两外侧肩点的中点）
        const double midDisp = dst_.top() + algo::shoulderMidY(flags_) * s;
        p.setPen(QPen(QColor(theme::kAccent), 1, Qt::DashLine));
        p.drawLine(QPointF(dst_.left(), midDisp), QPointF(dst_.right(), midDisp));

        QFont f = p.font();
        f.setBold(true);
        f.setPixelSize(11);
        p.setFont(f);
        for (int i = 0; i < 4; ++i) {
            const QRect r = markerRect(i);
            if (r.isNull())
                continue;
            p.fillRect(r, ok ? markerColor(i) : QColor(theme::kDanger));
            if (i == selIdx_) {
                p.setPen(QPen(QColor(255, 255, 255), 2));
                p.drawRect(r.adjusted(-2, -2, 1, 1));
            } else {
                p.setPen(QPen(QColor(255, 255, 255), 1));
                p.drawRect(r.adjusted(0, 0, -1, -1));
            }
            p.setPen(QColor(255, 255, 255));
            p.drawText(r, Qt::AlignCenter, QString::number(i + 1));
        }
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (!markersVisible_ || e->button() != Qt::LeftButton)
            return;
        const int i = hitTest(e->pos());
        if (i < 0)
            return;
        selIdx_ = i;
        dragIdx_ = i;
        dragOrigin_ = e->pos();
        dragAnchor_ = markerTopLeft(i);
        setFocus(Qt::MouseFocusReason);
        grabMouse();
        update();
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (dragIdx_ < 0) {
            const int h = markersVisible_ ? hitTest(e->pos()) : -1;
            if (h != hoverIdx_) {
                hoverIdx_ = h;
                setCursor(h >= 0 ? Qt::OpenHandCursor : Qt::PointingHandCursor);
                update();
            }
            return;
        }
        const double s = dispScale();
        if (s <= 0)
            return;
        // 增量式：按「按下点 → 当前点」的位移改锚点。不用「鼠标 − 牌子左上角」的偏移量，
        // 那样牌子被夹在图边后偏移量会失效，一拖就跳。
        const QPoint d = e->pos() - dragOrigin_;
        setMarkerTopLeft(dragIdx_, QPointF(dragAnchor_.x() + d.x() / s,
                                           dragAnchor_.y() + d.y() / s));
        update();
        if (onFlagsChanged)
            onFlagsChanged();
    }

    void mouseReleaseEvent(QMouseEvent *) override
    {
        if (dragIdx_ >= 0) {
            dragIdx_ = -1;
            releaseMouse();
            update();
        }
    }

    void leaveEvent(QEvent *) override
    {
        if (hoverIdx_ >= 0) {
            hoverIdx_ = -1;
            update();
        }
    }

    // 方向键微调选中的牌子（Shift ×5），数字键 1..4 选牌
    void keyPressEvent(QKeyEvent *e) override
    {
        if (!markersVisible_) {
            QWidget::keyPressEvent(e);
            return;
        }
        const int step = (e->modifiers() & Qt::ShiftModifier) ? 5 : 1;
        switch (e->key()) {
        case Qt::Key_Up:
            nudgeSelected(0, -step);
            return;
        case Qt::Key_Down:
            nudgeSelected(0, step);
            return;
        case Qt::Key_Left:
            nudgeSelected(-step, 0);
            return;
        case Qt::Key_Right:
            nudgeSelected(step, 0);
            return;
        case Qt::Key_1:
        case Qt::Key_2:
        case Qt::Key_3:
        case Qt::Key_4:
            selectMarker(e->key() - Qt::Key_1);
            return;
        default:
            break;
        }
        QWidget::keyPressEvent(e);
    }

    void resizeEvent(QResizeEvent *e) override
    {
        QWidget::resizeEvent(e);
        recomputeDst();
    }

private:
    void recomputeDst()
    {
        if (img_.isNull() || width() <= 0 || height() <= 0) {
            dst_ = QRectF();
            return;
        }
        const double s = std::min(double(width()) / img_.width(),
                                  double(height()) / img_.height());
        dst_ = QRectF((width() - img_.width() * s) / 2.0,
                      (height() - img_.height() * s) / 2.0,
                      img_.width() * s, img_.height() * s);
    }
    double dispScale() const
    {
        if (img_.isNull() || dst_.isEmpty())
            return 0.0;
        return dst_.width() / img_.width();
    }
    QPoint markerTopLeft(int i) const
    {
        switch (i) {
        case 0: return flags_.innerR;
        case 1: return flags_.outerR;
        case 2: return flags_.innerL;
        default: return flags_.outerL;
        }
    }
    void setMarkerTopLeft(int i, const QPointF &imgPos)
    {
        // 夹回图内：grabMouse 期间鼠标可以拖出控件（pos 为负 / 超界），负的 y 会
        // 一路传进 correctShoulders 的重映射循环，那里 scanLine(dy) 直接越界写崩。
        const int maxX = img_.width() - kMarker;
        const int maxY = img_.height() - kMarker;
        const QPoint c(qBound(0, qRound(imgPos.x()), qMax(0, maxX)),
                       qBound(0, qRound(imgPos.y()), qMax(0, maxY)));
        switch (i) {
        case 0: flags_.innerR = c; break;
        case 1: flags_.outerR = c; break;
        case 2: flags_.innerL = c; break;
        default: flags_.outerL = c; break;
        }
    }

    QImage img_;
    QRectF dst_;
    algo::ShoulderFlags flags_;
    int dragIdx_ = -1;
    int hoverIdx_ = -1;
    int selIdx_ = 0;
    QPoint dragOrigin_;
    QPoint dragAnchor_;
    bool markersVisible_ = true;
};


ShoulderDialog::ShoulderDialog(const QImage &image, QWidget *parent)
    : QDialog(parent)
    , src_(image)
{
    setWindowTitle(tr("肩膀位置矫正"));
    setModal(true);
    buildUi();
    resetFlagsToDefault();
    refreshButtons();

    setFixedWidth(std::max(scroll_->width() + 16, 380));   // 与滚动区/图例宽对齐（高度随内容）
    ui::fixDialogSizeToHint(this);
}

void ShoulderDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    tip_ = new QLabel(tr("移动肩膀位置标识牌至合适位置"));
    tip_->setObjectName(QStringLiteral("Lbl_Tip"));
    // 本窗唯一的整条主引导：沿用浅蓝信息条（Cut123 用户定稿），色值走公共件。
    tip_->setStyleSheet(ui::dialogStyle::noticeBar());
    root->addWidget(tip_);

    // 图例：序号做成小色块徽章，颜色与画布上的牌子一一对应（内=accent / 外=琥珀）；
    // 两列两行，380 宽也不挤。Lbl_Flag1..4 的文案去掉「1.」前缀（数字已由徽章承担）。
    auto *legendRow = new QHBoxLayout;
    legendRow->setSpacing(12);
    auto *legend = new QGridLayout;
    legend->setHorizontalSpacing(18);
    legend->setVerticalSpacing(4);
    const QString flagNames[4] = {tr("右肩膀内侧"), tr("右肩膀外侧"), tr("左肩膀内侧"),
                                  tr("左肩膀外侧")};
    for (int i = 0; i < 4; ++i) {
        auto *badge = new QLabel(QString::number(i + 1));
        badge->setObjectName(QStringLiteral("FlagBadge%1").arg(i + 1));
        badge->setAlignment(Qt::AlignCenter);
        badge->setStyleSheet(QStringLiteral(
            "background:%1;color:%2;font-size:10px;font-weight:600;border-radius:3px;"
            "min-width:14px;max-width:14px;min-height:14px;max-height:14px;")
                                 .arg(markerColor(i).name(),
                                      QLatin1String(theme::kSurface)));
        auto *lbl = new QLabel(flagNames[i]);
        lbl->setObjectName(QStringLiteral("Lbl_Flag%1").arg(i + 1));
        lbl->setStyleSheet(QStringLiteral("color:%1;font-size:12px;")
                               .arg(QString::fromLatin1(theme::kTextSecondary)));
        auto *cell = new QHBoxLayout;
        cell->setSpacing(6);
        cell->addWidget(badge);
        cell->addWidget(lbl);
        legend->addLayout(cell, i / 2, i % 2);
    }
    legendRow->addLayout(legend, 0);
    legendRow->addStretch(1);
    auto *hint = new QLabel(tr("方向键微调 1px，Shift 5px"));
    hint->setObjectName(QStringLiteral("Hint"));
    hint->setAlignment(Qt::AlignRight | Qt::AlignBottom);
    legendRow->addWidget(hint, 0);
    root->addLayout(legendRow);

    scroll_ = new QScrollArea;
    scroll_->setObjectName(QStringLiteral("ScrollBox"));
    scroll_->setWidgetResizable(true);
    // 滚动区钉到**照片尺寸**（上限 604×604 = DFM ScrollBox 的写死值）。
    scroll_->setFixedSize(std::min(604, src_.width() + 2), std::min(604, src_.height() + 2));
    canvas_ = new ShoulderCanvas;
    canvas_->setObjectName(QStringLiteral("Img_Shoulder"));
    canvas_->setImage(src_);
    canvas_->setToolTip(tr("拖动摆位；方向键 1px、Shift 5px，1-4 选牌"));
    scroll_->setWidget(canvas_);
    root->addWidget(scroll_, 0, Qt::AlignHCenter | Qt::AlignTop);

    // 实时状态行：拖动/微调时立刻显示两侧肩高与校验结果（原版只在点「矫正」后弹模态框）
    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("Lbl_Status"));
    status_->setMinimumHeight(18);
    root->addWidget(status_);

    canvas_->onFlagsChanged = [this] { updateStatus(); };

    auto *btns = new QHBoxLayout;
    btns->setSpacing(8);
    reloadBtn_ = new QPushButton(tr("撤销"));
    reloadBtn_->setObjectName(QStringLiteral("Btn_Reload"));
    reloadBtn_->setToolTip(tr("重摆标识牌"));
    reloadBtn_->setEnabled(false);
    runBtn_ = new QPushButton(tr("矫正"));
    runBtn_->setObjectName(QStringLiteral("Btn_Shoulder"));
    runBtn_->setToolTip(tr("拉平肩膀"));
    okBtn_ = new QPushButton(tr("确  定"));
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setDefault(true);
    okBtn_->setEnabled(false);
    auto *cancelBtn = new QPushButton(tr("取  消"));
    cancelBtn->setObjectName(QStringLiteral("Btn_Cancel"));
    cancelBtn->setAutoDefault(false);

    btns->addWidget(reloadBtn_);
    btns->addWidget(runBtn_);
    btns->addStretch(1);
    btns->addWidget(okBtn_);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    connect(runBtn_, &QPushButton::clicked, this, &ShoulderDialog::applyCorrectOrWarn);
    connect(reloadBtn_, &QPushButton::clicked, this, &ShoulderDialog::undoCorrection);
    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

void ShoulderDialog::resetFlagsToDefault()
{
    const QPair<int, int> est = algo::estimateShoulderRows(src_);
    canvas_->setFlags(algo::defaultShoulderFlags(src_.size(), est.first, est.second));
    canvas_->setMarkersVisible(true);
    canvas_->selectMarker(0);
    updateStatus();
}

algo::ShoulderFlags ShoulderDialog::flags() const
{
    return canvas_->flags();
}

void ShoulderDialog::setFlags(const algo::ShoulderFlags &f)
{
    canvas_->setFlags(f);
    updateStatus();
}

bool ShoulderDialog::markersVisible() const
{
    return canvas_ && canvas_->markersVisible();
}

// 门禁缝：牌子几何与选中态（ShoulderCanvas 无 Q_OBJECT，外部拿不到具体类型）
QRect ShoulderDialog::markerRect(int i) const
{
    return canvas_ ? canvas_->markerRect(i) : QRect();
}

int ShoulderDialog::hitTest(const QPoint &pos) const
{
    return canvas_ ? canvas_->hitTest(pos) : -1;
}

void ShoulderDialog::selectMarker(int i)
{
    if (canvas_)
        canvas_->selectMarker(i);
}

int ShoulderDialog::selectedMarker() const
{
    return canvas_ ? canvas_->selected() : -1;
}

void ShoulderDialog::nudgeSelected(int dx, int dy)
{
    if (!canvas_)
        return;
    canvas_->nudgeSelected(dx, dy);
    updateStatus();
}

QString ShoulderDialog::statusText() const
{
    return status_ ? status_->text() : QString();
}

void ShoulderDialog::updateStatus()
{
    if (!status_)
        return;
    if (corrected_ || !canvas_ || !canvas_->markersVisible()) {
        status_->clear();
        return;
    }
    const algo::ShoulderFlags f = canvas_->flags();
    const algo::ShoulderError e = algo::validateShoulderFlags(f);
    const QString danger =
        QStringLiteral("color:%1;font-weight:bold;").arg(QLatin1String(theme::kDanger));
    const QString muted =
        QStringLiteral("color:%1;").arg(QLatin1String(theme::kTextSecondary));
    if (e == algo::ShoulderError::OuterAboveInner) {
        status_->setText(tr("外侧不能高于内侧，请重新调整位置"));
        status_->setStyleSheet(danger);
        return;
    }
    if (e == algo::ShoulderError::TooSlanted) {
        status_->setText(tr("肩膀倾斜严重，无法校正"));
        status_->setStyleSheet(danger);
        return;
    }
    // 两侧肩点（外侧牌）的当前行与高差 —— 矫正会各拉一半到目标线
    const int yr = algo::shoulderPoint(f.outerR).y();
    const int yl = algo::shoulderPoint(f.outerL).y();
    status_->setText(tr("右肩 %1 · 左肩 %2 · 高差 %3px")
                         .arg(yr).arg(yl).arg(qAbs(yr - yl)));
    status_->setStyleSheet(muted);
}

algo::ShoulderError ShoulderDialog::tryCorrect()
{
    const algo::ShoulderError err = algo::validateShoulderFlags(canvas_->flags());
    if (err != algo::ShoulderError::None)
        return err;
    const QImage r = algo::correctShoulders(src_, canvas_->flags());
    if (r.isNull())
        return algo::ShoulderError::TooSlanted;   // 图非法 ⇒ 归到「无法校正」
    result_ = r;
    corrected_ = true;
    canvas_->setImage(result_);
    canvas_->setMarkersVisible(false);
    refreshButtons();
    updateStatus();
    return algo::ShoulderError::None;
}

void ShoulderDialog::undoCorrection()
{
    corrected_ = false;
    result_ = QImage();
    canvas_->setImage(src_);
    canvas_->setMarkersVisible(true);
    refreshButtons();
    updateStatus();
}

void ShoulderDialog::refreshButtons()
{
    runBtn_->setEnabled(!corrected_);
    reloadBtn_->setEnabled(corrected_);
    okBtn_->setEnabled(corrected_);
}

void ShoulderDialog::applyCorrectOrWarn()
{
    const algo::ShoulderError err = tryCorrect();
    if (err != algo::ShoulderError::None)
        showError(err);
}

void ShoulderDialog::showError(algo::ShoulderError e)
{
    if (e == algo::ShoulderError::OuterAboveInner) {
        // 原码 0x5D7908 逐字（GBK）：肩膀外侧不能高于肩膀内侧，\r请重新调整位置！
        QMessageBox::information(this, tr("提示"),
                                 tr("肩膀外侧不能高于肩膀内侧，\r请重新调整位置！"));
    } else if (e == algo::ShoulderError::TooSlanted) {
        // 原码 0x5D793C 逐字（GBK）：肩膀倾斜严重，无法校正！
        QMessageBox::information(this, tr("提示"), tr("肩膀倾斜严重，无法校正！"));
    }
}

} // namespace idui
