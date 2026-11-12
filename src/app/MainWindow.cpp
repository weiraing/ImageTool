#include <cstdio>

#include "app/MainWindow.h"

#include "core/config/AppConfig.h"
#include "core/io/ImageIO.h"
#include "ui/Theme.h"
#include "ui/WorkbenchPage.h"
#include "features/compress/ui/CompressPage.h"
#include "features/docclean/ui/DocCleanPage.h"
#include "features/edit/ui/EditPage.h"
#include "features/hwsim/ui/HwSimPage.h"
#include "features/seal/ui/SealPage.h"
#include "features/shape/ui/ShapePage.h"
#include "features/superres/ui/SuperResPage.h"
#include "features/idphoto/ui/IdPhotoPage.h"
#include "features/mosaic/ui/MosaicPage.h"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QMoveEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>

namespace {
constexpr int kShellWidth = 1320;
constexpr int kShellHeight = 860;

const char kShellModule[] = "shell/module";
const char kShellMaximized[] = "shell/maximized";
const char kShellRect[] = "shell/rect";
const char kShellOpenDir[] = "shell/openDir";

// 原生标题栏/任务栏要一个窗口图标：照侧栏品牌区 #BrandMark 画一枚（accent 圆角方块 + 白色「图」）。
QPixmap brandPixmap(int px)
{
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(Theme::kAccent));
    const qreal radius = px * 8.0 / 30.0;   // BrandMark 30px 时圆角 8，按比例缩放
    p.drawRoundedRect(QRectF(pm.rect()), radius, radius);
    QFont f(QStringLiteral("Microsoft YaHei UI"));
    f.setBold(true);
    f.setPixelSize(qRound(px * 15.0 / 30.0));
    p.setFont(f);
    p.setPen(QColor(Qt::white));
    p.drawText(pm.rect(), Qt::AlignCenter, QStringLiteral("图"));
    p.end();
    return pm;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(MainWindow::tr("多功能图片处理工具"));

    QIcon appIcon;
    for (int px : {16, 24, 32, 48, 64})
        appIcon.addPixmap(brandPixmap(px));
    setWindowIcon(appIcon);

    // 最小宽度按最吃宽度的页面（手写模拟的两列参数卡）反推：1310 = 参数区 1092 + 侧栏 188 + 余量。
    // ⚠️ 卡片是 setFixedWidth、布局压不动：窗口不够宽时卡片会把操作区挤出去、两列行溢出卡片。
    setMinimumSize(1310, 600);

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

    setCentralWidget(central);

    statusBar()->setSizeGripEnabled(false);
    // 窗口没有菜单栏，快捷键只能靠这里被看见一次
    statusBar()->showMessage(MainWindow::tr("就绪 · 把图片拖进窗口，或按 Ctrl+O 打开"));
    moduleLabel_ = new QLabel;
    moduleLabel_->setObjectName(QStringLiteral("Hint"));
    statusBar()->addPermanentWidget(moduleLabel_);

    restoreShellState();
    addShellShortcuts();

    Theme::applyWheelGuard(this);
}

void MainWindow::restoreShellState()
{
    const QSettings shell = AppConfig::settings(QStringLiteral("app"));

    // 默认几何：贴合屏幕可用区，否则底部内容会被裁掉
    const QRect avail = QApplication::primaryScreen()
                            ? QApplication::primaryScreen()->availableGeometry()
                            : QRect(0, 0, 1440, 900);
    QRect geom(avail.topLeft() + QPoint(10, 10),
               QSize(kShellWidth, kShellHeight).boundedTo(avail.size() - QSize(20, 20)));

    const QList<int> saved =
        AppConfig::commaInts(QStringLiteral("app"), QLatin1String(kShellRect));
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
    QSettings shell = AppConfig::settings(QStringLiteral("app"));
    shell.setValue(QLatin1String(kShellModule), moduleKey);
}

void MainWindow::saveShellState()
{
    QSettings shell = AppConfig::settings(QStringLiteral("app"));
    // 最大化/全屏时不能取 normalGeometry()（Windows 给的是含隐形边框的窗口框，比客户区大，
    const QRect geom = normalGeom_.isValid() ? normalGeom_ : geometry();
    shell.setValue(QLatin1String(kShellRect),
                   AppConfig::joinCommaInts({geom.x(), geom.y(), geom.width(), geom.height()}));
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
    openAct->setToolTip(MainWindow::tr("选择图片加入列表"));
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
    QString dir = AppConfig::settings(QStringLiteral("app"))
                      .value(QLatin1String(kShellOpenDir))
                      .toString();
    if (dir.isEmpty() || !QDir(dir).exists())
        dir = AppConfig::rootDir();

    const QStringList picked = QFileDialog::getOpenFileNames(
        this, MainWindow::tr("打开图片"), dir,
        algo::supportedReadFilters().join(QLatin1String(";;")));
    if (picked.isEmpty())
        return;

    QSettings shell = AppConfig::settings(QStringLiteral("app"));
    shell.setValue(QLatin1String(kShellOpenDir), QFileInfo(picked.first()).absolutePath());
    openFiles(picked);
    statusBar()->showMessage(MainWindow::tr("已打开 %1 张图片，已加入当前模块的图片列表")
                                 .arg(picked.size()),
                             6000);
}

QWidget *MainWindow::buildSidebar()
{
    auto *sidebar = new QWidget;
    sidebar->setObjectName(QStringLiteral("Sidebar"));
    sidebar->setFixedWidth(188);

    auto *box = new QVBoxLayout(sidebar);
    box->setContentsMargins(10, 12, 10, 10);
    box->setSpacing(4);

    auto *brand = new QWidget;
    brand->setObjectName(QStringLiteral("Brand"));
    auto *brandRow = new QHBoxLayout(brand);
    brandRow->setContentsMargins(4, 0, 0, 0);
    brandRow->setSpacing(9);

    auto *mark = new QLabel(MainWindow::tr("图"));
    mark->setObjectName(QStringLiteral("BrandMark"));
    mark->setFixedSize(30, 30);
    mark->setAlignment(Qt::AlignCenter);
    brandRow->addWidget(mark);

    auto *brandCol = new QVBoxLayout;
    brandCol->setSpacing(0);
    auto *brandTitle = new QLabel(MainWindow::tr("图片处理工具"));
    brandTitle->setObjectName(QStringLiteral("BrandTitle"));
    auto *brandSub = new QLabel(QStringLiteral("ImageTool"));
    brandSub->setObjectName(QStringLiteral("BrandSub"));
    brandCol->addWidget(brandTitle);
    brandCol->addWidget(brandSub);
    brandRow->addLayout(brandCol);
    brandRow->addStretch(1);
    box->addWidget(brand);
    box->addSpacing(12);

    auto *section = new QLabel(MainWindow::tr("功能模块"));
    section->setObjectName(QStringLiteral("NavSection"));
    box->addWidget(section);
    box->addSpacing(2);

    // 模块键与 config/<模块>.ini 同名：退出时记下的就是它，下次直接回到同一页
    box->addWidget(addNavItem(QStringLiteral("idcard"), MainWindow::tr("证件照制作"),
                              QStringLiteral("idphoto"), idPhotoPage_ = new IdPhotoPage));
    box->addWidget(addNavItem(QStringLiteral("doc"), MainWindow::tr("文档漂白矫正"),
                              QStringLiteral("docclean"), docPage_ = new DocCleanPage));
    box->addWidget(addNavItem(QStringLiteral("compress"), MainWindow::tr("批量压缩"),
                              QStringLiteral("compress"), compressPage_ = new CompressPage));
    box->addWidget(addNavItem(QStringLiteral("mosaic"), MainWindow::tr("马赛克拼图"),
                              QStringLiteral("mosaic"), mosaicPage_ = new MosaicPage));
    box->addWidget(addNavItem(QStringLiteral("shape"), MainWindow::tr("形状拼图"),
                              QStringLiteral("shape"), shapePage_ = new ShapePage));
    box->addWidget(addNavItem(QStringLiteral("superres"), MainWindow::tr("图像超分与增强"),
                              QStringLiteral("superres"), superResPage_ = new SuperResPage));
    box->addWidget(addNavItem(QStringLiteral("pen"), MainWindow::tr("手写模拟"),
                              QStringLiteral("hwsim"), hwsimPage_ = new HwSimPage));
    box->addWidget(addNavItem(QStringLiteral("stamp"), MainWindow::tr("电子印章制作"),
                              QStringLiteral("seal"), sealPage_ = new SealPage));

    // 图像编辑是独立的一页（不复用 WorkbenchPage 骨架），只在两条通用接线上与其它页一致：
    box->addWidget(addNavItem(QStringLiteral("edit"), MainWindow::tr("图像编辑"),
                              QStringLiteral("edit"), editPage_ = new EditPage));

    const QList<WorkbenchPage *> pages{idPhotoPage_, docPage_, compressPage_,
                                       mosaicPage_, shapePage_, hwsimPage_, superResPage_,
                                       sealPage_};
    for (WorkbenchPage *page : pages)
        connect(page, &WorkbenchPage::openImagesRequested, this, &MainWindow::chooseImages);

    // 图像编辑页不是 WorkbenchPage 的子类，单独接一条（同一条契约：空态点击 → 弹对话框）
    if (editPage_)
        connect(editPage_, &EditPage::openImagesRequested, this, &MainWindow::chooseImages);

    box->addStretch(1);

    auto *footer = new QLabel(MainWindow::tr("v0.1.0 · 本地处理，不上传"));
    footer->setObjectName(QStringLiteral("NavFooter"));
    box->addWidget(footer);

    return sidebar;
}

QPushButton *MainWindow::addNavItem(const QString &glyph, const QString &text,
                                    const QString &moduleKey, QWidget *page)
{
    stack_->addWidget(page);
    pageModule_.insert(page, moduleKey);

    auto *button = new QPushButton(text);
    // 彩色图标：每个模块一个固定色相（语义色表见 Theme autoIconColor）；选中态不换色。
    button->setIcon(Theme::icon(glyph, 16));
    button->setIconSize(QSize(16, 16));
    button->setProperty("navItem", true);
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setAccessibleName(text);
    navGroup_->addButton(button);
    navByKey_.insert(moduleKey, button);

    connect(button, &QPushButton::clicked, this, [this, page, text, moduleKey] {
        stack_->setCurrentWidget(page);
        if (moduleLabel_)
            moduleLabel_->setText(MainWindow::tr("当前模块：%1").arg(text));
        rememberModule(moduleKey);   // 切到哪个模块就记哪个（不等关闭）
    });
    return button;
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
