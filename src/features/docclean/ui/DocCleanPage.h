#pragma once

#include "app/ParamBinder.h"
#include "features/docclean/DocDetect.h"
#include "features/docclean/DocPipeline.h"
#include "ui/WorkbenchPage.h"

#include <QFuture>
#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QPolygonF>
#include <QRectF>
#include <QStringList>
#include <QVariant>

#include <atomic>
#include <memory>
#include <memory>

class CanvasInfoBar;
class ImageListPanel;
class ImageCanvas;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;

namespace ui { class OutputCard; }   // 五页共用的「输出卡」深模块（src/ui/widgets/OutputCard.h）

// 文档漂白与矫正（PictureCleaner 功能复刻）：两页参数卡（调整矫正 / 输出）+ 单画布工作区，动作集中在右上操作区。
// it.crop 不再由该入口产生（清掉），二次裁剪始终从未裁切原图重新开始。
class DocCleanPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit DocCleanPage(QWidget *parent = nullptr);
    // ⚠️ 必须显式声明析构：moc 生成的 TU 只 include 本头文件，隐式析构会对不完整的 ui::OutputCard
    ~DocCleanPage() override;

    // binder 表与 collect 是两条投影，加参数忘改下游没有任何东西会响；这两个只读入口让探针把两条投影冻成基线。
    // ⚠️ 本页 collect 无独立函数：卡片回调直接写 params_，探针 apply(defaults()) 后现读即可（不能叫 params()，会撞基类取法）。
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态
    const algo::DocParams &docParams() const { return params_; }
    // zoomprobe 直接读它们冻「确认裁剪写入 quad + 清 crop / 取消不写回 / 二次裁剪不递进」。
    QPolygonF currentCropQuad() const;
    QRectF currentCropRect() const;

private slots:
    void onImageChanged(const QString &path);
    void onImagesChanged();
    void onParamChanged();
    void onRotateLeft();
    void onRotateRight();
    void onInvert();
    void onCropToggle();
    void onFinishCrop();
    void onEraserToggled(bool on);
    void onBrushStroke(const QPointF &from, const QPointF &to);
    void onPickOutDir();
    void onSaveOne();
    void onBatchRun();
    void onBatchStop();
    void onPrint();
    void onResetParams() override;

private:
    struct Item {
        QString path;
        int rotate = 0;
        bool inverted = false;
        QPolygonF quad;
        QRectF crop;
        int status = 0;
        QImage base;
        QImage eraseMask;
    };

    Item &item(const QString &path);
    QImage buildDisplay(const Item &it) const;
    QImage buildUncropped(const Item &it) const;
    void applyCurrentToCanvas();
    void refreshBaseView();
    // 不能拿漂白结果图去检测四角/裁切），并置 baseEditing_ 屏蔽后台预览抢画面。
    void ensureBaseView();
    void showResultOnCanvas();
    void syncToolEnabled();
    struct EditSnapshot {
        int rotate = 0;
        bool inverted = false;
        QPolygonF quad;
        QRectF crop;
    };
    void pushUndo();
    void undoEdit();
    void redoEdit();
    void cancelCrop();                 // 裁切编辑中「取消」：不写回 item
    void setCropEditActive(bool editing);
    QString outputDir() const;
    QString outputPath(const Item &it) const;
    void schedulePreview();
    void buildWorkArea();
    void buildParamPages();
    void buildToneCard();
    void buildBleachCard();
    void buildCorrectionCard();
    void buildOutputCard();
    void buildFileCard();
    void buildActions();
    // 操作区按钮提示随左栏「范围」变（当前图片 / 列表全部）。
    // 必须在 buildActions() 之后、files_ 已建好的前提下调。
    void refreshActionTips();

    void setStatus(const QString &path, int status);
    void setBusy(bool running);
    // 「输出方式」三档（0 子目录 / 1 原路径重命名 / 2 指定路径）的落盘守卫；界面联动已收进 ui::OutputCard，
    // 本页只剩下标读法与「重命名必须有后缀」的闸。⚠️ 档位表行序是本页自有的（OutputSpec::modes），判档位一律用下面的名字。
    enum OutMode {
        OutModeSubdir = 0,
        OutModeRenameInPlace = 1,
        OutModePickDir = 2,
    };
    int outMode() const;
    bool ensureRenameSuffix(bool warn = true);   // 「原路径重命名」必须有后缀；自动保存走静默模式
    QStringList collectWorkSet() const;
    void saveCurrentAsync(bool interactive = true);

    // 骨架统一交给 ParamBinder；这里只保留「把一份参数快照写回界面」（applyState），因为它还要顺带刷新预览。
    void loadSettings();
    void saveSettings() override;   // 基类统一落盘口径（见 WorkbenchPage.h）
    void applyState(const QHash<QString, QVariant> &state);

    algo::DocParams params_;
    QHash<QString, Item> items_;
    QString curPath_;

    ImageListPanel *files_ = nullptr;
    ImageCanvas *srcCanvas_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;
    QImage lastResult_;
    bool resultShown_ = false;
    bool baseEditing_ = false;
    bool cropEditing_ = false;
    // 编辑态：裁剪(checked) 作为收笔出口恒启用；确认/取消启用；橡皮置灰（进裁剪会自动退橡皮）。
    // 插入顺序即显示顺序（addHeadWidget 按调用次序）。
    QPushButton *cancelCropBtn_ = nullptr;
    QPushButton *finishCropBtn_ = nullptr;
    QPushButton *eraserBtn_ = nullptr;
    bool erasing_ = false;
    int eraserRadius_ = 30;
    QList<EditSnapshot> undoStack_, redoStack_;
    bool cancelingCrop_ = false;

    QSlider *contrast_ = nullptr;
    QSlider *gamma_ = nullptr;
    QCheckBox *bleachOn_ = nullptr;
    QComboBox *bleachMode_ = nullptr;
    QSlider *strength_ = nullptr;

    QCheckBox *autoQuant_ = nullptr;
    QCheckBox *sharpen_ = nullptr;
    QCheckBox *grayEnh_ = nullptr;
    QSlider *grayEnhStrength_ = nullptr;
    QCheckBox *reduceNoise_ = nullptr;
    QSlider *reduceNoiseStrength_ = nullptr;

    QComboBox *bleachAlgo_ = nullptr;
    QSlider *depth_ = nullptr;
    QSlider *colorThr_ = nullptr;

    QPushButton *cropBtn_ = nullptr;
    QComboBox *cropMode_ = nullptr;

    QCheckBox *despeckle_ = nullptr;
    QSlider *despeckleRadius_ = nullptr;
    QCheckBox *transparent_ = nullptr;

    QComboBox *paper_ = nullptr;
    QCheckBox *landscape_ = nullptr;
    QSpinBox *dpi_ = nullptr;
    QComboBox *outFormat_ = nullptr;
    // 「文件输出」整张卡（输出方式 | 后缀 / 目录按钮 / 示例行）交给 ui::OutputCard。
    std::unique_ptr<ui::OutputCard> outCard_;

    // 操作区：第一行「保存」独占，第二行「打印 | 批处理」等分两列 + 参数重置（不设「停止」：批量中断走 Esc）。
    // ⚠️ range_ 是左栏图片列表标题行共享下拉的别名（非本页新建），只有指向 + 覆盖 tooltip 两件事在这里发生。
    QComboBox *range_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    QPushButton *batchBtn_ = nullptr;
    // 批量运行期间必须一起禁用的单张动作；否则会与后台批量线程同时写同一个输出文件。

    QFutureWatcher<QImage> previewWatcher_;
    QString previewPath_;   // 在途预览的归属图（finished 回调丢弃「已换图」的迟到结果）
    QFuture<QImage> previewJob_;
    bool previewRunning_ = false;
    bool previewPending_ = false;
    bool savingBusy_ = false;
    // 正在后台解码的图片路径（换图不再同步解码全分辨率原图，见 onImageChanged）
    QString baseLoading_;
    std::atomic<bool> batchStop_{false};
    std::shared_ptr<std::atomic_bool> batchStopFlag_;   // 工作线程只读副本（批量在跑时非空）
    bool batchRunning_ = false;

    ParamBinder binder_{QStringLiteral("docclean")};
};
