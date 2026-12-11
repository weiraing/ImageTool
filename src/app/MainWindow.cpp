#include "app/MainWindow.h"

#include "core/config/AppConfig.h"
#include "core/io/ImageIO.h"
#include "ui/Theme.h"
#include "ui/WorkbenchPage.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "features/improcess/ui/ImProcessPage.h"
#include "features/docclean/ui/DocCleanPage.h"
#include "features/edit/ui/EditPage.h"
#include "features/hwsim/ui/HwSimPage.h"
#include "features/seal/ui/SealPage.h"
#include "features/shape/ui/ShapePage.h"
#include "features/seam/ui/SeamPage.h"
#include "features/style/ui/StylePage.h"
#include "features/superres/ui/SuperResPage.h"
#include "features/idphoto/ui/IdPhotoPage.h"
#include "features/mosaic/ui/MosaicPage.h"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDir>
#include <QEvent>
#include <QEasingCurve>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QMoveEvent>
#include <QPainter>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QPointF>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

namespace {
constexpr int kShellWidth = 1200;
constexpr int kShellHeight = 860;
constexpr int kShellMinWidth = 1100;
// 窗口标题里状态提示的最大字数：超宽标题触发 DWM 省略号绘制路径、基线低 ~1px，
// 模块切换时标题文字上下波动 —— 统一截断让所有标题走同一条不溢出的绘制路径。
constexpr int kTitleHintMax = 18;

constexpr int kSidebarWidth = 56;
constexpr int kFlyoutHeight = 40;
constexpr int kFlyoutDuration = 260;

const char kShellModule[] = "shell/module";
const char kShellMaximized[] = "shell/maximized";
const char kShellRect[] = "shell/rect";
const char kShellOpenDir[] = "shell/openDir";

// 原生标题栏/任务栏图标：与 app.ico 共用 96 基准坐标，改动需同步 tools/make_app_icon.py。
QPixmap brandPixmap(int px)
{
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal k = px / 96.0;
    const auto v = [k](qreal n) { return n * k; };

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(theme::kAccent));
    p.drawRoundedRect(QRectF(0, 0, v(96), v(96)), v(22), v(22));

    p.setBrush(Qt::white);
    p.drawRoundedRect(QRectF(v(15.5), v(23.5), v(65), v(49)), v(8.5), v(8.5));
    p.setBrush(QColor(theme::kAccent));
    p.drawRoundedRect(QRectF(v(20.5), v(28.5), v(55), v(39)), v(3.5), v(3.5));

    p.setBrush(Qt::white);
    p.drawEllipse(QRectF(v(28.5), v(34.5), v(11), v(11)));
    const QPointF hills[] = {{v(22), v(64)}, {v(38), v(47)}, {v(50), v(58)},
                             {v(60), v(49)}, {v(74), v(64)}};
    p.drawPolygon(hills, 5);
    p.end();
    return pm;
}

} // namespace

int MainWindow::defaultShellWidth()
{
    return kShellWidth;
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    baseTitle_ = MainWindow::tr("多功能图片处理工具");
    setWindowTitle(baseTitle_);

    QIcon appIcon;
    for (int px : {16, 24, 32, 48, 64})
        appIcon.addPixmap(brandPixmap(px));
    setWindowIcon(appIcon);

    // 最小宽度按实测最吃宽度的页面（图像处理 768 / 文档漂白 720）反推：nav 56 + 页面 768 + 余量。
    // ⚠️ nav 56 与通用参数区 300 都不随窗口收缩，宽度只从左侧预览/列表挤出。
    setMinimumSize(kShellMinWidth, 600);

    auto *central = new QWidget(this);
    auto *outer = new QVBoxLayout(central);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *body = new QWidget;
    auto *rootLayout = new QHBoxLayout(body);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    stack_ = new QStackedWidget;
    navGroup_ = new QButtonGroup(this);
    navGroup_->setExclusive(true);

    rootLayout->addWidget(buildSidebar());
    rootLayout->addWidget(stack_, 1);
    outer->addWidget(body, 1);

    // 底部信息条已撤；各页状态文字跟着当前模块显示在标题基名之后。
    connect(stack_, &QStackedWidget::currentChanged, this, &MainWindow::updateWindowTitleFromPage);
    // 信息条变化 → 标题实时刷新，对页面栈下每个带信息条的页面一视同仁（不靠手工名单）：
    // 名单漏一页，那一页的提示就只在切入时取一次、之后全过期 —— 风格化页的信息条是隐藏的
    //（提示只走标题），漏接等于「已生成 / 已保存」无处可看。
    for (CanvasInfoBar *bar : stack_->findChildren<CanvasInfoBar *>()) {
        connect(bar, &CanvasInfoBar::infoChanged, this, [this, bar](const QString &) {
            // 非当前页的信息条不改标题（析构期页面栈可能已经没有当前页）
            const QWidget *current = stack_->currentWidget();
            if (current && current->isAncestorOf(bar))
                updateWindowTitleFromPage();
        });
    }
    updateWindowTitleFromPage();

    setCentralWidget(central);

    navFlyout_ = new QWidget(body);
    navFlyout_->setObjectName(QStringLiteral("NavFlyout"));
    navFlyout_->setAttribute(Qt::WA_StyledBackground, true);
    navFlyout_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    auto *flyRow = new QHBoxLayout(navFlyout_);
    // 左内边距 = 与按钮圆角重叠的 10px + 呼吸 8px，文字正好从按钮右缘外起排。
    flyRow->setContentsMargins(18, 0, 14, 0);
    flyRow->setSpacing(0);
    navFlyoutText_ = new QLabel(navFlyout_);
    navFlyoutText_->setObjectName(QStringLiteral("NavFlyoutText"));
    flyRow->addWidget(navFlyoutText_);
    navFlyout_->hide();

    navFlyoutFade_ = new QGraphicsOpacityEffect(navFlyout_);
    navFlyoutFade_->setOpacity(0.0);
    navFlyout_->setGraphicsEffect(navFlyoutFade_);
    navFlyoutAnim_ = new QPropertyAnimation(navFlyout_, "geometry", this);
    navFlyoutFadeAnim_ = new QPropertyAnimation(navFlyoutFade_, "opacity", this);
    navFlyoutGroup_ = new QParallelAnimationGroup(this);
    navFlyoutGroup_->addAnimation(navFlyoutAnim_);
    navFlyoutGroup_->addAnimation(navFlyoutFadeAnim_);
    connect(navFlyoutGroup_, &QParallelAnimationGroup::finished, this, [this] {
        if (!flyoutExpanding_)
            navFlyout_->hide();
    });

    statusBar()->setVisible(false);

    restoreShellState();
    addShellShortcuts();

    theme::applyWheelGuard(this);
}

void MainWindow::restoreShellState()
{
    const QSettings shell = appconfig::settings(QStringLiteral("app"));

    // 默认几何：贴合屏幕可用区，否则底部内容会被裁掉
    const QRect avail = QApplication::primaryScreen()
                            ? QApplication::primaryScreen()->availableGeometry()
                            : QRect(0, 0, 1440, 900);
    QRect geom(avail.topLeft() + QPoint(10, 10),
               QSize(kShellWidth, kShellHeight).boundedTo(avail.size() - QSize(20, 20)));

    const QList<int> saved =
        appconfig::commaInts(QStringLiteral("app"), QLatin1String(kShellRect));
    if (saved.size() == 4 && saved[2] > 0 && saved[3] > 0) {
        const QRect rect(saved[0], saved[1], saved[2], saved[3]);
        for (const QScreen *screen : QApplication::screens()) {
            const QRect av = screen->availableGeometry();
            if (!av.intersects(rect))
                continue;
            const QSize size = rect.size()
                                   .boundedTo(av.size())
                                   .expandedTo(QSize(minimumWidth(), minimumHeight()));
            // 左上角也拉回屏内，保证整块窗口都看得见、拖得着
            const QPoint pos(
                qBound(av.left(), rect.x(), qMax(av.left(), av.right() - size.width() + 1)),
                qBound(av.top(), rect.y(), qMax(av.top(), av.bottom() - size.height() + 1)));
            geom = QRect(pos, size);
            break;
        }
    }
    setGeometry(geom);
    normalGeom_ = geom;
    if (shell.value(QLatin1String(kShellMaximized)).toBool())
        setWindowState(Qt::WindowMaximized);

    const QString lastModule = shell.value(QLatin1String(kShellModule)).toString();
    QPushButton *nav = navByKey_.value(lastModule);
    if (!nav && !navGroup_->buttons().isEmpty())
        nav = static_cast<QPushButton *>(navGroup_->buttons().first());
    if (nav) {
        restoring_ = true;
        nav->click();
        restoring_ = false;
    }
}

// 「记住上次打开的模块」：切换即落盘，不等关闭 —— closeEvent 那刀兜不住进程被杀的情况。
void MainWindow::rememberModule(const QString &moduleKey)
{
    if (restoring_ || moduleKey.isEmpty())
        return;
    QSettings shell = appconfig::settings(QStringLiteral("app"));
    shell.setValue(QLatin1String(kShellModule), moduleKey);
}

void MainWindow::updateWindowTitleFromPage()
{
    const QWidget *page = stack_ ? stack_->currentWidget() : nullptr;
    CanvasInfoBar *bar = page ? page->findChild<CanvasInfoBar *>() : nullptr;
    QString hint = bar ? bar->currentText() : QString();
    // 提示为空时回退当前模块名：标题行永远有「 · 」+ CJK 尾字，DWM 标题行盒高度恒定 ——
    // 否则空提示标题（纯基名）的基线比带提示的低 ~1px，模块切换时标题文字上下波动
    // （物理像素实测：带提示前缀墨迹 10..21 / 空提示 9..19）。
    // 提示超 18 字硬截断、**不补省略号**：补「…」会在标题里显示截断记号（用户不要）；
    // 截断后标题不超宽，也不会触发 DWM 自己的省略号路径（那条路径基线低 ~1px）。
    // ⚠️ layoutgate ⑭「D 标题 = 基名 + 截断后的当前模块状态」按 18 字截断字面量做全等断言。
    if (hint.isEmpty()) {
        const QPushButton *nav = navByKey_.value(pageModule_.value(page, QString()));
        hint = nav ? nav->accessibleName() : QString();
    }
    if (hint.length() > kTitleHintMax)
        hint = hint.left(kTitleHintMax);
    setWindowTitle(hint.isEmpty() ? baseTitle_
                                  : baseTitle_ + QStringLiteral(" · ") + hint);
}

void MainWindow::saveShellState()
{
    QSettings shell = appconfig::settings(QStringLiteral("app"));
    // 最大化/全屏时不能取 normalGeometry()（Windows 给的是含隐形边框的窗口框，比客户区大）。
    const QRect geom = normalGeom_.isValid() ? normalGeom_ : geometry();
    shell.setValue(QLatin1String(kShellRect),
                   appconfig::joinCommaInts({geom.x(), geom.y(), geom.width(), geom.height()}));
    shell.setValue(QLatin1String(kShellMaximized), isMaximized());
    if (const QWidget *page = stack_->currentWidget())
        shell.setValue(QLatin1String(kShellModule), pageModule_.value(page));
}

void MainWindow::rememberNormalGeometry()
{
    if (!isMaximized() && !isFullScreen())
        normalGeom_ = geometry();
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    rememberNormalGeometry();
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    QMainWindow::moveEvent(event);
    rememberNormalGeometry();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // 参数落盘的最后一道：各页 300ms 防抖可能还没到期，关窗口在这里补一次。
    // 用 findChildren 而不是七个成员指针：以后加模块不会漏。
    const QList<WorkbenchPage *> pages = findChildren<WorkbenchPage *>();
    for (WorkbenchPage *page : pages)
        page->flushParams();
    if (editPage_)
        editPage_->flushParams();

    saveShellState();
    QMainWindow::closeEvent(event);
}

// 把窗口框整体夹回桌面可用区：任何一块屏幕的可用区装不下完整窗口框（含标题栏）时，
// 缩到装得下、并把左上角拉回屏内。⚠️ setGeometry 定位的是**客户区**，标题栏悬在客户区
// 上沿之外 —— 恢复高度≈桌面高度时标题栏正好顶出屏幕，关闭按钮看不见、软件关不掉。
// 只在首次显示后调用：frameMargins() 要等原生窗口建好才是真值。
void MainWindow::clampToDesktop()
{
    if (isMaximized() || isFullScreen())
        return;

    const QRect frame = frameGeometry();
    const QRect client = geometry();

    // 选与当前窗口框相交最大的屏幕（多屏时窗口在哪个屏就按哪个屏的可用区夹）
    const QScreen *host = QApplication::screenAt(frame.center());
    if (!host) {
        for (const QScreen *screen : QApplication::screens()) {
            if (screen->availableGeometry().intersects(frame)) {
                host = screen;
                break;
            }
        }
    }
    host = host ? host : QApplication::primaryScreen();
    if (!host)
        return;
    const QRect av = host->availableGeometry();
    if (av.contains(frame))
        return;   // 完整在桌面内，不动

    // ⚠️ 窗口框厚度用实测差值，不用 QWindow::frameMargins() —— 后者在 Windows 上
    //    可能不含不可见缩放边框，按它算会差出一个边框的高度照样顶出屏幕。
    const int frameW = frame.width() - client.width();    // 左右可见边框合计
    const int frameH = frame.height() - client.height();  // 标题栏 + 底部可见边框合计
    const QPoint clientOffset = client.topLeft() - frame.topLeft();

    // Windows 10/11 还有 ~8px 的**不可见**缩放边框：外部（GetWindowRect）量得到、Qt 坐标
    // 量不到。外侧口径也要整个窗口在桌面内，四边各补一份余量（高分屏下略保守，无碍）。
    constexpr int kInvisibleBorder = 8;

    // 全程按**客户区**坐标推导：客户区缩到「框装进可用区」的上限，位置钳在
    // [可用区左上 + 框偏移, 可用区右下 − 客户区尺寸 − 框偏移] 区间内。
    const QSize maxClient(qMax(1, av.width() - frameW - 2 * kInvisibleBorder),
                          qMax(1, av.height() - frameH - 2 * kInvisibleBorder));
    const QSize size = client.size()
                           .boundedTo(maxClient)
                           .expandedTo(QSize(minimumWidth(), minimumHeight()));
    const QPoint minPos = av.topLeft() + clientOffset + QPoint(kInvisibleBorder, kInvisibleBorder);
    const QPoint maxPos(qMax(minPos.x(), av.right() + 1 - size.width() - clientOffset.x() - kInvisibleBorder),
                        qMax(minPos.y(), av.bottom() + 1 - size.height() - clientOffset.y() - kInvisibleBorder));
    const QPoint pos(qBound(minPos.x(), client.x(), maxPos.x()),
                     qBound(minPos.y(), client.y(), maxPos.y()));
    setGeometry(QRect(pos, size));
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (shellFixupDone_)
        return;
    shellFixupDone_ = true;
    // 只在首次显示后调用：窗口框厚度此刻才真正量得出来（构造期 client==frame，差值为 0）
    QTimer::singleShot(0, this, [this] { clampToDesktop(); });
}

void MainWindow::addShellShortcuts()
{
    // 没有菜单栏，快捷键只能挂在窗口上（addAction 让整个窗口的按键都能命中）
    auto *openAct = new QAction(MainWindow::tr("打开图片…"), this);
    openAct->setShortcut(QKeySequence::Open);
    connect(openAct, &QAction::triggered, this, &MainWindow::chooseImages);
    addAction(openAct);

    auto *quitAct = new QAction(MainWindow::tr("退出"), this);
    quitAct->setShortcut(QKeySequence::Quit);
    // 走 close() 而不是 quit()：这样才会触发 closeEvent，把窗口状态存下来
    connect(quitAct, &QAction::triggered, this, &QWidget::close);
    addAction(quitAct);
}

void MainWindow::chooseImages()
{
    QString dir = appconfig::settings(QStringLiteral("app"))
                      .value(QLatin1String(kShellOpenDir))
                      .toString();
    if (dir.isEmpty() || !QDir(dir).exists())
        dir = appconfig::rootDir();

    const QStringList picked = QFileDialog::getOpenFileNames(
        this, MainWindow::tr("打开图片"), dir,
        algo::supportedReadFilters().join(QLatin1String(";;")));
    if (picked.isEmpty())
        return;

    QSettings shell = appconfig::settings(QStringLiteral("app"));
    shell.setValue(QLatin1String(kShellOpenDir), QFileInfo(picked.first()).absolutePath());
    openFiles(picked);
}

QWidget *MainWindow::buildSidebar()
{
    auto *sidebar = new QWidget;
    sidebar->setObjectName(QStringLiteral("Sidebar"));
    sidebar->setFixedWidth(kSidebarWidth);
    sidebar_ = sidebar;

    auto *box = new QVBoxLayout(sidebar);
    box->setContentsMargins(8, 12, 8, 10);
    box->setSpacing(5);

    // 上下对称留白：11 个图标作为一组在模块条里垂直居中。
    box->addStretch(1);

    // 模块键与 config/<模块>.ini 同名：退出时记下的就是它，下次直接回到同一页。
    // 图像编辑 / 图像处理置顶，其余保持原顺序。
    box->addWidget(addNavItem(QStringLiteral("edit"), MainWindow::tr("图像编辑"),
                              QStringLiteral("edit"), editPage_ = new EditPage));
    box->addWidget(addNavItem(QStringLiteral("sliders"), MainWindow::tr("图像处理"),
                              QStringLiteral("improcess"), new ImProcessPage));
    box->addWidget(addNavItem(QStringLiteral("superres"), MainWindow::tr("图像超分与增强"),
                              QStringLiteral("superres"), new SuperResPage));
    box->addWidget(addNavItem(QStringLiteral("mosaic"), MainWindow::tr("马赛克拼图"),
                              QStringLiteral("mosaic"), new MosaicPage));
    box->addWidget(addNavItem(QStringLiteral("shape"), MainWindow::tr("形状拼图"),
                              QStringLiteral("shape"), new ShapePage));
    box->addWidget(addNavItem(QStringLiteral("seam"), MainWindow::tr("内容感知缩放"),
                              QStringLiteral("seam"), new SeamPage));
    box->addWidget(addNavItem(QStringLiteral("style"), MainWindow::tr("图像风格化"),
                              QStringLiteral("style"), new StylePage));
    box->addWidget(addNavItem(QStringLiteral("idcard"), MainWindow::tr("证件照制作"),
                              QStringLiteral("idphoto"), new IdPhotoPage));
    box->addWidget(addNavItem(QStringLiteral("doc"), MainWindow::tr("文档漂白矫正"),
                              QStringLiteral("docclean"), new DocCleanPage));
    box->addWidget(addNavItem(QStringLiteral("pen"), MainWindow::tr("手写模拟"),
                              QStringLiteral("hwsim"), new HwSimPage));
    box->addWidget(addNavItem(QStringLiteral("stamp"), MainWindow::tr("电子印章制作"),
                              QStringLiteral("seal"), new SealPage));

    // 空态点击 → 弹对话框：工作台页的基类信号一条接全（上面的 addNavItem 已把各页放进页面栈）。
    // 图像编辑页不是 WorkbenchPage 的子类，单独接一条（同一条契约）。
    const QList<WorkbenchPage *> pages =
        stack_->findChildren<WorkbenchPage *>(QString(), Qt::FindDirectChildrenOnly);
    for (WorkbenchPage *page : pages)
        connect(page, &WorkbenchPage::openImagesRequested, this, &MainWindow::chooseImages);
    if (editPage_)
        connect(editPage_, &EditPage::openImagesRequested, this, &MainWindow::chooseImages);

    box->addStretch(1);
    return sidebar;
}

QPushButton *MainWindow::addNavItem(const QString &glyph, const QString &text,
                                    const QString &moduleKey, QWidget *page)
{
    stack_->addWidget(page);
    pageModule_.insert(page, moduleKey);

    auto *button = new QPushButton;
    // 彩色图标：每个模块一个固定色相（语义色表见 Theme autoIconColor）；选中态不换色。
    button->setIcon(theme::icon(glyph, 20));
    button->setIconSize(QSize(20, 20));
    button->setProperty("navItem", true);
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setAccessibleName(text);
    button->installEventFilter(this);
    navGroup_->addButton(button);
    navByKey_.insert(moduleKey, button);

    connect(button, &QPushButton::clicked, this, [this, page, moduleKey] {
        if (QWidget *old = stack_->currentWidget(); old && old != page) {
            if (auto *workbench = qobject_cast<WorkbenchPage *>(old))
                workbench->onPageDeactivated();
            else if (old == editPage_)
                editPage_->releaseTransientMemory();
        }
        stack_->setCurrentWidget(page);
        rememberModule(moduleKey);   // 切到哪个模块就记哪个（不等关闭）
    });
    return button;
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    auto *button = qobject_cast<QPushButton *>(watched);
    if (!(button && button->property("navItem").toBool()))
        return QMainWindow::eventFilter(watched, event);
    if (event->type() == QEvent::Enter)
        showNavFlyout(button);
    else if (event->type() == QEvent::Leave)
        hideNavFlyout();
    return false;
}

// 浮层挂在 body（模块条与页面栈的共同父）上：左缘压进图标按钮右端 10px，
// 与按钮共用圆角高度，展开后看起来是同一枚胶囊向右伸出的一截。
void MainWindow::showNavFlyout(QPushButton *button)
{
    if (!navFlyout_ || !sidebar_)
        return;
    QWidget *body = sidebar_->parentWidget();
    if (!body)
        return;

    if (flyoutButton_ && flyoutButton_ != button) {
        flyoutButton_->setProperty("navFlyout", false);
        flyoutButton_->style()->unpolish(flyoutButton_);
        flyoutButton_->style()->polish(flyoutButton_);
    }
    flyoutButton_ = button;
    button->setProperty("navFlyout", true);
    button->style()->unpolish(button);
    button->style()->polish(button);

    navFlyoutText_->setText(button->accessibleName());
    navFlyout_->setProperty("navActive", button->isChecked());
    navFlyout_->style()->unpolish(navFlyout_);
    navFlyout_->style()->polish(navFlyout_);
    navFlyout_->layout()->activate();

    const int w = navFlyout_->sizeHint().width();
    const QPoint top = button->mapTo(body, QPoint(0, 0));
    const int x = top.x() + button->width() - 10;
    const QRect collapsed(x, top.y(), 0, button->height());
    const QRect expanded(x, top.y(), w, button->height());

    navFlyoutGroup_->stop();
    navFlyout_->setGeometry(collapsed);
    navFlyout_->raise();
    navFlyout_->show();
    flyoutExpanding_ = true;

    QEasingCurve ease(QEasingCurve::OutBack);
    ease.setOvershoot(0.7);
    navFlyoutAnim_->setEasingCurve(ease);
    navFlyoutAnim_->setDuration(kFlyoutDuration);
    navFlyoutAnim_->setStartValue(collapsed);
    navFlyoutAnim_->setEndValue(expanded);

    navFlyoutFade_->setOpacity(0.0);
    navFlyoutFadeAnim_->setDuration(kFlyoutDuration - 20);
    navFlyoutFadeAnim_->setEasingCurve(QEasingCurve::InQuad);
    navFlyoutFadeAnim_->setStartValue(0.0);
    navFlyoutFadeAnim_->setEndValue(1.0);
    navFlyoutGroup_->start();
}

void MainWindow::hideNavFlyout()
{
    if (!navFlyout_ || !navFlyout_->isVisible())
        return;
    if (flyoutButton_) {
        flyoutButton_->setProperty("navFlyout", false);
        flyoutButton_->style()->unpolish(flyoutButton_);
        flyoutButton_->style()->polish(flyoutButton_);
        flyoutButton_ = nullptr;
    }
    navFlyoutGroup_->stop();
    QRect g = navFlyout_->geometry();
    flyoutExpanding_ = false;

    navFlyoutAnim_->setEasingCurve(QEasingCurve::InOutQuad);
    navFlyoutAnim_->setDuration(kFlyoutDuration - 30);
    navFlyoutAnim_->setStartValue(g);
    navFlyoutAnim_->setEndValue(QRect(g.x(), g.y(), 0, g.height()));

    navFlyoutFadeAnim_->setDuration(kFlyoutDuration - 70);
    navFlyoutFadeAnim_->setEasingCurve(QEasingCurve::InQuad);
    navFlyoutFadeAnim_->setStartValue(navFlyoutFade_->opacity());
    navFlyoutFadeAnim_->setEndValue(0.0);
    navFlyoutGroup_->start();
}

void MainWindow::openFiles(const QStringList &files)
{
    // 图片只进**当前**功能页的列表（模块间隔离，各页列表互不影响）；
    if (files.isEmpty())
        return;
    QWidget *cur = stack_->currentWidget();
    if (cur == editPage_) {
        editPage_->loadInitialFiles(files);
        return;
    }
    if (auto *wb = qobject_cast<WorkbenchPage *>(cur))
        wb->loadInitialFiles(files);
}
