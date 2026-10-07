#pragma once

#include "app/ParamBinder.h"
#include "features/superres/SuperResEngine.h"
#include "ui/WorkbenchPage.h"

#include <QProcess>
#include <QSharedPointer>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QEvent;
class QProgressBar;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class FolderTreePanel;
class ImageCanvas;
class CanvasPane;
class CanvasInfoBar;
template<typename T> class QFutureWatcher;

// 图像超分与增强（SuperImage 复刻）
//   ┌───────────┬──────────────────────────────────────────┐
//   │           │ [处理设置]                                │  ← 顶部 Tab 参数区（单页）
//   │ 目录树    ├──────────────────────────────────────────┤
//   │ (资源管理 │  模式与模型 │ 输出 │ 引擎与性能            │
//   │ 器风格)   ├──────────────────────────────────────────┤
//   │           │    预览                                   │
//   │           ├──────────────────────────────────────────┤
//   │           │    结果表（跑完逐行填结果；空态提示居中盖在表内）│
//   └───────────┴──────────────────────────────────────────┘
//
// 重活在 superimage/ 复刻套件里（Python + ONNX Runtime，全部本地推理），
// 本页只负责：参数 → 命令行、逐文件跑批、进度与结果（见 features/superres/SuperRes.h）。
class SuperResPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit SuperResPage(QWidget *parent = nullptr);
    ~SuperResPage() override;


protected:
    // 只用来跟随结果表视口尺寸摆放空态提示（见 buildWorkArea）
    bool eventFilter(QObject *obj, QEvent *ev) override;

private slots:
    void onResetParams() override;
    void onImagesChanged();
    void onRun();

private:
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();
    void updateModeUi();
    static QString modelLabel(const QString &key);
    // 结果表空态提示（盖在表格视口中间）：把原来落在日志里的「必要信息」
    // ——引擎未就绪原因 / 待处理张数——搬进结果框内。有结果行时自动隐藏。
    void updateEmptyHint();
    void refreshEnv();
    // 「输出方式」三件套（口径同批量压缩页）：按钮跟随 / 实时说明行
    int outMode() const;
    void refreshOutDirButton();
    void updateOutputHint();
    // 「推理设备」下拉的可用性：先探测，不可用就置灰且不可选（见 .cpp 里的 DeviceItemDelegate）
    struct DeviceProbe {
        bool dml = false;      // 真建一个 DML 会话成功（不是「dll 存在」这种猜测）
        QString detail;        // 失败原因（进 tooltip）
    };
    void startDeviceProbe();
    void onDeviceProbeDone(QFutureWatcher<bool> *watcher);
    void refreshDeviceUi();
    void updateEnvLabel();
    QString probeModelPath(const superres::EngineEnv &env) const;
    QStringList collectWorkSet() const;
    superres::Params currentParams() const;
    void showPreview(const QString &path);
    void refreshPreview();

    ParamBinder binder_;

    // 输出/引擎目录：走 ParamBinder::bindPath（重置不动，空 = 源目录）
    QString outDir_;
    QString engineDir_;

    // 卡片 1：模式与模型
    QComboBox *mode_ = nullptr;
    QComboBox *model_ = nullptr;          // 超分模型（超分模式）
    QCheckBox *bgUpscale_ = nullptr;      // 人像增强：背景同步 2x 超分
    QCheckBox *x16_ = nullptr;            // 超分：二次放大至 16x
    QCheckBox *compareCheck_ = nullptr;   // 预览：对比原图
    QCheckBox *skipExisting_ = nullptr;   // 输出：跳过已存在的产物
    QComboBox *edgeMode_ = nullptr;       // 抠图边缘：二值化 / 软边缘
    QComboBox *colorModel_ = nullptr;     // 上色模型 large/tiny
    QWidget *modelRow_ = nullptr;         // 各参数行（按模式显隐）
    QWidget *bgRow_ = nullptr;
    QWidget *colorRow_ = nullptr;
    QWidget *x16Row_ = nullptr;
    QWidget *edgeRow_ = nullptr;
    // 卡片 2：输出
    QLineEdit *suffix_ = nullptr;
    QComboBox *outMode_ = nullptr;      // 输出方式：0 源目录重命名 / 1 指定路径
    QLabel *outputHint_ = nullptr;      // 「写到哪里」的实时示例（照批量压缩页模板）
    QPushButton *outDirBtn_ = nullptr;
    // 卡片 3：引擎与性能
    QLineEdit *engineRoot_ = nullptr;     // 模型目录（<仓库>/models）
    QPushButton *engineBtn_ = nullptr;
    QLabel *envLabel_ = nullptr;
    QComboBox *device_ = nullptr;
    QSpinBox *tile_ = nullptr;
    QSpinBox *padding_ = nullptr;
    QWidget *tileRow_ = nullptr;
    QWidget *paddingRow_ = nullptr;

    // 设备探测（工作线程建会话 → 主线程刷下拉）
    QSharedPointer<DeviceProbe> probe_;
    QFutureWatcher<bool> *probeWatcher_ = nullptr;
    bool probePending_ = false;           // 探测期间又要求探测（换过目录）→ 跑完补一次
    bool dmlProbed_ = false;              // 探测过没有（没探测过 = 可用性未知，不置灰）
    bool dmlAvailable_ = false;
    QString dmlDetail_;                   // 不可用原因
    bool deviceSync_ = false;             // 程序改选中项期间不写 ini（别把探测结果覆盖掉用户的选择）
    bool envReady_ = false;               // 引擎就绪（envLabel_ 的两段文案各管一段）
    int envMissingCount_ = 0;             // 缺失项数量（空态提示里给个数，清单在 tooltip）
    QString envTip_;

    // 工作区
    FolderTreePanel *files_ = nullptr;
    ImageCanvas *canvas_ = nullptr;
    CanvasPane *pane_ = nullptr;
    QTreeWidget *results_ = nullptr;
    QLabel *emptyHint_ = nullptr;         // 结果表空态提示（results_->viewport() 的子控件）
    QProgressBar *progress_ = nullptr;
    QLabel *totalLabel_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    QString lastOutput_;                  // 最近一次成功产物（预览/自动加载用）
    QString lastInput_;                   // 结果表当前行的输入（对比原图用）

    superres::Engine *engine_ = nullptr;
};
