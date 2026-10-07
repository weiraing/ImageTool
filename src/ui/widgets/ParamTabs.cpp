#include "ui/widgets/ParamTabs.h"

#include "ui/widgets/ParamCard.h"

#include <QResizeEvent>
#include <QTabBar>
#include <QVBoxLayout>
#include <QWidget>

// ---------------------------------------------------------------- ParamTabs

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
        // 面板外套一层容器，顶部让出与卡片标题区等高的间距：
        // 这样面板的边框与卡片边框上下对齐，而不是和标题区顶齐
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
            // setParent 会让 Qt 自动把控件从旧页的行里摘掉
            sideWrap_->setParent(p.page);
            // 追加到末尾弹性项「之后」→ 面板贴右；行高由卡片与面板中较高者决定，
            // 于是两者永远等高（卡片会被 QGroupBox 的 Preferred 策略拉高）
            p.row->addWidget(sideWrap_, 0);
        }
        sideWrap_->show();
        // WorkbenchPage 构造时对操作区 hide() 过，而父控件 show() 不会覆盖「显式隐藏」，必须单独 show
        side_->show();
    }
    // 挂载/卸载都会改变卡片可用宽度，所有页都要重算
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
    // 末尾弹性：卡片一律靠左排布，剩余空间留在最右侧（而不是被均分到卡片之间）
    p.row->addStretch(1);

    setCurrentIndex(addTab(p.page, title));
    pages_.append(p);
    curPage_ = pages_.size() - 1;
    // 新建页也要挂操作区：调用方（WorkbenchPage）在有任何分页之前就把操作区交进来了，
    // 早于 addPage 的话这里不补一次，操作区会一直悬空。
    attachSide();
}

ParamCard *ParamTabs::addCard(const QString &title, int minWidth)
{
    auto *card = new ParamCard(title);
    if (minWidth > ParamCard::kMinWidth)
        card->setMinimumWidth(minWidth);

    if (curPage_ >= 0) {
        PageInfo &p = pages_[curPage_];
        // 插到末尾弹性项之前；stretch=0，宽度由 relayoutPage 统一给定
        p.row->insertWidget(p.row->count() - 1, card, 0);
        p.cards.append(card);
        relayoutPage(p);
    }
    return card;
}

// 按当前可用宽度给同一 Tab 内的卡片分配统一宽度：
//   n 张卡片 + (n-1) 个间距 恰好占满可用宽度，但不超过 ParamCard::kMaxWidth
void ParamTabs::relayoutPage(PageInfo &p)
{
    const int n = p.cards.size();
    if (n == 0)
        return;

    const QMargins m = p.row->contentsMargins();
    // 注意：resizeEvent 里子控件的几何尚未更新（布局是延迟激活的），
    // 因此不能用 p.page->width()，只能用 Tab 控件自身的宽度推算页面宽度。
    const int pageW = width() - 4;   // 减去 pane 的左右各 1~2px 边框

    // 右侧操作区（若挂在本页）与卡片同处一行，宽度要从可用宽度里扣掉
    int sideW = 0;
    if (sideWrap_ && sideWrap_->parentWidget() == p.page)
        sideW = sideWrap_->width();

    const int avail = pageW - m.left() - m.right() - p.row->spacing() * (n - 1)
                      - (sideW > 0 ? sideW + p.row->spacing() : 0);
    // 上限统一取 ParamCard::kMaxWidth：卡片再多也不会被拉长，多余宽度留在行末弹性项
    const int hi = ParamCard::kMaxWidth;
    const int w = qBound(ParamCard::kMinWidth, avail / n, hi);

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

void ParamTabs::selectFirst()
{
    if (count() > 0)
        setCurrentIndex(0);
}
