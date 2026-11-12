#pragma once

#include "app/ParamBinder.h"
#include "features/compress/Compress.h"
#include "ui/WorkbenchPage.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>

#include <memory>

namespace ui {
class OutputCard;   // 「输出」卡片（方式/后缀/目录/示例行）—— 五个页面共用的深模块
}

class CanvasInfoBar;
class ImageListPanel;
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

class CompressPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit CompressPage(QWidget *parent = nullptr);
    ~CompressPage() override;

    // binder 表（ini 键↔控件）与 collect（控件→引擎字段）是两条投影；这两个只读入口让探针把投影冻成基线。
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态
    algo::CompressParams collectParams();

private slots:
    void onImageChanged(const QString &path);
    void onImagesChanged();
    void onFormatChanged(int index);
    void onScaleChanged(int percent);
    void onOutWidthChanged(int width);
    void onOutHeightChanged(int height);
    void onRun();
    void onResultMenu(const QPoint &pos);
    void onResetParams() override;

private:
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();

    // 主操作按钮的悬停提示随「范围」变（只压当前图 / 压列表全部）。
    // 必须在 buildWorkArea() 之后才能调 —— files_ 是在那里建的。
    void refreshRunTip();

    QStringList collectWorkSet() const;
    void showWorkList(const QStringList &paths);
    void addResultRow(const algo::CompressResult &res);
    void finishBatch();

    void scheduleEstimate();
    void schedulePreview();
    void updateCanvasInfo(bool compressed);

    void updateScaleLabel();
    void syncSizeFieldsFromPercent();
    void updateSizeFieldsFromMode();

    algo::OutputMode outMode() const;

    void applyParamsFromUi();
    void setOutDir(const QString &dir);
    QString outputDir() const;

    // 骨架统一交给 ParamBinder：绑定表 + 缺省回退出厂默认 + loading 守卫 + 重置确认框。
    // 参数与控件一一对应地在 buildParamPages() 里 bind()，这里只留装载/保存的收尾动作。
    void loadSettings();
    void saveSettings() override;   // 基类统一落盘口径（见 WorkbenchPage.h）

    ImageListPanel *files_ = nullptr;
    ImageCanvas *canvas_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;
    QTreeWidget *results_ = nullptr;
    QLabel *totalLabel_ = nullptr;

    QComboBox *format_ = nullptr;
    QSlider *quality_ = nullptr;
    QLabel *qualityValue_ = nullptr;
    QCheckBox *quantize_ = nullptr;
    QSlider *colors_ = nullptr;
    QLabel *colorsValue_ = nullptr;
    QCheckBox *lossless_ = nullptr;
    QSlider *scale_ = nullptr;
    QLabel *scaleValue_ = nullptr;
    QSpinBox *outWidth_ = nullptr;
    QSpinBox *outHeight_ = nullptr;
    QComboBox *scaleAlgo_ = nullptr;      // 重采样算法（下标 = algo::ScaleAlgo）
    std::unique_ptr<ui::OutputCard> outCard_;
    QLabel *estimateLabel_ = nullptr;

    QPushButton *runBtn_ = nullptr;
    QProgressBar *progress_ = nullptr;

    ParamBinder binder_{QStringLiteral("compress")};

    algo::CompressParams params_;
    QString curPath_;
    bool running_ = false;

    algo::SizeMode sizeMode_ = algo::SizeMode::None;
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
