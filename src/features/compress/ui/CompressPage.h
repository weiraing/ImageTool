#pragma once

#include "app/ParamBinder.h"
#include "features/compress/Compress.h"
#include "ui/WorkbenchPage.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>

class CanvasInfoBar;
class FolderTreePanel;
class ImageCanvas;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTreeWidget;
class QWidget;
class QTreeWidgetItem;

// 批量压缩与格式转换
//   ┌───────────┬──────────────────────────────────────────┐
//   │           │ [压缩设置]                                │  ← 顶部 Tab 参数区（单页）
//   │ 目录树    ├──────────────────────────────────────────┤
//   │ (资源管理 │         预览画布（按当前参数压缩后的效果）   │
//   │  器风格)  ├──────────────────────────────────────────┤
//   │           │    工作清单（选完目录就列出，跑完填上结果）  │
//   └───────────┴──────────────────────────────────────────┘
class CompressPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit CompressPage(QWidget *parent = nullptr);
    ~CompressPage() override;

private slots:
    void onImageChanged(const QString &path);
    void onImagesChanged();
    void onFormatChanged(int index);
    void onScaleChanged(int percent);      // 拖「缩放」滑块 → Percent 模式
    void onOutWidthChanged(int width);     // 填宽度 → Width 模式（统一宽度）
    void onOutHeightChanged(int height);   // 填高度 → Height 模式（统一高度）
    void onRun();
    void onResultMenu(const QPoint &pos);
    void onResetParams() override;   // 参数重置：确认后把本模块参数恢复为出厂默认

private:
    // ---- 构建：构造函数按「参数区 / 操作区 / 工作区 / 连接」四段拆开，便于定位 ----
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();

    // ---- 批处理 ----
    QStringList collectWorkSet() const;   // 当前目录下的图片（剔除上一轮的产物）
    void showWorkList(const QStringList &paths);   // 把工作集先列成「待处理」清单
    void addResultRow(const algo::CompressResult &res);
    void finishBatch();

    // ---- 单图预览 ----
    void scheduleEstimate();
    void schedulePreview();
    void updateCanvasInfo(bool compressed);

    // ---- 输出尺寸的「比例 ↔ 宽 ↔ 高」三向联动 ----
    void updateScaleLabel();               // 把滑块当前值写成「N%」
    void syncSizeFieldsFromPercent();      // 由比例推宽高（Percent 模式下宽高是派生值）
    void updateSizeFieldsFromMode();       // 换图 / 载入设置后，按 sizeMode_ 重刷三个控件

    // ---- 输出方式（覆盖原图片 / 原路径重命名 / 指定路径）----
    algo::OutputMode outputMode() const;
    void refreshOutDirButton();            // 按钮文字随输出方式变（非「指定路径」时显示「源目录」）
    void updateOutputHint();               // 卡片底部一行说明，按当前方式换文案

    void applyParamsFromUi();
    void setOutDir(const QString &dir);
    QString outputDir() const;

    // ---- 参数持久化（下次启动沿用上次的设置）----
    // 骨架统一交给 ParamBinder：绑定表 + 缺省回退出厂默认 + loading 守卫 + 重置确认框。
    // 参数与控件一一对应地在 buildParamPages() 里 bind()，这里只留装载/保存的收尾动作。
    void loadSettings();
    void saveSettings();

    // 左 / 中
    FolderTreePanel *files_ = nullptr;
    ImageCanvas *canvas_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;
    QTreeWidget *results_ = nullptr;
    QLabel *totalLabel_ = nullptr;

    // 参数控件（参数容器与分页由 WorkbenchPage 持有）
    QComboBox *format_ = nullptr;
    QSlider *quality_ = nullptr;
    QLabel *qualityValue_ = nullptr;
    QCheckBox *quantize_ = nullptr;
    QSlider *colors_ = nullptr;
    QLabel *colorsValue_ = nullptr;
    QCheckBox *lossless_ = nullptr;
    // 输出尺寸：一行「缩放」滑块 + 一行「宽 | 高」两列 + 一行「缩放算法」，三者联动（见 sizeMode_）
    QSlider *scale_ = nullptr;            // 总比例（%）
    QLabel *scaleValue_ = nullptr;
    QSpinBox *outWidth_ = nullptr;        // 统一宽度（px，0 = 未设置）
    QSpinBox *outHeight_ = nullptr;       // 统一高度（px，0 = 未设置）
    QComboBox *scaleAlgo_ = nullptr;      // 重采样算法（下标 = algo::ScaleAlgo）
    QLineEdit *suffix_ = nullptr;
    QComboBox *outputMode_ = nullptr;     // 输出方式（下标 = algo::OutputMode）
    QPushButton *outDirBtn_ = nullptr;
    QLabel *outputHint_ = nullptr;        // 「输出」卡片底部那行说明（随输出方式换文案）
    QLabel *estimateLabel_ = nullptr;

    // 运行
    QPushButton *runBtn_ = nullptr;
    QProgressBar *progress_ = nullptr;   // 在「预览」标题行右端（CanvasPane::progressBar）

    // 参数持久化（绑定表在 buildParamPages() 里填）
    ParamBinder binder_{QStringLiteral("compress")};

    algo::CompressParams params_;
    QString outDir_;
    QString curPath_;
    bool running_ = false;

    // 输出尺寸联动：基准是**当前选中图的原始尺寸**（不是预览用的 1400 缩略图），
    // 只读文件头拿到，没选图时为 0（宽高框随之禁用）。
    algo::SizeMode sizeMode_ = algo::SizeMode::None;   // 最后一次操作的是哪个控件
    int baseW_ = 0;
    int baseH_ = 0;
    bool syncingSize_ = false;   // 联动写控件时置位，防止互相触发成死循环
    // 待处理清单的行：路径 → 行。跑完一批时按它把结果填回原来的行，而不是另插一行
    QHash<QString, QTreeWidgetItem *> workRows_;
    // 当前图片的原始缩略图：压缩预览每次都拿它重新压一遍，
    // 避免调滑块时反复读盘 + 解码原图。
    QImage thumb_;
    // 「预计大小」的后台任务结果：图片 + 估算字节。图片按路径缓存（estimateImg_），
    // 同一张图反复调参数只有第一次真解码。
    struct EstimateResult {
        QImage img;
        qint64 bytes;
    };
    QString estimatePath_;
    QImage estimateImg_;
    QFutureWatcher<EstimateResult> *estimateWatcher_ = nullptr;
    QFutureWatcher<QImage> *previewWatcher_ = nullptr;
    QFutureWatcher<algo::CompressResult> *batchWatcher_ = nullptr;
    QElapsedTimer batchTimer_;
};
