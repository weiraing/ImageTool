#include "ui/widgets/CanvasPane.h"

#include "ui/ImageCanvas.h"
#include "ui/Theme.h"

#include <QAbstractButton>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <QSpacerItem>
#include <QVBoxLayout>
#include <QVector>

namespace {
// 标题行的行高 = 行内控件的高度（theme::kHeadButtonHeight）。标题本身只有 ~14（11px 的
// #PanelTitle），行高实际由控件决定；两个窗格都用这一个值，两行表头才天然对齐。
constexpr int kHeadButtonHeight = theme::kHeadButtonHeight;

// 功能钮统一挂一个空槽位：宽固定、高跟标题行，按钮在槽内居中，页面不必自己拼间距。
QWidget *makeHeadSlot(QWidget *child, int h)
{
    auto *slot = new QWidget;
    slot->setObjectName(QStringLiteral("HeadButtonSlot"));
    slot->setFixedSize(theme::kHeadSlotWidth, h);
    if (child) {
        auto *lay = new QHBoxLayout(slot);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(0);
        lay->addWidget(child, 0, Qt::AlignCenter);
    }
    return slot;
}

}   // namespace

CanvasPane::CanvasPane(const QString &title, ImageCanvas *canvas, QWidget *parent)
    : QWidget(parent)
    , canvas_(canvas)
{
    auto *box = new QVBoxLayout(this);
    rootBox_ = box;
    box->setContentsMargins(0, 0, 0, 0);
    // 标题行 → 画布 的间距走 theme::kPaneSpacing：左栏图片列表用的是同一个值，
    // 两边内容才会从同一条水平线开始（改这个值要连 ImageListPanel 一起改，见 Theme.h）。
    box->setSpacing(theme::kPaneSpacing);

    title_ = new QLabel(title);
    title_->setObjectName(QStringLiteral("PanelTitle"));
    // 标题自己也要钉高度：行的实际高度 = 行内**最高**那一项，只要有一项超过 24（比如漏了
    // inHead 的文字按钮），整行就会被顶高、标题墨迹跟着下移。钉住之后行高恒为 24。
    title_->setFixedHeight(headH_);

    // 标题行右端的缩放入口，直接驱动本窗格的画布（双窗格页各自控制自己那张图）。
    // 2026-11-28 风格与超分预览标题行统一（viewBtn：30×30、20px 图标、无边框悬停底）——
    // 显示缩放键的只有马赛克/形状/证件照三页，原先 iconButton 的描边框与其余平底钮不搭。
    // ⚠️ 仍是 QPushButton + accessibleName 契约（iconfitgate 按「适应窗口」定位验字形）。
    auto *fitBtn = new QPushButton;
    fitBtn->setProperty("viewBtn", true);
    fitBtn->setIcon(theme::icon(QStringLiteral("fitFrame"), 20, QColor(theme::kText)));
    fitBtn->setIconSize(QSize(20, 20));
    fitBtn->setFixedSize(30, 30);
    fitBtn->setToolTip(CanvasPane::tr("适应窗口"));
    fitBtn->setAccessibleName(CanvasPane::tr("适应窗口"));
    fitBtn->setCursor(Qt::PointingHandCursor);
    fitBtn_ = fitBtn;

    // accessibleName 仍是「原始比例」—— 自动化脚本按它定位，别改成「1:1」。
    actualBtn_ = new QPushButton;
    actualBtn_->setProperty("viewBtn", true);
    actualBtn_->setIcon(theme::icon(QStringLiteral("actualSize"), 20, QColor(theme::kText)));
    actualBtn_->setIconSize(QSize(20, 20));
    actualBtn_->setFixedSize(30, 30);
    actualBtn_->setToolTip(CanvasPane::tr("原始比例"));
    actualBtn_->setAccessibleName(CanvasPane::tr("原始比例"));
    actualBtn_->setCursor(Qt::PointingHandCursor);

    head_ = new QHBoxLayout;
    head_->setContentsMargins(0, 0, 0, 0);
    head_->setSpacing(theme::kHeadSlotGap);
    head_->addWidget(title_);
    head_->addStretch(1);
    head_->addWidget(makeHeadSlot(fitBtn, headH_), 0, Qt::AlignVCenter);
    head_->addWidget(makeHeadSlot(actualBtn_, headH_), 0, Qt::AlignVCenter);
    box->addLayout(head_);

    box->addWidget(canvas_, 1);

    // fitView / zoomTo 内部都挡了「没有图」的情况，这里不用再判 hasImage
    connect(fitBtn, &QPushButton::clicked, canvas_, &ImageCanvas::fitView);
    connect(actualBtn_, &QPushButton::clicked, this,
            [this] { canvas_->zoomTo(1.0 / canvas_->zoom()); });
}

// 泛化内容重载：没有 ImageCanvas 就没有缩放联动，标题行只留标题（hwsim 的滑动多页预览）。
CanvasPane::CanvasPane(const QString &title, QWidget *content, QWidget *parent)
    : QWidget(parent)
{
    auto *box = new QVBoxLayout(this);
    rootBox_ = box;   // 泛化重载也要记住根布局，否则 setHeadSpacing(0) 失效、标题带比其余页高 4px。
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(theme::kPaneSpacing);

    title_ = new QLabel(title);
    title_->setObjectName(QStringLiteral("PanelTitle"));
    title_->setFixedHeight(headH_);

    head_ = new QHBoxLayout;
    head_->setContentsMargins(0, 0, 0, 0);
    head_->setSpacing(theme::kHeadSlotGap);
    head_->addWidget(title_);
    head_->addStretch(1);
    box->addLayout(head_);

    box->addWidget(content, 1);
}

void CanvasPane::setZoomControlsVisible(bool on)
{
    if (fitBtn_ && fitBtn_->parentWidget())
        fitBtn_->parentWidget()->setVisible(on);
    if (actualBtn_ && actualBtn_->parentWidget())
        actualBtn_->parentWidget()->setVisible(on);
}

void CanvasPane::setHeadHeight(int h)
{
    if (h <= 0 || h == headH_)
        return;
    headH_ = h;
    title_->setFixedHeight(h);
    // 缩放两钮不跟行高走：viewBtn 固定 30×30（2026-11-28 与超分标题行统一），行高由标题钉。
    for (int i = 0; i < head_->count(); ++i) {
        QWidget *w = head_->itemAt(i)->widget();
        if (w && w->objectName() == QStringLiteral("HeadButtonSlot"))
            w->setFixedHeight(h);
    }
}

void CanvasPane::setHeadSpacing(int px)
{
    if (rootBox_)
        rootBox_->setSpacing(px);
}

void CanvasPane::setHeadVShift(int px)
{
    // 墨迹下移 px = 文字居中区域整体下移 2*px（QLabel 在 contentsRect 里垂直居中，
    // 上边距 2*px 使度量中心落在 32-px、墨迹中心 ≈ 32-px-1，对准可见条带正中）。
    headVShift_ = px;
    title_->setContentsMargins(2, px * 2, 2, 0);
}

void CanvasPane::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 样式表 polish 会把 QLabel 的 contentsMargins 冲回默认 0；切页后重钉一次，
    // 保证各模块标题墨迹落在同一条线上（泛化窗格与 ImageCanvas 窗格 polish 时机不同）。
    if (title_ && headVShift_ > 0)
        title_->setContentsMargins(2, headVShift_ * 2, 2, 0);
}

void CanvasPane::setHeadPadding(int px)
{
    if (head_)
        head_->setContentsMargins(px, 0, px, 0);
}

void CanvasPane::setTitle(const QString &title)
{
    title_->setText(title);
}

void CanvasPane::addHeadWidget(QWidget *w)
{
    if (!w)
        return;
    // 单颗按钮直接挂行时补一层等宽槽位；成排传入的按钮行在 normalizeHeadRow() 里逐颗包。
    if (qobject_cast<QAbstractButton *>(w)) {
        w = makeHeadSlot(w, headH_);
    } else if (auto *lay = qobject_cast<QHBoxLayout *>(w->layout())) {
        normalizeHeadRow(w, lay);
    }
    // 标题行内的功能控件统一钉行高并标记 inHead（QSS 只对 QPushButton 生效，其余类型仅作标记）
    // —— 进入这一行的控件自动获得，页面不用自己管
    w->setProperty("inHead", true);
    // ⚠️ 高度也一并钉住：QCheckBox 算出 20、普通 QPushButton 算出 24，不钉则同一行两种高度、
    //    行高跟着「谁更高」变。钉成同一常量（setHeadHeight 可加高）后行高确定，不再依赖 QSS padding。
    w->setFixedHeight(headH_);
    // 插在「适应窗口」之前。泛化构造的行没有缩放钮：直接排在 stretch 之后（行右端），
    // 不能套用 count-2 的算式（会把第一个控件插到标题左边去）。
    int idx = head_->count();
    if (fitBtn_)
        --idx;
    if (actualBtn_)
        --idx;
    head_->insertWidget(idx, w);
}

void CanvasPane::normalizeHeadRow(QWidget *row, QHBoxLayout *lay)
{
    struct Entry { QWidget *widget; int blanks; };
    QVector<Entry> entries;
    int leading = 0, trailing = 0, left = 0, top = 0, right = 0, bottom = 0;
    lay->getContentsMargins(&left, &top, &right, &bottom);
    const auto slotsFor = [](int px) {
        return px > 0 ? qMax(1, qRound(double(px) / (theme::kHeadSlotWidth + theme::kHeadSlotGap))) : 0;
    };
    leading += slotsFor(left);
    trailing += slotsFor(right);
    for (int i = 0; i < lay->count(); ++i) {
        QLayoutItem *it = lay->itemAt(i);
        if (QWidget *child = it->widget()) {
            entries.append({child, 0});
        } else if (QSpacerItem *sp = it->spacerItem()) {
            const int n = slotsFor(sp->sizeHint().width());
            if (entries.isEmpty())
                leading += n;
            else
                entries.last().blanks += n;
        }
    }
    if (!entries.isEmpty())
        entries.last().blanks += trailing;
    while (QLayoutItem *it = lay->takeAt(0))
        delete it;
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(theme::kHeadSlotGap);
    int slotCount = leading;
    for (const Entry &e : entries)
        slotCount += 1 + e.blanks;
    for (int i = 0; i < leading; ++i)
        lay->addWidget(makeHeadSlot(nullptr, headH_));
    for (const Entry &e : entries) {
        lay->addWidget(makeHeadSlot(e.widget, headH_));
        for (int i = 0; i < e.blanks; ++i)
            lay->addWidget(makeHeadSlot(nullptr, headH_));
    }
    row->setFixedWidth(slotCount * theme::kHeadSlotWidth
                       + qMax(0, slotCount - 1) * theme::kHeadSlotGap);
}
