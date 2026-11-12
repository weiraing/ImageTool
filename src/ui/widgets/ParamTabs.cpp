#include "ui/widgets/ParamTabs.h"

#include "ui/widgets/ParamCard.h"

#include <QResizeEvent>
#include <QTabBar>
#include <QVBoxLayout>
#include <QWidget>


ParamTabs::ParamTabs(QWidget *parent)
    : QTabWidget(parent)
{
    setUsesScrollButtons(false);
    tabBar()->setExpanding(false);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    // 切 Tab 时把操作区一起搬到新页（注意 addPage 里 pages_ 还没 append，需挡一下越界）
    connect(this, &QTabWidget::currentChanged, this, [this](int index) {
        if (index >= 0 && index < pages_.size()) {
            curPage_ = index;
            attachSide();
        }
    });
}

void ParamTabs::setSideWidget(QWidget *widget)
{
    side_ = widget;
    attachSide();
}

void ParamTabs::attachSide()
{
    if (!side_)
        return;

    if (!sideWrap_) {
        sideWrap_ = new QWidget;
        auto *lay = new QVBoxLayout(sideWrap_);
        lay->setContentsMargins(0, ParamCard::kTitleInset, 0, 0);
        lay->setSpacing(0);
        lay->addWidget(side_);
        sideWrap_->setFixedWidth(side_->minimumWidth());
    }

    if (curPage_ >= 0 && curPage_ < pages_.size()) {
        PageInfo &p = pages_[curPage_];
        if (sideWrap_->parentWidget() != p.page) {
            sideWrap_->setParent(p.page);
            p.row->addWidget(sideWrap_, 0);
        }
        sideWrap_->show();
        // WorkbenchPage 构造时对操作区 hide() 过，而父控件 show() 不会覆盖「显式隐藏」，必须单独 show
        side_->show();
    }
    for (PageInfo &p : pages_)
        relayoutPage(p);
}

void ParamTabs::addPage(const QString &title)
{
    PageInfo p;
    p.page = new QWidget;
    p.row = new QHBoxLayout(p.page);
    p.row->setContentsMargins(8, 7, 8, 8);
    p.row->setSpacing(8);
    // 卡片与操作区之间的弹性项：卡片一律靠左，剩余空间留在两者之间。
    // ⚠️ 必须自己拿住 item 指针（不能只用 addStretch）：操作区追加行末、卡片插弹性项之前靠它定位，否则整排卡片被推到右侧。
    p.row->addStretch(1);
    p.gap = p.row->itemAt(p.row->count() - 1)->spacerItem();

    setCurrentIndex(addTab(p.page, title));
    pages_.append(p);
    curPage_ = pages_.size() - 1;
    attachSide();
}

ParamCard *ParamTabs::addCard(const QString &title, int minWidth)
{
    auto *card = new ParamCard(title);
    if (minWidth > ParamCard::kMinWidth)
        card->setMinimumWidth(minWidth);

    if (curPage_ >= 0) {
        PageInfo &p = pages_[curPage_];
        p.row->insertWidget(p.cards.size(), card, 0);
        p.cards.append(card);
        relayoutPage(p);
    }
    return card;
}

void ParamTabs::setPageCardMinWidth(int w)
{
    if (curPage_ < 0 || curPage_ >= pages_.size())
        return;
    PageInfo &p = pages_[curPage_];
    p.minW = qBound(0, w, ParamCard::kMaxWidth);
    relayoutPage(p);
}

void ParamTabs::setPageCardSlots(int n)
{
    if (curPage_ < 0 || curPage_ >= pages_.size())
        return;
    PageInfo &p = pages_[curPage_];
    p.colSlots = qMax(0, n);
    relayoutPage(p);
}

// 按当前可用宽度给同一 Tab 内的卡片分配统一宽度：
void ParamTabs::relayoutPage(PageInfo &p)
{
    const int n = p.cards.size();
    if (n == 0)
        return;

    // 宽度的「份数」：默认 = 实际卡数；声明了更大列数按声明值算（小于实际卡数以实际兜底，否则挤成一堆）。
    // ⚠️ 局部变量也不能叫 slots（Qt 的宏，见 ParamTabs.h 里 PageInfo::colSlots）。
    const int cols = qMax(n, p.colSlots);

    const QMargins m = p.row->contentsMargins();
    // 注意：resizeEvent 里子控件的几何尚未更新（布局是延迟激活的），
    const int pageW = width() - 4;

    int sideW = 0;
    if (sideWrap_ && sideWrap_->parentWidget() == p.page)
        sideW = sideWrap_->width();

    // 扣掉卡间隙时用 cols 而不是 n：这样「2 张卡声明 4 列」算出来的单卡宽度与真正的 4 卡页
    // **逐像素相同**（否则会差 2 个间隙 ÷ 4 ≈ 4px，切分页时卡片会轻微跳动）。
    const int avail = pageW - m.left() - m.right() - p.row->spacing() * (cols - 1)
                      - (sideW > 0 ? sideW + p.row->spacing() : 0);
    const int hi = ParamCard::kMaxWidth;
    // 下限：默认 kMinWidth；页面显式放宽过就用页面自己的。
    // ⚠️ 下限不能硬顶：宽度一旦大于 avail/n 整行超出页面宽，右侧操作区被静默裁掉；宁可让卡内控件被裁。
    const int lo = qBound(0, p.minW > 0 ? p.minW : ParamCard::kMinWidth, hi);
    const int fit = avail / cols;
    const int w = qBound(qMin(lo, fit), fit, hi);

    for (ParamCard *c : p.cards) {
        if (c->width() != w)
            c->setFixedWidth(w);
    }
}

void ParamTabs::resizeEvent(QResizeEvent *event)
{
    QTabWidget::resizeEvent(event);
    for (PageInfo &p : pages_)
        relayoutPage(p);
}

// 参数区最小宽度不能等于「当前页卡片固定宽度之和」——卡片宽度又按本控件宽度算，正反馈死锁
QSize ParamTabs::minimumSizeHint() const
{
    const QSize base = QTabWidget::minimumSizeHint();
    const int w = qMax(ParamCard::kMinWidth, tabBar()->minimumSizeHint().width()) + 16;
    return QSize(w, base.height());
}

void ParamTabs::selectFirst()
{
    if (count() > 0)
        setCurrentIndex(0);
}
