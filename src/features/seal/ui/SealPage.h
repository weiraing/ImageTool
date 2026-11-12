#pragma once

#include "app/ParamBinder.h"
#include "features/seal/Seal.h"
#include "ui/BackgroundJob.h"
#include "ui/WorkbenchPage.h"

#include <QColor>
#include <QHash>
#include <QImage>
#include <QVariant>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QVBoxLayout;

// 电子印章制作：圆形章 / 方形章参数化生成（复刻电子印章图片生成器 V3.0）。
// 版式沿用图像编辑页的三区骨架：顶部印章类型标签栏（圆形章/方形章，QButtonGroup +
// toolTab 样式）、左侧印章预览、右侧固定宽参数区（标题 + QStackedWidget 参数页）。
// ⚠️ 字体来自系统字体族名（QFontDatabase::families()），列表随机器不同 —— ini 里存族名字符串不存序号。
class SealPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit SealPage(QWidget *parent = nullptr);
    ~SealPage() override;

    // 门禁读缝：binder 键表要冻进 paramgate 基线
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }
    seal::Params paramsFromUi() const;

private slots:
    void onRender();
    void onRenderFinished();
    void onSaveAs();
    void onPickColor();
    void onPickCenterImage();
    void onColorComboChanged(int index);

private:
    // ── 布局构建 ──
    void buildParamPages();                     // 编排：收基类参数行 + 依次建控制区/各页卡片/顶栏
    void buildControlArea();                    // 右侧固定宽参数区（标题 + 参数页栈）
    void buildRoundCards();                     // 圆形章 3 张卡（印章文字/字体与排版/图案与样式）
    void buildSquareCards();                    // 方形章 2 张卡（印章正文/边框与尺寸）
    void buildEllipseCards();                   // 椭圆章 3 张卡（外圈与中心/章名与防伪码/边线与输出）
    void buildPersonalCards();                  // 私章 1 张卡（印面与输出）
    void buildTypeBar();                        // 顶部类型标签栏 + 保存印章按钮
    void buildWorkArea();                       // 左预览 + 右参数区的三区骨架
    void applyTypeUi(seal::Shape shape);        // 切 tab 的纯 UI 联动（栈页 + 标题，不触渲染）
    void loadBundledFonts();                    // data/seal/fonts 站方篆隶书法注册进应用字体表

    // ── 连线与绑定 ──
    void wireSignals();                         // 全页 connect 集中地 + 防抖/落盘口径
    void bindParams();                          // binder 键表 = ini 契约（键只增不减，动前重冻 paramgate）

    // ── 渲染与保存（private slots 声明见上）──

    // ── 颜色与中心图案 ──
    void syncColorSwatch();
    void syncColorCombo();
    void readColorsFromCombos();
    void refreshCenterImageEnabled();

    // ── 状态持久化 ──
    void loadSettings();
    void saveSettings() override;
    void applyState(const QHash<QString, QVariant> &state);

    void setBusy(bool busy);

    // ── 顶部类型标签栏 / 右侧参数区 ──
    // ⚠️ 三处对齐（同 EditPage）：typeGroup_ 按钮 id = typeStack_ 页号 = 形状映射（0 圆 1 方）。
    QWidget *toolBar_ = nullptr;       // 顶部标签栏：类型 tab + 右端保存按钮
    QButtonGroup *typeGroup_ = nullptr;
    QPushButton *saveBtn_ = nullptr;   // 另存为对话框（标签栏右端）
    QWidget *controlArea_ = nullptr;   // 右侧参数区（固定宽）
    QLabel *controlTitle_ = nullptr;   // 参数区标题 = 当前印章类型名
    QStackedWidget *typeStack_ = nullptr;

    // ── 圆形章 ──
    QLineEdit *mainText_ = nullptr;
    QLineEdit *bottomText_ = nullptr;
    QCheckBox *guideLines_ = nullptr;
    QSpinBox *guideLineLength_ = nullptr;
    QSpinBox *guideLineWidth_ = nullptr;
    QSpinBox *guideShift_ = nullptr;
    QLineEdit *rider1_ = nullptr;
    QLineEdit *rider2_ = nullptr;
    QLineEdit *rider3_ = nullptr;
    QSpinBox *rider1Size_ = nullptr;
    QSpinBox *rider2Size_ = nullptr;
    QSpinBox *rider3Size_ = nullptr;
    QSpinBox *rider1Shift_ = nullptr;
    QSpinBox *rider2Shift_ = nullptr;
    QSpinBox *rider3Shift_ = nullptr;
    QSpinBox *riderCharWidth_ = nullptr;
    QLineEdit *innerText_ = nullptr;
    QComboBox *fontCombo_ = nullptr;
    QSpinBox *fontSize_ = nullptr;
    QSpinBox *charSpacing_ = nullptr;
    QSpinBox *charWidth_ = nullptr;
    QSpinBox *arcAngle_ = nullptr;
    QSpinBox *arcOffset_ = nullptr;
    QSpinBox *shiftX_ = nullptr;
    QSpinBox *shiftY_ = nullptr;
    QSpinBox *riderFontSize_ = nullptr;
    QComboBox *riderLayout_ = nullptr;
    QCheckBox *innerRing_ = nullptr;
    QSpinBox *innerRingWidth_ = nullptr;
    QSpinBox *innerFontSize_ = nullptr;
    QCheckBox *innerBold_ = nullptr;
    QSpinBox *innerArcAngle_ = nullptr;
    QSpinBox *innerArcOffset_ = nullptr;
    QComboBox *colorCombo_ = nullptr;
    QPushButton *colorBtn_ = nullptr;
    QComboBox *centerCombo_ = nullptr;
    QSpinBox *centerSize_ = nullptr;
    QPushButton *centerImgBtn_ = nullptr;
    QPushButton *clearImgBtn_ = nullptr;
    QSpinBox *ringWidth_ = nullptr;
    QSpinBox *roundW_ = nullptr;
    QSpinBox *roundH_ = nullptr;
    QCheckBox *doubleRing_ = nullptr;
    QSpinBox *rWidth_ = nullptr;
    QSpinBox *rHeight_ = nullptr;
    QSpinBox *rDpi_ = nullptr;

    // ── 方形章 ──
    QLineEdit *sqText_ = nullptr;
    QSpinBox *sqCharsPerCol_ = nullptr;
    QSpinBox *sqCharSpacing_ = nullptr;
    QSpinBox *sqFontSize_ = nullptr;
    QSpinBox *sqCharWidth_ = nullptr;
    QComboBox *sqBold_ = nullptr;
    QComboBox *sqFontCombo_ = nullptr;
    QComboBox *sqColorCombo_ = nullptr;
    QPushButton *sqColorBtn_ = nullptr;
    QSpinBox *sqFrameWidth_ = nullptr;
    QSpinBox *sqPadTop_ = nullptr;
    QSpinBox *sqPadBottom_ = nullptr;
    QSpinBox *sqPadLeft_ = nullptr;
    QSpinBox *sqPadRight_ = nullptr;
    QSpinBox *sqWidth_ = nullptr;
    QSpinBox *sqHeight_ = nullptr;
    QSpinBox *sqDpi_ = nullptr;

    // ── 椭圆章（复刻 raybyte 椭圆章表单）──
    QLineEdit *eCompany_ = nullptr;
    QSpinBox *eCompanySize_ = nullptr;
    QSpinBox *eCompanySpacing_ = nullptr;
    QSpinBox *eCompanyMargin_ = nullptr;
    QComboBox *eCenterType_ = nullptr;      // 五角星/自定义文字/无
    QLineEdit *eCenterText_ = nullptr;
    QSpinBox *eCenterSize_ = nullptr;
    QSpinBox *eCenterOffsetY_ = nullptr;
    QSpinBox *eCenterOffsetX_ = nullptr;
    QLineEdit *eStampName_ = nullptr;
    QSpinBox *eStampNameSize_ = nullptr;
    QSpinBox *eStampNameOffsetY_ = nullptr;
    QSpinBox *eStampNameOffsetX_ = nullptr;
    QLineEdit *eSecurity_ = nullptr;
    QSpinBox *eSecuritySize_ = nullptr;
    QSpinBox *eSecuritySpacing_ = nullptr;
    QSpinBox *eSecurityMargin_ = nullptr;
    QSpinBox *eOuterBorder_ = nullptr;
    QCheckBox *eShowInner_ = nullptr;
    QSpinBox *eInnerBorder_ = nullptr;
    QSpinBox *eBorderGap_ = nullptr;
    QComboBox *eColorCombo_ = nullptr;
    QPushButton *eColorBtn_ = nullptr;
    QCheckBox *eAging_ = nullptr;
    QSpinBox *eAgingLevel_ = nullptr;
    QSpinBox *eWidth_ = nullptr;
    QSpinBox *eHeight_ = nullptr;
    QSpinBox *eDpi_ = nullptr;

    // ── 私章篆刻 ──
    QButtonGroup *pTemplateGroup_ = nullptr;   // 12 个印蜕模板缩略钮（按钮 id 0..11 ↔ 模板号 1..12）
    QLineEdit *pText_ = nullptr;
    QComboBox *pFontCombo_ = nullptr;
    QSpinBox *pFontSize_ = nullptr;
    QSpinBox *pSpacingX_ = nullptr;
    QSpinBox *pSpacingY_ = nullptr;
    QComboBox *pColorCombo_ = nullptr;
    QPushButton *pColorBtn_ = nullptr;
    QComboBox *pSize_ = nullptr;            // 尺寸档位（站方 180~400；宽高 = 尺寸+24 画布口径）
    QSpinBox *pWidth_ = nullptr;
    QSpinBox *pHeight_ = nullptr;
    QSpinBox *pDpi_ = nullptr;

    ImageCanvas *canvas_ = nullptr;
    QLabel *hintLabel_ = nullptr;

    ParamBinder binder_{QStringLiteral("seal")};

    QColor color_ = QColor(0xE6, 0x00, 0x12);          // 圆形章颜色
    QColor sqColor_ = QColor(0xE6, 0x00, 0x12);        // 方形章颜色
    QColor eColor_ = QColor(0xE6, 0x00, 0x12);         // 椭圆章颜色
    QColor pColor_ = QColor(0xE6, 0x00, 0x12);         // 私章颜色
    QString centerImagePath_;
    QString patternDir_;                               // <data>/seal/patterns 中心贴图目录
    QString shapesDir_;                                // <data>/seal/shapes 私章印蜕模板目录
    QVector<QPair<QString, QString>> personalFonts_;   // 打包字体（显示名=文件名茎, family）
    QString outDir_;
    seal::Shape shape_ = seal::Shape::Round;

    QImage preview_;
    bool hasRendered_ = false;

    ui::BackgroundJob<seal::Result> renderJob_;
    bool renderRunning_ = false;
    bool renderPending_ = false;
};
