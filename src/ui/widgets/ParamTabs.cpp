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
            // 追加到行末 → 落在弹性项之后，因此面板贴右；
            // 行高由卡片与面板中较高者决定，于是两者永远等高（卡片会被 QGroupBox 的 Preferred 策略拉高）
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
    // 卡片与右侧操作区之间的弹性项：卡片一律靠左排布，剩余空间留在两者之间
    // （而不是被均分到卡片之间，也不是堆在整排卡片的左边）。
    // ⚠️ 必须自己拿住这个 item 的指针（不能只用 addStretch）：操作区是「追加到行末」的，
    //    卡片是「插到弹性项之前」的 —— 只有显式持有才能在两者之间定位它。
    //    否则 addWidget(sideWrap_) 一执行，弹性项就被留在行首，整排卡片被推到右侧：
    //    手写模拟「笔迹与预设」页只有 2 张卡、各顶到上限 380，实测左侧空出 162 逻辑像素。
    p.row->addStretch(1);
    p.gap = p.row->itemAt(p.row->count() - 1)->spacerItem();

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
        // 插到弹性项**之前**（弹性项紧跟在已有的卡片后面，所以它的下标恒等于卡片数）。
        // stretch=0，宽度由 relayoutPage 统一给定。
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
//   n 张卡片 + (n-1) 个间距 恰好占满可用宽度，但不超过 ParamCard::kMaxWidth
void ParamTabs::relayoutPage(PageInfo &p)
{
    const int n = p.cards.size();
    if (n == 0)
        return;

    // 宽度的「份数」：默认 = 实际卡数；本页声明了更大的列数时按声明值算（见 setPageCardSlots
    // ——「只有 2 张卡，但要和别的分页的 4 张卡等宽」）。声明值小于实际卡数时以实际卡数兜底，
    // 否则卡片会挤成一堆。
    // ⚠️ 局部变量也不能叫 `slots`（Qt 的宏，见 ParamTabs.h 里 PageInfo::colSlots 的说明）。
    const int cols = qMax(n, p.colSlots);

    const QMargins m = p.row->contentsMargins();
    // 注意：resizeEvent 里子控件的几何尚未更新（布局是延迟激活的），
    // 因此不能用 p.page->width()，只能用 Tab 控件自身的宽度推算页面宽度。
    const int pageW = width() - 4;   // 减去 pane 的左右各 1~2px 边框

    // 右侧操作区（若挂在本页）与卡片同处一行，宽度要从可用宽度里扣掉
    int sideW = 0;
    if (sideWrap_ && sideWrap_->parentWidget() == p.page)
        sideW = sideWrap_->width();

    // 扣掉卡间隙时用 cols 而不是 n：这样「2 张卡声明 4 列」算出来的单卡宽度与真正的 4 卡页
    // **逐像素相同**（否则会差 2 个间隙 ÷ 4 ≈ 4px，切分页时卡片会轻微跳动）。
    const int avail = pageW - m.left() - m.right() - p.row->spacing() * (cols - 1)
                      - (sideW > 0 ? sideW + p.row->spacing() : 0);
    // 上限统一取 ParamCard::kMaxWidth：卡片再多也不会被拉长，多余宽度留在行末弹性项
    const int hi = ParamCard::kMaxWidth;
    // 下限：默认 kMinWidth；页面显式放宽过就用页面自己的。
    // ⚠️ 下限**不能硬顶**：卡片是 setFixedWidth，宽度一旦大于 avail/n，整行就超出页面宽度、
    //    把右侧操作区挤出窗口右边缘（Qt 只是默默裁掉，不报错）。窗口被压到比「n×下限」还窄时
    //    （切到更小的屏幕、侧栏变宽……），宁可让卡内控件被裁，也不能让操作区消失。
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

void ParamTabs::selectFirst()
{
    if (count() > 0)
        setCurrentIndex(0);
}
