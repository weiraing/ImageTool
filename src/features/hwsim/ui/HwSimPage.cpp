#include "features/hwsim/ui/HwSimPage.h"

#include "features/hwsim/HwSimControls.h"
#include "features/hwsim/HwSimHints.h"
#include "features/hwsim/HwSimPaths.h"
#include "features/hwsim/HwSimPreset.h"
#include "features/hwsim/HwSimTextImport.h"

#include "core/util/Format.h"

#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"              // ui::pickDirectory（保存结果的目录选择框）
#include "ui/widgets/PageStackView.h"
#include "ui/widgets/CanvasPane.h"   // ⚠️ 不是死 include：makeCanvasPane() 返回 CanvasPane*（前向声明成员的完整类型）
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"    // ⚠️ 不是死 include：params() 来自基类 WorkbenchPage，返回 ParamTabs*
#include "ui/widgets/ColorPickerDialog.h"
                                     //    （M5 教训：grep 判死 include 必错，只有编译是判据）
// ⚠️ `<QSplitter>` / `<QTimer>` 不是死 include：前向声明成员的完整类型在这里用到，只是类型名不出现在正文。

#include <QAbstractSpinBox>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QTimer>
#include <QSpinBox>
#include <QTransform>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>

namespace {

constexpr const char *kModule = "hwsim";

// 素材根 = <exe>/data/hwsim（分发素材与用户数据同在 data 树里，靠目录名分开；presets/user 是「另存为…」写的）。
// ⚠️ 路径解析已搬到 features/hwsim/HwSimPaths.{h,cpp}（hwsim::，有 hwsimpathgate 门禁）。
QString assetRoot()
{
    return AppConfig::moduleDataDir(QString::fromUtf8(kModule));
}

// 参数预设 = 参考软件的 18 行纯文本，顺序**不能改**（两边的预设可互相直接用）。
// ⚠️ 字段序表与解析/序列化/列表装配已搬到 features/hwsim/HwSimPreset.{h,cpp}（有 hwsimprestgate 门禁）。

constexpr int kDefFontSize = 100;
constexpr int kDefLineGap = 50;
constexpr int kDefWordSpacing = 0;
constexpr int kDefMarginUp = 200;
constexpr int kDefMarginDown = 500;
constexpr int kDefMarginLeft = 250;
constexpr int kDefMarginRight = 20;
// 边距 UI 单位毫米；像素换算比例取纸张资产的 20 px/mm（A4 = 210×297 mm = 4200×5940 px）。
// ini 与 18 行预设仍存像素（参考软件契约 + 老配置不动），换算只发生在界面两端（见 binder 边距四键）。
constexpr double kPxPerMm = 20.0;
// 段落缩进出厂默认 0（= 参考软件行为，不加缩进）——保证老用户的输出逐字节不变。
constexpr int kDefParagraphIndent = 0;
constexpr int kDefPerturbX = 4;
constexpr int kDefPerturbY = 4;
constexpr double kDefPerturbTheta = 0.05;
// 笔迹深浅出厂 10%（2026-11-13 用户要求；⚠️ HwSim.h 引擎默认仍是 0 —— 直接调引擎的调用方
// 与旧版逐字节兼容的口径不动，只改界面出厂值）。
constexpr int kDefInkJitter = 10;
constexpr const char *kDefFontFile = "华阳手写体.ttf";
constexpr const char *kDefBgFile = "A4本子.jpg";

// 参数改动后自动重绘的防抖间隔
constexpr int kAutoPreviewMs = 500;

// 「填入示例」的示例文字（空行分段）
const QString kSampleText = QStringLiteral(
    "今天翻开笔记本，随手写下一些想法。\n\n"
    "有些字写得轻快，有些字却匆匆带过。看着这些不太工整的笔画，反而让人觉得亲切。\n\n"
    "不一定每一行都得整齐划一，写得自然一点，留住纸面上真实的温度。");

// ⚠️ 名字用 QT_TRANSLATE_NOOP 而非 tr()（tr 要求字面量参数）；取值用 QCoreApplication::translate，lupdate 能扫到。
struct InkPreset
{
    const char *name;
    int r, g, b;
};

const InkPreset kInkPresets[] = {
    {QT_TRANSLATE_NOOP("HwSimPage", "纯黑"),   0,   0,   0},
    {QT_TRANSLATE_NOOP("HwSimPage", "蓝黑"),  27,  42,  82},
    {QT_TRANSLATE_NOOP("HwSimPage", "蓝色"),  31,  78, 156},
    {QT_TRANSLATE_NOOP("HwSimPage", "深灰"),  60,  60,  60},
    {QT_TRANSLATE_NOOP("HwSimPage", "墨绿"),  30,  91,  58},
    {QT_TRANSLATE_NOOP("HwSimPage", "棕色"),  90,  58,  34},
    {QT_TRANSLATE_NOOP("HwSimPage", "红色"), 178,  34,  34},
};
constexpr int kInkPresetCount = int(sizeof(kInkPresets) / sizeof(kInkPresets[0]));

// 末项「自定义…」的 userData 是无效 QColor —— 用「有效/无效」区分常见墨色与自定义（表里加减颜色不用改判断）。
constexpr const char *kInkCustomLabel = QT_TRANSLATE_NOOP("HwSimPage", "自定义…");

// 本页两个 Tab 的卡片宽度下限（每张卡都按它设 setPageCardMinWidth）。
// ⚠️ 卡内布局按最窄情况算：卡宽 148 → 内容区 122，每行「标签+4+控件」必须 ≤122 否则被边框静默裁掉；改布局前把窗口缩到最小量一遍。
constexpr int kHwSimCardMin = 148;

// 窄卡（内容区 122）里的下拉框：保留 hugContents 的「弹层按最长条目定宽」，控件本身可压缩。
// hugContents 的 Fixed 策略会顶出卡片右边界；setMinimumWidth 顶掉 minimumSizeHint，窄卡缩到 minW、拉宽跟着变宽。
void makeComboCompact(QComboBox *combo, int minW)
{
    ParamCard::hugContents(combo);
    combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    combo->setMinimumWidth(minW);
}

} // namespace


HwSimPage::HwSimPage(QWidget *parent)
    : WorkbenchPage(HwSimPage::tr("手写模拟"), parent)
{
    setShellModule(binder_.module());

    buildParamPages();
    buildActions();
    buildWorkArea();
    wireSignals();

    renderJob_.setOnFinished([this] { onRenderFinished(); });

    binder_.captureDefaults();
    loadSettings();

    refreshAssetCombos();
    refreshPresets();

    refreshFontFromPath();
    refreshBackgroundFromPath();
    syncBackgroundPreview();
    updateDerivedHints();
}

HwSimPage::~HwSimPage()
{
    // 先摘掉完成回调（别让后台任务收尾时打到正在析构的界面），再等后台任务结束。
    renderJob_.setOnFinished(nullptr);
    renderJob_.waitForFinished();
}


void HwSimPage::buildParamPages()
{
    // 数字框统一走 ParamCard::makeSpin / hugSpin（范围 + 初值 + 提示 + 按上限位数贴合宽度），别写死宽度：

    // ⚠️ 每个 Tab 都按 3 列算宽（setPageCardSlots(3)，同形状拼图口径）：两 Tab 卡片逐像素等宽，切页不跳。
    // ⚠️ 必须显式 setPageCardMinWidth：ParamTabs 默认按 kMinWidth(176) 夹卡宽会顶出右侧操作区。
    addParamPage(HwSimPage::tr("字体与排版"));
    params()->setPageCardMinWidth(kHwSimCardMin);
    params()->setPageCardSlots(3);
    {
        auto *card = params()->addCard(HwSimPage::tr("字体与墨色"), kHwSimCardMin);

        fontCombo_ = new QComboBox;
        fontCombo_->setAccessibleName(HwSimPage::tr("内置字体"));
        fontCombo_->setToolTip(HwSimPage::tr("换自己的字体，选「选择字体…」"));
        makeComboCompact(fontCombo_, 60);
        card->addRow(HwSimPage::tr("内置"), fontCombo_);

        fontSize_ = ParamCard::makeSpin(1, 2000, kDefFontSize,
                             HwSimPage::tr("字的基础大小（像素）；行距 = 字竖直间距 + 本值"));
        fontSizeSigma_ = ParamCard::makeSpin(0, 200, 0,
                                  HwSimPage::tr("每个字的字号随机浮动幅度（0 = 大小完全一致）"));
        card->addPairRowContent(HwSimPage::tr("字号"), fontSize_,
                                HwSimPage::tr("波动"), fontSizeSigma_);
        card->alignPairColumns();

        // 「字体颜色」行：常见手写墨色下拉 + 当前颜色色块（原 R/G/B 三框）；末尾「自定义…」/点色块弹取色器。
        // ⚠️ 下拉不参与 binder_.bind()：真参数是 red/green/blue 三键（预设格式要与参考软件互通），取值/回填在 paramsFromUi()/syncInkCombo()。
        inkCombo_ = new QComboBox;
        inkCombo_->setAccessibleName(HwSimPage::tr("字体颜色"));
        inkCombo_->setToolTip(HwSimPage::tr("精确取色选「自定义…」，或点右边色块"));
        for (int i = 0; i < kInkPresetCount; ++i) {
            const InkPreset &ip = kInkPresets[i];
            inkCombo_->addItem(QCoreApplication::translate("HwSimPage", ip.name),
                               QVariant::fromValue(QColor(ip.r, ip.g, ip.b)));
        }
        inkCombo_->addItem(QCoreApplication::translate("HwSimPage", kInkCustomLabel),
                           QVariant::fromValue(QColor()));
        // 窄卡里标签+色块已占 80，下拉只剩 42 连 2 字墨色名都显示不全 ⇒ 标签用「墨色」；无障碍名仍是「字体颜色」（自动化契约）。
        makeComboCompact(inkCombo_, 64);

        // 色块做成**纯图标按钮**（Theme::iconButton），图标就是当前颜色，点它开取色器。
        // ⚠️ 绝不能 setText —— setFixedSize(24,24) 会把文字裁成一条缝。
        inkBtn_ = Theme::iconButton(QStringLiteral("image"),
                                    HwSimPage::tr("当前字体颜色；点击打开取色器"),
                                    24);
        inkBtn_->setAccessibleName(HwSimPage::tr("字体颜色色块"));
        card->addInlineRow({new QLabel(HwSimPage::tr("墨色")), inkCombo_, inkBtn_});
    }
    {
        auto *card = params()->addCard(HwSimPage::tr("纸张与页边距"), kHwSimCardMin);

        bgCombo_ = new QComboBox;
        // ⚠️ 无障碍名保持「内置底图」不变 —— 自动化脚本的定位契约（标签可缩，契约名不动）。
        bgCombo_->setAccessibleName(HwSimPage::tr("内置底图"));
        bgCombo_->setToolTip(HwSimPage::tr("用自己的图，选「选择底图…」"));
        makeComboCompact(bgCombo_, 60);
        card->addRow(HwSimPage::tr("纸张"), bgCombo_);

        // 「纸张方向」：竖版（默认）/ 横版（底图顺时针转 90°，见 paperImage()）。本项目扩展参数，
        // 不进 18 行预设只落 ini。⚠️ 可见文字与「字距与排版」卡的横/竖单选同文 ——
        // 无障碍名加「纸张」前缀防 UIA 撞名（项目约定：标签可缩，契约名唯一）。
        paperPortrait_ = new QRadioButton(HwSimPage::tr("竖版"));
        paperPortrait_->setChecked(true);
        paperPortrait_->setAccessibleName(HwSimPage::tr("纸张竖版"));
        paperPortrait_->setToolTip(HwSimPage::tr("纸张竖放（默认）"));
        paperLandscape_ = new QRadioButton(HwSimPage::tr("横版"));
        paperLandscape_->setAccessibleName(HwSimPage::tr("纸张横版"));
        paperLandscape_->setToolTip(HwSimPage::tr("纸张横放，底图顺时针转 90°"));
        paperGroup_ = new QButtonGroup(this);
        paperGroup_->addButton(paperPortrait_, 0);
        paperGroup_->addButton(paperLandscape_, 1);
        card->addInlineRow({new QLabel(HwSimPage::tr("纸张方向")), paperPortrait_, paperLandscape_});

        // 边距四框：UI 单位毫米（两位小数 —— 0.01 mm = 0.2 px，像素值来回换算不丢精度）。
        // ⚠️ 去上下箭头 + 后缀「 mm」：带箭头再带后缀一行装不下（1100 窗宽卡内容区 ~285 的行预算）。
        const auto makeMarginSpin = [](int defPx, const QString &tip) {
            auto *spin = new QDoubleSpinBox;
            spin->setRange(-250.0, 1000.0);   // = 旧像素范围 -5000..20000 ÷ 20
            spin->setDecimals(2);
            spin->setSuffix(QStringLiteral(" mm"));
            spin->setValue(defPx / kPxPerMm);
            spin->setToolTip(tip);
            spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
            ParamCard::hugSpinBare(spin);
            return spin;
        };
        marginUp_ = makeMarginSpin(kDefMarginUp,
                        HwSimPage::tr("首行上方的留白（毫米），可为负；竖版时是首列上方的留白"));
        marginDown_ = makeMarginSpin(kDefMarginDown,
                          HwSimPage::tr("末行下方的留白（毫米），可为负；竖版时是末列下方的留白"));
        marginLeft_ = makeMarginSpin(kDefMarginLeft,
                          HwSimPage::tr("每行左侧留白（毫米），可为负；竖版时是文字块左侧留白"));
        marginRight_ = makeMarginSpin(kDefMarginRight,
                           HwSimPage::tr("每行右侧留白（毫米），可为负；"
                                          "实际右边距还要减去 2 倍字水平间距（与参考软件一致）"));

        // 边距行中缝的「联动」开关：勾选后两边保持相等（点开先把 下=上 / 右=左 对齐，之后改任一边
        // 另一边跟着走，见 wireSignals）。miniTool 属性给勾选态 accent 边框（同「移动」开关的选中观感）。
        const auto makeLink = [](const QString &accName, const QString &tip) {
            auto *btn = Theme::iconButton(QStringLiteral("link"), tip, 22, 14);
            btn->setProperty("miniTool", true);
            btn->setCheckable(true);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setAccessibleName(accName);
            return btn;
        };
        linkUpDown_ = makeLink(HwSimPage::tr("上下边距联动"),
                               HwSimPage::tr("点开后上下边距保持相等（下 = 上）；再点解除"));
        linkLeftRight_ = makeLink(HwSimPage::tr("左右边距联动"),
                                  HwSimPage::tr("点开后左右边距保持相等（右 = 左）；再点解除"));

        // 每行：组 A 贴卡片左缘、组 B 贴卡片右缘，中缝放联动开关（两侧等宽 stretch ⇒ 开关恒居中）。
        // 3 字标签 + 数字框 ~120（1100 窗宽卡内容区 ~285），两侧组对称放得下。
        const auto marginRow = [card](const QString &a, QDoubleSpinBox *sa, QPushButton *link,
                                      const QString &b, QDoubleSpinBox *sb) {
            auto *row = card->addRowLayout(4);
            row->addWidget(new QLabel(a));
            row->addWidget(sa);
            row->addStretch(1);
            row->addWidget(link);
            row->addStretch(1);
            row->addWidget(new QLabel(b));
            row->addWidget(sb);
        };
        marginRow(HwSimPage::tr("上边距"), marginUp_, linkUpDown_,
                  HwSimPage::tr("下边距"), marginDown_);
        marginRow(HwSimPage::tr("左边距"), marginLeft_, linkLeftRight_,
                  HwSimPage::tr("右边距"), marginRight_);
    }
    {
        // 「字距与行距」+「排版」合并为一张卡（2026-11-13 每个 Tab 三等分，4 卡并 3 卡）。
        // ⚠️ 卡高上限 4 参数行：字距对 / 行距对 / 排版+方向行 / 缩进行；
        //     原来两条分割线让位（挤行靠行距分组），所有控件先创建、后统一摆行。
        auto *card = params()->addCard(HwSimPage::tr("字距与排版"), kHwSimCardMin);

        // 两列严格 50/50 等分（2026-11-13 用户要求）：卡内容区 ~296、半栏 ~148 ≥「字距+数字框」~96
        // （旧 226 宽卡 97/98 的挤行问题已不存在）→ 用 addPairRow，两行两列天然对齐，不再要 alignPairColumns。
        wordSpacing_ = ParamCard::makeSpin(-500, 2000, kDefWordSpacing,
                                HwSimPage::tr("相邻两字之间额外留出的空隙（像素）"));
        wordSpacingSigma_ = ParamCard::makeSpin(0, 200, 0,
                                     HwSimPage::tr("字距随机浮动幅度（0 = 字距完全一致）"));
        card->addPairRow(HwSimPage::tr("字距"), wordSpacing_,
                         HwSimPage::tr("字距波动"), wordSpacingSigma_);

        lineGap_ = ParamCard::makeSpin(0, 2000, kDefLineGap,
                            HwSimPage::tr("两行之间的空隙；实际行距 = 本值 + 字号"));
        lineGapSigma_ = ParamCard::makeSpin(0, 200, 0,
                                 HwSimPage::tr("每行上下随机浮动幅度（0 = 行绝对水平）"));
        card->addPairRow(HwSimPage::tr("行距"), lineGap_,
                         HwSimPage::tr("行距波动"), lineGapSigma_);

        gridLayout_ = new QCheckBox(HwSimPage::tr("按格子排版"));
        gridLayout_->setToolTip(HwSimPage::tr("勾选后每个字占固定格子，适合作文格纸"));

        layoutGroup_ = new QButtonGroup(this);
        layoutHorizontal_ = new QRadioButton(HwSimPage::tr("横版"));
        layoutVertical_ = new QRadioButton(HwSimPage::tr("竖版"));
        layoutHorizontal_->setChecked(true);
        layoutGroup_->addButton(layoutHorizontal_, int(hwsim::TextLayout::Horizontal));
        layoutGroup_->addButton(layoutVertical_, int(hwsim::TextLayout::VerticalRight));

        // 「方向」只在竖版下有意义 —— 横版时禁用（横/竖单选是模式切换出口，不禁用）；具体含义放进 tooltip。
        directionLabel_ = new QLabel(HwSimPage::tr("方向"));
        directionLeft_ = new QRadioButton(HwSimPage::tr("左侧"));
        directionRight_ = new QRadioButton(HwSimPage::tr("右侧"));
        directionRight_->setChecked(true);
        directionLeft_->setToolTip(HwSimPage::tr("第一列贴左边距，列从左往右排"));
        directionRight_->setToolTip(HwSimPage::tr("第一列贴右边距，列从右往左排"));
        directionGroup_ = new QButtonGroup(this);
        directionGroup_->addButton(directionLeft_, int(hwsim::TextLayout::VerticalLeft));
        directionGroup_->addButton(directionRight_, int(hwsim::TextLayout::VerticalRight));

        // 可见标签恢复全名「段落缩进」（2026-11-13 用户要求；原先 2 字「缩进」是 226 宽卡挤行年代的妥协），
        // 无障碍名同为「段落缩进」（契约名不变）。
        paragraphIndent_ = ParamCard::makeSpin(
            0, 5000, kDefParagraphIndent,
            HwSimPage::tr("每段第一行向右缩进的像素（0 = 不缩进）；竖版时是每段首列向下缩进。\n"
                          "中文习惯缩进 2 个字 ≈ 2 × 字号。"));

        // 「排版 | 方向」两列严格等分 + 中缝竖分割线（2026-11-13 用户要求）；「格子排版 | 缩进」
        // 两列等分（无分割线）。半栏 ~145：左半「排版+横+竖」~123、右半「方向+左+右」~115、
        // 「按格子排版」81、「缩进+数字框」93，都放得下。
        const auto dirRow = card->addSplitHalfRow(true);
        dirRow.first->addWidget(new QLabel(HwSimPage::tr("排版")));
        dirRow.first->addWidget(layoutHorizontal_);
        dirRow.first->addWidget(layoutVertical_);
        dirRow.first->addStretch(1);
        dirRow.second->addWidget(directionLabel_);
        dirRow.second->addWidget(directionLeft_);
        dirRow.second->addWidget(directionRight_);
        dirRow.second->addStretch(1);

        const auto gridRow = card->addSplitHalfRow(false);
        gridRow.first->addWidget(gridLayout_);
        gridRow.first->addStretch(1);
        gridRow.second->addWidget(new QLabel(HwSimPage::tr("段落缩进")));
        gridRow.second->addWidget(paragraphIndent_);
        gridRow.second->addStretch(1);
        refreshDirectionEnabled();
    }

    // 与 Tab 1 逐像素等宽、切页不跳动；同样按 3 列算宽（三等分），下限仍是 148（见 kHwSimCardMin）。
    addParamPage(HwSimPage::tr("笔迹与预设"));
    params()->setPageCardMinWidth(kHwSimCardMin);
    params()->setPageCardSlots(3);
    {
        // 「笔画抖动」+「墨迹随机」合并为一张卡（2026-11-13 用户要求）：位移对 / 旋转种子对 / 深浅滑杆 3 行，
        // 前两行沿用「字距与排版」卡的两列严格等分口径（半栏 ~145：种子行 ~128 放得下）。
        // ⚠️ Tab 2 仍是 slots(3)（与 Tab 1 逐像素等宽、切页不跳）；合并后本 Tab 2 张卡，第三格留空。
        // 卡名「笔迹随机」不与行标签同文（行：水平位移/竖直位移/旋转/种子/笔迹深浅）。
        auto *card = params()->addCard(HwSimPage::tr("笔迹随机"), kHwSimCardMin);

        perturbX_ = ParamCard::makeSpin(0, 200, kDefPerturbX,
                             HwSimPage::tr("每根笔画左右随机偏移的幅度（像素）；0 = 不偏移"));
        perturbY_ = ParamCard::makeSpin(0, 200, kDefPerturbY,
                             HwSimPage::tr("每根笔画上下随机偏移的幅度（像素）；0 = 不偏移"));
        card->addPairRow(HwSimPage::tr("水平位移"), perturbX_,
                         HwSimPage::tr("竖直位移"), perturbY_);

        perturbTheta_ = new QDoubleSpinBox;
        // 上限 0.79 rad ≈ 45°：旋转幅度的合理极值（出厂预设 0.05 ≈ 3°；原 3.14 = 半圈，字已不成形）。
        // ⚠️ 旧用户预设里 >0.79 的值载入时会被夹到上限 —— 用户要求加合适上限的取舍。
        perturbTheta_->setRange(0.0, 0.79);
        perturbTheta_->setSingleStep(0.01);
        perturbTheta_->setDecimals(2);
        perturbTheta_->setValue(kDefPerturbTheta);
        perturbTheta_->setToolTip(HwSimPage::tr("笔画随机旋转幅度（弧度，0.05 ≈ 3°，上限 45°）"));
        ParamCard::hugSpin(perturbTheta_);

        // 种子（0～2000000000）：hugSpin 按最长值给宽，再用 setMinimumWidth 放开下限与「旋转」挤进一行。
        // ⚠️ 上下箭头去掉（种子填一次就不再动）；⚠️ 下限只能到 64：最小窗口下第二列只剩 67，沿用 70 会顶破卡片。
        seed_ = new QSpinBox;
        seed_->setRange(0, 2000000000);
        seed_->setValue(0);
        seed_->setToolTip(HwSimPage::tr("0=每次随机；非 0 固定随机种子"));
        seed_->setButtonSymbols(QAbstractSpinBox::NoButtons);
        ParamCard::hugSpin(seed_);
        seed_->setMinimumWidth(64);

        card->addPairRow(HwSimPage::tr("笔迹旋转"), perturbTheta_,
                         HwSimPage::tr("种子"), seed_);

        const auto jitter = card->addSlider(
            HwSimPage::tr("笔迹深浅"), 0, 100, kDefInkJitter, [this](int v) {
                if (inkJitterValue_)
                    inkJitterValue_->setText(QString::number(v) + QStringLiteral("%"));
            });
        inkJitter_ = jitter.slider;
        inkJitterValue_ = jitter.valueLabel;
        inkJitter_->setAccessibleName(HwSimPage::tr("笔迹深浅随机变化"));
        inkJitterValue_->setAccessibleName(HwSimPage::tr("笔迹深浅数值"));
        inkJitter_->setToolTip(HwSimPage::tr("每根笔画墨色深浅随机浮动的幅度；0 = 深浅完全一致，数值越大落笔轻重越明显"));
        inkJitterValue_->setFixedWidth(
            QFontMetrics(inkJitterValue_->font()).horizontalAdvance(QStringLiteral("100%")) + 2);
        inkJitterValue_->setText(QString::number(kDefInkJitter) + QStringLiteral("%"));
    }
    {
        auto *card = params()->addCard(HwSimPage::tr("预设与输出"), kHwSimCardMin);

        preset_ = new QComboBox;
        // ⚠️ 不能叫「参数预设」——那是 Tab 的标题，UIA 会先命中 Tab
        preset_->setAccessibleName(HwSimPage::tr("预设列表"));
        preset_->setToolTip(HwSimPage::tr("选中即套用整套参数"));
        // 预设名很长，窄卡里必须允许压缩，否则 minimumSizeHint 撑破卡片（弹层仍按最长条目定宽，展开不裁字）。
        preset_->setMinimumWidth(60);
        card->addWidget(preset_);

        auto *saveBtn = Theme::glyphButton(QStringLiteral("save"), HwSimPage::tr("另存为…"));
        saveBtn->setAccessibleName(HwSimPage::tr("另存为预设"));
        saveBtn->setToolTip(HwSimPage::tr("保存当前参数为预设"));

        auto *delBtn = Theme::glyphButton(QStringLiteral("remove"), HwSimPage::tr("删除"));
        delBtn->setAccessibleName(HwSimPage::tr("删除预设"));
        delBtn->setToolTip(HwSimPage::tr("删除选中的预设；出厂预设不可删"));

        card->addEvenRow({saveBtn, delBtn}, 5);

        connect(saveBtn, &QPushButton::clicked, this, &HwSimPage::onPresetSave);
        connect(delBtn, &QPushButton::clicked, this, &HwSimPage::onPresetDelete);
    }
    binder_.bindValue("red",
                      [this] { return inkColor_.red(); },
                      [this](const QVariant &v) {
                          setInkColor(QColor(qBound(0, v.toInt(), 255), inkColor_.green(),
                                             inkColor_.blue()));
                      });
    binder_.bindValue("green",
                      [this] { return inkColor_.green(); },
                      [this](const QVariant &v) {
                          setInkColor(QColor(inkColor_.red(), qBound(0, v.toInt(), 255),
                                             inkColor_.blue()));
                      });
    binder_.bindValue("blue",
                      [this] { return inkColor_.blue(); },
                      [this](const QVariant &v) {
                          setInkColor(QColor(inkColor_.red(), inkColor_.green(),
                                             qBound(0, v.toInt(), 255)));
                      });
    binder_.bind("fontSize", fontSize_);
    binder_.bind("fontSizeSigma", fontSizeSigma_);
    binder_.bind("lineGap", lineGap_);
    binder_.bind("lineGapSigma", lineGapSigma_);
    binder_.bind("wordSpacing", wordSpacing_);
    binder_.bind("wordSpacingSigma", wordSpacingSigma_);
    // 边距四键：ini/预设存像素（18 行契约 + 老配置），界面显示毫米 —— 换算在 getter/setter 两端。
    binder_.bindValue("marginUp",
                      [this] { return qRound(marginUp_->value() * kPxPerMm); },
                      [this](const QVariant &v) { marginUp_->setValue(v.toDouble() / kPxPerMm); });
    binder_.bindValue("marginDown",
                      [this] { return qRound(marginDown_->value() * kPxPerMm); },
                      [this](const QVariant &v) { marginDown_->setValue(v.toDouble() / kPxPerMm); });
    binder_.bindValue("marginLeft",
                      [this] { return qRound(marginLeft_->value() * kPxPerMm); },
                      [this](const QVariant &v) { marginLeft_->setValue(v.toDouble() / kPxPerMm); });
    binder_.bindValue("marginRight",
                      [this] { return qRound(marginRight_->value() * kPxPerMm); },
                      [this](const QVariant &v) { marginRight_->setValue(v.toDouble() / kPxPerMm); });
    binder_.bind("paragraphIndent", paragraphIndent_);
    binder_.bind("perturbX", perturbX_);
    binder_.bind("perturbY", perturbY_);
    binder_.bind("perturbTheta", perturbTheta_);
    binder_.bind("inkJitter", inkJitter_);
    binder_.bind("gridLayout", gridLayout_);
    // 排版方向存成 int（hwsim::TextLayout）：0 横版 / 1 竖版右起 / 2 竖版左起。
    // ⚠️ 不进 18 行预设（参考软件格式，加了就对不上）只落 ini；读预设时用当前值补齐（同 gridLayout/seed/outDir）。
    binder_.bindValue("layout",
                      [this] { return int(layoutMode()); },
                      [this](const QVariant &v) { setLayoutMode(hwsim::TextLayout(v.toInt())); });
    // 纸张方向存成 int：0 竖版 / 1 横版。⚠️ 不进 18 行预设（参考软件格式，加了就对不上）只落 ini；
    // 读预设时用当前值补齐（同 layout/gridLayout，见 loadPresetFile）。
    binder_.bindValue("paperOrientation",
                      [this] { return paperLandscape() ? 1 : 0; },
                      [this](const QVariant &v) { setPaperLandscape(v.toInt() != 0); });
    binder_.bind("seed", seed_);

    // 路径类：不进 defaults_，「参数重置」不动它们；出厂默认指向内置素材（用户没选过文件时用）。
    binder_.bindPath("fontPath", hwsim::hwsimAssetPath(assetRoot(), hwsim::kFontsSub, QString::fromUtf8(kDefFontFile)));
    binder_.bindPath("bgPath", hwsim::hwsimAssetPath(assetRoot(), hwsim::kBackgroundsSub, QString::fromUtf8(kDefBgFile)));
    binder_.bindPath("outDir");
}


void HwSimPage::buildActions()
{
    runBtn_ = addAction(HwSimPage::tr("生成预览"), QStringLiteral("run"),
                        HwSimPage::tr("按当前参数把右侧文字渲染到纸张上（每次结果都不一样）"),
                        /*accent=*/true);

    // 「保存结果」取代原「导出 + 打开」两钮（2026-11-13 用户要求）：整行单钮，弹目录选择框，
    // 把预览结果（可能多页）按序号命名落盘，见 onSaveResults。
    saveResultBtn_ = addAction(HwSimPage::tr("保存结果"), QStringLiteral("save"),
                               HwSimPage::tr("把预览结果保存到指定目录；多页自动按序号命名"));

    addResetAction(HwSimPage::tr("把本模块的全部参数恢复为软件初始值。\n"
                                 "字体、纸张底图与输出目录会保留。"));

    params()->selectFirst();   // 建页过程中当前页会跟到最后一次 addPage，必须复位到第一个分区
}


void HwSimPage::buildWorkArea()
{
    // 纵向滑动多页预览（参考 ommcmm 手写文字生成器）：所有页上下堆叠，滚轮/滚动条滑过全部页，
    // 不再有「页码下拉框」翻页。页序号由 PageStackView 在每页上方小字画出。
    pageView_ = new PageStackView;
    auto *pane = makeCanvasPane(HwSimPage::tr("预览"), pageView_);
    pane->setZoomControlsVisible(false);

    hintLabel_ = new QLabel;
    hintLabel_->setObjectName(QStringLiteral("Hint"));
    hintLabel_->setWordWrap(true);
    hintLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto *left = new QWidget;
    auto *leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 0, 0);
    leftBox->setSpacing(6);
    leftBox->addWidget(pane, 1);
    leftBox->addWidget(hintLabel_);

    // 标题与左栏「预览」表头同一套样式（#PanelTitle）：从前用 #Hint，两栏标题深浅/字重不一致（用户报过）。
    auto *title = new QLabel(HwSimPage::tr("文字内容"));
    title->setObjectName(QStringLiteral("PanelTitle"));
    // 行高钉到 Theme::kHeadButtonHeight（= 24，与画布窗格标题行同高）：不钉住标题比左边矮一截、
    // 画布与输入框顶边错位；两处钉成同值后两个标题对齐、顶边同线。
    title->setFixedHeight(Theme::kHeadButtonHeight);

    countLabel_ = new QLabel;
    countLabel_->setObjectName(QStringLiteral("Hint"));

    auto *headRow = new QHBoxLayout;
    headRow->setContentsMargins(0, 0, 0, 0);
    headRow->addWidget(title);
    headRow->addStretch(1);

    // 标题行右端三个按键：填入示例 / 导入 TXT / DOCX / 清空（基础 QSS = 24 高，与标题行同高；
    // 基础按钮样式就是截图里的圆角胶囊，不再加属性）。
    const auto headBtn = [](const QString &text, const QString &tip) {
        auto *btn = new QPushButton(text);
        btn->setToolTip(tip);
        btn->setAccessibleName(text);
        btn->setCursor(Qt::PointingHandCursor);
        return btn;
    };
    sampleBtn_ = headBtn(HwSimPage::tr("填入示例"),
                         HwSimPage::tr("填入一段示例文字，直接点「生成预览」看效果"));
    importBtn_ = headBtn(HwSimPage::tr("导入 TXT / DOCX"),
                         HwSimPage::tr("从 .txt 或 .docx 文件导入要手写的文字"));
    clearBtn_ = headBtn(HwSimPage::tr("清空"),
                        HwSimPage::tr("清空文字内容"));
    headRow->addWidget(sampleBtn_);
    headRow->addWidget(importBtn_);
    headRow->addWidget(clearBtn_);

    text_ = new QPlainTextEdit;
    // ⚠️ 右侧标题标签的文字也叫「文字内容」，若这里同名，UIA 会先命中那个不可聚焦的标签
    text_->setAccessibleName(HwSimPage::tr("文字输入框"));
    text_->setPlaceholderText(HwSimPage::tr("在这里输入或粘贴要手写的内容……\n\n"
                                             "换行 = 换一行；点右侧「生成预览」出图，每次笔迹都不同。"));
    text_->setLineWrapMode(QPlainTextEdit::WidgetWidth);

    // 字数统计挂在本区**底部**（右对齐），标题行只留三个按键
    auto *countRow = new QHBoxLayout;
    countRow->setContentsMargins(0, 0, 0, 0);
    countRow->addStretch(1);
    countRow->addWidget(countLabel_);

    auto *right = new QWidget;
    auto *rightBox = new QVBoxLayout(right);
    rightBox->setContentsMargins(0, 0, 0, 0);
    // 与画布窗格共用同一个间距（Theme::kPaneSpacing，见 Theme.h）：表头 → 内容 的间距
    rightBox->setSpacing(Theme::kPaneSpacing);
    rightBox->addLayout(headRow);
    rightBox->addWidget(text_, 1);
    rightBox->addLayout(countRow);

    workArea()->addWidget(makeSplitter({left, right}, {3, 2}, {760, 380}, QStringLiteral("workspace")), 1);
}

void HwSimPage::wireSignals()
{
    // 渲染期间冻结三个动作；本模块没有进度条，也没有左侧照片列表
    setBatchTargets(nullptr, {runBtn_, saveResultBtn_, resetAction()});

    connect(runBtn_, &QPushButton::clicked, this, &HwSimPage::onRender);
    connect(saveResultBtn_, &QPushButton::clicked, this, &HwSimPage::onSaveResults);
    // 文字标题行：填示例 / 导入 / 清空。文字只改输入框，不自动重排（交给「生成预览」，见 textChanged 注）
    connect(sampleBtn_, &QPushButton::clicked, this,
            [this] { text_->setPlainText(kSampleText); });
    connect(importBtn_, &QPushButton::clicked, this, &HwSimPage::onImportText);
    connect(clearBtn_, &QPushButton::clicked, this, [this] { text_->clear(); });
    connect(inkBtn_, &QPushButton::clicked, this, &HwSimPage::onPickInkColor);
    connect(fontCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::onFontComboChanged);
    connect(bgCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::onBgComboChanged);
    connect(preset_, &QComboBox::currentIndexChanged, this, &HwSimPage::onPresetChanged);
    // 拖到画布空态 / 页面任意处 → 第一张当纸张底图：filesDropped → loadInitialFiles
    // 的接线在基类（WorkbenchPage 构造函数）里，这里覆盖了虚函数就自动走自己的语义。

    // 防抖自动预览：参数改动后重画（只在已经出过图之后，避免一进页面就狂算）
    setupParamDebounce(kAutoPreviewMs);
    setupParamSaving();   // 落盘：统一 300ms 防抖 + 退出兜底（不再每个控件立刻写 ini）
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        if (!hasRendered_ || text_->toPlainText().trimmed().isEmpty())
            return;
        onRender();
    });

    const auto schedule = [this] {
        if (binder_.isLoading())
            return;
        updateDerivedHints();
        touchParams();
    };

    for (QSpinBox *s : {fontSize_, fontSizeSigma_, lineGap_, lineGapSigma_, wordSpacing_,
                        wordSpacingSigma_, paragraphIndent_, perturbX_, perturbY_, seed_})
        connect(s, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
    // 边距四框与「旋转」都是小数框（边距 UI 单位毫米），同一循环接线
    for (QDoubleSpinBox *s : {marginUp_, marginDown_, marginLeft_, marginRight_, perturbTheta_})
        connect(s, &QDoubleSpinBox::valueChanged, this, [schedule](double) { schedule(); });
    connect(inkJitter_, &QSlider::valueChanged, this, [schedule](int) { schedule(); });
    connect(gridLayout_, &QCheckBox::toggled, this, [schedule](bool) { schedule(); });
    connect(inkCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::onInkComboChanged);

    // 「排版」卡：横/竖切换要顺带刷新「方向」那一行的可用性；方向本身只改参数。
    // ⚠️ 一组单选里「取消选中」和「选中」都会发 toggled，只认 checked == true 的那次。
    connect(layoutGroup_, &QButtonGroup::buttonToggled, this,
            [this, schedule](QAbstractButton *, bool checked) {
                if (!checked)
                    return;
                refreshDirectionEnabled();
                schedule();
            });
    connect(directionGroup_, &QButtonGroup::buttonToggled, this,
            [schedule](QAbstractButton *, bool checked) {
                if (checked)
                    schedule();
            });

    // 边距「联动」开关：点开先把 下=上 / 右=左 对齐（值相同不发 valueChanged），之后双向同步。
    // ⚠️ 加载期（读 ini/重置/套预设）不动作 —— 预设与出厂默认里两边允许不相等，要逐键落位。
    connect(linkUpDown_, &QPushButton::toggled, this, [this](bool on) {
        if (on && !binder_.isLoading())
            marginDown_->setValue(marginUp_->value());
    });
    connect(linkLeftRight_, &QPushButton::toggled, this, [this](bool on) {
        if (on && !binder_.isLoading())
            marginRight_->setValue(marginLeft_->value());
    });
    // 双向同步：setValue 用 QSignalBlocker 防回环。被同步的那边 valueChanged 不发，
    // 防抖/提示由「用户正在改的那边」的 schedule 统一做，这里不重复。
    connect(marginUp_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!binder_.isLoading() && linkUpDown_->isChecked()) {
            QSignalBlocker b(marginDown_);
            marginDown_->setValue(v);
        }
    });
    connect(marginDown_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!binder_.isLoading() && linkUpDown_->isChecked()) {
            QSignalBlocker b(marginUp_);
            marginUp_->setValue(v);
        }
    });
    connect(marginLeft_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!binder_.isLoading() && linkLeftRight_->isChecked()) {
            QSignalBlocker b(marginRight_);
            marginRight_->setValue(v);
        }
    });
    connect(marginRight_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!binder_.isLoading() && linkLeftRight_->isChecked()) {
            QSignalBlocker b(marginLeft_);
            marginLeft_->setValue(v);
        }
    });

    // 纸张方向：换向 = 换纸 —— 画布立刻换成转好的底图（内部代次 +1、清旧预览），提示与防抖走统一 schedule。
    connect(paperGroup_, &QButtonGroup::buttonToggled, this,
            [this, schedule](QAbstractButton *, bool checked) {
                if (!checked)
                    return;
                if (!binder_.isLoading())
                    syncBackgroundPreview();
                schedule();
            });

    // 文字只更新字数与状态，不自动重排（整页重排代价不小，交给「生成预览」）
    requireReadyFor(runBtn_, [this] { return !text_->toPlainText().trimmed().isEmpty(); });
    connect(text_, &QPlainTextEdit::textChanged, this, [this] {
        const QString t = text_->toPlainText();
        int lines = 1;
        for (const QChar &c : t)
            if (c == QLatin1Char('\n'))
                ++lines;
        countLabel_->setText(HwSimPage::tr("%1 字 · %2 行").arg(t.size()).arg(lines));
        refreshActionState();
    });
}


hwsim::Params HwSimPage::paramsFromUi() const
{
    hwsim::Params p;
    p.fontSize = fontSize_->value();
    p.lineGap = lineGap_->value();
    p.wordSpacing = wordSpacing_->value();
    p.marginUp = qRound(marginUp_->value() * kPxPerMm);
    p.marginDown = qRound(marginDown_->value() * kPxPerMm);
    p.marginLeft = qRound(marginLeft_->value() * kPxPerMm);
    p.marginRight = qRound(marginRight_->value() * kPxPerMm);
    p.paragraphIndent = paragraphIndent_->value();
    p.fontSizeSigma = fontSizeSigma_->value();
    p.lineGapSigma = lineGapSigma_->value();
    p.wordSpacingSigma = wordSpacingSigma_->value();
    p.perturbXSigma = perturbX_->value();
    p.perturbYSigma = perturbY_->value();
    p.perturbThetaSigma = perturbTheta_->value();
    p.inkJitter = inkJitter_->value();
    p.ink = inkColor_;
    p.gridLayout = gridLayout_->isChecked();
    p.layout = layoutMode();
    p.seed = quint64(seed_->value());
    return p;
}

void HwSimPage::syncInkSwatch()
{
    if (!inkBtn_)
        return;
    const QColor c = inkColor_;

    // 按钮是纯图标按钮（Theme::iconButton，固定 24×24），图标就是当前颜色的 14×14 色块。
    // ⚠️ 绝不能 setText —— setFixedSize(24,24) 会把文字裁成一条缝；按 devicePixelRatioF() 出图，1.5× 屏幕描边不发虚。
    constexpr int kSide = 14;
    const qreal dpr = inkBtn_->devicePixelRatioF();
    QPixmap pm(qRound(kSide * dpr), qRound(kSide * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(c);
    QPainter p(&pm);
    p.setPen(QColor(0, 0, 0, 70));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(0.5, 0.5, kSide - 1.0, kSide - 1.0));
    p.end();

    inkBtn_->setIcon(QIcon(pm));
    inkBtn_->setIconSize(QSize(kSide, kSide));
    inkBtn_->setToolTip(HwSimPage::tr("当前字体颜色 %1；点击打开取色器").arg(c.name().toUpper()));
}

void HwSimPage::setInkColor(const QColor &c)
{
    if (!c.isValid())
        return;
    inkColor_ = c;
    syncInkSwatch();
    syncInkCombo();
}

// 反查语义（命中常见墨色 ⇒ 选中它；否则末项「自定义…」）见 hwsim::hwsimInkIndexFor（HwSimControls.cpp，有门禁）。
// ⚠️ 必须 QSignalBlocker：setCurrentIndex 发 currentIndexChanged，而 onInkComboChanged 对「自定义…」是弹调色板 —— 读设置会卡死在取色器。
void HwSimPage::syncInkCombo()
{
    if (!inkCombo_)
        return;
    QVector<QColor> choices;
    const int customIdx = inkCombo_->count() - 1;
    for (int i = 0; i < customIdx; ++i)
        choices.append(inkCombo_->itemData(i).value<QColor>());
    const int hit = hwsim::hwsimInkIndexFor(inkColor_, choices);

    QSignalBlocker block(inkCombo_);
    inkCombo_->setCurrentIndex(hit);
}


// 由两个单选组读出当前排版方向。⚠️ 只有「竖版」选中时「方向」才有意义，横版一律 Horizontal
hwsim::TextLayout HwSimPage::layoutMode() const
{
    return hwsim::hwsimLayoutMode(layoutVertical_ && layoutVertical_->isChecked(),
                                  directionLeft_ && directionLeft_->isChecked());
}

// 反填两个单选组（读 ini / 读预设都走它）。目标态规则见 hwsim::hwsimLayoutActionFor（有门禁）。
// ⚠️ 必须 QSignalBlocker：setChecked 发 toggled，而接线 lambda 会 saveSettings() —— 读设置期间回写会冲掉未加载完的值。
void HwSimPage::setLayoutMode(hwsim::TextLayout m)
{
    if (!layoutHorizontal_ || !layoutVertical_)
        return;
    const hwsim::HwSimLayoutAction want = hwsim::hwsimLayoutActionFor(
        m, directionLeft_ && directionLeft_->isChecked(), directionRight_ && directionRight_->isChecked());
    {
        QSignalBlocker b1(layoutHorizontal_);
        QSignalBlocker b2(layoutVertical_);
        QSignalBlocker b3(directionLeft_);
        QSignalBlocker b4(directionRight_);
        layoutVertical_->setChecked(want.verticalChecked);
        layoutHorizontal_->setChecked(want.horizontalChecked);
        if (want.setLeft)
            directionLeft_->setChecked(want.leftChecked);
        if (want.setRight)
            directionRight_->setChecked(want.rightChecked);
    }
    refreshDirectionEnabled();
}

// 横版时「方向」那一行整体禁用 —— 横版没有「第一列从哪一侧起」这回事。
// ⚠️ 禁用的只是方向行，横/竖两个单选永远可点（模式切换出口不能禁用）。
void HwSimPage::refreshDirectionEnabled()
{
    if (!directionLabel_)
        return;
    const bool vertical = layoutVertical_ && layoutVertical_->isChecked();
    directionLabel_->setEnabled(vertical);
    directionLeft_->setEnabled(vertical);
    directionRight_->setEnabled(vertical);
}


bool HwSimPage::paperLandscape() const
{
    return paperLandscape_ && paperLandscape_->isChecked();
}

// 反填纸张方向（读 ini / 重置 / 套预设都走它）。⚠️ 必须 QSignalBlocker：setChecked 发 toggled，
// 而接线 lambda 会 syncBackgroundPreview + 落盘 —— 加载期间回写会冲掉还没读完的值（同 setLayoutMode）。
void HwSimPage::setPaperLandscape(bool landscape)
{
    if (!paperPortrait_ || !paperLandscape_)
        return;
    QSignalBlocker b1(paperPortrait_);
    QSignalBlocker b2(paperLandscape_);
    paperLandscape_->setChecked(landscape);
    paperPortrait_->setChecked(!landscape);
}

// 纸张方向应用后的纸：横版 = 底图顺时针转 90°（纸横过来），渲染管线不动。
// 预览画布（syncBackgroundPreview）、提示行（updateDerivedHints）、渲染与校验（onRender）统一取这版，
// 保证「看到的纸 = 出图的纸」；边距仍是文字块到转后纸边的留白。
QImage HwSimPage::paperImage() const
{
    if (background_.isNull() || !paperLandscape())
        return background_;
    return background_.transformed(QTransform().rotate(90));
}


void HwSimPage::refreshAssetCombos()
{
    const auto pickCurrent = [](QComboBox *combo, const QString &path) {
        if (!combo)
            return;
        QSignalBlocker block(combo);
        int idx = -1;
        for (int i = 0; i < combo->count(); ++i) {
            if (combo->itemData(i, Qt::UserRole + 1).toBool())
                continue;
            if (QDir::cleanPath(combo->itemData(i).toString()) == QDir::cleanPath(path)) {
                idx = i;
                break;
            }
        }
        combo->setCurrentIndex(idx < 0 ? 0 : idx);
    };

    if (fontCombo_) {
        QSignalBlocker block(fontCombo_);
        fontCombo_->clear();
        QDir dir(hwsim::hwsimAssetPath(assetRoot(), hwsim::kFontsSub));
        const QStringList files = dir.entryList({QStringLiteral("*.ttf"), QStringLiteral("*.otf"),
                                                 QStringLiteral("*.ttc")},
                                                QDir::Files, QDir::Name);
        bool bundled = false;
        for (const QString &f : files)
            if (QDir::cleanPath(dir.absoluteFilePath(f)) == QDir::cleanPath(fontPath_))
                bundled = true;
        if (!fontPath_.isEmpty() && !bundled)
            fontCombo_->addItem(HwSimPage::tr("（自选）%1").arg(QFileInfo(fontPath_).fileName()),
                                fontPath_);
        for (const QString &f : files)
            fontCombo_->addItem(QFileInfo(f).completeBaseName(), dir.absoluteFilePath(f));
        // 末尾追加动作项「选择字体…」（UserRole + 1 标记）：onFontComboChanged 见标记就弹文件对话框。
        // ⚠️ 必须排在 pickCurrent() 之前（否则选中项会被这一项覆盖）。
        fontCombo_->addItem(HwSimPage::tr("选择字体…"), QVariant());
        fontCombo_->setItemData(fontCombo_->count() - 1, true, Qt::UserRole + 1);
        pickCurrent(fontCombo_, fontPath_);
    }

    if (bgCombo_) {
        QSignalBlocker block(bgCombo_);
        bgCombo_->clear();
        const QDir root(hwsim::hwsimAssetPath(assetRoot(), hwsim::kBackgroundsSub));
        const QStringList filters{QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"),
                                  QStringLiteral("*.png"), QStringLiteral("*.bmp"),
                                  QStringLiteral("*.webp")};
        QStringList items;
        for (const QString &f : root.entryList(filters, QDir::Files, QDir::Name))
            items << QFileInfo(f).completeBaseName() + QLatin1Char('\t') + root.absoluteFilePath(f);
        for (const QString &sub : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QDir d(root.absoluteFilePath(sub));
            for (const QString &f : d.entryList(filters, QDir::Files, QDir::Name))
                items << sub + QLatin1Char('/') + QFileInfo(f).completeBaseName()
                             + QLatin1Char('\t') + d.absoluteFilePath(f);
        }
        bool bundled = false;
        for (const QString &it : items)
            if (QDir::cleanPath(it.section(QLatin1Char('\t'), 1)) == QDir::cleanPath(bgPath_))
                bundled = true;
        if (!bgPath_.isEmpty() && !bundled)
            bgCombo_->addItem(HwSimPage::tr("（自选）%1").arg(QFileInfo(bgPath_).fileName()),
                              bgPath_);
        for (const QString &it : items)
            bgCombo_->addItem(it.section(QLatin1Char('\t'), 0, 0),
                              it.section(QLatin1Char('\t'), 1));
        // 末尾追加动作项「选择底图…」（UserRole + 1 标记，与「选择字体…」同一套做法）：
        // onBgComboChanged 见标记就弹文件对话框。⚠️ 必须排在 pickCurrent() 之前（否则选中项会被覆盖）。
        bgCombo_->addItem(HwSimPage::tr("选择底图…"), QVariant());
        bgCombo_->setItemData(bgCombo_->count() - 1, true, Qt::UserRole + 1);
        pickCurrent(bgCombo_, bgPath_);
    }

    syncAssetComboTips();
}

// 卡片窄（一页 4 张时只有 ~176px）时下拉框放不下长名字会显示省略号，
void HwSimPage::syncAssetComboTips()
{
    if (fontCombo_)
        fontCombo_->setToolTip(hwsim::hwsimFontComboTip(fontCombo_->currentText()));
    if (bgCombo_)
        bgCombo_->setToolTip(hwsim::hwsimBgComboTip(bgCombo_->currentText()));
}

bool HwSimPage::refreshFontFromPath()
{
    if (fontPath_.isEmpty() || !QFileInfo::exists(fontPath_)) {
        renderFont_ = QFont();
        return false;
    }
    const int id = QFontDatabase::addApplicationFont(fontPath_);
    if (id < 0)
        return false;
    const QStringList families = QFontDatabase::applicationFontFamilies(id);
    if (families.isEmpty())
        return false;
    QFont f(families.first());
    f.setPixelSize(fontSize_->value());
    renderFont_ = f;
    return true;
}

bool HwSimPage::refreshBackgroundFromPath()
{
    if (bgPath_.isEmpty() || !QFileInfo::exists(bgPath_)) {
        background_ = QImage();
        return false;
    }
    QImage img(bgPath_);
    if (img.isNull()) {
        background_ = QImage();
        return false;
    }
    background_ = img;
    return true;
}

// 把当前纸张底图铺到预览上。用户选底图（下拉/拖入/载入预设）后必须立刻看见这张纸长什么样
void HwSimPage::syncBackgroundPreview()
{
    if (!pageView_)
        return;

    ++bgGeneration_;

    if (background_.isNull()) {
        pageView_->setImages({});
        pageView_->setInfoTip(QString());
        return;
    }

    pages_.clear();
    if (saveResultBtn_)
        saveResultBtn_->setEnabled(false);

    // 纸张单页也走滑动栈（与渲染结果同一根滚动轴，生成时不会跳视图）
    pageView_->setImages({paperImage()});
    pageView_->setInfoTip(HwSimPage::tr("当前显示的是纸张底图本身；点「生成预览」看手写效果"));
}

void HwSimPage::updateDerivedHints()
{
    if (!hintLabel_)
        return;
    hintLabel_->setText(hwsim::hwsimDerivedHint(paperImage(), renderFont_, paramsFromUi()));
}


QString HwSimPage::presetDir() const
{
    return hwsim::hwsimAssetPath(assetRoot(), hwsim::kUserPresetSub);
}

void HwSimPage::refreshPresets()
{
    if (!preset_)
        return;
    QSignalBlocker block(preset_);
    preset_->clear();
    preset_->addItem(HwSimPage::tr("（未选择）"), QString());

    const QDir userDir(presetDir());
    const QDir factoryDir(hwsim::hwsimAssetPath(assetRoot(), hwsim::kFactoryPresetSub));
    const QVector<hwsim::HwSimPresetEntry> entries = hwsim::hwsimPresetEntries(
        userDir.absolutePath(),
        userDir.entryList({QStringLiteral("*.txt")}, QDir::Files, QDir::Name),
        factoryDir.absolutePath(),
        factoryDir.entryList({QStringLiteral("*.txt")}, QDir::Files, QDir::Name));
    for (const hwsim::HwSimPresetEntry &e : entries)
        preset_->addItem(e.name, e.path);

    const QString last = AppConfig::settings(QString::fromLatin1(kModule))
                             .value(QStringLiteral("hwsim/lastPreset"))
                             .toString();
    if (!last.isEmpty()) {
        const int i = preset_->findText(last, Qt::MatchFixedString);
        if (i > 0)
            preset_->setCurrentIndex(i);
    }
}

bool HwSimPage::loadPresetFile(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QString all = QString::fromUtf8(f.readAll());
    f.close();

    // 解析段（18 行格式）已搬到 hwsim::hwsimParsePresetText（HwSimPreset.cpp，有门禁）
    QHash<QString, QVariant> state;
    if (!hwsim::hwsimParsePresetText(all, assetRoot(), &state))
        return false;

    state.insert(QStringLiteral("gridLayout"), gridLayout_->isChecked());
    state.insert(QStringLiteral("layout"), int(layoutMode()));
    state.insert(QStringLiteral("paperOrientation"), paperLandscape() ? 1 : 0);
    state.insert(QStringLiteral("paragraphIndent"), paragraphIndent_->value());
    state.insert(QStringLiteral("inkJitter"), inkJitter_->value());
    state.insert(QStringLiteral("seed"), seed_->value());
    state.insert(QStringLiteral("outDir"), outDir_);

    applyState(state);

    refreshAssetCombos();
    if (!refreshFontFromPath())
        QMessageBox::warning(this, HwSimPage::tr("字体加载失败"),
                             HwSimPage::tr("预设里的字体文件打不开：\n%1").arg(fontPath_));
    if (!refreshBackgroundFromPath())
        QMessageBox::warning(this, HwSimPage::tr("底图读取失败"),
                             HwSimPage::tr("预设里的底图打不开：\n%1").arg(bgPath_));
    syncBackgroundPreview();
    updateDerivedHints();
    saveSettings();
    return true;
}

bool HwSimPage::savePresetFile(const QString &file) const
{
    // 序列化段已搬到 hwsim::hwsimSerializePreset（HwSimPreset.cpp，有门禁）
    hwsim::HwSimPresetView view;
    view.fontPath = fontPath_;
    view.bgPath = bgPath_;
    view.ink = inkColor_;
    view.perturbTheta = perturbTheta_->value();
    view.wordSpacing = wordSpacing_->value();
    view.wordSpacingSigma = wordSpacingSigma_->value();
    view.lineGap = lineGap_->value();
    view.lineGapSigma = lineGapSigma_->value();
    view.fontSize = fontSize_->value();
    view.fontSizeSigma = fontSizeSigma_->value();
    view.perturbX = perturbX_->value();
    view.perturbY = perturbY_->value();
    view.marginUp = marginUp_->value();
    view.marginLeft = marginLeft_->value();
    view.marginRight = marginRight_->value();
    view.marginDown = marginDown_->value();
    const QStringList out = hwsim::hwsimSerializePreset(assetRoot(), view);

    QFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write((out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
    return true;
}


void HwSimPage::applyState(const QHash<QString, QVariant> &state)
{
    // ⚠️ 路径必须先落地：紧接着 binder_.apply() 会改 SpinBox 触发 valueChanged → schedule() → saveSettings()，
    applyPaths(state);
    // 参数交给 ParamBinder：内部有 LoadingGuard，期间的一切 save() 都会被跳过
    binder_.apply(state);
    syncInkSwatch();
    syncInkCombo();
}

void HwSimPage::applyPaths(const QHash<QString, QVariant> &state)
{
    // state 里没带的键（loadSettings 只带参数）回退到 binder_ 的路径表；空串一律自愈为出厂素材 ——
    const auto pick = [&state, this](const char *key) {
        const QString k = QString::fromLatin1(key);
        const QString v = state.contains(k) ? state.value(k).toString() : binder_.path(key);
        return v.isEmpty() ? binder_.path(key) : v;
    };

    fontPath_ = hwsim::hwsimResolveAssetPath(assetRoot(), pick("fontPath"));
    bgPath_ = hwsim::hwsimResolveAssetPath(assetRoot(), pick("bgPath"));
    outDir_ = pick("outDir");
    if (outDir_.isEmpty())
        outDir_ = AppConfig::rootDir() + QStringLiteral("/output");
}

void HwSimPage::loadSettings()
{
    // 参数来自 ini（缺键由 ParamBinder 回退到出厂默认）；三个路径由 applyPaths 取。
    applyState(binder_.load());
}

void HwSimPage::saveSettings()
{
    // 路径不进 defaults_，所以「参数重置」不会动它们
    binder_.setPath("fontPath", fontPath_);
    binder_.setPath("bgPath", bgPath_);
    binder_.setPath("outDir", outDir_);
    binder_.save();
}


// 素材下拉（字体 / 底图）改选的共用骨架：动作项分支、同路径短路、落盘时机完全一样，
void HwSimPage::onAssetComboChanged(int index, const AssetSlot &slot)
{
    syncAssetComboTips();
    if (index < 0)
        return;

    // 列表最后一项是动作项「选择字体… / 选择底图…」（UserRole + 1 标记），不是素材 —— 弹文件对话框。
    // ⚠️ 无论选没选成都要 refreshAssetCombos() 把下拉挪回真实素材：取消时 currentIndex 会停在动作项上。
    if (slot.combo->itemData(index, Qt::UserRole + 1).toBool()) {
        slot.pick();
        refreshAssetCombos();
        return;
    }

    const QString path = slot.combo->itemData(index).toString();
    if (path.isEmpty() || QDir::cleanPath(path) == QDir::cleanPath(*slot.path))
        return;
    *slot.path = path;
    if (!slot.reload())
        QMessageBox::warning(this, slot.failTitle, slot.failText.arg(path));
    if (slot.afterReload)
        slot.afterReload();
    updateDerivedHints();
    saveSettings();
}

void HwSimPage::onFontComboChanged(int index)
{
    onAssetComboChanged(index, {fontCombo_, &fontPath_,
                                [this] { onPickFont(); },
                                [this] { return refreshFontFromPath(); },
                                HwSimPage::tr("字体加载失败"),
                                HwSimPage::tr("打不开字体文件：\n%1"),
                                nullptr});
}

void HwSimPage::onBgComboChanged(int index)
{
    onAssetComboChanged(index, {bgCombo_, &bgPath_,
                                [this] { onPickBackground(); },
                                [this] { return refreshBackgroundFromPath(); },
                                HwSimPage::tr("底图读取失败"),
                                HwSimPage::tr("打不开图片：\n%1"),
                                [this] { syncBackgroundPreview(); }});
}

void HwSimPage::onPickFont()
{
    const QString path = QFileDialog::getOpenFileName(
        this, HwSimPage::tr("选择手写字体"), QFileInfo(fontPath_).absolutePath(),
        HwSimPage::tr("字体文件 (*.ttf *.otf *.ttc);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    fontPath_ = path;
    if (!refreshFontFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("字体加载失败"),
                             HwSimPage::tr("这个字体文件无法加载：\n%1").arg(path));
        return;
    }
    // 列表重建交给调用方（onFontComboChanged）统一做 —— 那里还要覆盖「用户取消对话框」的分支。
    updateDerivedHints();
    saveSettings();
}

void HwSimPage::onPickBackground()
{
    const QString path = QFileDialog::getOpenFileName(
        this, HwSimPage::tr("选择纸张底图"), QFileInfo(bgPath_).absolutePath(),
        HwSimPage::tr("图片 (*.jpg *.jpeg *.png *.bmp *.webp);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    bgPath_ = path;
    if (!refreshBackgroundFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("底图读取失败"),
                             HwSimPage::tr("这个图片无法读取：\n%1").arg(path));
        return;
    }
    refreshAssetCombos();
    syncBackgroundPreview();
    updateDerivedHints();
    saveSettings();
}

void HwSimPage::onPickInkColor()
{
    const QColor c = ColorPickerDialog::getColor(inkColor_, this, HwSimPage::tr("选择字体颜色"));
    if (!c.isValid())
        return;
    setInkColor(c);
    saveSettings();
    updateDerivedHints();
    touchParams();
}

// 「字体颜色」下拉换了一项。⚠️ 「自定义…」的 userData 是无效 QColor，用「有效/无效」区分常见墨色与自定义
void HwSimPage::onInkComboChanged(int index)
{
    if (index < 0 || binder_.isLoading())
        return;
    const QColor c = inkCombo_->itemData(index).value<QColor>();
    if (!c.isValid()) {
        onPickInkColor();
        syncInkCombo();
        return;
    }
    setInkColor(c);
    saveSettings();
    updateDerivedHints();
    touchParams();
}

void HwSimPage::onPresetChanged(int index)
{
    const QString file = preset_->itemData(index).toString();
    if (file.isEmpty())
        return;
    if (!loadPresetFile(file)) {
        QMessageBox::warning(this, HwSimPage::tr("预设读取失败"),
                             HwSimPage::tr("这个预设文件读不了或格式不对：\n%1").arg(file));
        return;
    }
    AppConfig::settings(QString::fromLatin1(kModule))
        .setValue(QStringLiteral("hwsim/lastPreset"), preset_->itemText(index));
}

void HwSimPage::onPresetSave()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, HwSimPage::tr("另存为预设"),
                                               HwSimPage::tr("预设名称："),
                                               QLineEdit::Normal, QString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;
    const QString safe = util::sanitizeFileName(name);
    if (safe.isEmpty())
        return;

    QDir().mkpath(presetDir());
    const QString file = presetDir() + QLatin1Char('/') + safe + QStringLiteral(".txt");
    if (QFileInfo::exists(file)
        && QMessageBox::question(this, HwSimPage::tr("覆盖预设"),
                                 HwSimPage::tr("预设「%1」已存在，覆盖它吗？").arg(safe))
               != QMessageBox::Yes)
        return;
    if (!savePresetFile(file)) {
        QMessageBox::warning(this, HwSimPage::tr("保存失败"),
                             HwSimPage::tr("写不进这个文件：\n%1").arg(file));
        return;
    }
    refreshPresets();
    const int i = preset_->findText(safe, Qt::MatchFixedString);
    if (i > 0) {
        QSignalBlocker block(preset_);
        preset_->setCurrentIndex(i);
    }
    AppConfig::settings(QString::fromLatin1(kModule))
        .setValue(QStringLiteral("hwsim/lastPreset"), safe);
}

void HwSimPage::onPresetDelete()
{
    const int index = preset_->currentIndex();
    const QString file = preset_->itemData(index).toString();
    if (file.isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("删除预设"),
                                 HwSimPage::tr("先在下拉里选中一个预设。"));
        return;
    }
    if (QFileInfo(file).absolutePath() == QFileInfo(hwsim::hwsimAssetPath(assetRoot(), hwsim::kFactoryPresetSub)).absoluteFilePath()) {
        QMessageBox::information(this, HwSimPage::tr("删除预设"),
                                 HwSimPage::tr("出厂预设不可删除，"
                                                "可以用「另存为…」存成自己的副本。"));
        return;
    }
    const QString name = preset_->itemText(index);
    if (QMessageBox::question(this, HwSimPage::tr("删除预设"),
                              HwSimPage::tr("确定删除预设「%1」？").arg(name))
        != QMessageBox::Yes)
        return;
    QFile::remove(file);
    if (AppConfig::settings(QString::fromLatin1(kModule))
            .value(QStringLiteral("hwsim/lastPreset"))
            .toString()
        == name)
        AppConfig::settings(QString::fromLatin1(kModule))
            .remove(QStringLiteral("hwsim/lastPreset"));
    refreshPresets();
}

void HwSimPage::onResetParams()
{
    const bool wasLandscape = paperLandscape();
    if (!binder_.reset(this, HwSimPage::tr("手写模拟"),
                       HwSimPage::tr("字号 / 字距 / 行距 / 边距 / 墨色 / 笔画抖动"),
                       HwSimPage::tr("字体、纸张底图与输出目录")))
        return;
    updateDerivedHints();
    // 方向被重置回竖版时要补换纸 —— binder 加载期信号被挡（见 setPaperLandscape 的 QSignalBlocker），
    // paperGroup_ 的 toggled 接线不会走，画布会留在横版朝向上。
    if (paperLandscape() != wasLandscape)
        syncBackgroundPreview();
    params()->selectFirst();
}


void HwSimPage::onRender()
{
    if (renderRunning_) {
        renderPending_ = true;
        return;
    }
    const QString raw = text_->toPlainText();
    if (raw.trimmed().isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("没有文字"),
                                 HwSimPage::tr("先在右侧输入要手写的内容。"));
        return;
    }
    if (!refreshFontFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("字体不可用"),
                             HwSimPage::tr("当前字体加载失败，请重新选一个字体文件。"));
        return;
    }
    if (!refreshBackgroundFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("底图不可用"),
                             HwSimPage::tr("当前纸张底图读取失败，请重新选一张。"));
        return;
    }

    hwsim::Params p = paramsFromUi();
    QFont f = renderFont_;
    f.setPixelSize(qMax(1, p.fontSize));

    const QImage paper = paperImage();   // 纸张方向应用后的纸：校验与渲染都用它（与预览同一版）
    const QString problem = hwsim::validate(paper, f, p);
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, HwSimPage::tr("参数不合适"), problem);
        return;
    }

    renderGeneration_ = bgGeneration_;
    renderRunning_ = true;
    renderPending_ = false;
    setBusy(true);

    const QString text = raw;
    const QImage bg = paper;
    const QFont font = f;
    // ⚠️ 本任务很短（一页几百毫秒），不提供停止按钮，只保证同一时刻只有一个在跑
    renderJob_.start([text, bg, font, p] { return hwsim::render(text, bg, font, p); });
}

void HwSimPage::onRenderFinished()
{
    // 「迟到的 finished」守卫已由 BackgroundJob 负责（旧任务的 finished 不会走到这里）。
    // 零结果按失败走，交给下面的 error 分支收尾。
    hwsim::Result r;
    if (renderJob_.resultCount() > 0)
        r = renderJob_.result();
    else
        r.error = HwSimPage::tr("渲染过程发生异常");
    renderRunning_ = false;

    if (renderGeneration_ != bgGeneration_) {
        setBusy(false);
        if (renderPending_)
            onRender();
        return;
    }

    if (!r.error.isEmpty()) {
        setBusy(false);
        QMessageBox::warning(this, HwSimPage::tr("生成失败"), r.error);
        if (renderPending_)
            onRender();
        return;
    }

    pages_ = r.pages;
    if (!pages_.isEmpty()) {
        hasRendered_ = true;
        // 全部页铺进滑动栈：滚轮/滚动条从第 1 页滑到最后一页，页码小字画在每页上方
        pageView_->setImages(pages_);
        pageView_->setInfoTip(pages_.size() > 1
                                  ? HwSimPage::tr("文字较长，共 %1 页；滚动浏览，导出会写出全部页")
                                        .arg(pages_.size())
                                  : QString());
    }

    setBusy(false);   // ⚠️ 必须在 pages_ 赋值之后：导出按钮的可用性取决于它

    if (renderPending_)
        onRender();
}

// 「导入 TXT / DOCX」：选文件 → hwsim::hwsimLoadTextFromFile（编码/docx 解析见 HwSimTextImport）
// → 整体替换输入框内容。不自动重排，交给「生成预览」。
void HwSimPage::onImportText()
{
    const QString path = QFileDialog::getOpenFileName(
        this, HwSimPage::tr("导入文字"), QString(),
        HwSimPage::tr("文字文件 (*.txt *.docx);;纯文本 (*.txt);;Word 文档 (*.docx)"));
    if (path.isEmpty())
        return;

    QString error;
    const QString content = hwsim::hwsimLoadTextFromFile(path, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, HwSimPage::tr("导入失败"), error);
        return;
    }
    if (content.trimmed().isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("文件是空的"),
                                 HwSimPage::tr("该文件里没有可导入的文字。"));
        return;
    }
    text_->setPlainText(content);
}


// 「保存结果」：选一个目录，把预览结果（可能多页）按序号命名写入 PNG。
// 序号 3 位补零（001/002/…）—— 文件管理器按名排序才不会 1、10、100 乱序；同号文件覆盖。
// outDir_ 记住本次选择（ini 持久化），下次打开对话框默认落在上次的目录。
void HwSimPage::onSaveResults()
{
    if (pages_.isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("还没有结果"),
                                 HwSimPage::tr("先点「生成预览」，再保存。"));
        return;
    }
    const QString dir = ui::pickDirectory(this, HwSimPage::tr("选择保存位置"), outDir_);
    if (dir.isEmpty())
        return;
    outDir_ = dir;
    saveSettings();
    QDir().mkpath(outDir_);

    int saved = 0;
    for (int i = 0; i < pages_.size(); ++i) {
        const QString file = outDir_ + QStringLiteral("/手写稿_%1.png")
                                                .arg(i + 1, 3, 10, QLatin1Char('0'));
        if (pages_.at(i).save(file, "PNG"))
            ++saved;
    }
    if (saved == 0) {
        QMessageBox::warning(this, HwSimPage::tr("保存失败"),
                             HwSimPage::tr("写不进所选目录：\n%1").arg(outDir_));
        return;
    }
    if (QMessageBox::question(
            this, HwSimPage::tr("保存完成"),
            HwSimPage::tr("已保存 %1 张到：\n%2\n\n要打开这个目录吗？").arg(saved).arg(outDir_))
        == QMessageBox::Yes)
        QDesktopServices::openUrl(QUrl::fromLocalFile(outDir_));
}


void HwSimPage::setBusy(bool busy)
{
    // 三个动作按钮由基类一起冻结/解冻；本模块只有「保存结果」多一条判据（得先有图）
    setBatchRunning(busy);
    saveResultBtn_->setEnabled(!busy && !pages_.isEmpty());
    runBtn_->setText(busy ? HwSimPage::tr("生成中…") : HwSimPage::tr("生成预览"));
}

void HwSimPage::loadInitialFiles(const QStringList &paths)
{
    for (const QString &p : paths) {
        const QImage probe(p);
        if (probe.isNull())
            continue;
        bgPath_ = p;
        if (refreshBackgroundFromPath()) {
            syncBackgroundPreview();
            updateDerivedHints();
            saveSettings();
        }
        break;
    }
}
