#pragma once

#include "app/ParamBinder.h"
#include "features/idphoto/IdBackEditor.h"
#include "features/idphoto/IdBackSet.h"
#include "features/idphoto/IdLayout.h"
#include "features/idphoto/IdShoulder.h"
#include "features/idphoto/IdPipeline.h"
#include "features/idphoto/IdSpecs.h"
#include "features/idphoto/PrintStore.h"
#include "ui/SidebarPage.h"

#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QPair>
#include <QPolygonF>
#include <QRectF>

class CanvasPane;
class ImageListPanel;
class ImageCanvas;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QTimer;

// 证件照制作页（证照之星复刻）：SidebarPage 通用版式 —— 左列「上预览·裁剪 / 下图片列表」+ 右参数区（单页签 + 卡片列）。
// 预览 = 保存 = 排版统一走 algo::runIdPipeline。
class IdPhotoPage : public SidebarPage
{
    Q_OBJECT

public:
    explicit IdPhotoPage(QWidget *parent = nullptr);

    // binder 表与 collect 是两条投影，加参数忘改下游无任何反应；探针用这两个只读入口把两条投影冻成基线。
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态
    // 预览/保存/排版共用一份参数（预览 = 保存同一坐标系：有裁剪框时肤色区平移到裁剪后坐标）；无裁剪框的预览由 schedulePreview 自行把 outPx 改成整图原尺寸（避免整图被拉伸成规格比例）。
    algo::IdPhotoParams pipelineParams() const;
    algo::SheetParams sheetParams() const;
    // 「图像增强」对话框的回写通路（tools/adjustgate.cpp 驱动口）：三个共用字段写回滑杆（带量程夹取），
    // 六个专属字段写进成员；公开供门禁验「对话框返回 → 页面状态」这一跳，运行期只有对话框会调它。
    void applyAdjustParams(const algo::AdjustParams &p);
    // 肤色优化回写通路（tools/skingate.cpp 驱动口，口径同 applyAdjustParams）：目标肤色只存 RGB 三键
    algo::SkinParams skinTarget() const;
    void applySkinTarget(const algo::SkinParams &p);
    void applySkinRegion(const QPolygonF &r);
    // 门禁驱动口（tools/skingate.cpp）：SkinRegionDialog 的落地口 —— 对话框区域是**裁剪坐标**。
    void applySkinRegionFromDialog(const QPolygonF &croppedRegion);
    bool applyDetailEdit(const QImage &editedCropped);
    // 门禁读缝（tools/detailgate.cpp）：烘焙后读回整张 base，核对写进裁剪区的位置。
    QImage baseImage() const { return curPath_.isEmpty() ? QImage() : item(curPath_).base; }
    // 门禁读缝（tools/rotategate.cpp）：验证旋转后裁剪框清空（清空→不重摆）。
    QRectF cropRect() const { return curPath_.isEmpty() ? QRectF() : item(curPath_).crop; }
    // 门禁驱动口（rotategate/bwgate/undogate/savegate）：钉一个已知裁剪框，**不记撤销步**
    void setCropRectForGate(const QRectF &rect);
    // 旋转的破坏性回写（tools/rotategate.cpp 驱动口）：整图替换；旋转改变像素坐标系 ⇒ 旧裁剪框与肤色测量区一律清空（不自动重摆，用户要裁再点 自动/手动裁切）。
    bool applyRotate(const QImage &rotatedBase);
    // 「默认背景设置」回写通路（tools/backsetgate.cpp 驱动口，复刻 TFRM_BACKSET）：把选中的背景预设
    bool applyBackSetResult(const algo::BackgroundPreset &p);
    // 「调整肩膀高低」破坏性回写（tools/shouldergate.cpp 驱动口，复刻 TFRM_SHOULDER）：与细节四项同链路，作用在裁剪后的工作图上，确定后烘回 Item::base 裁剪区；尺寸不一致 ⇒ 拒绝并返回 false。
    bool applyShoulderCorrect(const QImage &corrected);
    // 「智能背景替换」破坏性回写（tools/backeditgate.cpp 驱动口，复刻 TFRM_BACK）：把「抠图+新背景」合成图烘回 Item::base 裁剪区（与细节四项/肩膀矫正同一条链路）。尺寸不一致 ⇒ 拒绝。
    bool applyBackEditResult(const QImage &composed);
    // 排版打印设置回写通路（tools/sheetgate.cpp 驱动口）：对话框确定后整份 SheetParams 写回；与 applyAdjustParams 同口径：运行期只有对话框会调它。
    void applySheetParams(const algo::SheetParams &p);
    // 默认文件名主干（不含扩展名）= 源文件名 + "_" + 规格名 + "_" + 宽x高（例：a_标准2寸_413x626）。
    // 保存窗口拿它当默认名，因此「后缀」不再进界面、也不再进 ini。
    QString defaultSaveStem() const;
    static QString saveStemFor(const QString &sourcePath, const algo::IdSpec &spec);
    // 用户在文件名框里自己写了 jpg/png 就照写，否则按当前筛选器补/换扩展名。
    static QString ensureImageExt(const QString &path, const QString &ext);
    // 门禁驱动口（tools/savegate.cpp）：按路径扩展名写盘（jpg 走规格大小上限二分降质，png 无损直写），不弹框。运行期由 onSave 调。
    bool savePhotoAs(const QString &path);
    // 门禁读缝（tools/savegate.cpp D 段）：规格数据当前真源 = algo::specList(<模块数据目录>)。
    QString specsDir() const;
    const algo::IdSpec &currentSpec() const;
    // 门禁驱动口（tools/savegate.cpp D 段）：把内存规格表灌进页面并选中指定 id，端到端验证
    // 「规格自带大小上限 → onSave 自动降质」。生产路径经对话框落盘；探针不写用户数据，故用此内存入口。运行期零调用。
    void applySpecsForGate(const QVector<algo::IdSpec> &specs, const QString &selectId);
    // 落成裁剪框并记一步撤销。与对话框「确定」走同一条路径；运行期只有 onManualCut() 会调它。
    void applyManualCrop(const QRect &rect);
    bool applyAutoCrop();
    // 「AI复杂背景」按钮（复刻原版 PM_Back → Item_ComBack）：开本图 AI 抠图（modnet matte）；门禁口 tools/combackgate.cpp；按钮 checkable，再点 = 关闭（各记一步撤销）。
    void onAiBack();
    // AI matte 供给（保存/排版路径）：命中缓存直接用，未命中同步推理；失败返回空图并提示。
    QImage ensureAiMatte(const QImage &cropped);
    // 产品管线参数（保存/排版/预览共用入口的保存侧）：pipelineParams + AI matte 供给。
    algo::IdPhotoParams productParams(const QImage &cropped);
    // 门禁读缝（tools/zoomprobe.cpp）：预览画布本身；缩放上下限在页面构造时配在画布上。
    ImageCanvas *previewCanvas() const { return srcCanvas_; }
    // 门禁读缝（tools/memgate.cpp）：逐图缓存条目数，移除列表项后必须跟着缩。
    int cachedItemCountForGate() const { return items_.size(); }
    void onPageDeactivated() override;

    // ⚠️ 所有「会动图」的处理类入口（共 18 个）一律登记进 needImage_，漏登记 = 无图时仍可点；系统设置类（规格设置/色彩参数/默认背景/排版设置）恒可用；纯参数控件不动（原版主窗无参数控件）。
    bool uiReady() const;
    // 门禁驱动口（tools/readygate.cpp 等）：强制就绪态 —— 按钮禁用时 click() 静默无反应，先强制就绪再点。
    void setUiReadyForGate(bool ready);
    // 门禁读缝（tools/readygate.cpp）：处理类入口清单，探针逐个核对可用性。
    const QList<QWidget *> &needImageWidgets() const { return needImage_; }

private slots:
    void onImageChanged(const QString &path);
    void onImagesChanged(const QStringList &images);
    void onSpecChanged();
    void onParamChanged();
    void onOneClick();
    void onAutoCrop();
    void onManualCut();     // 照片裁切 → 手动裁切…：套框裁切工具（复刻 TFRM_FRAMECUT）
    void onSave();
    void onSheetDialog();
    void onSizeDialog();    // 规格设置：增/改/删规格 + 从规格仓库搜索（复刻 TFRM_SIZE）
    void onAdjustDialog();  // 图像增强：中调/对比度+暗部·亮部/饱和度/色彩平衡/锐度（复刻 TFRM_ADJUST）
    void onSkinRegionDialog(); // 基于肤色修正：套索圈测量区（复刻 TFRM_SKINREGION）
    void onSkinColorDialog();  // 肤色参数设置：目标肤色六框（复刻 TFRM_COLOR）
    void onHighlightDialog();  // 细节调整：去除皮肤高光（复刻 TFRM_HIGHLIGHT）
    void onStainDialog();      // 细节调整：去除皮肤斑点（复刻 TFRM_STAIN）
    void onRubberDialog();     // 细节调整：精细橡皮擦（复刻 TFRM_RUBBER）
    void onClothDialog();      // 服装替换（复刻 TFRM_CLOTH / 主菜单 Item_ClothClick）
    void onOneClickSmooth();
    void onRotateAuto();
    void onRotateCW90();
    void onRotateCCW90();
    void onRotateDegree();     // 旋转：任意角度…（复刻 TFRM_ROTATEDEGREE）
    void onBlackWhite();
    void onBackSetDialog();    // 默认背景设置…（复刻 TFRM_BACKSET：带预览的背景选择）
    void onShoulderDialog();   // 细节调整：调整肩膀高低…（复刻 TFRM_SHOULDER：4 标识牌矫正）
    void onBackEditDialog();   // 智能背景替换…（复刻 TFRM_BACK：魔术擦抠图 + 8 格色板换底）
    void onResetParams() override;

protected:
    ui::PageSnapshot captureSnapshot() const override;
    void restoreSnapshot(const ui::PageSnapshot &s) override;

private:
    struct Item {
        QString path;
        QRectF crop;
        bool matting = false;   // 换底状态（原版无此常驻开关：一键完成 / 背景卡换底动作才开启）
        bool aiMatting = false; // AI 抠图（复刻原版「AI复杂背景」）：开启后抠图步走 modnet matte
        bool aiPrevMatting = false;
        QImage aiMatte;        // AI matte 缓存（对应 aiMatteKey 的裁剪框；破坏性回写/裁剪变化失效）
        bool aiMatteValid = false;
        QRectF aiMatteKey;
        QImage base;       // 原图缓存（切换图片时释放）
        QPolygonF skinRegion;
    };

    Item &item(const QString &path);
    const Item &item(const QString &path) const;
    QImage croppedSource() const;
    bool editEntryGuard();
    // 原图还没落地（后台解码中 / 解码失败）。换图的后台解码窗口内处理类入口保持原态可点（见 syncUiEnabled），
    // 没走 editEntryGuard 的入口靠它把点击变成空操作 —— 等同禁用。
    bool basePending() const;
    void resetUndoBase();

    void reloadSpecs();
    // ⚠️ 新增处理类入口时记得加进这张表（漏登记 = 无图时按钮仍可点）。
    void collectNeedImageWidgets();
    void syncUiEnabled();

    void buildParamPages();
    void buildSpecPage();
    void buildColorAdjustPage();
    void buildActions();
    void bindParams();

    void applyCurrentToCanvas();
    // 「保存」默认目录：当前图所在目录（保存成功后记进 saveDir_，下次仍开在那里）。
    QString outputDir() const;
    void updateSpecUi();
    void refillSpecCombo();
    void ensureDefaultCrop();     // 没有裁剪框时给一个居中默认框（自动裁切估不出头位时的兜底）
    void syncRowColLimits();
    void onBgChanged();
    void syncBgButtons();
    void refreshCustomPapers();
    // 纸张 binder 键的读写（值口径同旧下拉条目 data：内置 = int 枚举，自建 = "custom:<名>"）
    QVariant paperValue() const;
    void setPaperValue(const QVariant &v);
    void reloadBackPlate();
    void schedulePreview();
    void loadSettings();
    void saveSettings() override;   // 基类统一落盘口径（见 WorkbenchPage.h）
    // 打印排版设置对话框（复刻 TFRM_PRINTSETUP）：入口在「排版打印」窗里，确定后写回 sheetParams。返回是否被接受。
    bool openPrintSetupDialog();

    QString curPath_;
    // 正在后台解码的图片路径（换图不再同步解码全分辨率原图，见 onImageChanged）；
    // 非空 = 处于「解码窗口」：处理类入口保持原态，不随换图闪灰（见 syncUiEnabled）。
    QString baseLoading_;
    QHash<QString, Item> items_;
    QVector<algo::IdSpec> specs_;
    QString specId_ = QStringLiteral("oneInch");
    QRgb bgColor_ = qRgb(255, 255, 255);
    QRgb bgColor2_ = qRgb(219, 233, 248);
    QString bgImagePath_;
    bool srcNeedsFit_ = true;

    ImageListPanel *files_ = nullptr;
    ImageCanvas *srcCanvas_ = nullptr;
    CanvasPane *srcPane_ = nullptr;
    QString srcTitleBase_;

    QComboBox *spec_ = nullptr;
    QLabel *specInfo_ = nullptr;

    // 抠图与背景 Tab（抠图状态在 Item::matting，无界面开关 —— 原版口径）
    int bgKind_ = 0;
    bool bgHorizontal_ = false;
    QPushButton *aiBackBtn_ = nullptr;   // 「AI复杂背景」（checkable，复刻原版 Item_ComBack）
    QPushButton *rotDegreeBtn_ = nullptr;
    QList<QPair<QRgb, QPushButton *>> bgSwatches_;

    QCheckBox *autoWb_ = nullptr;
    // contrast/saturation 由「图像增强」对话框编辑；brightness/temperature 原版无对应项 ⇒ 恒为 0，不改像素行为。
    int brightness_ = 0;
    int contrast_ = 0;
    int saturation_ = 0;
    int temperature_ = 0;
    int smooth_ = 0;
    int sharpen_ = 0;
    // 「图像增强」对话框专属的六个字段（复刻 TFRM_ADJUST）。对比度/饱和度/锐度三项不在这里 —— 与页面滑杆是同一份数据（对话框只是超集编辑器），分两份存会静默错位。
    int adjustMidtone_ = 0;
    bool adjustDark_ = true;
    bool adjustLight_ = true;
    int adjustBalR_ = 0;
    int adjustBalG_ = 0;
    int adjustBalB_ = 0;
    // 目标肤色（复刻 TFRM_COLOR 六框；只存 RGB，Lab 恒由 rgbToLab 派生）；⚠️ 出厂默认为偏白皙的自定肤色：原 DFM Value=0 会把首次使用的脸修黑（skingate 冻结此值）。
    int skinR_ = 176;
    int skinG_ = 136;
    int skinB_ = 120;

    int paperKind_ = int(algo::SheetPaper::Photo6in);
    QString customPaperName_;
    bool landscape_ = true;
    bool autoFill_ = false;
    int cols_ = 4;
    int rows_ = 2;
    int gapX_ = 1;
    int gapY_ = 1;
    bool cutLines_ = true;
    QString caption_;
    bool centered_ = true;
    double originXMm_ = 1.0;
    double originYMm_ = 1.0;
    bool codeOn_ = false;
    int codeStyle_ = int(algo::CodeStyle::Text);
    int codePos_ = int(algo::CodePos::Outside);
    double codeHeightMm_ = 4.0;
    QString codeFont_;
    QString backPlatePath_;
    QImage backPlate_;             // backPlatePath_ 的加载缓存（不持久化像素）
    QVector<algo::CustomPaper> customPapers_;
    QString printerName_;
    // 最近一次保存目录（bindPath ⇒ 参数重置不动它；没存过就落到源图所在目录）
    QString saveDir_;

    // 裁剪（it.crop 清空 ⇒ 成品 = 整图），无裁剪框时预览整图；裁剪框由「自动/手动裁切」落下，载图/换规格/旋转一律清空（不自动重摆）。
    QPushButton *saveBtn_ = nullptr;
    QPushButton *oneBtn_ = nullptr;
    QList<QWidget *> needImage_;
    int gateReady_ = -1;
    // 预览载荷：成品图 + 抠图是否生效 + AI matte（后台推理产出，落地进 Item 缓存）与失败原因
    struct PreviewOut {
        QImage image;
        bool applied = false;
        QImage matte;
        QString aiError;
    };
    QFutureWatcher<PreviewOut> previewWatcher_;
    QString aiPreviewPath_;   // 本次预览发起时的照片路径（落地时比对，防抖期间换图不写错缓存）
    // 预览单飞：上一条管线在跑时只记 pending，落地后按最新参数补跑（不往线程池堆任务）
    bool previewRunning_ = false;
    bool previewPending_ = false;

    ParamBinder binder_{QStringLiteral("idphoto")};
};
