#pragma once

#include "app/ParamBinder.h"
#include "features/idphoto/IdLayout.h"
#include "features/idphoto/IdPipeline.h"
#include "features/idphoto/IdSpecs.h"
#include "ui/WorkbenchPage.h"

#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QPair>
#include <QRectF>
#include <QStringList>

class CanvasPane;
class FolderTreePanel;
class ImageCanvas;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;

// 证件照制作（证照之星复刻）
//   ┌───────────┬────────────────────────────────┬──────────┐
//   │           │ [规格与抠图][色彩与输出]        │ 一键完成  │
//   │ 目录树    │  规格模板│抠图│背景            │ 保存成品  │
//   │           │  （智能裁剪/裁剪框开关在规格卡）│ 排版打印  │
//   │           ├────────────────────────────────┤ 参数重置  │
//   │           │  原图(裁剪框+模板辅助线) │ 成品 │          │
//   └───────────┴────────────────────────────────┴──────────┘
// Tab 只有两页（能合则合）：「规格与抠图」= 规格模板/抠图/背景 三卡，
// 「色彩与输出」= 色彩优化/排版/输出 三卡。
// 操作区与其他模块同宽（156），只留 4 个全流程动作；裁剪相关动作进了规格模板卡
// （同 docclean 把「四角检测」放卡里的思路）。参数能成对的都走双列（addSliderPair /
// addPairRow / addEvenRow），配合动作精简把参数区高度压到与操作区齐平。
// 流水线唯一真源在 algo::runIdPipeline：预览 / 保存 / 排版 / coretest 全走它。
// 裁剪框锁规格纵横比（ImageCanvas::setCropAspect），模板辅助线（头顶线/眼线）
// 用 ImageCanvas 的叠加线段机制随裁剪框联动；方向键可微调裁剪框。
//
// 构建分两个 Tab builder + 操作区 builder，绑定表在 bindParams 一次性登记 ——
// 必须在 binder_.captureDefaults() 之前完成。
class IdPhotoPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit IdPhotoPage(QWidget *parent = nullptr);

private slots:
    void onImageChanged(const QString &path);
    void onCategoryChanged();
    void onSpecChanged();
    void onCropToggle();
    void onCropChanged(const QRectF &rect);
    void onParamChanged();
    void onOneClick();
    void onAutoCrop();
    void onPickBgColor();
    void onPickBgColor2();
    void onPickBgImage();
    void onSave();
    void onSheetDialog();   // 排版打印：预览 + 打印 + 保存排版图
    void onResetParams() override;

private:
    struct Item {
        QString path;
        QRectF crop;       // 图像坐标的裁剪框（空 = 未裁剪）
        QImage base;       // 原图缓存（切换图片时释放）
    };

    Item &item(const QString &path);
    const Item &item(const QString &path) const;
    QImage croppedSource() const;             // 当前图按裁剪框取出（未缩放）
    algo::IdPhotoParams pipelineParams() const;
    algo::SheetParams sheetParams() const;

    // ---- 构建（各自建控件 + 接信号，返回后由 bindParams 统一登记）----
    void buildParamPages();
    void buildSpecPage();        // 分区「规格与抠图」：规格模板/抠图/背景
    void buildColorOutputPage(); // 分区「色彩与输出」：色彩优化/排版/输出
    void buildActions();
    void bindParams();

    void applyCurrentToCanvas();
    // 「输出」卡：输出方式 / 建议名实时示例（口径同批量压缩页）
    int outMode() const;
    QString productStem() const;   // 成品文件主干：原名 + 后缀（后缀默认 = 规格名）
    QString effectiveSuffix() const;   // 后缀生效值：没填时回落到「_规格名」
    void updateOutputHint();       // 实时示例行（随方式 / 规格 / 后缀 / 格式变）
    void refreshOutDirButton();    // 目录按钮跟随输出方式启用 / 改名（口径同批量压缩页）
    void updateSpecUi();          // 规格信息、裁剪比例、辅助线、纸张行列上限
    void updateGuides();          // 头顶线/眼线叠加（跟随裁剪框）
    void ensureDefaultCrop();     // 没有裁剪框时给一个居中默认框
    void syncRowColLimits();
    void syncBgButtons();
    void schedulePreview();
    void loadSettings();
    void saveSettings();
    QString outputDir() const;

    // ---- 状态 ----
    QString curPath_;
    // 正在后台解码的图片路径（换图不再同步解码全分辨率原图，见 onImageChanged）
    QString baseLoading_;
    QHash<QString, Item> items_;
    QString specId_ = QStringLiteral("oneInch");
    QRgb bgColor_ = qRgb(255, 255, 255);
    QRgb bgColor2_ = qRgb(219, 233, 248);
    QString bgImagePath_;
    bool resNeedsFit_ = true;     // 成品预览首次落图 / 换图后自动「适应窗口」一次

    // ---- 左 / 中 ----
    FolderTreePanel *files_ = nullptr;
    ImageCanvas *srcCanvas_ = nullptr;
    ImageCanvas *resCanvas_ = nullptr;
    CanvasPane *srcPane_ = nullptr;
    CanvasPane *resPane_ = nullptr;
    QString resTitleBase_;        // 成品窗格基础标题（抠图提示只追加后缀）

    // 规格 Tab（「规格与抠图」页）
    QComboBox *category_ = nullptr;
    QComboBox *spec_ = nullptr;
    QLabel *specInfo_ = nullptr;

    // 抠图与背景 Tab
    QCheckBox *mattingOn_ = nullptr;
    QSlider *tolerance_ = nullptr;
    QSlider *feather_ = nullptr;
    QSlider *maskShift_ = nullptr;
    QComboBox *bgKind_ = nullptr;
    QList<QPair<QRgb, QPushButton *>> bgSwatches_;   // 底色快捷色板
    QPushButton *bgColorBtn_ = nullptr;              // 自定义背景色
    QPushButton *bgColor2Btn_ = nullptr;             // 渐变另一端
    QCheckBox *bgHorizontal_ = nullptr;
    QPushButton *bgImageBtn_ = nullptr;

    // 色彩 Tab
    QCheckBox *autoWb_ = nullptr;
    QSlider *brightness_ = nullptr;
    QSlider *contrast_ = nullptr;
    QSlider *saturation_ = nullptr;
    QSlider *temperature_ = nullptr;
    QSlider *smooth_ = nullptr;
    QSlider *sharpen_ = nullptr;

    // 排版输出 Tab
    QComboBox *paper_ = nullptr;
    QCheckBox *landscape_ = nullptr;
    QCheckBox *autoFill_ = nullptr;
    QSpinBox *cols_ = nullptr;
    QSpinBox *rows_ = nullptr;
    QSlider *gap_ = nullptr;
    QCheckBox *cutLines_ = nullptr;
    QLineEdit *caption_ = nullptr;
    QComboBox *outMode_ = nullptr;       // 输出方式：0 每次询问（对话框）/ 1 直接写入
    QComboBox *outFormat_ = nullptr;
    QLineEdit *outSuffix_ = nullptr;      // 文件名后缀（追加在规格名之后）
    QPushButton *outDirBtn_ = nullptr;    // 输出目录（保存对话框的默认位置 / 直接写入的落点）
    QString outDir_;                      // 空 = 源图旁的「证件照」子目录
    QLabel *outputHint_ = nullptr;   // 实时示例说明（随规格 / 格式变）
    QSlider *quality_ = nullptr;

    // 裁剪框显示开关在规格模板卡里（原为操作区的「裁剪」按钮）
    QCheckBox *cropShow_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    QFutureWatcher<QPair<QImage, bool>> previewWatcher_;   // 图 + 抠图是否生效

    ParamBinder binder_{QStringLiteral("idphoto")};
};
