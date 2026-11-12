#pragma once

#include "app/ParamBinder.h"
#include "features/shape/ShapeCollage.h"
#include "features/shape/ui/ShapeTileEditor.h"
#include "features/shape/ui/ShapeAnimPlayback.h"
#include "features/shape/ui/ShapeAssets.h"
#include "ui/BackgroundJob.h"
#include "ui/WorkbenchPage.h"

#include <QHash>
#include <QImage>
#include <QVariant>

class CanvasInfoBar;
class ImageCanvas;
class ImageListPanel;
class ParamCard;
class BgPhotoDropZone;
class ColorSwatchButton;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPixmap;
class QPushButton;
class QRadioButton;
class QSlider;
class QSpinBox;

class RunOverlay;

// 形状拼图：把图片列表里的照片自动铺进一个形状（长方形 / 格 / 心形 / 圆形 / 文字 / 定制）。
// 复刻参考软件 Shape Collage Pro；界面按项目四区骨架重排（上参数 + 右上操作 / 下左图片列表 / 下右预览）。
// ⚠️ 每个 Tab **3 张卡**（4 张时每张 ~224，「标签 + 自动按钮 + 数字框 + 单位」的行必然溢出）。
class ShapePage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit ShapePage(QWidget *parent = nullptr);
    ~ShapePage() override;

    // binder 表与 collect 是两条投影，加参数忘改下游没有任何东西会响；只读入口把投影冻成基线，运行期零影响。
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态
    shapecollage::Params paramsFromUi() const;

    // 与 refreshPreviewCard 走**同一段绘制**（转调 shapeui::renderAppearancePreview，注入尺寸/DPR 以便离屏比对）。
    // ⚠️ 锁的是「控件 → spec」的**接线**；spec 的绘制侧由 fn/* 层单独门禁。运行期零影响。
    QPixmap previewPixmap(const QSize &logicalSize, qreal dpr) const;

    // 与 withSilhouette 同一段绘制，但掩膜由外部注入（`resultMask_` 只有真构建才填）。
    QImage previewSilhouette(const QImage &base, const QImage &mask) const;

private slots:
    void onRun();
    void onSaveResult();
    void onBuildFinished();
    void onResetParams() override;

private:
    bool eventFilter(QObject *watched, QEvent *event) override;

    void buildParamPages();
    ParamCard *buildShapeCard();
    ParamCard *buildSizeArrangeCard();   // 「尺寸」+「排布」合并卡（2026-11-07）
    ParamCard *buildBackgroundCard();    // 「背景和边框」——2026-11-07 起摆在第 1 页第 3 槽
    ParamCard *buildRotationCard();
    ParamCard *buildShadowCard();
    ParamCard *buildOptionCard();
    void buildActions();
    void buildWorkArea();
    void wireSignals();

    void syncShapeState();      // 形状单选 → 「订制形状」方框的启用态（文字行**不再**跟着灰，见实现里的原版实测）
    void growShadowRange(double valuePct);
    void resetShadowRange();
    void growSpacingRange(double valuePct);
    void resetSpacingRange();
    void syncAutoStates();
    void refreshAutoValues();
    void updateDerivedHint();
    void openTextShapeDialog();    // 「...」按钮 → 「文字形的拼贴形状」对话框（原版同名窗口）
    void pickCustomShape();
    void refreshCustomPreview();
    void pickBgColor();
    void pickBorderColor();
    void pickBgPhoto();
    void syncColorSwatches();
    void refreshPreviewPhoto(); // 取「图片列表」第一张当预览小样里的照片（按路径缓存，别每次重读磁盘）
    void refreshPreviewCard();  // 「外观」Tab 里的背景 + 边界小样

    void setBusy(bool busy);
    bool doSave(const QString &path);
    QString outputDir() const;

    void onEditToggled(bool on);
    void refreshEditedView();
    qreal editedViewScale() const;
    void updateEditCursor(const QPointF &imgPos);

    // 不勾（出厂）⇒ 原样返回。⚠️ 存盘永远走不带剪影的 result_。
    QImage withSilhouette(const QImage &base) const;
    void wireAnimHooks();
    void wireAssetHooks();

    void loadSettings();
    void saveSettings() override;   // 基类统一落盘口径（见 WorkbenchPage.h）
    void applyState(const QHash<QString, QVariant> &state);

    QButtonGroup *shapeGroup_ = nullptr;
    QRadioButton *shapeRect_ = nullptr;
    QRadioButton *shapeGrid_ = nullptr;
    QRadioButton *shapeHeart_ = nullptr;
    QRadioButton *shapeCircle_ = nullptr;
    QRadioButton *shapeText_ = nullptr;
    QRadioButton *shapeMore_ = nullptr;
    QLineEdit *shapeTextEdit_ = nullptr;
    QPushButton *textDialogBtn_ = nullptr;
    QPushButton *customShapePreview_ = nullptr;

    QPushButton *autoCollageBtn_ = nullptr;
    QPushButton *autoPhotoBtn_ = nullptr;
    QPushButton *autoCountBtn_ = nullptr;
    QPushButton *autoSpacingBtn_ = nullptr;
    QDoubleSpinBox *collageW_ = nullptr;
    QDoubleSpinBox *collageH_ = nullptr;
    QComboBox *collageUnit_ = nullptr;
    QDoubleSpinBox *photoSize_ = nullptr;
    QComboBox *photoUnit_ = nullptr;
    QComboBox *countMode_ = nullptr;   // 「全部 / 手动」——原两颗单选收成下拉（0=全部，1=手动）
    QSpinBox *countSpin_ = nullptr;
    QSlider *spacingSlider_ = nullptr;
    QLabel *spacingValueLabel_ = nullptr;   // 图片间距只读数值显示（原可编辑数值框已删，滑块是唯一输入）

    QButtonGroup *bgGroup_ = nullptr;
    QRadioButton *bgColorRadio_ = nullptr;
    QRadioButton *bgTransparentRadio_ = nullptr;
    QRadioButton *bgPhotoRadio_ = nullptr;
    ColorSwatchButton *bgColorBtn_ = nullptr;
    BgPhotoDropZone *bgPhotoDrop_ = nullptr;   // 「照片」旁的拖放小方框（点击选图 / 拖图进来，原版同款）
    ColorSwatchButton *borderColorBtn_ = nullptr;
    QSlider *borderSlider_ = nullptr;
    QLabel *borderValueLabel_ = nullptr;   // 边框尺寸只读数值显示（原可编辑数值框已删，滑块是唯一输入）
    QLabel *previewSwatch_ = nullptr;
    // 预览小样的照片 = 图片列表**第一张**（原版口径；没有照片退回 4:3 灰占位块）。
    // 按路径缓存缩略图：refreshPreviewCard() 被每条滑杆的 valueChanged 打到，不能每次重读磁盘。
    QString previewPhotoPath_;
    QImage previewPhotoImage_;
    // 背景照片同理按路径缓存（mutable：previewPixmap 是 const，但解码不能每次滑杆 tick 都来一遍）。
    mutable QString bgPhotoCachePath_;
    mutable QImage bgPhotoCache_;
    // 自动值用的「代表长宽比 / 最大长边」按图片列表内容缓存（每个 tick 都走 refreshAutoValues，
    QStringList autoPhotoKey_;
    double autoPhotoAspect_ = 1.0;
    double autoPhotoLongEdge_ = 0.0;

    QSlider *randomSlider_ = nullptr;
    QSlider *avgAngleSlider_ = nullptr;
    QLabel *avgAngleValueLabel_ = nullptr;   // 平均角度只读数值显示（原可编辑数值框已删，滑块是唯一输入）
    QSlider *maxAngleSlider_ = nullptr;
    QLabel *maxAngleValueLabel_ = nullptr;   // 最高角度只读数值显示（同上）
    QSlider *shadowXSlider_ = nullptr;
    QLabel *shadowXValueLabel_ = nullptr;    // 阴影水平偏移只读数值显示（同上）
    QSlider *shadowYSlider_ = nullptr;
    QLabel *shadowYValueLabel_ = nullptr;    // 阴影垂直偏移只读数值显示（同上）
    QCheckBox *noShadowCheck_ = nullptr;
    QCheckBox *jaggedCheck_ = nullptr;
    QCheckBox *sameSizeCheck_ = nullptr;
    QCheckBox *animateCheck_ = nullptr;        // 观赏布局动画（原版在「选项」菜单里）
    QCheckBox *silhouetteCheck_ = nullptr;

    ImageListPanel *files_ = nullptr;
    ImageCanvas *canvas_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;
    // 处理进度走超分页同款的预览遮罩（RunOverlay），页头不再摆进度条。
    RunOverlay *runOverlay_ = nullptr;

    QPushButton *runBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;

    ParamBinder binder_{QStringLiteral("shape")};
    // 四个尺寸参数里当前「自动」的那一个（界面上的「自动 / 手动」按钮由它驱动）。
    // ⚠️ 出厂 = **照片尺寸自动**（参考软件出厂是拼贴尺寸自动，此处**有意偏离**）；两处出厂口径
    shapecollage::AutoParam autoParam_ = shapecollage::AutoParam::PhotoSize;
    QString outDir_;

    QImage result_;
    QImage resultMask_;
    QSize resultSize_;
    int resultCount_ = 0;
    bool hasResult_ = false;

    shapeui::ShapeTileEditor tileEditor_;
    QPushButton *editBtn_ = nullptr;

    ui::BackgroundJob<shapecollage::Result> buildJob_;
    bool building_ = false;

    // 「观赏布局动画」回放机件：状态 + 节拍定时器 + 逐帧渲染**全在它里面**（见 ShapeAnimPlayback.h），
    // 页面只注入 Hooks。它是本页的子 QObject（析构次序由 Qt 管）。
    shapeui::ShapeAnimPlayback *anim_ = nullptr;
    // 外部资源（颜色 / 背景照片 / 订制形状图 / 文字参数）的状态 + 变更入口 + ini 键，全在 ShapeAssets（见其头文件）：
    // 本页只保留「弹哪个对话框」「刷哪些控件」。它不是 QObject、不持有控件 ⇒ 直接**按值**放（无析构次序问题）。
    shapeui::ShapeAssets assets_;
    // 用户点过「取消」：区分「主动中止」与「真的失败」—— 前者不该再弹「创建失败」框。
    bool cancelRequested_ = false;
};
