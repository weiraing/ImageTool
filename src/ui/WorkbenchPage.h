#pragma once

#include <QList>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <utility>

class QDragEnterEvent;
class QDropEvent;
class QProgressBar;
class QPushButton;
class QSplitter;
class QTimer;
class QVBoxLayout;

class FolderTreePanel;
class ImageCanvas;
class CanvasPane;
class ParamTabs;

// 功能页外壳：窗口固定切成四个区，子类只能通过下面的 API 往区里放东西。
//
//   ┌────────┬──────────────────────────────────────┬────────┐
//   │ ① 功能 │ ② 上方参数控制区                      │ ③ 操作 │
//   │ 区     │ [Tab] [Tab]                           │ 区     │
//   │ 模块   │ ┌────────┐┌────────┐┌────────┐        │ （右上）│
//   │ 导航   │ │参数卡片 ││参数卡片 ││参数卡片 │        │ 开始处理│
//   │        │ └────────┘└────────┘────────┘        │ 保存    │
//   │(主窗口 ├──────────────────────────────────────┴────────┤
//   │ 侧栏)  │ ④ 下方工作区（目录树 / 画布 / 结果清单）        │
//   └────────┴───────────────────────────────────────────────┘
//
// ① 左侧功能区：主窗口的「功能模块」导航（MainWindow），一个模块一页，
//    不归本类管 —— 页面自己不再摆一条同级导航栏。
// ② 上方参数控制区：params() 返回的 ParamTabs，顶部分页条 + 每页若干张 ParamCard 横向排列。
//    分页用 addParamPage() 声明，卡片用 params()->addCard() 往当前分页放。
// ③ 右上操作区：addAction() 建出的竖列，挂在参数卡片行的最右侧、与卡片等高。
// ④ 下方工作区：workArea()，子类把 makeSplitter() 搭好的分栏 addWidget 进来。
//
// 加一个新功能分区 = 加一个 addParamPage()（+ 它的卡片），四区骨架不用动。
//
// 页面整体接受文件拖入，统一通过 filesDropped() 抛出，子类只需连接处理。
class WorkbenchPage : public QWidget
{
    Q_OBJECT

public:
    WorkbenchPage(const QString &title, QWidget *parent = nullptr);
    ~WorkbenchPage() override;

    // 「主窗口打开图片 → 分发到各模块」的入口：默认实现 = 让左侧目录树导航到第一张
    // 所在目录（六个模块里五个是这条语义；手写模拟覆盖它，把拖进来的图当纸张底图）。
    // 页面拖放（filesDropped）也接在同一处：以前是六个页面各写一遍这条连接。
    virtual void loadInitialFiles(const QStringList &paths);

signals:
    void filesDropped(const QStringList &paths);
    // 画布空态那块「点击或拖入图片」被点了一下 → 主窗口去弹「打开图片」对话框
    void openImagesRequested();
    // 参数防抖到期：连续拖滑块只发一次（见 setupParamDebounce）
    void paramSettled();

protected:
    // 模块键（= config/<模块>.ini 的文件名）。子类在构造函数的**第一句**调用它，
    // 之后 makeSplitter() 才能把工作区分隔比例写进同一个 ini 的 [shell] 组。
    // 不调用 = 不做记忆（分隔条每次回到代码里写死的初始宽度）。
    void setShellModule(const QString &module);

    // 把左侧目录树登记给基类：loadInitialFiles 的默认实现与拖放接线都要用它。
    // 在 buildWorkArea 里建好 FolderTreePanel 后调一次。
    void setFilePanel(FolderTreePanel *panel);

    // ---- ② 上方参数控制区：声明一个参数分页 ----
    // 顶部分页条上多一个 Tab，同时开一页空白分页；之后用 params()->addCard() 往这一页放卡片。
    // title 就是 Tab 上的文字，也是 UIA 脚本定位分页用的名字。
    void addParamPage(const QString &title);
    ParamTabs *params() const { return params_; }

    // ---- ② 参数改动的防抖调度（五个模块形态完全一样，收在这里）----
    // 建完控件调用一次 setupParamDebounce(毫秒)，把 paramSettled() 连到页面的
    // 「重算预览 + 存设置」槽；之后控件回调里只写 touchParams()。
    void setupParamDebounce(int intervalMs);
    void touchParams();   // 重新计时（不建 timer 就调用 = 什么都不做）

    // ---- ③ 右上操作区 ----
    // 添加一个动作按钮（垂直排列、占满列宽）。text/glyph 随模块不同而不同，
    // 例如「一键完成」「开始压缩」「保存」「打印」。accent=true 生成强调色按钮，
    // 用于模块的「主操作」（如「开始处理」）。
    // 6 个以上动作会把参数区撑得很高：先想想哪些能进参数卡（文档漂白的
    // 「四角检测」、证件照的「智能裁剪」都在卡里），操作区只留全流程动作。
    QPushButton *addAction(const QString &text, const QString &glyph,
                           const QString &tip = QString(), bool accent = false);
    // 插入一段固定间隔，用于把「执行类」与「辅助类」动作分组
    void addActionGap(int px = 8);
    // 追加一个自定义控件（如进度条），紧跟已有按钮、位于末尾弹性项之前
    void addActionWidget(QWidget *widget);

    // 把两个动作按钮并排成**一行两列**（左、右各占列宽一半），插到列末（末尾弹性项之前）。
    // 两个按钮必须已经用 addAction() / addOpenOutDirAction() 建出来 —— 本函数只把它们从
    // 竖列里摘出来、重新装进一个横向行容器，不新建按钮、不接管 connect。
    // ⚠️ 行内每个按钮只有 (kActionColumnWidth − 16 − 6) / 2 ≈ 67 逻辑像素，而按钮自身要
    //    「文字 + 图标 15 + 图标间距 4 + 内边距 16 + 边框 2」= 文字 + 37 → **文字最多 2 个汉字**
    //    （24 + 37 = 61 ≤ 67）。3 个字（36+37 = 73）就会被裁掉尾巴。
    //    所以调用方要把按钮文字缩到 2 字，并用 setAccessibleName() 保住原来的自动化契约名。
    void addActionRow(QPushButton *left, QPushButton *right);

    // 「参数重置」：五个模块都有这一个辅助动作，于是构造也收在一起 ——
    // 自动与执行类动作隔开、图标固定 refresh、accessibleName 固定「参数重置」
    // （自动化脚本按它定位）。点击直接进下面的虚函数，页面只管实现恢复链路。
    // 返回值与 resetAction() 是同一个按钮（跑批时要一起禁用）。
    QPushButton *addResetAction(const QString &tip);
    QPushButton *resetAction() const { return resetBtn_; }

    // 「打开输出目录」：四个模块都有这一个动作，构造也收在一起 —— 文字与图标固定，
    // 点击 = mkpath + 资源管理器打开；dir() 返回空串（输出目录还没定）就什么都不做。
    // shortText 非空时用它当按钮可见文字（操作区一行两列那种窄场合，见 addActionRow），
    // **无障碍名始终是「打开输出目录」**，自动化脚本不受文字缩短影响。
    QPushButton *addOpenOutDirAction(const QString &tip,
                                     const std::function<QString()> &dir,
                                     const QString &shortText = QString());
    // 操作区列宽：要放得下「开始压缩并保存」这类 7 字按钮 + 图标
    // （140 时 7 字会顶到边框，156 留出约 15px 余量）
    static constexpr int kActionColumnWidth = 156;

    // ---- 批量 / 后台任务的界面状态（③ 与 ④ 一起动）----
    // 跑批时要冻结什么，一次登记好：进度条宿主 + 单张动作按钮 + 左侧目录树。
    // 之后 setBatchRunning() 一处切换，页面不再各写三份同样的 if/else。
    // progress 传 CanvasPane::progressBar()（传 nullptr = 本模块没有进度条）。
    void setBatchTargets(QProgressBar *progress, const QList<QPushButton *> &oneShotButtons,
                         FolderTreePanel *fileTree = nullptr);
    // 只负责「禁用单张动作 + 显隐进度条 + 冻结目录树」；
    // 页面自己的额外动作（轮询定时器、按钮改字等）在调用前后各写各的。
    void setBatchRunning(bool running);

    // 「参数重置」的实现入口：弹确认框 → 恢复出厂参数 → 跑本模块的刷新链路。
    // 基类什么都不做，页面覆盖它（用 binder_.reset() 起头，措辞与确认框就统一了）。
    virtual void onResetParams();

    // ---- ④ 下方工作区 ----
    QVBoxLayout *workArea() const { return workArea_; }

    // 建「画布 + 窗格」并把画布空态的两种交互接到页面级信号上：
    //   · 空态被点 → openImagesRequested()（由主窗口弹对话框）
    //   · 文件拖到空态上 → filesDropped()（与拖到页面其它地方同一条路）
    // 六页八处都是这一句，所以收在基类里 —— 各页自己 new CanvasPane 的话，
    // 每处都得记得接这两条，漏一处就表现为「那一页的空态点不动」。
    CanvasPane *makeCanvasPane(const QString &title, ImageCanvas *canvas);

    // 可拖拽分栏：stretch / sizes 可省略（sizes 需与 panes 等长）。
    // 给了 key 且已 setShellModule() 时：首次用 sizes 当初始宽度，之后
    // 用户拖到哪就记到哪（退出时写 config/<模块>.ini 的 [shell] 组）。
    QSplitter *makeSplitter(const QList<QWidget *> &panes,
                            const QList<int> &stretch = {},
                            const QList<int> &sizes = {},
                            const QString &key = QString());

    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    ParamTabs *params_ = nullptr;
    QWidget *actionBar_ = nullptr;
    QVBoxLayout *actionColumn_ = nullptr;
    QVBoxLayout *workArea_ = nullptr;
    QString shellModule_;
    FolderTreePanel *filePanel_ = nullptr;   // setFilePanel 登记，loadInitialFiles 默认实现用
    // 需要记忆分隔比例的分栏（key + 控件指针，控件由布局接管所有权）
    QList<std::pair<QString, QSplitter *>> shellSplitters_;
    // 参数防抖（setupParamDebounce 建，之后由 Qt 父子关系持有）
    QTimer *paramDebounce_ = nullptr;
    QPushButton *resetBtn_ = nullptr;   // addResetAction 建出的「参数重置」
    // 跑批时冻结的对象，见 setBatchTargets()
    QProgressBar *batchProgress_ = nullptr;
    QList<QPushButton *> batchOneShot_;
    FolderTreePanel *batchFileTree_ = nullptr;
    // 跑完让进度条在满格上停留一下再收起（见 setBatchRunning），单次触发
    QTimer *batchProgressHide_ = nullptr;
};
