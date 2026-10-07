#include <cstdio>

#include <cstdio>

#include "app/Language.h"
#include "app/MainWindow.h"

#include "core/config/AppConfig.h"
#include "core/io/ImageIO.h"
#include "ui/Theme.h"
#include "ui/WorkbenchPage.h"
#include "features/compress/ui/CompressPage.h"
#include "features/docclean/ui/DocCleanPage.h"
#include "features/hwsim/ui/HwSimPage.h"
#include "features/superres/ui/SuperResPage.h"
#include "features/idphoto/ui/IdPhotoPage.h"
#include "features/mosaic/ui/MosaicPage.h"

#ifdef Q_OS_WIN
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <windowsx.h>   // GET_X_LPARAM / GET_Y_LPARAM
#endif

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMoveEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QVBoxLayout>

namespace {
// 无边框窗口「算作边缘」的厚度（逻辑像素）：鼠标落在这圈内 → 交给系统做原生缩放
constexpr int kResizeBorder = 5;

// 首次运行（没有 ini）时的窗口尺寸，高度会再贴合屏幕可用区
constexpr int kShellWidth = 1320;
constexpr int kShellHeight = 860;

// config/app.ini 的 [shell] 组
const char kShellModule[] = "shell/module";
const char kShellMaximized[] = "shell/maximized";
const char kShellRect[] = "shell/rect";   // "x,y,w,h"
const char kShellOpenDir[] = "shell/openDir";   // 上次「打开图片」停在哪个目录

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(MainWindow::tr("多功能图片处理工具"));

    // 去掉系统标题栏，改用下面自绘的 #TitleBar。
    // 只保留 Qt::CustomizeWindowHint（不带 WindowTitleHint）→ 不生成 WS_CAPTION，
    // 但 WS_THICKFRAME 还在，窗口依然可以被系统拉伸/吸附，也保留投影与圆角。
    setWindowFlags(Qt::Window | Qt::CustomizeWindowHint | Qt::WindowSystemMenuHint);

    // 最小宽度按最吃宽度的页面反推：手写模拟「字体与排版」页 4 张卡一行，其中「字距与行距」
    // 卡是**一行两个参数（两列）**，单行最宽 = 字距(24) + 4 + 数字框(70) + 列间隙(6)
    // + 波动(24) + 4 + 数字框(63) = **195 逻辑像素**；卡内内容区 = 卡宽 − 26.7
    // → 卡宽必须 ≥ 222。4×222 + 3×8 卡间隙 + 页边距 16 + 操作区 156 + 行间距 8 = 1092（参数区），
    // 加侧栏 188 与右边距 20 = 1302；取 **1310** 留一点余量。
    // ⚠️ 卡片是 setFixedWidth、布局压不动 —— 窗口窄到装不下时，卡片行会把右侧操作区挤出窗口；
    //    而 `relayoutPage` 的下限软夹又会把卡片压到 222 以下，**卡内两列行就会溢出到隔壁卡片上**
    //    （实测窗口 1040 时溢出 43px，`docs/_dump.ps1` 报 4 处 OVERFLOW）。
    //    所以这条最小宽度是「两列布局」的硬需求，不是随便取的余量。
    setMinimumSize(1310, 600);

    auto *central = new QWidget(this);
    auto *outer = new QVBoxLayout(central);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    titleBar_ = buildTitleBar();
    outer->addWidget(titleBar_);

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

    // ---------- 状态栏 ----------
    statusBar()->setSizeGripEnabled(false);
    // 无边框窗口没有菜单栏，快捷键只能靠这里被看见一次
    statusBar()->showMessage(MainWindow::tr("就绪 · 把图片拖进窗口，或按 Ctrl+O 打开"));
    moduleLabel_ = new QLabel;
    moduleLabel_->setObjectName(QStringLiteral("Hint"));
    statusBar()->addPermanentWidget(moduleLabel_);

    restoreShellState();   // 要等导航建好：按上次记录的模块键选中那一页
    addShellShortcuts();

    Theme::applyWheelGuard(this);
    syncMaxButton();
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
        // 落在哪块屏就用哪块屏校验（拔了副屏 / 改过分辨率时旧坐标可能已经够不着）
        for (const QScreen *screen : QApplication::screens()) {
            const QRect av = screen->availableGeometry();
            if (!av.intersects(rect))
                continue;
            // 尺寸夹在「最小可用尺寸」和「这块屏的可用尺寸」之间
            const QSize size = rect.size()
                                   .boundedTo(av.size())
                                   .expandedTo(QSize(minimumWidth(), minimumHeight()));
            // 左上角也拉回屏内，保证整块窗口都看得见、拖得着
            // （qMax 兜底：屏比最小尺寸还窄时上界会小于下界，这时就贴左上角）
            const QPoint pos(
                qBound(av.left(), rect.x(), qMax(av.left(), av.right() - size.width() + 1)),
                qBound(av.top(), rect.y(), qMax(av.top(), av.bottom() - size.height() + 1)));
            geom = QRect(pos, size);
            break;
        }
    }
    setGeometry(geom);
    normalGeom_ = geom;   // 隐藏状态下不会有 resize/move 事件，先自己记一份
    if (shell.value(QLatin1String(kShellMaximized)).toBool())
        setWindowState(Qt::WindowMaximized);   // 隐藏状态下只记录，show() 时才生效

    const QString lastModule = shell.value(QLatin1String(kShellModule)).toString();
    QPushButton *nav = navByKey_.value(lastModule);
    if (!nav && !navGroup_->buttons().isEmpty())
        nav = static_cast<QPushButton *>(navGroup_->buttons().first());
    if (nav)
        nav->click();   // 触发 clicked → 切页 + 更新状态栏模块名
}

void MainWindow::saveShellState()
{
    QSettings shell = AppConfig::settings(QStringLiteral("app"));
    // 最大化 / 全屏时不能取 normalGeometry()：Windows 给的是**窗口框**（含那圈隐形
    // 边框），比 Qt 的 geometry()（客户区）大 16px，来回几次窗口会一路往上爬。
    // 所以用拉伸/移动时自己记下的那份普通几何。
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
    saveShellState();
    QMainWindow::closeEvent(event);
}

void MainWindow::addShellShortcuts()
{
    // 没有菜单栏，快捷键只能挂在窗口上（addAction 让整个窗口的按键都能命中）
    auto *openAct = new QAction(MainWindow::tr("打开图片…"), this);
    openAct->setShortcut(QKeySequence::Open);   // Ctrl+O
    openAct->setToolTip(MainWindow::tr("选一张或多张图片，各模块都会直接收到"));
    connect(openAct, &QAction::triggered, this, &MainWindow::chooseImages);
    addAction(openAct);

    auto *quitAct = new QAction(MainWindow::tr("退出"), this);
    quitAct->setShortcut(QKeySequence::Quit);   // Ctrl+Q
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
        dir = AppConfig::rootDir();   // 上次没记上（或那个目录已经没了）

    const QStringList picked = QFileDialog::getOpenFileNames(
        this, MainWindow::tr("打开图片"), dir,
        algo::supportedReadFilters().join(QLatin1String(";;")));
    if (picked.isEmpty())
        return;

    QSettings shell = AppConfig::settings(QStringLiteral("app"));
    shell.setValue(QLatin1String(kShellOpenDir), QFileInfo(picked.first()).absolutePath());
    openFiles(picked);
    statusBar()->showMessage(MainWindow::tr("已打开 %1 张图片，各模块都能直接用").arg(picked.size()),
                             6000);
}

QWidget *MainWindow::buildTitleBar()
{
    // 一条 32px 的窄条：左侧整块留空（拖动窗口用），右侧三个窗口按钮。
    // 高度 = 1px 上边距 + 30px 按钮 + 1px 下边框（样式表 #TitleBar 的 border-bottom）。
    auto *bar = new QWidget;
    bar->setObjectName(QStringLiteral("TitleBar"));
    bar->setFixedHeight(32);

    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 1, 0, 0);
    row->setSpacing(0);
    row->addStretch(1);   // 不放文字：侧栏品牌区已有应用名，重复；这块空白即拖动区

    winBtns_ = new QWidget;
    winBtns_->setObjectName(QStringLiteral("WinBtns"));
    auto *btns = new QHBoxLayout(winBtns_);
    btns->setContentsMargins(0, 0, 0, 0);
    btns->setSpacing(0);

    auto *minBtn = Theme::windowButton(QStringLiteral("winMin"), MainWindow::tr("最小化"));
    minBtn->setObjectName(QStringLiteral("WinMinBtn"));
    connect(minBtn, &QPushButton::clicked, this, &MainWindow::showMinimized);

    maxBtn_ = Theme::windowButton(QStringLiteral("winMax"), MainWindow::tr("最大化"));
    maxBtn_->setObjectName(QStringLiteral("WinMaxBtn"));
    // 名称固定，便于自动化定位；状态变化只改 tooltip 与图标
    maxBtn_->setAccessibleName(MainWindow::tr("最大化或还原"));
    connect(maxBtn_, &QPushButton::clicked, this, &MainWindow::toggleMaximized);

    auto *closeBtn = Theme::windowButton(QStringLiteral("winClose"), MainWindow::tr("关闭"));
    closeBtn->setObjectName(QStringLiteral("WinCloseBtn"));
    connect(closeBtn, &QPushButton::clicked, this, &QWidget::close);

    btns->addWidget(minBtn);
    btns->addWidget(maxBtn_);
    btns->addWidget(closeBtn);
    row->addWidget(winBtns_);

    return bar;
}

void MainWindow::toggleMaximized()
{
    if (isMaximized())
        showNormal();
    else
        showMaximized();
}

void MainWindow::syncMaxButton()
{
    if (!maxBtn_)
        return;
    const bool max = isMaximized() || isFullScreen();
    maxBtn_->setIcon(Theme::icon(max ? QStringLiteral("winRestore") : QStringLiteral("winMax"), 14,
                                 QColor(Theme::kTextSecondary)));
    maxBtn_->setToolTip(max ? MainWindow::tr("向下还原") : MainWindow::tr("最大化"));
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange)
        syncMaxButton();
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    if (eventType == QByteArrayLiteral("windows_generic_MSG")) {
        auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST) {
            const int sx = GET_X_LPARAM(msg->lParam);
            const int sy = GET_Y_LPARAM(msg->lParam);

            // ① 窗口边缘 → 交给系统做原生缩放（最大化时不做，否则会多出一圈「隐形边框」）
            if (!isMaximized() && !isFullScreen()) {
                RECT wr{};
                GetWindowRect(reinterpret_cast<HWND>(winId()), &wr);
                const int b = qRound(kResizeBorder * devicePixelRatioF());
                const bool left = sx < wr.left + b;
                const bool right = sx >= wr.right - b;
                const bool top = sy < wr.top + b;
                const bool bottom = sy >= wr.bottom - b;
                int hit = 0;
                if (top && left)           hit = HTTOPLEFT;
                else if (top && right)     hit = HTTOPRIGHT;
                else if (bottom && left)   hit = HTBOTTOMLEFT;
                else if (bottom && right)  hit = HTBOTTOMRIGHT;
                else if (left)             hit = HTLEFT;
                else if (right)            hit = HTRIGHT;
                else if (top)              hit = HTTOP;
                else if (bottom)           hit = HTBOTTOM;
                if (hit != 0) {
                    *result = hit;
                    return true;
                }
            }

            // ② 标题栏空白区 → HTCAPTION：拖动、贴边吸附全部交给系统，比自己写 mouseMove 更贴近原生手感。
            //    ⚠️ 三个窗口按钮所在的子矩形必须排除，否则点击会被系统当成「拖标题栏」而点不到按钮。
            if (titleBar_ && winBtns_) {
                const QPoint local =
                    mapFromGlobal((QPointF(sx, sy) / devicePixelRatioF()).toPoint());
                if (titleBar_->geometry().contains(local)) {
                    const QRect btns(winBtns_->mapTo(this, QPoint(0, 0)), winBtns_->size());
                    if (!btns.contains(local)) {
                        *result = HTCAPTION;
                        return true;
                    }
                }
            }
        }

        // ③ 双击标题栏 → 最大化 / 还原。
        //    非客户区的双击，Windows 用 WM_NCLBUTTONDBLCLK **代替**第二次 WM_NCLBUTTONDOWN，
        //    而 Qt 不保证把它转下来，所以两条路都接：DBLCLK 是正路，另加「自己数两次 DOWN 间隔」兜底。
        //    用 lastToggleMs_ 去重，避免两条路同时命中时来回切两次。
        if (msg->wParam == HTCAPTION
            && (msg->message == WM_NCLBUTTONDBLCLK || msg->message == WM_NCLBUTTONDOWN)) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            const bool isDblMsg = (msg->message == WM_NCLBUTTONDBLCLK);
            const bool twoDowns = captionDownMs_ != 0
                                  && now - captionDownMs_ <= QApplication::doubleClickInterval();
            if (isDblMsg || twoDowns) {
                captionDownMs_ = 0;
                if (now - lastToggleMs_ > 400) {
                    lastToggleMs_ = now;
                    toggleMaximized();
                }
                if (isDblMsg) {
                    *result = 0;
                    return true;
                }
            } else {
                captionDownMs_ = now;
            }
        }
    }
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

QWidget *MainWindow::buildSidebar()
{
    auto *sidebar = new QWidget;
    sidebar->setObjectName(QStringLiteral("Sidebar"));
    sidebar->setFixedWidth(188);

    auto *box = new QVBoxLayout(sidebar);
    box->setContentsMargins(10, 12, 10, 10);
    box->setSpacing(4);

    // ---------- 品牌区 ----------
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

    // ---------- 功能导航 ----------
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
    box->addWidget(addNavItem(QStringLiteral("pen"), MainWindow::tr("手写模拟"),
                              QStringLiteral("hwsim"), hwsimPage_ = new HwSimPage));
    box->addWidget(addNavItem(QStringLiteral("superres"), MainWindow::tr("图像超分与增强"),
                              QStringLiteral("superres"), superResPage_ = new SuperResPage));

    // 画布空态那块「点击或拖入图片」被点一下 → 主窗口去弹「打开图片」对话框。
    // 六页共用同一句：画布只发出「用户想放图进来」的意图，对话框归主窗口。
    // （侧栏底部原来那个「打开图片…」按钮已删 —— 入口挪到画布中央更贴近操作。）
    const QList<WorkbenchPage *> pages{idPhotoPage_, docPage_, compressPage_,
                                       mosaicPage_, hwsimPage_, superResPage_};
    for (WorkbenchPage *page : pages)
        connect(page, &WorkbenchPage::openImagesRequested, this, &MainWindow::chooseImages);

    box->addStretch(1);

    // 语言下拉：中文是源语言、永远在列；其它语言要有 <软件目录>/i18n/imtool_<代号>.qm
    // 才会出现（没翻译包就别摆个选不动的下拉）。切换只记进 config/app.ini，重启生效。
    const QStringList locales = Language::available();
    if (locales.size() > 1) {
        lang_ = new QComboBox;
        for (const QString &locale : locales)
            lang_->addItem(Language::displayName(locale), locale);
        lang_->setCurrentIndex(qMax(0, locales.indexOf(Language::code())));
        lang_->setAccessibleName(MainWindow::tr("语言"));
        lang_->setToolTip(MainWindow::tr("界面语言，切换后重启程序生效。\n"
                                         "翻译文件放在软件目录的 i18n/ 里，只有中文时这里不显示。"));
        connect(lang_, &QComboBox::activated, this, [this] {
            Language::setCode(lang_->currentData().toString());
            statusBar()->showMessage(MainWindow::tr("语言已设为 %1，重启程序后生效")
                                         .arg(lang_->currentText()), 8000);
        });
        box->addWidget(lang_);
        box->addSpacing(4);
    }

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
    button->setIcon(Theme::icon(glyph, 16, QColor(Theme::kTextSecondary)));
    button->setIconSize(QSize(16, 16));
    button->setProperty("navItem", true);
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setAccessibleName(text);
    navGroup_->addButton(button);
    navByKey_.insert(moduleKey, button);

    // 图标随选中态变色：默认浅灰，选中变强调色 —— 否则勾选态的字变色了、
    // 图标还是一团黑（用户反馈「图标与功能/状态不符」的一部分）
    connect(button, &QPushButton::toggled, button, [button, glyph] {
        button->setIcon(Theme::icon(glyph, 16, QColor(button->isChecked()
                                                          ? QColor(Theme::kAccentHover)
                                                          : QColor(Theme::kTextSecondary))));
    });

    connect(button, &QPushButton::clicked, this, [this, page, text] {
        stack_->setCurrentWidget(page);
        if (moduleLabel_)
            moduleLabel_->setText(MainWindow::tr("当前模块：%1").arg(text));
    });
    return button;
}

void MainWindow::openFiles(const QStringList &files)
{
    // 同一批文件同时进入各列表页，切换工具时无需重复添加
    idPhotoPage_->loadInitialFiles(files);
    docPage_->loadInitialFiles(files);
    compressPage_->loadInitialFiles(files);
    mosaicPage_->loadInitialFiles(files);
    hwsimPage_->loadInitialFiles(files);
    superResPage_->loadInitialFiles(files);
}
