#pragma once

#include "app/ParamBinder.h"
#include "features/superres/SuperResEngine.h"
#include "ui/WorkbenchPage.h"

#include <QHash>
#include <QSet>
#include <QSharedPointer>
#include <QStringList>
#include <QVector>

#include <memory>

class QCheckBox;
class QComboBox;
class QEvent;
class QLabel;
class QPushButton;
class QShowEvent;
class QSpinBox;
class ImageListPanel;
class CompareCanvas;
class ModeSwitch;
class RunOverlay;
class CanvasPane;
class CanvasInfoBar;
template<typename T> class QFutureWatcher;

namespace ui { class OutputCard; }   // 五页共用的「输出卡」深模块（src/ui/widgets/OutputCard.h）

// 图像超分与增强（SuperImage 复刻）：左侧照片列表 + 单页参数卡（模式/输出/引擎）+ 预览。
class SuperResPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit SuperResPage(QWidget *parent = nullptr);
    ~SuperResPage() override;

    // binder 表（ini 键↔控件）与 collect（控件→引擎字段）是两条投影；这两个只读入口让探针把投影冻成基线。
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态
    superres::Params currentParams() const;

private slots:
    void onResetParams() override;
    void onImagesChanged();
    void onRun();
    void onSaveResult();

private:
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();
    // 主操作提示随左栏「范围」变（只跑当前图 / 跑列表全部）。
    // 必须在 buildWorkArea() 之后调 —— files_ 是在那里建的。
    void refreshRunTip();
    void updateModeUi();
    static QString modelLabel(const QString &key);
    static QString mattingModelLabel(const QString &key);
    static QString mattingModelTip(const QString &key);
    static QString colorizeModelLabel(const QString &key);
    static QString colorizeModelTip(const QString &key);
    // 抠图下拉重建（静态常驻档 + rembg/ 本地模型白名单扫描 + 动作项），弹出前经 eventFilter 重跑。
    void repopulateMattingCombo();
    // 上色下拉重建（静态 4 档 + colorize/ 本地模型白名单扫描 + 动作项），同上。
    void repopulateColorizeCombo();
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void refreshEnv();
    // 「输出方式」三件套全在 ui::OutputCard 里（本页只读 outMode()）。
    // ⚠️ 本页目录按钮是五页里唯一不走 ui::syncDirButton 的（全路径写在按钮上）—— 经 OutputSpec::syncDirButton 保留。
    int outMode() const;
    struct DeviceProbeItem {
        QString key;
        QString probe;
                             // 否则 "dml" 会自己兜底到别的卡，探测结论对不上这块卡
        bool ok = false;
        QString detail;      // 不可用原因（进 tooltip）
    };
    struct DeviceProbe {
        QVector<DeviceProbeItem> items;
    };
    void buildDeviceCombo();
    void startDeviceProbe();
    void onDeviceProbeDone(QFutureWatcher<void> *watcher);
    void refreshDeviceUi();
    void updateEnvLabel();
    bool deviceUsable(const QString &device) const;
    QString probeModelPath(const superres::EngineEnv &env) const;
    QStringList collectWorkSet() const;
    // 「超分遍数」判据（超分模式 + 勾了 16x ⇒ 2）—— 抽出来是因为两处要用，其中一处
    int passesFromUi() const;
    void showPreview(const QString &path);
    void saveSettings() override;

    ParamBinder binder_;

    QString engineDir_;

    QComboBox *mode_ = nullptr;
    QComboBox *model_ = nullptr;
    QComboBox *mattingModel_ = nullptr;
    QString mattingActiveKey_;   // 抠图下拉里最近一次选中的真实模型 key（动作项弹回用）
    QString colorizeActiveKey_;  // 上色下拉里最近一次选中的真实模型 key（动作项弹回用，同上）
    QCheckBox *bgUpscale_ = nullptr;
    QCheckBox *x16_ = nullptr;
    QComboBox *edgeMode_ = nullptr;
    QComboBox *colorModel_ = nullptr;
    QWidget *modelRow_ = nullptr;
    QWidget *mattingModelRow_ = nullptr;
    QWidget *bgRow_ = nullptr;
    QWidget *colorRow_ = nullptr;
    QWidget *x16Row_ = nullptr;
    QWidget *edgeRow_ = nullptr;
    std::unique_ptr<ui::OutputCard> outCard_;
    QPushButton *engineBtn_ = nullptr;
    void syncEngineButton();
    QLabel *envLabel_ = nullptr;
    QComboBox *device_ = nullptr;
    QSpinBox *tile_ = nullptr;
    QSpinBox *padding_ = nullptr;
    QWidget *tileRow_ = nullptr;
    QWidget *paddingRow_ = nullptr;

    // 设备探测（工作线程逐块建会话 → 主线程刷下拉）
    QSharedPointer<DeviceProbe> probe_;
    QFutureWatcher<void> *probeWatcher_ = nullptr;
    bool probePending_ = false;
    bool dmlProbed_ = false;
    bool dmlProbeStarted_ = false;       // 懒探测：首次显示本页才触发，启动不碰 DML
    QHash<QString, QString> deviceBlocked_;   // 设备串 → 不可用原因（无键 = 可用）
    QHash<QString, QString> deviceTips_;
    QSet<QString> probeDone_;             // 已探过的设备串（换模型目录才清，避免每次启动重探）
    QString probeRoot_;
    QString probeNote_;                   // 探测跑不起来的原因（没有模型文件）
    bool deviceSync_ = false;             // 程序改选中项期间不写 ini（别把探测结果覆盖掉用户的选择）
    bool envReady_ = false;
    int envMissingCount_ = 0;
    QString envTip_;

    ImageListPanel *files_ = nullptr;
    CompareCanvas *canvas_ = nullptr;
    CanvasPane *pane_ = nullptr;
    // 处理中遮罩（复刻 Upscayl 的 progress-bar 展示）：进度只在预览区，页头不再摆进度条。
    RunOverlay *runOverlay_ = nullptr;
    // 「透镜视图 [开关] 滑块视图」（复刻 Upscayl 对比视图切换，替代原「对比原图」勾选框）。
    // 开关只在有产物可比时可用（无对比时置灰，同旧勾选框口径）。
    QWidget *viewRow_ = nullptr;
    ModeSwitch *viewSwitch_ = nullptr;
    // 「自动保存」勾选框（默认不勾，住在输出卡「输出方式」行）：不勾时产物只在预览里看，不写任何文件。
    QCheckBox *autoSave_ = nullptr;
    QString runInputPath_;            // fileStarted 时记下输入路径，完成后与产物配对进对比视图
    bool hasResultSummary_ = false;   // 跑过一批后页脚是结果汇总，onImagesChanged 别覆盖
    QLabel *totalLabel_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    // 「保存结果」：「自动保存」不勾时产物只停在预览里，这颗钮把当前预览的产物落盘。
    QPushButton *saveBtn_ = nullptr;
    QString lastOutput_;
    QString lastInput_;
    QImage lastResultImage_;   // 最近一次成功产物的图（隐式共享）；画布切回原图时清空

    superres::Engine *engine_ = nullptr;
};
