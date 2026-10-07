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
class QTimer;

// 文档漂白与矫正（PictureCleaner 功能复刻）
//   ┌───────────┬────────────────────────────────┬────────────┐
//   │           │ [调整矫正][后处理与输出]        │ 范围 [▾]   │
//   │ 目录树    │                                │ 开始处理   │  ← 右上操作区
//   │ (资源管理 ├────────────────────────────────┤ 保存       │
//   │  器风格)  │  原图/处理基底 │ 漂白结果        │ 打印       │
//   └───────────┴────────────────────────────────┴────────────┘
// 「调整矫正」= 原「常用 + 预处理 + 矫正裁切」合并（3 张卡片）；
// 「后处理与输出」= 原「后处理 + 输出」合并（3 张卡片：图像后处理 / 输出规格 / 文件输出）。
// 单张/批量/打印等动作全部集中在右上操作区（见 WorkbenchPage::addAction）。
//
// 「一键处理」与「批量处理」走的是同一条流水线，只是作用对象不同 → 已合并为
// 「范围（当前图片 / 当前目录全部）+ 开始处理」，见 onRun()。
class DocCleanPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit DocCleanPage(QWidget *parent = nullptr);

private slots:
    void onImageChanged(const QString &path);
    void onImagesChanged();
    void onParamChanged();
    void onRotateLeft();
    void onRotateRight();
    void onInvert();
    void onDetectCorners();
    void onApplyCorrect();
    void onQuadReset();
    void onCropToggle();
    void onPickBgColor();
    void onPickOutDir();
    void onRun();          // 按「范围」分派：当前图片 → onProcessOne / 当前目录全部 → onBatchRun
    void onProcessOne();   // 当前图片：检测 -> 校正 -> 漂白 -> 预览（可选自动保存）
    void onSaveOne();
    void onBatchRun();
    void onBatchStop();
    void onPrint();
    void onOverwriteOriginal();
    void onResetParams() override;   // 参数重置：确认后把本模块参数恢复为出厂默认

private:
    struct Item {
        QString path;
        int rotate = 0;            // 右旋次数 0..3
        bool inverted = false;
        QPolygonF quad;            // 透视四点（旋转后坐标），空=不校正
        QRectF crop;               // 裁切（旋转后坐标），空=不裁切
        int status = 0;            // 0 未处理 1 已处理未保存 2 已保存
        QImage base;               // 当前选中项的即时基底图（含旋转/反色/裁切，不含四点校正）
    };

    Item &item(const QString &path);
    QImage buildDisplay(const Item &it) const;          // 旋转/反色/裁切后的图
    algo::DetectOptions detectOptions() const;          // 把「快速 / 平滑 σ」组装成检测参数
    void applyCurrentToCanvas();
    QString outputDir() const;
    QString outputPath(const Item &it) const;
    void schedulePreview();
    // ---- 四区构建（骨架见 WorkbenchPage）----
    void buildWorkArea();       // ④ 下方工作区：目录树 + 双画布
    // ② 上方参数控制区：两页六卡，一卡一个构建方法（与 MosaicPage 的 buildXxxCard 同款）
    void buildParamPages();
    void buildToneCard();        // 「调整矫正」· 图像调整
    void buildBleachCard();      // 「调整矫正」· 漂白
    void buildCorrectionCard();  // 「调整矫正」· 矫正与裁切
    void buildPostCard();        // 「后处理与输出」· 图像后处理
    void buildOutputCard();      // 「后处理与输出」· 输出规格
    void buildFileCard();        // 「后处理与输出」· 文件输出
    void buildActions();        // ③ 右上操作区

    void setStatus(const QString &path, int status);
    void setBusy(bool running);
    // 「输出方式」三档（0 子目录 / 1 原路径重命名 / 2 指定路径）的界面联动与落盘守卫，
    // 结构照搬批量压缩页的 outputMode_ / refreshOutDirButton / updateOutputHint 三件套
    int outMode() const;
    void refreshOutDirButton();
    void updateOutputHint();
    bool ensureRenameSuffix();   // 「原路径重命名」必须有后缀，否则会覆盖源文件
    // 换图后把四角自动检测成橡皮筋（显示图上跑，检测内部自带缩图，代价小）
    void autoDetectQuad();
    // 单张落盘：校正 → 漂白 → 编码写盘整条链后台跑（原来在主线程同步执行，大图冻住数秒）
    void saveCurrentAsync();

    // ---- 参数持久化（config/docclean.ini）----
    // 骨架统一交给 ParamBinder（绑定表 + 缺省回退 + loading 守卫 + 重置确认框）；
    // 这里只保留「把一份参数快照写回界面」这一步，因为它还要顺带刷新预览。
    void loadSettings();
    void saveSettings();
    void applyState(const QHash<QString, QVariant> &state);

    algo::DocParams params_;
    QHash<QString, Item> items_;
    QString curPath_;

    // 左 / 中
    FolderTreePanel *files_ = nullptr;
    ImageCanvas *srcCanvas_ = nullptr;
    ImageCanvas *resCanvas_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;

    // 常用 Tab
    QSlider *contrast_ = nullptr;
    QSlider *gamma_ = nullptr;
    QCheckBox *bleachOn_ = nullptr;
    QComboBox *bleachMode_ = nullptr;
    QSlider *strength_ = nullptr;

    // 预处理 Tab
    QCheckBox *autoQuant_ = nullptr;
    QCheckBox *sharpen_ = nullptr;
    QCheckBox *grayEnh_ = nullptr;
    QSlider *grayEnhStrength_ = nullptr;
    QCheckBox *reduceNoise_ = nullptr;
    QSlider *reduceNoiseStrength_ = nullptr;

    // 漂白扩展（预处理 Tab）
    QComboBox *bleachAlgo_ = nullptr;
    QSlider *depth_ = nullptr;
    QSlider *colorThr_ = nullptr;

    // 矫正裁切 Tab
    QPushButton *detectBtn_ = nullptr;
    QPushButton *correctBtn_ = nullptr;
    QPushButton *cropBtn_ = nullptr;
    QCheckBox *autoDetect_ = nullptr;
    QCheckBox *autoTransform_ = nullptr;
    QCheckBox *fastDetect_ = nullptr;
    QSlider *cornerSigma_ = nullptr;   // 检测前平滑强度 0.5..3.0
    QComboBox *cropMode_ = nullptr;

    // 后处理（并入「后处理与输出」Tab）
    QCheckBox *despeckle_ = nullptr;
    QSlider *despeckleRadius_ = nullptr;
    QSlider *darken_ = nullptr;
    QCheckBox *replaceBg_ = nullptr;
    QPushButton *bgColorBtn_ = nullptr;
    QSlider *bgTol_ = nullptr;
    QCheckBox *transparent_ = nullptr;
    QSlider *transThreshold_ = nullptr;

    // 输出（并入「后处理与输出」Tab）
    QComboBox *paper_ = nullptr;
    QCheckBox *landscape_ = nullptr;
    QSpinBox *dpi_ = nullptr;
    QCheckBox *snapDpi_ = nullptr;
    QComboBox *outFormat_ = nullptr;
    QSlider *quality_ = nullptr;
    QLabel *qualityValue_ = nullptr;   // 「质量」滑块的当前值（JPEG 质量）
    QLineEdit *prefix_ = nullptr;
    QLineEdit *suffix_ = nullptr;
    QCheckBox *autoSave_ = nullptr;
    QComboBox *outMode_ = nullptr;      // 输出方式（下标 = outMode() 的三档）
    QPushButton *outDirBtn_ = nullptr;
    QLabel *outputHint_ = nullptr;      // 「写到哪里」的实时示例（随方式 / 后缀 / 目录变）
    QString outDir_;

    // 操作区：范围（当前图片 / 当前目录全部）+ 开始处理 + 保存 + 打印 + 参数重置
    // （不设「停止」按钮：批量中断走 Esc 快捷键，见 onBatchStop）
    QComboBox *range_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    // 单张动作（开始处理/保存/打印）：批量运行期间必须一起禁用，
    // 否则会与后台批量线程同时写同一个输出文件
    QProgressBar *progress_ = nullptr;

    QFutureWatcher<QImage> previewWatcher_;
    // 预览任务「只许一个在跑，后来的排队」：QFutureWatcher 换新任务后旧 finished 仍可能
    // 迟到，回调里拿成员里的 future 判 isFinished() 过滤；跑批期间参数又变的用
    // previewPending_ 记一笔，跑完用最新参数补一次（QtConcurrent::run 的任务本身不可取消）。
    QFuture<QImage> previewJob_;
    bool previewRunning_ = false;
    bool previewPending_ = false;
    // 单张保存任务在跑（防重入；界面冻结由 setBatchRunning + 忙碌进度条接管）
    bool savingBusy_ = false;
    // 正在后台解码的图片路径（换图不再同步解码全分辨率原图，见 onImageChanged）
    QString baseLoading_;
    std::atomic<bool> batchStop_{false};
    bool batchRunning_ = false;
    QRgb bgColor_ = qRgb(255, 255, 255);

    // 参数持久化（绑定表在构造函数末尾填）
    ParamBinder binder_{QStringLiteral("docclean")};
};
