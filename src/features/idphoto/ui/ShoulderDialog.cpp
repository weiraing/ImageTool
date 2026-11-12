#include "features/idphoto/ui/ShoulderDialog.h"

#include "ui/Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace idui {

namespace {

constexpr int kMarker = 16;

} // namespace

// **故意不用 Q_OBJECT**（std::function 回调，免 moc），形制同 idui::BrushCanvas。
class ShoulderCanvas : public QWidget
{
public:
    explicit ShoulderCanvas(QWidget *parent = nullptr) : QWidget(parent)
    {
        setCursor(Qt::PointingHandCursor);
    }

    void setImage(const QImage &img)
    {
        img_ = img;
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
        update();
    }
    bool markersVisible() const { return markersVisible_; }

    std::function<void()> onFlagsChanged;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(Theme::kCanvasBg));
        if (img_.isNull()) {
            dst_ = QRectF();
            return;
        }
        const double s = std::min(double(width()) / img_.width(),
                                  double(height()) / img_.height());
        dst_ = QRectF((width() - img_.width() * s) / 2.0,
                      (height() - img_.height() * s) / 2.0,
                      img_.width() * s, img_.height() * s);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(dst_, img_);
        if (!markersVisible_)
            return;
        // 标识牌：flags_ 存**源图坐标**锚点（语义不变，algo 直接采样这些点）；
        const QPoint pts[4] = {flags_.innerR, flags_.outerR, flags_.innerL, flags_.outerL};
        QFont f = p.font();
        f.setBold(true);
        f.setPixelSize(11);
        for (int i = 0; i < 4; ++i) {
            const QPointF tl(dst_.left() + pts[i].x() * s, dst_.top() + pts[i].y() * s);
            const QRect r(tl.toPoint(), QSize(kMarker, kMarker));
            p.fillRect(r, QColor(Theme::kAccent));
            p.setPen(QPen(QColor(255, 255, 255), 1));
            p.drawRect(r.adjusted(0, 0, -1, -1));
            p.setPen(QColor(255, 255, 255));
            p.setFont(f);
            p.drawText(r, Qt::AlignCenter, QString::number(i + 1));
        }
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (!markersVisible_ || e->button() != Qt::LeftButton)
            return;
        dragIdx_ = hitTest(e->pos());
        if (dragIdx_ >= 0) {
            dragOff_ = e->pos() - markerDisplayTopLeft(dragIdx_);
            grabMouse();
        }
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (dragIdx_ < 0)
            return;
        // 屏幕坐标 → 源图坐标（贴合比例反算）；钳制仍发生在源图坐标系
        setMarkerTopLeft(dragIdx_, toSource(e->pos() - dragOff_));
        update();
        if (onFlagsChanged)
            onFlagsChanged();
    }

    void mouseReleaseEvent(QMouseEvent *) override
    {
        if (dragIdx_ >= 0) {
            dragIdx_ = -1;
            releaseMouse();
        }
    }

private:
    double dispScale() const
    {
        if (img_.isNull() || dst_.isEmpty())
            return 0.0;
        return dst_.width() / img_.width();
    }
    QPointF toSource(const QPointF &widgetPos) const
    {
        const double s = dispScale();
        if (s <= 0)
            return {};
        return QPointF((widgetPos.x() - dst_.left()) / s,
                       (widgetPos.y() - dst_.top()) / s);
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
    QPoint markerDisplayTopLeft(int i) const
    {
        const double s = dispScale();
        const QPoint p = markerTopLeft(i);
        return QPoint(qRound(dst_.left() + p.x() * s), qRound(dst_.top() + p.y() * s));
    }
    void setMarkerTopLeft(int i, const QPointF &imgPos)
    {
        // 夹回图内：grabMouse 期间鼠标可以拖出控件（pos 为负 / 超界），负的 y 会
        // 一路传进 correctShoulders 的重映射循环，那里 scanLine(dy) 直接越界写崩。
        const int maxX = img_.width() - kMarker, maxY = img_.height() - kMarker;
        const QPoint c(qBound(0, qRound(imgPos.x()), qMax(0, maxX)),
                       qBound(0, qRound(imgPos.y()), qMax(0, maxY)));
        switch (i) {
        case 0: flags_.innerR = c; break;
        case 1: flags_.outerR = c; break;
        case 2: flags_.innerL = c; break;
        default: flags_.outerL = c; break;
        }
    }
    int hitTest(const QPoint &pos) const
    {
        for (int i = 0; i < 4; ++i) {
            if (QRect(markerDisplayTopLeft(i), QSize(kMarker, kMarker)).contains(pos))
                return i;
        }
        return -1;
    }

    QImage img_;
    QRectF dst_;
    algo::ShoulderFlags flags_;
    int dragIdx_ = -1;
    QPoint dragOff_;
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
    adjustSize();
}

void ShoulderDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    tip_ = new QLabel(tr("移动肩膀位置标识牌至合适位置"));
    tip_->setObjectName(QStringLiteral("Lbl_Tip"));
    tip_->setStyleSheet(
        QStringLiteral("background:#E9F0FE;color:#16181C;font-weight:bold;"
                       "padding:3px 6px;border-radius:3px;"));
    root->addWidget(tip_);

    auto *legend = new QHBoxLayout;
    legend->setSpacing(16);
    auto *l1 = new QLabel(tr("1.右肩膀内侧"));
    l1->setObjectName(QStringLiteral("Lbl_Flag1"));
    auto *l2 = new QLabel(tr("2.右肩膀外侧"));
    l2->setObjectName(QStringLiteral("Lbl_Flag2"));
    auto *l3 = new QLabel(tr("3.左肩膀内侧"));
    l3->setObjectName(QStringLiteral("Lbl_Flag3"));
    auto *l4 = new QLabel(tr("4.左肩膀外侧"));
    l4->setObjectName(QStringLiteral("Lbl_Flag4"));
    legend->addWidget(l1);
    legend->addWidget(l2);
    legend->addWidget(l3);
    legend->addWidget(l4);
    legend->addStretch(1);
    root->addLayout(legend);

    scroll_ = new QScrollArea;
    scroll_->setObjectName(QStringLiteral("ScrollBox"));
    scroll_->setWidgetResizable(true);
    // 滚动区钉到**照片尺寸**（上限 604×604 = DFM ScrollBox）：原版写死 604×604，
    scroll_->setFixedSize(std::min(604, src_.width() + 2), std::min(604, src_.height() + 2));
    canvas_ = new ShoulderCanvas;
    canvas_->setObjectName(QStringLiteral("Img_Shoulder"));
    canvas_->setImage(src_);
    scroll_->setWidget(canvas_);
    root->addWidget(scroll_, 0, Qt::AlignHCenter | Qt::AlignTop);

    auto *btns = new QHBoxLayout;
    btns->setSpacing(8);
    reloadBtn_ = new QPushButton(tr("撤销"));
    reloadBtn_->setObjectName(QStringLiteral("Btn_Reload"));
    reloadBtn_->setToolTip(tr("放弃矫正，重摆标识牌"));
    reloadBtn_->setEnabled(false);
    runBtn_ = new QPushButton(tr("矫正"));
    runBtn_->setObjectName(QStringLiteral("Btn_Shoulder"));
    runBtn_->setToolTip(tr("按标识牌拉平两侧肩膀"));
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
}

algo::ShoulderFlags ShoulderDialog::flags() const
{
    return canvas_->flags();
}

void ShoulderDialog::setFlags(const algo::ShoulderFlags &f)
{
    canvas_->setFlags(f);
}

bool ShoulderDialog::markersVisible() const
{
    return canvas_ && canvas_->markersVisible();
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
    return algo::ShoulderError::None;
}

void ShoulderDialog::undoCorrection()
{
    corrected_ = false;
    result_ = QImage();
    canvas_->setImage(src_);
    canvas_->setMarkersVisible(true);
    refreshButtons();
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
