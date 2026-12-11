#pragma once

#include "ui/UndoStack.h"

#include <QHBoxLayout>
#include <QList>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <utility>

class QDragEnterEvent;
class QDropEvent;
class QPushButton;
class QShortcut;
class QSplitter;
class QTimer;
class QVBoxLayout;

class ImageListPanel;
class ImageCanvas;
class CanvasPane;

class WorkbenchPage : public QWidget
{
    Q_OBJECT

public:
    WorkbenchPage(const QString &title, QWidget *parent = nullptr);
    ~WorkbenchPage() override;

    virtual void loadInitialFiles(const QStringList &paths);

    // 切走模块时由主窗口调用：释放只在本模块内有意义的重缓存（会话特征、非当前图等）。
    virtual void onPageDeactivated() {}

signals:
    void filesDropped(const QStringList &paths);
    void openImagesRequested();
    // 参数防抖到期：连续拖滑块只发一次（见 setupParamDebounce）
    void paramSettled();

public:
    // 门禁读缝（tools/undogate.cpp）：栈里有多少步、游标在哪、能否上一步/下一步、
    // 第 i 步的动作名。纯查询、无副作用 —— 放公开区是因为门禁只拿到页面基类指针。
    int undoCount() const { return undoStack_.count(); }
    int undoIndex() const { return undoStack_.index(); }
    bool canUndo() const { return undoStack_.canUndo(); }
    bool canRedo() const { return undoStack_.canRedo(); }
    QString undoLabelAt(int i) const { return undoStack_.labelAt(i); }

    // 门禁读缝：操作区按钮全集、是否载图、跑批驱动口。
    QList<QPushButton *> actionButtons() const { return actionButtons_; }
    QList<QPushButton *> imageGatedActions() const { return imageGatedActions_; }
    bool hasImages() const { return hasImages_; }
    bool batchRunning() const { return batchRunning_; }
    void setBatchRunningForGate(bool running) { setBatchRunning(running); }

    // 立即把参数写盘（不等防抖）。给「退出」这条兜底路径用 —— `MainWindow::closeEvent`
    // 会遍历所有页面调它，保证「改完立刻关窗口」不丢参数（口径见 setupParamSaving 的注释）。
    void flushParams() { saveSettings(); }

    // 参数落盘防抖的统一间隔（毫秒）—— 全项目只有这一个数，EditPage 也取这个常量（别另写 300）。
    // ⚠️ 这是落盘的间隔；预览防抖各页另有自己的值（按计算成本调）。
    static constexpr int kParamSaveMs = 300;

protected:
    // 模块键（= config/<模块>.ini 的文件名），子类构造函数第一句调用；
    // 之后 makeSplitter() 才能把分隔比例写进同一 ini 的 [shell] 组。不调用 = 不做记忆。
    void setShellModule(const QString &module);

    // 把左侧照片列表登记给基类（loadInitialFiles 默认实现与拖放接线都要用）；buildWorkArea 建好面板后调一次。
    // ⚠️ 宽度只在这里 setFixedWidth 钉死、页面不许碰；省略 width = 统一 kFileColumnWidth，
    // 只有用户明确要求的页才传别的值。传 0 = 不钉宽（超分页把列表当底部横条，宽度跟随左列）。
    void setFilePanel(ImageListPanel *panel, int width = kFileColumnWidth);

    // 登记「必须有图片才能点」的操作区按钮（追加，与 requireReadyFor 同一口径）；状态由 setFilePanel()
    // 的列表信号驱动。
    void requireImagesFor(const QList<QPushButton *> &buttons);
    void setHasImages(bool has);
    void requireReadyFor(QPushButton *button, const std::function<bool()> &ready);
    void refreshActionState();

    // ⚠️ 这条链路只负责预览；落盘另有统一口径，见 setupParamSaving()。
    void setupParamDebounce(int intervalMs);
    void touchParams();

    // 连续变化 → touchParams() 停手 300ms 落盘；离散动作 → 直接 saveSettings()；退出兜底 → closeEvent 遍历调 flushParams()。
    // ⚠️ 兜底不挂 aboutToQuit（门禁探针会构造真页面、覆盖 build/config/*.ini 成夹具值）；用法：调一次 setupParamSaving()，子类覆盖 saveSettings()。
    void setupParamSaving();
    virtual void saveSettings() {}

    // 建一个动作按钮并登记进 actionButtons()（契约：样式、鼠标、跑批冻结都认这份登记），
    // **不摆放** —— 按钮没有父对象，进哪个版式由页面自己定：SidebarPage::addAction 放进顶部操作带，
    // improcess 页搬进自建的标题行。
    QPushButton *addAction(const QString &text, const QString &glyph,
                           const QString &tip = QString(), bool accent = false);

    // 「参数重置」：图标固定 refresh、accessibleName 固定（自动化按它定位）。
    // 点击进下面的虚函数，页面只管实现恢复链路；返回值与 resetAction() 同一个按钮（跑批时一起禁用）。
    QPushButton *addResetAction(const QString &tip);
    QPushButton *resetAction() const { return resetBtn_; }

    // 图标钮版：undoArc / redoArc 两枚图标钮挂进画布窗格标题行的行容器（页面自建
    // ActionRow，行内还有旋转三钮等同排钮）—— 与图像编辑页撤销/重做同一套字形
    // （undo2 直箭头、redo 时钟面，观感不对，别用）；禁用态换灰图文字钮版完全一致 ——
    // 门禁按契约定位，分不出摆放差异。2026-11-28 风格与超分标题行统一（viewBtn 30×30）。
    void addUndoHeadActions(QHBoxLayout *row);
    void pushUndo(const QString &label);
    void clearUndo();

    // 抓当前可撤销状态。基类默认给空快照（= 该页不参与撤销，pushUndo 直接落空）。
    virtual ui::PageSnapshot captureSnapshot() const { return ui::PageSnapshot(); }
    virtual void restoreSnapshot(const ui::PageSnapshot &) {}
    virtual void onUndoStateChanged() {}

    // 工作区左栏（图片列表）宽度，六个功能页共用同一个值，由 setFilePanel() 钉死。
    // ⚠️ 不能再往下收 —— 左栏底部工具条最小宽度约 194px（算式见 ImageListPanel 构造函数），再窄「N 照片」被静默裁掉。
    static constexpr int kFileColumnWidth = 270;

    // 跑批要冻结的东西一次登记好（单张动作按钮 + 照片列表），setBatchRunning() 一处切换。
    void setBatchTargets(const QList<QPushButton *> &oneShotButtons,
                         ImageListPanel *fileList = nullptr);
    // 只负责「禁用单张动作 + 冻结照片列表」；
    void setBatchRunning(bool running);

    virtual void onResetParams();

    QVBoxLayout *workArea() const { return workArea_; }

    // 建「画布 + 窗格」，把空态两种交互接到页面级信号：点击 → openImagesRequested()，
    // 拖入 → filesDropped()。收在基类里省得六页八处各接一遍，漏一处空态就点不动。
    CanvasPane *makeCanvasPane(const QString &title, ImageCanvas *canvas);
    // 泛化内容重载（内容不是 ImageCanvas：无空态交互、无缩放联动）。
    CanvasPane *makeCanvasPane(const QString &title, QWidget *content);

    // orientation 默认水平（六页共用的左右分栏）；超分页左列「上预览 / 下列表」传 Qt::Vertical。
    QSplitter *makeSplitter(const QList<QWidget *> &panes,
                            const QList<int> &stretch = {},
                            const QList<int> &sizes = {},
                            const QString &key = QString(),
                            Qt::Orientation orientation = Qt::Horizontal);

    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void doUndo();
    void doRedo();
    void refreshUndoActions();
    // addUndoHeadActions 的公共尾部（契约名 + connect + 快捷键 + 初始态）
    void installUndoActions();

    QVBoxLayout *workArea_ = nullptr;
    QString shellModule_;
    ImageListPanel *filePanel_ = nullptr;
    // 需要记忆分隔比例的分栏（key + 控件指针，控件由布局接管所有权）
    QList<std::pair<QString, QSplitter *>> shellSplitters_;
    // 参数防抖（setupParamDebounce 建，之后由 Qt 父子关系持有）—— 只驱动预览重算
    QTimer *paramDebounce_ = nullptr;
    // 参数落盘防抖（setupParamSaving 建）—— 与预览那条**分开**：预览间隔各页按自己的节奏设。
    QTimer *saveTimer_ = nullptr;
    QPushButton *resetBtn_ = nullptr;
    // 跑批时冻结的对象，见 setBatchTargets()
    QList<QPushButton *> batchOneShot_;
    QList<QPushButton *> actionButtons_;
    QList<QPushButton *> imageGatedActions_;
    QList<std::pair<QPushButton *, std::function<bool()>>> readyGatedActions_;
    bool hasImages_ = false;
    bool batchRunning_ = false;
    ImageListPanel *batchFileList_ = nullptr;
    // 撤销栈：栈语义全在 ui::UndoStack 里，这里只持有 + 两个按钮
    ui::UndoStack undoStack_;
    bool undoRestoring_ = false;
    QPushButton *undoBtn_ = nullptr;
    QPushButton *redoBtn_ = nullptr;
};
