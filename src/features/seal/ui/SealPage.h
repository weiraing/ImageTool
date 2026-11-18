#pragma once

#include "app/ParamBinder.h"
#include "features/seal/Seal.h"
#include "ui/BackgroundJob.h"
#include "ui/WorkbenchPage.h"

#include <QColor>
#include <QHash>
#include <QImage>
#include <QVariant>

#include <array>

class QButtonGroup;
class QCheckBox;
class ParamCard;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QRadioButton;
class QSpinBox;
class QStackedWidget;
class QVBoxLayout;

// 每枚印章（圆/椭/方）各自一套做旧控件，互不共享 —— 切 tab 各读各的值。
struct AgingWidgets {
    ParamCard *card = nullptr;
    QCheckBox *aging = nullptr;
    QSpinBox *level = nullptr;
    QCheckBox *spot = nullptr;
    QSpinBox *spotLevel = nullptr;
    QCheckBox *rough = nullptr;
    QDoubleSpinBox *roughWidth = nullptr;
    QDoubleSpinBox *roughHeight = nullptr;
    QDoubleSpinBox *roughProb = nullptr;
    QDoubleSpinBox *roughShift = nullptr;
    QSpinBox *roughPoints = nullptr;
    QCheckBox *sec = nullptr;
    QSpinBox *secCount = nullptr;
    QDoubleSpinBox *secLength = nullptr;
    QDoubleSpinBox *secWidth = nullptr;
    QDoubleSpinBox *secAngle = nullptr;
};

// 电子印章制作：圆形/椭圆/方形/私章参数化生成（复刻电子印章图片生成器 V3.0 + raybyte stamp 站）。
// 版式沿用图像编辑页的三区骨架：顶部类型标签栏 + 左侧预览 + 右侧固定宽参数区。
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
    void onSealColorClicked(int shapeIdx, int index);   // 颜色平铺色块点击：shapeIdx = Shape 序，index = 色块位（末位 = 自定义）
    void onPickCenterImage();

private:
    // ── 布局构建 ──
    void buildParamPages();                     // 编排：收基类参数行 + 依次建控制区/各页卡片/顶栏
    void buildControlArea();                    // 右侧固定宽参数区（标题 + 参数页栈）
    void buildRoundCards();
    void buildAgingCards();     // 圆/椭/方各建一套独立「做旧设置」卡（私章无做旧）
    void buildAgingCard(AgingWidgets &w);
    AgingWidgets &agingFor(seal::Shape shape);   // shape → 对应做旧控件套；私章不可达
    const AgingWidgets &agingFor(seal::Shape shape) const;
    void buildSquareCards();                    // 方形章 2 张卡（印章正文/边框与尺寸）
    void buildEllipseCards();                   // 椭圆章 3 张卡（外圈与中心/章名与防伪码/边线与输出）
    void buildPersonalCards();                  // 私章 1 张卡（印面与输出）
    void buildTypeBar();                        // 顶部类型标签栏 + 保存印章按钮
    void buildWorkArea();                       // 左预览 + 右参数区的三区骨架
    void applyTypeUi(seal::Shape shape);        // 切 tab 的纯 UI 联动（栈页 + 标题，不触渲染）
    void loadBundledFonts();                    // 扫 data/seal/fonts 取家族名（不驻留字体，见 bundledFontPaths_）
    void ensureSelectedBundledFonts();          // 把三个字体下拉当前选中的打包字体注册进应用字体表
    void ensureBundledFontLoaded(const QString &family);

    // ── 连线与绑定 ──
    void wireSignals();                         // 全页 connect 集中地 + 防抖/落盘口径
    void bindParams();                          // binder 键表 = ini 契约（键只增不减，动前重冻 paramgate）

    // ── 渲染与保存（private slots 声明见上）──

    // ── 颜色与中心图案 ──
    void syncSealSwatches();        // 四个 tab 的颜色平铺色块按成员色回填选中态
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
    std::array<AgingWidgets, 3> aging_;     // 索引 = 形状序（0 圆 / 1 方 / 2 椭），各自独立
    QVBoxLayout *roundBox_ = nullptr;       // 三页签卡栈（做旧卡插入目标）
    QVBoxLayout *ellipseBox_ = nullptr;
    QVBoxLayout *squareBox_ = nullptr;

    // ── 圆形章 ──
    QLineEdit *mainText_ = nullptr;
    QLineEdit *bottomText_ = nullptr;
    QSpinBox *bottomSize_ = nullptr;        // 下弧文字字号（独立小类参数）
    QSpinBox *bottomSpacing_ = nullptr;     // 下弧字距（像素，0 = 紧排）
    QSpinBox *bottomCharWidth_ = nullptr;   // 下弧字宽（% 拉伸）
    QSpinBox *bottomDist_ = nullptr;        // 下弧中心位移（像素，正 = 向环底下移）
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
    QSpinBox *rider1Spacing_ = nullptr;     // 字距（像素，负 = 收紧）
    QSpinBox *rider2Spacing_ = nullptr;
    QSpinBox *rider3Spacing_ = nullptr;
    QSpinBox *rider1CharWidth_ = nullptr;   // 字宽（% 字形横向拉伸）
    QSpinBox *rider2CharWidth_ = nullptr;
    QSpinBox *rider3CharWidth_ = nullptr;
    QRadioButton *rider1Arc_ = nullptr;     // 排列：弧形
    QRadioButton *rider1Parallel_ = nullptr;  // 排列：水平
    QRadioButton *rider2Arc_ = nullptr;
    QRadioButton *rider2Parallel_ = nullptr;
    QRadioButton *rider3Arc_ = nullptr;
    QRadioButton *rider3Parallel_ = nullptr;
    QSpinBox *rider1Dist_ = nullptr;        // 中心位移（文字到章中心的距离，0 = 默认位置）
    QSpinBox *rider2Dist_ = nullptr;
    QSpinBox *rider3Dist_ = nullptr;
    QLineEdit *innerText_ = nullptr;
    QComboBox *fontCombo_ = nullptr;
    QSpinBox *fontSize_ = nullptr;
    QSpinBox *charSpacing_ = nullptr;
    QSlider *charWidth_ = nullptr;          // 主文字字符宽度（% 拉伸）滑杆
    QSpinBox *arcAngle_ = nullptr;
    QSpinBox *textMargin_ = nullptr;        // 边距（主文字到外环圈的距离）
    QSpinBox *riderFontSize_ = nullptr;
    QCheckBox *innerRing_ = nullptr;
    QSpinBox *innerRingWidth_ = nullptr;
    QSpinBox *innerFontSize_ = nullptr;
    QCheckBox *innerBold_ = nullptr;
    QSpinBox *innerSpacing_ = nullptr;      // 内环字距（像素，0 = 紧排）
    QSpinBox *innerRadius_ = nullptr;       // 内环圆圈半径（0~章半径，显式参数）
    QRadioButton *innerPosTop_ = nullptr;   // 位置：上弧
    QRadioButton *innerPosBottom_ = nullptr;  // 位置：下弧（出厂）
    QWidget *innerPosBox_ = nullptr;        // 位置单选容器（独立父级成组 + 整体置灰）
    QSpinBox *innerDist_ = nullptr;         // 内环距离 = 文字中心到章心的距离（0~章半径）
    QCheckBox *rider1On_ = nullptr;         // 附文启用开关（未勾整块置灰且不渲染）
    QCheckBox *rider2On_ = nullptr;
    QCheckBox *rider3On_ = nullptr;
    QVector<QPushButton *> rColorSwatches_;   // 颜色平铺色块（前 kColorPresetCount 个预设，末位「自定义」）
    QComboBox *centerCombo_ = nullptr;
    QSlider *centerSize_ = nullptr;         // 图案大小（% 半径占比）滑杆
    QPushButton *centerImgBtn_ = nullptr;
    QPushButton *clearImgBtn_ = nullptr;
    QSpinBox *ringWidth_ = nullptr;
    QSpinBox *roundW_ = nullptr;
    QSpinBox *roundH_ = nullptr;
    QCheckBox *doubleRing_ = nullptr;
    QSpinBox *rWidth_ = nullptr;
    QSpinBox *rHeight_ = nullptr;
    QSpinBox *rDpi_ = nullptr;

    // ── 方形章（2026-11-15 改复刻 raybyte 方形章表单）──
    QLineEdit *sqText_ = nullptr;
    QSpinBox *sqFontSize_ = nullptr;        // 0 = 按格子自动
    QComboBox *sqFontCombo_ = nullptr;
    QVector<QPushButton *> sqColorSwatches_;
    QCheckBox *sqDouble_ = nullptr;         // 双线边框
    QSpinBox *sqOuter_ = nullptr;           // 外边线宽
    QSpinBox *sqInner_ = nullptr;           // 内边线宽
    QSpinBox *sqGap_ = nullptr;             // 双线间距

    QComboBox *sqSize_ = nullptr;           // 尺寸档位（站方 180~400；画布 = 尺寸+20）
    QSpinBox *sqWidth_ = nullptr;           // 隐藏保活喂 binder（画布 = 档位+20）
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
    QVector<QPushButton *> eColorSwatches_;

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
    QVector<QPushButton *> pColorSwatches_;
    QComboBox *pSize_ = nullptr;            // 尺寸档位（站方 180~400；宽高 = 尺寸+24 画布口径）
    QSpinBox *pWidth_ = nullptr;
    QSpinBox *pHeight_ = nullptr;
    QSpinBox *pDpi_ = nullptr;

    ImageCanvas *canvas_ = nullptr;
    QLabel *hintLabel_ = nullptr;

    ParamBinder binder_{QStringLiteral("seal")};

    QColor color_ = QColor(0xE6, 0x00, 0x12);          // 圆形章颜色
    QColor sqColor_ = QColor(0xE6, 0x00, 0x12);        // 方形章颜色（四 tab 出厂同红，与 paramgate 基线一致）
    QColor eColor_ = QColor(0xE6, 0x00, 0x12);         // 椭圆章颜色
    QColor pColor_ = QColor(0xE6, 0x00, 0x12);         // 私章颜色
    QString centerImagePath_;
    QString patternDir_;                               // <data>/seal/patterns 中心贴图目录
    QString shapesDir_;                                // <data>/seal/shapes 私章印蜕模板目录
    QVector<QPair<QString, QString>> personalFonts_;   // 打包字体（显示名=文件名茎, family）
    // 启动内存优化：站方字体共 ~86MB，构造期全部 addApplicationFont 会让进程常驻 +200MB 级
    // （Qt freetype 把字体数据整个读进内存）。改为扫描期只取家族名，选到谁（下拉当前值 /
    // 渲染前兜底）才注册谁；家族名 → 文件路径在扫描期记下，注册 id 记录在此防重复注册。
    QHash<QString, QString> bundledFontPaths_;   // 家族名 → 字体文件路径
    QHash<QString, int> bundledFontIds_;         // 家族名 → addApplicationFont 返回 id（已驻留）
    QString outDir_;
    seal::Shape shape_ = seal::Shape::Round;

    QImage preview_;
    bool hasRendered_ = false;

    ui::BackgroundJob<seal::Result> renderJob_;
    bool renderRunning_ = false;
    bool renderPending_ = false;
};
