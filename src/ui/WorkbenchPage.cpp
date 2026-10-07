#include "ui/WorkbenchPage.h"

#include "core/config/AppConfig.h"
#include "core/io/FileScan.h"
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/FolderTreePanel.h"
#include "ui/widgets/ParamTabs.h"

#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDir>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSize>
#include <QSizePolicy>
#include <QSplitter>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

// ---- 工作区分隔比例：存进 config/<模块>.ini 的 [shell] 组，一行形如 workspace=270,910 ----
namespace {

// 跑完批处理之后，进度条停在满格多久再收起（毫秒）。
// 太短（<600）用户来不及看见「到 100% 了」；太长（>2500）会和下一次操作抢注意力。
constexpr int kProgressLingerMs = 1200;

QList<int> readShellSizes(const QString &module, const QString &key, int paneCount)
{
    const QList<int> saved = AppConfig::commaInts(module, QStringLiteral("shell/") + key);
    if (saved.size() != paneCount)
        return {};   // 栏数和当前布局对不上（改版过）→ 旧比例作废，用代码里的初始宽度
    for (int v : saved) {
        if (v <= 0)
            return {};
    }
    return saved;
}

void writeShellSizes(const QString &module, const QString &key, const QList<int> &sizes)
{
    QSettings s = AppConfig::settings(module);
    s.setValue(QStringLiteral("shell/") + key, AppConfig::joinCommaInts(sizes));
}

} // namespace

WorkbenchPage::WorkbenchPage(const QString &title, QWidget *parent)
    : QWidget(parent)
{
    // title = 模块显示名，目前只服务于调用处的可读性（六个页面都写着 tr("手写模拟") 这种）。
    // ⚠️ 不要拿它去 setAccessibleName：侧栏导航按钮（QPushButton）已经叫这个名字，
    //    页面再叫一遍，UIA 脚本按名字查找时会先命中这个不可聚焦的页面容器。
    Q_UNUSED(title);

    setAcceptDrops(true);
    // 模块名不占标题栏，改为无障碍名（UIA 定位用）。
    // ⚠️ 不给页面设 tooltip：模块的说明性文字在侧栏与状态栏都看得到，
    //    一个跟着鼠标在全页面乱飘的大提示框只会有干扰。

    // 拖放 → loadInitialFiles（虚函数，手写模拟页覆盖成「第一张当纸张底图」）。
    // 以前是六个页面各写一遍这条连接；连接里走虚函数，覆盖页自动走自己的语义。
    connect(this, &WorkbenchPage::filesDropped, this, [this](const QStringList &paths) {
        loadInitialFiles(paths);
    });

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 6, 10, 8);
    root->setSpacing(7);

    // ---------- ② 上方参数控制区 ----------
    // 高度由卡片行自己决定（不占弹性），剩余竖向空间全部给下方工作区。
    params_ = new ParamTabs(this);
    root->addWidget(params_);

    // ---------- ③ 右上操作区 ----------
    // 竖列面板，按钮自上而下排列；交给参数区挂到卡片行最右侧后与卡片自动等高。
    actionBar_ = new QWidget(this);
    actionBar_->setObjectName(QStringLiteral("Panel"));
    actionBar_->setFixedWidth(kActionColumnWidth);
    actionBar_->hide();
    actionColumn_ = new QVBoxLayout(actionBar_);
    actionColumn_->setContentsMargins(8, 8, 8, 8);
    actionColumn_->setSpacing(6);
    actionColumn_->addStretch(1);   // 按钮靠上，多余空间留在列底
    params_->setSideWidget(actionBar_);

    // ---------- ④ 下方工作区 ----------
    workArea_ = new QVBoxLayout;
    workArea_->setSpacing(7);
    workArea_->setContentsMargins(0, 0, 0, 0);
    root->addLayout(workArea_, 1);
}

void WorkbenchPage::addParamPage(const QString &title)
{
    params_->addPage(title);
}

void WorkbenchPage::setFilePanel(FolderTreePanel *panel)
{
    filePanel_ = panel;
}

void WorkbenchPage::loadInitialFiles(const QStringList &paths)
{
    if (!paths.isEmpty() && filePanel_)
        filePanel_->navigateTo(paths.first());
}

void WorkbenchPage::setupParamDebounce(int intervalMs)
{
    paramDebounce_ = new QTimer(this);
    paramDebounce_->setSingleShot(true);
    paramDebounce_->setInterval(intervalMs);
    connect(paramDebounce_, &QTimer::timeout, this, &WorkbenchPage::paramSettled);
}

void WorkbenchPage::touchParams()
{
    if (paramDebounce_)
        paramDebounce_->start();
}

QPushButton *WorkbenchPage::addResetAction(const QString &tip)
{
    addActionGap(10);   // 与上面的执行类动作分组
    resetBtn_ = addAction(tr("参数重置"), QStringLiteral("refresh"), tip);
    connect(resetBtn_, &QPushButton::clicked, this, &WorkbenchPage::onResetParams);
    return resetBtn_;
}

void WorkbenchPage::onResetParams()
{
    // 基类没有参数可重置：页面覆盖它，用 binder_.reset() 起头
}

QPushButton *WorkbenchPage::addOpenOutDirAction(const QString &tip,
                                                const std::function<QString()> &dir,
                                                const QString &shortText)
{
    auto *button = addAction(shortText.isEmpty() ? tr("打开输出目录") : shortText,
                             QStringLiteral("folder"), tip);
    // 文字可能被调用方缩短（一行两列的窄场合），无障碍名固定不变 —— 自动化脚本按它定位。
    button->setAccessibleName(tr("打开输出目录"));
    connect(button, &QPushButton::clicked, this, [dir] {
        const QString d = dir();
        if (d.isEmpty())
            return;
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });
    return button;
}

void WorkbenchPage::setBatchTargets(QProgressBar *progress,
                                    const QList<QPushButton *> &oneShotButtons,
                                    FolderTreePanel *fileTree)
{
    batchProgress_ = progress;
    batchOneShot_ = oneShotButtons;
    batchFileTree_ = fileTree;
}

void WorkbenchPage::setBatchRunning(bool running)
{
    // 单张动作（含「开始处理」）与批量互斥：它们和后台线程写的是同一批输出文件
    for (QPushButton *b : batchOneShot_) {
        if (b)
            b->setEnabled(!running);
    }
    if (batchProgress_) {
        if (running) {
            // 新任务开始：撤掉上一次「跑完停留」的收起计时，否则它会把这一轮又藏起来
            if (batchProgressHide_)
                batchProgressHide_->stop();
            batchProgress_->setVisible(true);
        } else {
            // 跑完先停在满格再收起。从前是「立刻隐藏 + setValue(0)」——
            // 顺序还写反了（先隐藏后赋值），用户根本看不见它走到过 100%，
            // 一条只在中间晃一下就消失的进度条，比没有还让人心里没底。
            // ⚠️ 只有「页面没接管结束文案」时才替它推到满格。文档漂白中止后会把
            //    format 改成「已停止」，那时候再填满就是自相矛盾（满格却说停了）。
            if (batchProgress_->format() == QLatin1String("%p%"))
                batchProgress_->setValue(batchProgress_->maximum());
            if (!batchProgressHide_) {
                batchProgressHide_ = new QTimer(this);
                batchProgressHide_->setSingleShot(true);
                connect(batchProgressHide_, &QTimer::timeout, this, [this] {
                    if (batchProgress_)
                        batchProgress_->setVisible(false);
                });
            }
            batchProgressHide_->start(kProgressLingerMs);
        }
    }
    if (batchFileTree_)
        batchFileTree_->setInteractionEnabled(!running);
}

QPushButton *WorkbenchPage::addAction(const QString &text, const QString &glyph, const QString &tip,
                                      bool accent)
{
    auto *button = accent ? Theme::accentButton(glyph, text, tip)
                          : Theme::glyphButton(glyph, text, tip);
    button->setCursor(Qt::PointingHandCursor);
    button->setMinimumHeight(24);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    // 插到末尾弹性项之前，保证按钮始终从列顶开始堆叠
    actionColumn_->insertWidget(actionColumn_->count() - 1, button);
    return button;
}

void WorkbenchPage::addActionGap(int px)
{
    actionColumn_->insertSpacing(actionColumn_->count() - 1, px);
}

void WorkbenchPage::addActionWidget(QWidget *widget)
{
    // 同样插到末尾弹性项之前，让控件紧跟在按钮下面而不是掉到列底
    actionColumn_->insertWidget(actionColumn_->count() - 1, widget);
}

void WorkbenchPage::addActionRow(QPushButton *left, QPushButton *right)
{
    if (!left || !right)
        return;

    // 两个按钮此前已被 addAction() 插进竖列 —— 先摘出来。removeWidget 只把它们移出布局，
    // 父控件仍是 actionBar_（insertWidget 当时 reparent 过），所以下面要显式改父到行容器。
    actionColumn_->removeWidget(left);
    actionColumn_->removeWidget(right);

    auto *row = new QWidget(actionBar_);
    row->setObjectName(QStringLiteral("ActionRow"));   // 透明底（见 style.qss）
    auto *box = new QHBoxLayout(row);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(6);
    left->setParent(row);
    right->setParent(row);
    // 各占一半：水平策略设成 Ignored（同 ParamCard::addEvenRow）—— 只给相同的 stretch 的话，
    // Qt 分的是「剩余空间」，两个按钮文字宽度不同就会一宽一窄。
    left->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    right->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    box->addWidget(left, 1);
    box->addWidget(right, 1);
    addActionWidget(row);
}

QSplitter *WorkbenchPage::makeSplitter(const QList<QWidget *> &panes, const QList<int> &stretch,
                                       const QList<int> &sizes, const QString &key)
{
    auto *splitter = new QSplitter(Qt::Horizontal);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(6);
    for (int i = 0; i < panes.size(); ++i) {
        splitter->addWidget(panes[i]);
        splitter->setStretchFactor(i, i < stretch.size() ? stretch[i] : 0);
    }
    if (sizes.size() == panes.size())
        splitter->setSizes(sizes);
    if (!key.isEmpty() && !shellModule_.isEmpty()) {
        const QList<int> saved = readShellSizes(shellModule_, key, panes.size());
        if (!saved.isEmpty())
            splitter->setSizes(saved);   // 宽度总和会和当前不同，Qt 按比例摊到实际可用宽度
        shellSplitters_.append({key, splitter});
    }
    return splitter;
}

void WorkbenchPage::setShellModule(const QString &module)
{
    shellModule_ = module;
}

WorkbenchPage::~WorkbenchPage()
{
    if (shellModule_.isEmpty())
        return;
    for (const auto &entry : shellSplitters_) {
        if (entry.second)
            writeShellSizes(shellModule_, entry.first, entry.second->sizes());
    }
}

void WorkbenchPage::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

CanvasPane *WorkbenchPage::makeCanvasPane(const QString &title, ImageCanvas *canvas)
{
    auto *pane = new CanvasPane(title, canvas);
    // 信号转信号：画布只负责说「用户想放图进来 / 拖进来这些文件」，
    // 具体怎么办是页面（或主窗口）的事 —— 画布不认识对话框，也不该认识。
    connect(canvas, &ImageCanvas::openRequested, this, &WorkbenchPage::openImagesRequested);
    connect(canvas, &ImageCanvas::filesDropped, this, &WorkbenchPage::filesDropped);
    return pane;
}

void WorkbenchPage::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls())
        return;
    const QStringList files = algo::expandDropUrls(event->mimeData()->urls());
    event->acceptProposedAction();
    if (!files.isEmpty())
        emit filesDropped(files);
}
