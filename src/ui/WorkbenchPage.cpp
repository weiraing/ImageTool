#include "ui/WorkbenchPage.h"

#include "core/config/AppConfig.h"
#include "core/io/FileScan.h"
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ImageListPanel.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QSize>
#include <QSizePolicy>
#include <QSplitter>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QList<int> readShellSizes(const QString &module, const QString &key, int paneCount)
{
    const QList<int> saved = appconfig::commaInts(module, QStringLiteral("shell/") + key);
    if (saved.size() != paneCount)
        return {};
    for (int v : saved) {
        if (v <= 0)
            return {};
    }
    return saved;
}

void writeShellSizes(const QString &module, const QString &key, const QList<int> &sizes)
{
    // 门禁探针也构造真页面 ⇒ 析构时同样会走到这里，把探针里的分栏宽度写进用户的 ini。
    // 与 ParamBinder::save() 同一个开关：跑测试时设 IMTOOL_NO_SAVE=1。
    if (qEnvironmentVariableIsSet("IMTOOL_NO_SAVE"))
        return;
    QSettings s = appconfig::settings(module);
    s.setValue(QStringLiteral("shell/") + key, appconfig::joinCommaInts(sizes));
}

} // namespace

WorkbenchPage::WorkbenchPage(const QString &title, QWidget *parent)
    : QWidget(parent)
{
    // title = 模块显示名，只服务于调用处的可读性。
    // ⚠️ 不要拿它去 setAccessibleName：侧栏导航按钮已叫这个名字，UIA 按名查找会先命中这个不可聚焦容器。
    Q_UNUSED(title);

    setAcceptDrops(true);
    // 模块名不占标题栏，改为无障碍名（UIA 定位用）。
    // ⚠️ 不给页面设 tooltip：说明文字侧栏/状态栏都有，跟着鼠标乱飘的大提示框只有干扰。

    // 拖放 → loadInitialFiles（虚函数，覆盖页自动走自己的语义）。
    connect(this, &WorkbenchPage::filesDropped, this, [this](const QStringList &paths) {
        loadInitialFiles(paths);
    });

    // 根布局全宽出血：顶部功能标签栏、右栏都贴到页面边缘，不留缝；内容边距由各页的工作区自己补。
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // 工作区占掉标签栏以下的全部竖向空间；顶部还有功能标签栏的页面把它插在根布局第 0 行。
    workArea_ = new QVBoxLayout;
    workArea_->setSpacing(7);
    workArea_->setContentsMargins(0, 0, 0, 0);
    root->addLayout(workArea_, 1);
}

void WorkbenchPage::setFilePanel(ImageListPanel *panel, int width)
{
    filePanel_ = panel;
    if (!panel)
        return;
    // 左栏宽度在这里钉死，六个功能页只有一个来源（页面不必也不该再关心宽度）。
    // ⚠️ 必须是固定宽度而非分栏初始宽度：sizes 只是起点，缩小过一次就会把压窄值写进 ini 回不去；setFixedWidth 令 min==max 夹住这一栏。
    // width <= 0 = 不钉宽：列表横跨所在列的整个宽度（超分页底部横条），高度才参与分栏。
    if (width > 0)
        panel->setFixedWidth(width);
    // 列表是本页「有没有图片」的唯一状态源；载图/清空都发 imagesChanged。
    connect(panel, &ImageListPanel::imagesChanged, this,
            [this](const QStringList &images) { setHasImages(!images.isEmpty()); });
}

void WorkbenchPage::loadInitialFiles(const QStringList &paths)
{
    // 打开/拖进来的图片整批进列表（已按路径去重，重复打开同一批不会翻倍）。
    if (!paths.isEmpty() && filePanel_)
        filePanel_->addPaths(paths);
}

void WorkbenchPage::setupParamDebounce(int intervalMs)
{
    paramDebounce_ = new QTimer(this);
    paramDebounce_->setSingleShot(true);
    paramDebounce_->setInterval(intervalMs);
    connect(paramDebounce_, &QTimer::timeout, this, &WorkbenchPage::paramSettled);
}

// 参数落盘：全项目统一口径（三条规则见头文件），与 setupParamDebounce 是两条独立链路。
// ⚠️ 不挂 aboutToQuit：门禁探针也构造真页面，会把 build/config/*.ini 覆写成夹具值；退出兜底在 MainWindow::closeEvent，见 flushParams()。
void WorkbenchPage::setupParamSaving()
{
    if (saveTimer_)
        return;
    saveTimer_ = new QTimer(this);
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(kParamSaveMs);
    connect(saveTimer_, &QTimer::timeout, this, &WorkbenchPage::saveSettings);
}

void WorkbenchPage::touchParams()
{
    if (paramDebounce_)
        paramDebounce_->start();
    if (saveTimer_)
        saveTimer_->start();
}

QPushButton *WorkbenchPage::addResetAction(const QString &tip)
{
    resetBtn_ = addAction(tr("参数重置"), QStringLiteral("refresh"), tip);
    connect(resetBtn_, &QPushButton::clicked, this, &WorkbenchPage::onResetParams);
    return resetBtn_;
}

void WorkbenchPage::onResetParams()
{
}

// 只做三件事：建按钮、装快捷键、把栈的 canUndo/canRedo 映射到按钮 Enabled（栈语义见 ui/UndoStack.h）。

// 两个摆位的公共尾部：契约名（objectName 是门禁契约 Btn_Undo / Btn_Redo，改要同步 undogate）。
void WorkbenchPage::installUndoActions()
{
    undoBtn_->setAccessibleName(tr("撤销"));
    redoBtn_->setAccessibleName(tr("恢复"));
    undoBtn_->setObjectName(QStringLiteral("Btn_Undo"));
    redoBtn_->setObjectName(QStringLiteral("Btn_Redo"));
    connect(undoBtn_, &QPushButton::clicked, this, &WorkbenchPage::doUndo);
    connect(redoBtn_, &QPushButton::clicked, this, &WorkbenchPage::doRedo);

    // 快捷键 Ctrl+Z / Ctrl+R（复刻 DFM 实测值）；⚠️ GAP.md 写的「Ctrl+X」是笔误，原软件没有这条。
    auto *scUndo = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Z")), this);
    auto *scRedo = new QShortcut(QKeySequence(QStringLiteral("Ctrl+R")), this);
    connect(scUndo, &QShortcut::activated, this, &WorkbenchPage::doUndo);
    connect(scRedo, &QShortcut::activated, this, &WorkbenchPage::doRedo);
    scUndo->setContext(Qt::WindowShortcut);
    scRedo->setContext(Qt::WindowShortcut);

    refreshUndoActions();
}

// ⚠️ 禁用态必须 iconDual 换灰图：单色 QIcon 在 setEnabled(false) 后 Qt 几乎不淡化
// 2026-11-28 风格与超分预览标题行统一（viewBtn：30×30、20px、无边框悬停底）；钮挂进页面
// 自建的标题行 ActionRow（行容器吃 addHeadWidget 的行高，钮保持 30），不再各自占一行项。
// objectName 是门禁契约 Btn_Undo / Btn_Redo（undogate），改要同步。
void WorkbenchPage::addUndoHeadActions(QHBoxLayout *row)
{
    const auto makeHeadUndoBtn = [this, &row](const QString &glyph, const QString &objName,
                                              const QString &tip) {
        auto *b = new QPushButton;
        b->setObjectName(objName);
        b->setProperty("viewBtn", true);
        b->setIcon(theme::iconDual(glyph, 20, QColor(theme::kText),
                                   QColor(theme::kTextMuted)));
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(30, 30);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        row->addWidget(b, 0, Qt::AlignVCenter);
        return b;
    };
    undoBtn_ = makeHeadUndoBtn(QStringLiteral("undoArc"), QStringLiteral("Btn_Undo"), tr("Ctrl+Z"));
    redoBtn_ = makeHeadUndoBtn(QStringLiteral("redoArc"), QStringLiteral("Btn_Redo"), tr("Ctrl+R"));
    installUndoActions();
}

void WorkbenchPage::pushUndo(const QString &label)
{
    if (undoRestoring_)
        return;
    ui::PageSnapshot s = captureSnapshot();
    if (s.isEmpty())
        return;   // 该页不参与撤销（captureSnapshot 的默认实现），或当前没有可存的东西
    s.label = label;
    if (undoStack_.push(std::move(s)))
        refreshUndoActions();
}

void WorkbenchPage::clearUndo()
{
    undoStack_.clear();
    refreshUndoActions();
}

void WorkbenchPage::doUndo()
{
    const ui::PageSnapshot *s = undoStack_.undo();
    if (!s)
        return;
    const ui::PageSnapshot copy = *s;
    undoRestoring_ = true;
    restoreSnapshot(copy);
    undoRestoring_ = false;
    refreshUndoActions();
    onUndoStateChanged();
}

void WorkbenchPage::doRedo()
{
    const ui::PageSnapshot *s = undoStack_.redo();
    if (!s)
        return;
    const ui::PageSnapshot copy = *s;
    undoRestoring_ = true;
    restoreSnapshot(copy);
    undoRestoring_ = false;
    refreshUndoActions();
    onUndoStateChanged();
}

void WorkbenchPage::refreshUndoActions()
{
    if (undoBtn_)
        undoBtn_->setEnabled(canUndo());
    if (redoBtn_)
        redoBtn_->setEnabled(canRedo());
}

void WorkbenchPage::requireImagesFor(const QList<QPushButton *> &buttons)
{
    imageGatedActions_ += buttons;
    refreshActionState();
}

void WorkbenchPage::setHasImages(bool has)
{
    if (hasImages_ == has)
        return;
    hasImages_ = has;
    refreshActionState();
}

void WorkbenchPage::requireReadyFor(QPushButton *button, const std::function<bool()> &ready)
{
    if (!button || !ready)
        return;
    readyGatedActions_.append(std::make_pair(button, ready));
    refreshActionState();
}

void WorkbenchPage::refreshActionState()
{
    const bool on = hasImages_ && !batchRunning_;
    for (QPushButton *b : imageGatedActions_) {
        if (b)
            b->setEnabled(on);
    }
    for (const auto &g : readyGatedActions_) {
        if (g.first)
            g.first->setEnabled(!batchRunning_ && g.second());
    }
}

void WorkbenchPage::setBatchTargets(const QList<QPushButton *> &oneShotButtons,
                                    ImageListPanel *fileList)
{
    batchOneShot_ = oneShotButtons;
    batchFileList_ = fileList;
}

void WorkbenchPage::setBatchRunning(bool running)
{
    batchRunning_ = running;
    // 单张动作（含「开始处理」）与批量互斥：它们和后台线程写的是同一批输出文件
    for (QPushButton *b : batchOneShot_) {
        if (b)
            b->setEnabled(!running);
    }
    if (batchFileList_)
        batchFileList_->setInteractionEnabled(!running);
    // 上面的解冻是无条件的，会把空态本该灰掉的按钮点亮；最后按图片状态纠正回来。
    refreshActionState();
}

QPushButton *WorkbenchPage::addAction(const QString &text, const QString &glyph, const QString &tip,
                                      bool accent)
{
    auto *button = accent ? theme::accentButton(glyph, text, tip)
                          : theme::glyphButton(glyph, text, tip);
    button->setCursor(Qt::PointingHandCursor);
    button->setMinimumHeight(24);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    actionButtons_.append(button);
    return button;
}

QSplitter *WorkbenchPage::makeSplitter(const QList<QWidget *> &panes, const QList<int> &stretch,
                                       const QList<int> &sizes, const QString &key,
                                       Qt::Orientation orientation)
{
    auto *splitter = new QSplitter(orientation);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(6);
    for (int i = 0; i < panes.size(); ++i) {
        splitter->addWidget(panes[i]);
        splitter->setStretchFactor(i, i < stretch.size() ? stretch[i] : 0);
    }
    if (sizes.size() == panes.size())
        splitter->setSizes(sizes);
    if (!key.isEmpty() && !shellModule_.isEmpty()) {
        QList<int> saved = readShellSizes(shellModule_, key, panes.size());
        if (!saved.isEmpty()) {
            // ⚠️ 固定宽度的栏不认存档值：存档宽度 > 当前固定宽度时，qGeomCalc 的收缩路径会把
            // 多出的那段直接丢掉（不分给别的栏）→ 右边凭空出空隙；改写成固定宽度则走增长路径，空隙消失。
            for (int i = 0; i < saved.size() && i < panes.size(); ++i) {
                QWidget *w = panes.at(i);
                if (w->minimumWidth() > 0 && w->minimumWidth() == w->maximumWidth())
                    saved[i] = w->minimumWidth();
            }
            splitter->setSizes(saved);
        }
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
    connect(canvas, &ImageCanvas::openRequested, this, &WorkbenchPage::openImagesRequested);
    connect(canvas, &ImageCanvas::filesDropped, this, &WorkbenchPage::filesDropped);
    return pane;
}

// 泛化内容重载：没有 ImageCanvas 的空态交互/缩放联动可接
CanvasPane *WorkbenchPage::makeCanvasPane(const QString &title, QWidget *content)
{
    return new CanvasPane(title, content);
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
