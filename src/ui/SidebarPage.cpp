#include "ui/SidebarPage.h"

#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSplitter>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

SidebarPage::SidebarPage(const QString &title, QWidget *parent)
    : WorkbenchPage(title, parent)
{
    controlArea_ = new QWidget(this);   // 早挂进页面树：构造期间的 findChild（门禁/需要就绪态收集）能找到参数区里的控件
    controlArea_->setObjectName(QStringLiteral("SidebarControlArea"));
    controlArea_->setFixedWidth(300);
    auto *controlBox = new QVBoxLayout(controlArea_);
    controlBox->setContentsMargins(0, 0, 0, 10);
    controlBox->setSpacing(0);

    actionHead_ = new QWidget;
    actionHead_->setObjectName(QStringLiteral("SidebarActionHead"));
    actionHead_->setFixedHeight(theme::kTallPaneHead);
    controlBox->addWidget(actionHead_);
    headBox_ = new QHBoxLayout(actionHead_);
    headBox_->setContentsMargins(12, 0, 12, 0);
    headBox_->setSpacing(8);

    paramTabs_ = new QTabWidget(controlArea_);
    paramTabs_->setObjectName(QStringLiteral("SidebarParamTabs"));
    // 页签区吃满右栏剩余高度，卡片超高时由各页内的 ParamScroll 纵向滚动；
    // 不能再回 Maximum + 底部 stretch —— 那样页签只按内容定高，超长卡片会被裁掉。
    paramTabs_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    paramTabs_->tabBar()->setFixedHeight(theme::kSidebarTabBarHeight);
    controlBox->addWidget(paramTabs_);
}

QVBoxLayout *SidebarPage::addControlTab(const QString &title)
{
    auto *page = new QWidget(paramTabs_);
    page->setObjectName(QStringLiteral("SidebarParamPage"));
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(12, theme::kPaneSpacing, 12, 0);
    box->setSpacing(8);
    box->addStretch(1);
    auto *scroll = ui::wrapParamScroll(page);
    paramTabs_->addTab(scroll, title);
    paramTabs_->setCurrentWidget(scroll);
    currentTabBox_ = box;
    return box;
}

ParamCard *SidebarPage::addCard(const QString &title)
{
    auto *card = new ParamCard(title);
    card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    if (currentTabBox_)
        currentTabBox_->insertWidget(currentTabBox_->count() - 1, card);
    return card;
}

QPushButton *SidebarPage::addAction(const QString &text, const QString &glyph,
                                    const QString &tip)
{
    QPushButton *button = WorkbenchPage::addAction(text, glyph, tip);
    button->setProperty("inHead", true);
    button->setProperty("flatHead", true);
    button->setFixedHeight(28);
    button->setIconSize(QSize(24, 24));
    button->setIcon(theme::icon(glyph, 24));
    button->style()->unpolish(button);
    button->style()->polish(button);
    headBox_->addWidget(button, 1);
    return button;
}

QPushButton *SidebarPage::addResetAction(const QString &tip)
{
    QPushButton *reset = WorkbenchPage::addResetAction(tip);
    reset->setObjectName(QStringLiteral("SidebarResetTabBtn"));
    reset->setText(QString());
    reset->setIconSize(QSize(18, 18));
    reset->setProperty("iconOnly", true);
    reset->setFixedSize(24, 24);
    reset->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    reset->style()->unpolish(reset);
    reset->style()->polish(reset);
    // QTabWidget 的 corner widget 会把按钮压小并下移，直接按页签栏高度定位。
    reset->setParent(paramTabs_);
    // 页签容器布局激活后宽度才会到位（构造期 place 拿到的是过时窄值，且页面尺寸不再变化
    // 时没有后续事件重放）——盯住它的 Resize 随时重放。
    paramTabs_->installEventFilter(this);
    reset->show();
    placeResetTabButton();
    return reset;
}

void SidebarPage::buildSidebarWorkArea(QWidget *preview, QWidget *bottom,
                                       const QString &splitKey, int bottomHeight)
{
    QSplitter *vsplit = makeSplitter({preview, bottom}, {1, 0},
                                     {620, qMax(80, bottomHeight)}, splitKey,
                                     Qt::Vertical);

    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(vsplit, 1);
    body->addWidget(controlArea_);
    workArea()->addLayout(body, 1);
}

void SidebarPage::buildSidebarWorkArea(QWidget *preview, ImageListPanel *files,
                                       const QString &splitKey)
{
    setFilePanel(files, 0);

    // 左列竖向分栏：上预览 / 下图片列表。列表固定单行网格，高度锁到刚好装下。
    vsplit_ = makeSplitter({preview, files}, {1, 0}, {620, 240}, splitKey, Qt::Vertical);
    vsplit_->setObjectName(QStringLiteral("SidebarWorkspaceSplitter"));
    vsplit_->setHandleWidth(0);
    vsplit_->handle(1)->setFixedHeight(0);
    vsplit_->handle(1)->installEventFilter(this);
    const auto lockFilePanelHeight = [this, files] {
        if (!vsplit_)
            return;
        const int h = files->compactCollapsed() ? files->compactCollapsedHeight()
                                                : files->compactStripHeight();
        const QList<int> sizes = vsplit_->sizes();
        const int total = sizes.value(0, 0) + sizes.value(1, 0);
        const int avail = total > 0 ? total : (vsplit_->height() - vsplit_->handleWidth());
        files->setFixedHeight(h);
        vsplit_->setSizes({qMax(1, avail - h), h});
        vsplit_->handle(1)->setCursor(Qt::ArrowCursor);
    };
    connect(files, &ImageListPanel::compactCollapseChanged, this, lockFilePanelHeight);
    // 先按当前列表状态锁一次高度（信号只在折叠态变化时发）。
    lockFilePanelHeight();

    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(vsplit_, 1);
    body->addWidget(controlArea_);
    workArea()->addLayout(body, 1);
}

void SidebarPage::buildSinglePaneWorkArea(QWidget *left, ImageListPanel *files)
{
    setFilePanel(files, 0);

    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(left, 1);
    body->addWidget(controlArea_);
    workArea()->addLayout(body, 1);
}

bool SidebarPage::eventFilter(QObject *watched, QEvent *event)
{
    // 页签容器每次变宽都把重置钮重新钉到右端（构造期 place 拿不到最终宽度，见 addResetAction）。
    if (watched == paramTabs_ && event->type() == QEvent::Resize) {
        placeResetTabButton();
    }
    // 紧凑列表高度锁死：吞掉分栏手柄的拖拽，别留「拖得动但弹回」的错觉。
    if (vsplit_ && watched == vsplit_->handle(1)) {
        const QEvent::Type type = event->type();
        if (type == QEvent::MouseButtonPress || type == QEvent::MouseMove
            || type == QEvent::MouseButtonRelease || type == QEvent::MouseButtonDblClick)
            return true;
    }
    return WorkbenchPage::eventFilter(watched, event);
}

void SidebarPage::resizeEvent(QResizeEvent *event)
{
    WorkbenchPage::resizeEvent(event);
    placeResetTabButton();
}

void SidebarPage::showEvent(QShowEvent *event)
{
    WorkbenchPage::showEvent(event);
    placeResetTabButton();
}

void SidebarPage::placeResetTabButton()
{
    QPushButton *reset = resetAction();
    if (!reset || !paramTabs_)
        return;
    const int band = paramTabs_->tabBar()->height();
    reset->setGeometry(paramTabs_->width() - 26, (band - 24) / 2, 24, 24);
    reset->raise();
}
