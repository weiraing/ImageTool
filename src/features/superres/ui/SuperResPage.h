#pragma once

#include "app/ParamBinder.h"
#include "features/superres/SuperResEngine.h"
#include "ui/SidebarPage.h"

#include <QColor>
#include <QHash>
#include <QSet>
#include <QSharedPointer>
#include <QStringList>
#include <QVector>

#include <memory>
#include <mutex>

class QAbstractButton;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QEvent;
class QLabel;
class QPushButton;
class QRadioButton;
class QShowEvent;
class QSlider;
class QSpinBox;
class QTimer;
class ImageListPanel;
class CompareCanvas;
class RunOverlay;
class CanvasPane;
namespace edit { class SamEngine; }
template<typename T> class QFutureWatcher;

// 抠图背景色块真源（Cards 建块 / Page 回填与点击共用，避免两处口径漂移）。
namespace superresBackdrop {
struct Preset {
    const char *name;
    QRgb rgb;
};
inline constexpr Preset kPresets[] = {
    { "白", qRgb(255, 255, 255) },
    { "蓝", qRgb(0x43, 0x8E, 0xDB) },
    { "红", qRgb(0xBE, 0x00, 0x11) },
    { "黑", qRgb(0x00, 0x00, 0x00) },
};
inline constexpr int kPresetCount = 4;
inline constexpr int kCheckerCount = 2;   // [0] 浅格 / [1] 深格
inline constexpr int kCustomIndex = kCheckerCount + kPresetCount;
inline constexpr int kSwatchCount = kCustomIndex + 1;
} // namespace superresBackdrop

// 图像超分与增强（SuperImage 复刻）：左列「上预览 / 下图片列表」+ 右侧参数区（SidebarPage 通用版式）。
class SuperResPage : public SidebarPage
{
    Q_OBJECT

public:
    explicit SuperResPage(QWidget *parent = nullptr);
    ~SuperResPage() override;
    void onPageDeactivated() override;

    // binder 表（ini 键↔控件）与 collect（控件→引擎字段）是两条投影；这两个只读入口让探针把投影冻成基线。
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态
    superres::Params currentParams() const;
    // 门禁驱动口（tools/memgate.cpp）：空文件表跑一轮，验批次结束即放会话。
    superres::Engine *engineForGate() const { return engine_; }

private slots:
    void onResetParams() override;
    void onImagesChanged();
    void onRun();
    void onSaveResult();
    void onEditMethodToggled();
    void onEditShapeToggled();

private:
    // 设备探测：工作线程逐块建会话 → 主线程刷下拉。
    struct DeviceProbeItem {
        QString key;
        // 点名设备串：推荐项 "dml" 会兜底到别的卡，探测结论对不上这块卡。
        QString probe;
        bool ok = false;
        QString detail;   // 不可用原因（进 tooltip）
    };
    struct DeviceProbe {
        QVector<DeviceProbeItem> items;
    };

    // 构建
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();

    // 模式 / 视图同步
    QString modeKeyFromUi() const;
    void setModeKey(const QString &key);
    void syncModeVisibility();
    void syncViewModeIcons();
    void syncOutputHint();

    // 编辑卡（bgsub 同款）
    void enterCanvasEdit();
    void exitCanvasEdit();
    // 丢弃编辑态（换图 / 重跑）：方法钮回弹、画布退出，涂改不提交（旧产物已作废）。
    void dropCanvasEdit();
    void setViewSwitchEnabled(bool on);
    void syncEditButtons();
    void syncEditParamsEnabled();
    // 智能笔（形状第三档）：画布落点 → 后台跑一次 SAM 分割 → 结果交回画布落图。
    void onSmartPenTriggered(const QVector<QPoint> &pts, const QVector<int> &labels);
    QString samModelDir() const;   // sam/ 两件模型齐全的目录；空 = 没装智能笔模型
    void syncBgSwatches();
    void onBgClicked(int idx);

    // 模型下拉：静态档 + 本地模型白名单扫描 + 动作项，弹出前经 eventFilter 重跑。
    static QString modelLabel(const QString &key);
    static QString mattingModelLabel(const QString &key);
    static QString mattingModelTip(const QString &key);
    static QString colorizeModelLabel(const QString &key);
    static QString colorizeModelTip(const QString &key);
    void repopulateMattingCombo();
    void repopulateColorizeCombo();

    // 引擎与设备
    void refreshEnv();
    void buildDeviceCombo();
    void startDeviceProbe();
    void onDeviceProbeDone(QFutureWatcher<void> *watcher);
    void refreshDeviceUi();
    void updateEnvLabel();
    bool deviceUsable(const QString &device) const;
    bool deviceRunsOnGpu(const QString &device) const;
    QString probeModelPath(const superres::EngineEnv &env) const;
    void syncEngineButton();
    void scheduleWarmup();   // 参数变化后防抖预热当前模式会话
    void doWarmup();

    // 事件与运行
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    int passesFromUi() const;   // 超分模式且勾了 16x ⇒ 2 遍
    void showPreview(const QString &path);
    void setStatusText(const QString &text, const QString &tip = QString());
    void saveSettings() override;

    // 绑定与引擎目录
    ParamBinder binder_;
    QString engineDir_;

    // 模式与模型卡
    QButtonGroup *modeGroup_ = nullptr;
    QComboBox *model_ = nullptr;
    QWidget *upscaleModelRow_ = nullptr;
    QCheckBox *x16_ = nullptr;
    QWidget *x16Row_ = nullptr;
    QCheckBox *bgUpscale_ = nullptr;
    QWidget *bgUpscaleRow_ = nullptr;
    QComboBox *mattingModel_ = nullptr;
    QWidget *mattingModelRow_ = nullptr;
    QButtonGroup *edgeModeGroup_ = nullptr;
    QRadioButton *edgeBin_ = nullptr;
    QRadioButton *edgeSoft_ = nullptr;
    QWidget *edgeModeRow_ = nullptr;
    QComboBox *colorModel_ = nullptr;
    QWidget *colorModelRow_ = nullptr;

    // 引擎与性能卡
    QPushButton *engineDirBtn_ = nullptr;
    QLabel *envStatusLabel_ = nullptr;
    QComboBox *device_ = nullptr;
    QSpinBox *tile_ = nullptr;
    QSpinBox *padding_ = nullptr;
    QWidget *tileRow_ = nullptr;
    QWidget *paddingRow_ = nullptr;

    // 编辑卡（仅抠图模式）：方法/形状/尺寸/背景/掩膜，操作画布 alpha；撤销/重做/确定三钮在预览标题行。
    QWidget *editCard_ = nullptr;
    QAbstractButton *eraseBtn_ = nullptr;
    QAbstractButton *restoreBtn_ = nullptr;
    QAbstractButton *circleBtn_ = nullptr;
    QAbstractButton *squareBtn_ = nullptr;
    QAbstractButton *smartPenBtn_ = nullptr;   // 形状第三档：智能笔，点一下按主体整块处理
    QSlider *brushSizeSlider_ = nullptr;
    QLabel *brushSizeValueLabel_ = nullptr;
    QCheckBox *maskViewCheck_ = nullptr;
    // 掩膜红色叠加的不透明度（0..1，默认同 bgsub 网站 0.2）。
    QSlider *maskAlphaSlider_ = nullptr;
    QLabel *maskAlphaValueLabel_ = nullptr;   // 与滑杆同显隐/同置灰（ParamCard 的数值标签）
    double maskAlpha_ = 0.2;
    QAbstractButton *undoBtn_ = nullptr;
    QAbstractButton *redoBtn_ = nullptr;
    QAbstractButton *confirmEditBtn_ = nullptr;   // 「确定」= 完成编辑（提交并退出编辑态）
    // 编辑三钮在预览标题行的容器（仅抠图模式显示，syncModeVisibility 控显隐）。
    QWidget *editHeadRow_ = nullptr;
    // 抠图背景（处理设置卡「边缘」下方）：浅/深棋盘格 + 纯色预设 + 自定义取色。
    // 对比态与编辑态都垫在 alpha 下；纯色在保存时合成，棋盘格保持透明。
    QWidget *bgRow_ = nullptr;
    QLabel *bgLabel_ = nullptr;     // 行标签与色块同显隐（ParamCard::addRow 不联动标签）
    QVector<QPushButton *> bgSwatches_;
    QColor bgColor_;                // 无效 = 棋盘格透明底
    bool bgDarkChecker_ = false;    // 透明底用深色格还是浅色格

    // 输出：保存弹对话框，默认建议路径由 outputPathFor 给出（原图旁，原名_功能.后缀）。
    QSlider *quality_ = nullptr;
    QLabel *outHint_ = nullptr;

    // 工作区与画布
    ImageListPanel *files_ = nullptr;
    CompareCanvas *canvas_ = nullptr;
    CanvasPane *previewPane_ = nullptr;
    RunOverlay *runOverlay_ = nullptr;
    // 透镜 / 滑块 / 分屏视图三枚图标钮，恒一者选中（空画布下切换只改视图模式）。
    QWidget *viewRow_ = nullptr;
    QAbstractButton *lensBtn_ = nullptr;
    QAbstractButton *sliderBtn_ = nullptr;
    QAbstractButton *sideBtn_ = nullptr;

    // 运行状态
    QSharedPointer<DeviceProbe> probe_;
    QFutureWatcher<void> *probeWatcher_ = nullptr;
    QTimer *warmupTimer_ = nullptr;
    QFutureWatcher<void> *warmupWatcher_ = nullptr;
    bool warmupPending_ = false;
    QString warmupKey_;   // 已预热的参数签名，避免重复建会话
    bool probePending_ = false;
    bool dmlProbed_ = false;
    bool dmlProbeStarted_ = false;   // 懒探测：首次显示本页才触发，启动不碰 DML
    QHash<QString, QString> deviceBlocked_;   // 设备串 → 不可用原因（无键 = 可用）
    QHash<QString, QString> deviceStructBlocked_;   // 本机没有该类显卡的偏好档（"dgpu"/"igpu"）
    QHash<QString, QString> deviceTips_;
    QSet<QString> probeDone_;   // 已探过的设备串（换模型目录才清，避免每次启动重探）
    QString probeRoot_;
    QString probeUnavailableNote_;   // 探测跑不起来的原因（没有模型文件）
    bool deviceSync_ = false;   // 程序改选中项期间不写 ini（别把探测结果覆盖掉用户的选择）
    bool envReady_ = false;
    QString envTip_;

    QString inputPath_;   // 当前处理的输入图：fileStarted 记下，与产物配对进对比态
    QPushButton *runBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    QImage lastResultImage_;   // 最近一次成功产物（隐式共享）；画布切回原图时清空
    QString previewPending_;   // 后台解码中的预览路径：迟到落地丢弃判据（showPreview）
    QImage lastOriginal_;      // 与产物配对的原图（退出编辑回对比态要用）

    // 智能笔引擎与编辑会话。sam_ 首次用到才建（shared_ptr：异步任务要跨线程持有，页面可能先析构）；
    // samDir_ 由 refreshEnv 解析（与本页模型同根的 sam/），缺模型时智能笔钮置灰；
    // samImage_ = 本轮编辑喂给 SAM 的原图 RGB888 副本 —— 同一张 QImage 反复传，引擎才按 cacheKey 复用特征；
    // editGeneration_ 进/出编辑 +1，迟到的分割结果据此丢弃；
    // samLock_ 把各次分割串行化（引擎不是线程安全的：等结果期间退出再进编辑、又点一下，会有两个
    // 后台任务撞上同一个引擎）—— 用 shared_ptr 是因为锁得比页面活得久。
    std::shared_ptr<edit::SamEngine> sam_;
    QString samDir_;
    QImage samImage_;
    int samImageGen_ = -1;      // samImage_ 属于哪一轮编辑
    int editGeneration_ = 0;
    bool editActive_ = false;   // 上次同步时的编辑态，用来识别进/出编辑
    std::shared_ptr<std::mutex> samLock_ = std::make_shared<std::mutex>();

    superres::Engine *engine_ = nullptr;
};
