#pragma once

#include "app/ParamBinder.h"
#include "features/improcess/ImProcess.h"
#include "ui/WorkbenchPage.h"

#include <QElapsedTimer>
#include <QSharedPointer>
#include <QSize>

#include <memory>

class CanvasInfoBar;
class QAbstractButton;
class QButtonGroup;
class QComboBox;
class QLabel;
class QStackedWidget;
class QPushButton;
class QSemaphore;
class QSlider;
class QSpinBox;
class QTemporaryDir;
class QTreeWidget;
class QTreeWidgetItem;
template<typename T> class QFutureWatcher;

namespace ui { class OutputCard; }

// 图像处理（Qt 原生管线：ImageIO 读写 + Resample 重采样 + 自研 PNG 量化）：工具条 + 处理队列表格 + 顶部参数卡。
// 流程：配参数 → 「预览处理」（逐张试跑，处理后的尺寸/大小/格式写进表格）→「确认处理」落盘；
// 参数或列表一动，预览结果作废，必须重新预览后才能执行。
// 表格首列是勾选框：只有勾选的行参与预览/确认（新增行默认勾选）。
class ImProcessPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit ImProcessPage(QWidget *parent = nullptr);
    // ⚠️ 析构必须落在本 .cpp（OutputCard 完整可见处）：unique_ptr 成员的隐式析构
    //    若在头文件里被实例化，前向声明类型直接编译失败。
    ~ImProcessPage() override;

    void loadInitialFiles(const QStringList &paths) override;

    // 门禁读缝（tools/paramgate.cpp）：绑定表 + 控件当前值聚合出的参数。
    ParamBinder &paramBinder() { return binder_; }
    algo::ImProcessParams collectParams();

    struct RowResult {
        QString src;
        QString tempPath;
        QString error;
        qint64 bytes = 0;
        QSize dims;
    };

protected:
    void loadSettings();
    void saveSettings() override;

private:
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();

    void addPaths(const QStringList &paths);
    void removeSelected();
    void clearRows();
    void updateCountLabel();
    void refreshParamEnabled();
    void refreshSummary();
    void applyParamsFromUi();
    void refreshAlgoHint();
    void syncFormatFromAlgo();
    void onAlgoSelected(int id);
    void onFormatSelected(int index);
    void invalidatePreview();
    bool ensureOutputSafe();

    void onPreview();
    void onConfirm();
    void finishPreview();
    void finishConfirm();

    QTreeWidgetItem *findRow(const QString &path) const;
    void setRowPreview(QTreeWidgetItem *it, const RowResult &r);

    ParamBinder binder_{QStringLiteral("improcess")};

    // 参数卡
    QComboBox *format_ = nullptr;
    QButtonGroup *algoGroup_ = nullptr;      // 压缩算法平铺选项（id = ImCompressAlgo）
    QLabel *algoHint_ = nullptr;
    QComboBox *sizeMode_ = nullptr;
    QSlider *scale_ = nullptr;
    QLabel *scaleValue_ = nullptr;
    QSpinBox *outWidth_ = nullptr;
    QSpinBox *outHeight_ = nullptr;
    std::unique_ptr<ui::OutputCard> outCard_;

    algo::ImProcessParams params_;

    // 工作区
    QTreeWidget *table_ = nullptr;
    CanvasInfoBar *infoBar_ = nullptr;
    QLabel *countLabel_ = nullptr;
    QPushButton *addImagesBtn_ = nullptr;
    QPushButton *addFolderBtn_ = nullptr;
    QPushButton *removeBtn_ = nullptr;
    QPushButton *clearBtn_ = nullptr;
    QPushButton *previewBtn_ = nullptr;
    QPushButton *confirmBtn_ = nullptr;
    QElapsedTimer batchTimer_;

    // 三区骨架（图像编辑同款）：顶部功能标签栏 + 左队列右参数
    QWidget *toolBar_ = nullptr;
    QButtonGroup *funcGroup_ = nullptr;
    QWidget *controlArea_ = nullptr;
    QLabel *controlTitle_ = nullptr;   // 控制区标题随 tab 变（EditPage refreshControlTitle 同款）
    QStackedWidget *controlStack_ = nullptr;

    bool previewValid_ = false;
    int previewGen_ = 0;        // 预览代次：参数/列表一动就 ++，迟到的旧结果按代次丢弃
    int previewRunGen_ = -1;    // 在跑的这一轮预览的代次（结果回填按它过滤）
    QStringList confirmSrcs_;   // 确认任务的行序快照（源路径，与 ok[] 对位；跑批中行被删也不串位）
    QSharedPointer<QTemporaryDir> previewDir_;
    QSharedPointer<QSemaphore> gate_;
    QFutureWatcher<RowResult> *previewWatcher_ = nullptr;
    QFutureWatcher<QList<bool>> *confirmWatcher_ = nullptr;
};
