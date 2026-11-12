#pragma once

#include "ui/UndoStack.h"

#include <QList>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <utility>

class QDragEnterEvent;
class QDropEvent;
class QProgressBar;
class QPushButton;
class QShortcut;
class QSplitter;
class QTimer;
class QVBoxLayout;

class ImageListPanel;
class ImageCanvas;
class CanvasPane;
class ParamTabs;

class WorkbenchPage : public QWidget
{
    Q_OBJECT

public:
    WorkbenchPage(const QString &title, QWidget *parent = nullptr);
    ~WorkbenchPage() override;

    virtual void loadInitialFiles(const QStringList &paths);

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
    // ⚠️ 宽度只在这里 setFixedWidth 钉死、页面不许碰；省略 width = 统一 kFileColumnWidth，只有用户明确要求的页才传别的值。
    void setFilePanel(ImageListPanel *panel, int width = kFileColumnWidth);

    // 登记「必须有图片才能点」的操作区按钮；状态由 setFilePanel() 的列表信号驱动。
    void requireImagesFor(const QList<QPushButton *> &buttons);
    void setHasImages(bool has);
    void requireReadyFor(QPushButton *button, const std::function<bool()> &ready);
    void refreshActionState();

    void addParamPage(const QString &title);
    ParamTabs *params() const { return params_; }

    // ⚠️ 这条链路只负责预览；落盘另有统一口径，见 setupParamSaving()。
    void setupParamDebounce(int intervalMs);
    void touchParams();

    // 连续变化 → touchParams() 停手 300ms 落盘；离散动作 → 直接 saveSettings()；退出兜底 → closeEvent 遍历调 flushParams()。
    // ⚠️ 兜底不挂 aboutToQuit（门禁探针会构造真页面、覆盖 build/config/*.ini 成夹具值）；用法：调一次 setupParamSaving()，子类覆盖 saveSettings()。
    void setupParamSaving();
    virtual void saveSettings() {}

    QPushButton *addAction(const QString &text, const QString &glyph,
                           const QString &tip = QString(), bool accent = false);
    void addActionGap(int px = 8);
    void addActionWidget(QWidget *widget);

    // 把两个已有动作按钮并排成一行两列，插到列末（不新建按钮、不接管 connect）。
    // ⚠️ 每个按钮只有 ~67 逻辑像素，文字最多 2 个汉字（3 字被裁尾）→ 缩到 2 字并用 setAccessibleName() 保住契约名。
    void addActionRow(QPushButton *left, QPushButton *right);

    // 「参数重置」：图标固定 refresh、accessibleName 固定（自动化按它定位），自动与执行类动作隔开。
    // 点击进下面的虚函数，页面只管实现恢复链路；返回值与 resetAction() 同一个按钮（跑批时一起禁用）。
    QPushButton *addResetAction(const QString &tip);
    QPushButton *resetAction() const { return resetBtn_; }

    QPushButton *addOpenOutDirAction(const QString &tip,
                                     const std::function<QString()> &dir,
                                     const QString &shortText = QString());

    // 图标钮版：undoArc / redoArc 两枚图标钮挂到画布窗格标题行右端 —— 与图像编辑页
    // 撤销/重做同一套字形（undo2 直箭头、redo 时钟面，观感不对，别用）；禁用态换灰图
    // 文字钮版完全一致 —— 门禁按契约定位，分不出摆放差异。
    void addUndoHeadActions(CanvasPane *pane);
    void pushUndo(const QString &label);
    void clearUndo();

    // 抓当前可撤销状态。基类默认给空快照（= 该页不参与撤销，pushUndo 直接落空）。
    virtual ui::PageSnapshot captureSnapshot() const { return ui::PageSnapshot(); }
    virtual void restoreSnapshot(const ui::PageSnapshot &) {}
    virtual void onUndoStateChanged() {}

    static constexpr int kActionColumnWidth = 156;

    // 工作区左栏（图片列表）宽度，六个功能页共用同一个值，由 setFilePanel() 钉死。
    // ⚠️ 不能再往下收 —— 左栏底部工具条最小宽度约 194px（算式见 ImageListPanel 构造函数），再窄「N 照片」被静默裁掉。
    static constexpr int kFileColumnWidth = 270;

    // 跑批要冻结的东西一次登记好（进度条宿主 + 单张动作按钮 + 照片列表），setBatchRunning() 一处切换。
    void setBatchTargets(QProgressBar *progress, const QList<QPushButton *> &oneShotButtons,
                         ImageListPanel *fileList = nullptr);
    // 只负责「禁用单张动作 + 显隐进度条 + 冻结照片列表」；
    void setBatchRunning(bool running);

    virtual void onResetParams();

    QVBoxLayout *workArea() const { return workArea_; }

    // 建「画布 + 窗格」，把空态两种交互接到页面级信号：点击 → openImagesRequested()，
    // 拖入 → filesDropped()。收在基类里省得六页八处各接一遍，漏一处空态就点不动。
    CanvasPane *makeCanvasPane(const QString &title, ImageCanvas *canvas);
    // 泛化内容重载（内容不是 ImageCanvas：无空态交互、无缩放联动）。
    CanvasPane *makeCanvasPane(const QString &title, QWidget *content);

    QSplitter *makeSplitter(const QList<QWidget *> &panes,
                            const QList<int> &stretch = {},
                            const QList<int> &sizes = {},
                            const QString &key = QString());

    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void doUndo();
    void doRedo();
    void refreshUndoActions();
    // addUndoActions / addUndoHeadActions 的公共尾部（契约名 + connect + 快捷键 + 初始态）
    void installUndoActions();

    ParamTabs *params_ = nullptr;
    QWidget *actionBar_ = nullptr;
    QVBoxLayout *actionColumn_ = nullptr;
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
    QProgressBar *batchProgress_ = nullptr;
    QList<QPushButton *> batchOneShot_;
    QList<QPushButton *> actionButtons_;
    QList<QPushButton *> imageGatedActions_;
    QList<std::pair<QPushButton *, std::function<bool()>>> readyGatedActions_;
    bool hasImages_ = false;
    bool batchRunning_ = false;
    ImageListPanel *batchFileList_ = nullptr;
    QTimer *batchProgressHide_ = nullptr;
    // 撤销栈：栈语义全在 ui::UndoStack 里，这里只持有 + 两个按钮
    ui::UndoStack undoStack_;
    bool undoRestoring_ = false;
    QPushButton *undoBtn_ = nullptr;
    QPushButton *redoBtn_ = nullptr;
};
