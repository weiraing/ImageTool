#include "features/hwsim/ui/HwSimPage.h"

#include "core/util/Format.h"

#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"

#include <QAbstractSpinBox>   // QAbstractSpinBox::NoButtons（种子框去箭头）
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <cmath>

namespace {

constexpr const char *kModule = "hwsim";

// 素材根 = <exe>/data/hwsim（随软件分发的只读素材与用户自己存的东西同在一棵 data 树里，
// 靠目录名分开：fonts / backgrounds / presets/system 是分发来的，presets/user 是「另存为…」写的）
constexpr const char *kFontSub = "fonts";
constexpr const char *kBgSub = "backgrounds";
constexpr const char *kPresetSub = "presets/system";
constexpr const char *kUserPresetSub = "presets/user";

// 参数预设 = 参考软件的 18 行纯文本，顺序**不能改**（这样两边的预设可以互相直接用）
const char *kPresetKeys[] = {
    "red", "green", "blue", "fontPath", "bgPath",
    "wordSpacing", "wordSpacingSigma", "lineGap", "lineGapSigma",
    "fontSize", "fontSizeSigma", "perturbX", "perturbY", "perturbTheta",
    "marginUp", "marginLeft", "marginRight", "marginDown",
};
constexpr int kPresetFieldCount = int(sizeof(kPresetKeys) / sizeof(kPresetKeys[0]));

// 出厂默认值 = 参考软件自带的「华阳体 A4本子」预设
constexpr int kDefFontSize = 100;
constexpr int kDefLineGap = 50;
constexpr int kDefWordSpacing = 0;
constexpr int kDefMarginUp = 200;
constexpr int kDefMarginDown = 500;
constexpr int kDefMarginLeft = 250;
constexpr int kDefMarginRight = 20;
constexpr int kDefPerturbX = 4;
constexpr int kDefPerturbY = 4;
constexpr double kDefPerturbTheta = 0.05;
constexpr const char *kDefFontFile = "华阳手写体.ttf";
constexpr const char *kDefBgFile = "A4本子.jpg";

// 参数改动后自动重绘的防抖间隔
constexpr int kAutoPreviewMs = 500;

// ---- 「字体颜色」下拉的选项：仿真手写里常见的几种墨色 ----
// 取的是真实书写工具的颜色：中性笔/签字笔的纯黑、鞣酸铁钢笔水的蓝黑、圆珠笔的蓝、
// 铅笔的深灰，以及墨绿 / 棕 / 红几种彩色墨水。
// ⚠️ 名字用 QT_TRANSLATE_NOOP 标记而不是 tr()：tr() 要求字面量参数，表里传变量提不出词条。
//    取值时用 QCoreApplication::translate("HwSimPage", …)，lupdate / tools/strings.py 能扫到。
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

// 下拉末项「自定义…」的 userData 是一个**无效 QColor** —— 用「有效 / 无效」区分
// 「常见墨色」与「自定义」，比另存一个魔数下标稳（表里加减颜色不用改这个判断）。
constexpr const char *kInkCustomLabel = QT_TRANSLATE_NOOP("HwSimPage", "自定义…");

QString assetPath(const char *sub, const QString &name = QString())
{
    QString dir = AppConfig::moduleDataDir(QString::fromUtf8(kModule))
                  + QLatin1Char('/') + QString::fromUtf8(sub);
    return name.isEmpty() ? dir : dir + QLatin1Char('/') + name;
}

// 本页两个 Tab 的**卡片宽度下限**（每张卡都按它设 `setPageCardMinWidth`）。
// 默认窗口（1320 逻辑宽）下两页的卡片**一样宽**：Tab 1 有 4 张卡 → 每张约 **226 逻辑像素**；
// Tab 2 只有 2 张卡，但声明了 `setPageCardSlots(4)`（用户要求「每张卡占 1/4」）→ 也是 226。
// 两页内容区都是 **200**。窗口压到最小宽度时，卡片会一路缩到 148（内容区 122）。
// ⚠️ 所以卡内布局一律按**最窄的情况**算：卡宽 148 → 内容区 = 148 − 26
//    （1px 边框 + QSS `padding 4px 8px` + 布局 `contentsMargins(4,5,4,6)`，左右各一份）= **122**。
//    每一行的「标签宽 + 4 + 控件宽」都必须 ≤ 122，否则控件会被卡片右边框裁掉 ——
//    Qt 不报错，只是把数字框的上下箭头、按钮文字末尾静静切掉。
//    改卡内布局前先跑 docs/_dump.ps1 看 `overflow check`（并把窗口缩到最小再量一次）。
// 与 MainWindow::setMinimumSize 是一对，但**窗口最小宽不再由这条下限决定**：本页「字距与行距」
// 卡是两列布局，单行最宽 195 → 卡宽必须 ≥ 222（见 MainWindow.cpp 的推导），所以最小窗口宽
// 取 1310。这里的 148 只在「其它页 / 其它模块」的意义上还是个下限。
constexpr int kHwSimCardMin = 148;

// 窄卡（内容区 122）里的下拉框。
// 保留 hugContents 的「弹层按最长条目定宽」（展开时不能裁字），只把控件本身改成可压缩：
// hugContents 会把水平策略设成 Fixed（宽度 = 最长条目），在 122 宽的内容区里会直接顶出
// 卡片右边界。setMinimumWidth() 会顶掉 QComboBox 的 minimumSizeHint（后者按当前条目算），
// 于是窄卡里缩到 minW、窗口拉宽时又跟着变宽。
void makeComboCompact(QComboBox *combo, int minW)
{
    ParamCard::hugContents(combo);
    combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    combo->setMinimumWidth(minW);
}

} // namespace

// ---------------------------------------------------------------- 构造

HwSimPage::HwSimPage(QWidget *parent)
    : WorkbenchPage(HwSimPage::tr("手写模拟"), parent)
{
    setShellModule(binder_.module());

    buildParamPages();
    buildActions();
    buildWorkArea();
    wireSignals();

    // 后台渲染的观察者：构造即建好，之后只用 setFuture 换任务
    watcher_ = new QFutureWatcher<hwsim::Result>(this);
    connect(watcher_, &QFutureWatcherBase::finished, this, &HwSimPage::onRenderFinished);

    binder_.captureDefaults();   // 先记住出厂默认值（此时控件都是构造初值），再读设置
    loadSettings();

    // 内置素材下拉与预设列表要在字体/底图路径确定之后填
    refreshAssetCombos();
    refreshPresets();

    refreshFontFromPath();
    refreshBackgroundFromPath();
    syncBackgroundPreview();   // 一进页面就把当前纸张铺到预览上（没底图时才留空态）
    updateDerivedHints();
}

HwSimPage::~HwSimPage()
{
    // QFutureWatcher 挂在 this 上，析构时它会等后台任务收尾；
    // 这里只把 future 断开，避免回调打到正在析构的界面。
    if (watcher_)
        watcher_->disconnect();
}

// ---------------------------------------------------------------- 参数区

void HwSimPage::buildParamPages()
{
    // 数字框统一按「取值域里最长的那个值」定宽（hugSpin），别写死宽度：
    // 写死太宽会让「带上下箭头的输入框」显得空、太窄会把上限值末位裁掉（如 -5000..20000 的页边距）。
    // width > 0 时才用显式宽度（当前无调用方使用，保留给特殊场合）。
    // 数字框统一走 ParamCard::makeSpin（范围 + 初值 + 提示 + 按上限位数贴合宽度）

    // ================= Tab 1 · 字体与排版（4 张卡一行、等分） =================
    // 演变：4 Tab → 2 Tab × 3 卡 → 1 Tab × 6 卡 → 2 Tab（4 卡 + 2 卡）→ 本页「字距与行距」「页边距」
    // 「字体与墨色 · 字号行」改两列（2026-10-07 用户要求「卡片内改两列布局」）。
    // 6 张卡挤一行时每张只有 148 逻辑宽（内容区 122，账见 kHwSimCardMin），太挤 ——
    // 把「笔画抖动」「预设与输出」挪到第二个 Tab 后本页剩 4 张卡，每张约 226 逻辑宽（内容区 199）。
    // ⚠️ **两列是按卡、按行决定的**，不是全页统一规则：
    //    · 页边距：标签 1 字，「上 + 数字框」= 12+4+77 = 93 ≤ 半栏 97 → 用 addPairRow（等分）✓
    //    · 字距与行距 / 字体与墨色的「字号 + 波动」：把 4 字标签缩成 2 字（字距波动 / 字号波动 → 波动）
    //      后 98+6+91 = 195 ≤ 内容区 199 ✓，但「字距 + 数字框」= 98 > 半栏 97 → 必须用
    //      addPairRowContent（按内容分宽）而不是等分
    //    · 纸张底图 / 字体与墨色里带下拉框的行**放不下**：「内置 + 下拉框」= 24+4+94 = 122 > 97
    // ⚠️ 下限必须显式放宽：ParamTabs 默认按 ParamCard::kMinWidth(176) 夹卡片宽度，
    //    而卡片是 setFixedWidth、布局压不动 → 4×176 也会超出可用宽度，右侧操作区被顶出窗口。
    //    窗口最小宽已经被这些两列行顶到 1310（卡宽 222、内容区 195，见 MainWindow::setMinimumSize），
    //    所以两列在「最小窗口」下也刚好放得下 —— 前提是别再动这个最小宽度。
    addParamPage(HwSimPage::tr("字体与排版"));
    params()->setPageCardMinWidth(kHwSimCardMin);
    {
        auto *card = params()->addCard(HwSimPage::tr("字体与墨色"), kHwSimCardMin);

        fontCombo_ = new QComboBox;
        fontCombo_->setAccessibleName(HwSimPage::tr("内置字体"));
        fontCombo_->setToolTip(HwSimPage::tr("软件自带的手写字体；要换成自己的字体，"
                                             "选列表最后的「选择字体…」。"));
        makeComboCompact(fontCombo_, 60);
        card->addRow(HwSimPage::tr("内置"), fontCombo_);
        // 「选择字体…」不再是独立按钮，而是**下拉列表的最后一项**（用户要求把这两行并成一行）：
        // 选中它就弹文件对话框，选完 / 取消都由 onFontComboChanged 重建列表挪回真实字体。
        // 列表内容（含这一项）在 refreshAssetCombos() 里填。

        fontSize_ = ParamCard::makeSpin(1, 2000, kDefFontSize,
                             HwSimPage::tr("字的基础大小（像素）；行距 = 字竖直间距 + 本值"));
        fontSizeSigma_ = ParamCard::makeSpin(0, 200, 0,
                                  HwSimPage::tr("每个字的字号随机浮动幅度（0 = 大小完全一致）"));
        // **一行两个参数（两列）**，标签同样缩成 2 字：「字号波动」→「波动」（同「字距与行距」卡）。
        // ⚠️ 4 字标签两列放不下：24+4+70 + 6 + 48+4+63 = 219 > 内容区 199。
        // 缩成「波动」后 98 + 6 + 91 = 195 ≤ 199 ✓（与「字距」那行完全同宽，两卡观感一致）。
        // 用 addPairRowContent 的理由同「字距与行距」：等分半栏 97 < 「字号 + 数字框」98。
        card->addPairRowContent(HwSimPage::tr("字号"), fontSize_,
                                HwSimPage::tr("波动"), fontSizeSigma_);
        card->alignPairColumns();

        // 「字体颜色」一行：常见手写墨色下拉 + 当前颜色色块。
        // 原来是 R/G/B 三个数字框（要手工凑 0～255），换成下拉后绝大多数场合一步到位；
        // 末尾留一个「自定义…」（点色块也一样），要精确取色时弹系统调色板 ——
        // 否则能表达的颜色从 1677 万种缩到 7 种，是功能倒退。
        // ⚠️ 下拉**不参与** binder_.bind()：真正的参数仍然是 ini / 预设里的 red / green / blue
        //    三个键（18 行预设格式要和参考软件互通，不能改成枚举），下拉只是这三个值的快捷入口。
        //    取值 / 回填分别由 paramsFromUi() 与 syncInkCombo() 负责。
        inkCombo_ = new QComboBox;
        inkCombo_->setAccessibleName(HwSimPage::tr("字体颜色"));
        inkCombo_->setToolTip(HwSimPage::tr("常见的手写墨色；要精确取色选最后的「自定义…」，"
                                            "或点右边的色块。"));
        for (int i = 0; i < kInkPresetCount; ++i) {
            const InkPreset &ip = kInkPresets[i];
            inkCombo_->addItem(QCoreApplication::translate("HwSimPage", ip.name),
                               QVariant::fromValue(QColor(ip.r, ip.g, ip.b)));
        }
        inkCombo_->addItem(QCoreApplication::translate("HwSimPage", kInkCustomLabel),
                           QVariant::fromValue(QColor()));   // 无效 QColor = 「自定义…」
        // 窄卡里标签 + 色块已经占掉 48+4+4+24 = 80，下拉只剩 42 —— 连 2 字墨色名都显示不全，
        // 所以标签用「墨色」（24）。无障碍名仍是「字体颜色」，自动化脚本不受影响。
        makeComboCompact(inkCombo_, 64);

        // 色块做成**纯图标按钮**（Theme::iconButton），图标就是当前颜色，点它开系统调色板。
        // ⚠️ 绝不能 setText —— setFixedSize(24,24) 会把文字裁成一条缝。
        inkBtn_ = Theme::iconButton(QStringLiteral("image"),
                                    HwSimPage::tr("当前字体颜色；点击打开系统调色板"),
                                    24);
        inkBtn_->setAccessibleName(HwSimPage::tr("字体颜色色块"));
        card->addInlineRow({new QLabel(HwSimPage::tr("墨色")), inkCombo_, inkBtn_});
    }
    {
        auto *card = params()->addCard(HwSimPage::tr("纸张底图"), kHwSimCardMin);

        bgCombo_ = new QComboBox;
        bgCombo_->setAccessibleName(HwSimPage::tr("内置底图"));
        bgCombo_->setToolTip(HwSimPage::tr("软件自带的纸张底图；要用自己的图点下面的「选择底图…」。"));
        makeComboCompact(bgCombo_, 60);
        card->addRow(HwSimPage::tr("内置"), bgCombo_);

        bgBtn_ = Theme::glyphButton(QStringLiteral("image"), HwSimPage::tr("选择底图…"));
        bgBtn_->setAccessibleName(HwSimPage::tr("选择底图"));
        bgBtn_->setToolTip(HwSimPage::tr("使用任意图片作为纸张；成品尺寸 = 底图尺寸"));
        card->addWidget(bgBtn_);
    }
    {
        auto *card = params()->addCard(HwSimPage::tr("字距与行距"), kHwSimCardMin);

        // **一行两个参数（两列）**，标签相应缩成 2 字：「字距波动」→「波动」、「行距波动」→「波动」。
        // ⚠️ 这是用户确认过的取舍：本页卡片只有 226 逻辑宽（内容区 200），4 字标签排两列放不下 ——
        //    「字距波动」= 48+4+63 = 115，两列要 115+6+115 = 236 > 200。
        //    想恢复 4 字标签就必须把本页卡片加宽（4 卡页做不到）或减到 3 张卡。
        // ⚠️ 必须用 addPairRowContent 而不是 addPairRow：后者是严格 50/50，半栏只有
        //    (200−6)/2 = 97，而「字距 + 数字框」= 24+4+70 = 98 —— **超 1px**，数字框右侧的
        //    上下箭头会被卡片边框裁掉（`docs/_dump.ps1` 的 overflow check 会报出来）。
        //    按内容分宽后：98 + 6 + 91 = 195 ≤ 200 ✓（`alignPairColumns()` 再把两行第一列拉平）。
        wordSpacing_ = ParamCard::makeSpin(-500, 2000, kDefWordSpacing,
                                HwSimPage::tr("相邻两字之间额外留出的空隙（像素）"));
        wordSpacingSigma_ = ParamCard::makeSpin(0, 200, 0,
                                     HwSimPage::tr("字距随机浮动幅度（0 = 字距完全一致）"));
        card->addPairRowContent(HwSimPage::tr("字距"), wordSpacing_,
                                HwSimPage::tr("波动"), wordSpacingSigma_);

        // 字距组与行距组之间加一条分隔线（用户要求）—— 两组都是「基准值 + 波动」，
        // 不加线时四行长得一模一样，容易看串行。
        card->addSeparator();

        lineGap_ = ParamCard::makeSpin(0, 2000, kDefLineGap,
                            HwSimPage::tr("两行之间的空隙；实际行距 = 本值 + 字号"));
        lineGapSigma_ = ParamCard::makeSpin(0, 200, 0,
                                 HwSimPage::tr("每行上下随机浮动幅度（0 = 行绝对水平）"));
        card->addPairRowContent(HwSimPage::tr("行距"), lineGap_,
                                HwSimPage::tr("波动"), lineGapSigma_);
        card->alignPairColumns();   // 两行第一列取同一宽度 → 第二个数字框左边缘对齐

        // 原「换行」卡并入本卡：按格子排版时每格步进 = 字距 + 字号，本来就跟字距绑在一起
        gridLayout_ = new QCheckBox(HwSimPage::tr("按格子排版"));
        gridLayout_->setToolTip(HwSimPage::tr("勾选后每个字占据固定格子（步进 = 字距 + 字号），"
                                               "适合作文格纸；不勾选则按字宽自然推进（默认）"));
        card->addInlineRow({gridLayout_}, 0);
    }
    {
        auto *card = params()->addCard(HwSimPage::tr("页边距"), kHwSimCardMin);

        // **一行两个参数（两列）**：上/下、左/右。标签本来就是 1 字，两列放得下 ——
        // 每半栏 = (200−6)/2 = 97，而「上 + 数字框」= 12+4+77 = 93 ✓，所以直接用
        // addPairRow（严格 50/50，符合「一行两个参数值 → 等分」的默认规则）。
        marginUp_ = ParamCard::makeSpin(-5000, 20000, kDefMarginUp,
                             HwSimPage::tr("首行上方的留白（像素），可为负"));
        marginDown_ = ParamCard::makeSpin(-5000, 20000, kDefMarginDown,
                               HwSimPage::tr("末行下方的留白（像素），可为负"));
        marginLeft_ = ParamCard::makeSpin(-5000, 20000, kDefMarginLeft,
                               HwSimPage::tr("每行左侧留白（像素），可为负"));
        marginRight_ = ParamCard::makeSpin(-5000, 20000, kDefMarginRight,
                                HwSimPage::tr("每行右侧留白（像素），可为负；"
                                               "实际右边距还要减去 2 倍字水平间距（与参考软件一致）"));
        card->addPairRow(HwSimPage::tr("上"), marginUp_, HwSimPage::tr("下"), marginDown_);
        card->addPairRow(HwSimPage::tr("左"), marginLeft_, HwSimPage::tr("右"), marginRight_);
    }

    // ================= Tab 2 · 笔迹与预设（2 张卡，各占 1/4 列宽） =================
    // 从 Tab 1 挪过来的两张：「笔画抖动」是笔迹本身的随机性，「预设与输出」是整页级的存取 ——
    // 都不参与「纸张 + 排版」的日常微调，放第二页（输出/存取类卡片按约定排所在 Tab 最后一列）。
    // ⚠️ 本页只有 2 张卡，但宽度**按 4 列等分算**（用户要求「每张卡占 1/4」）→ 与 Tab 1 的四张卡
    //    逐像素等宽（226 逻辑），切分页时卡片不会变宽/跳动；右半边余下两个列宽的空档。
    //    于是卡内布局也按 **226（内容区 200）** 算，不再是「2 卡页顶到上限 380（内容区 354）」；
    //    下限仍是 148 —— 窗口压到最小宽度时卡片会缩到 148（内容区 122），见 kHwSimCardMin。
    addParamPage(HwSimPage::tr("笔迹与预设"));
    params()->setPageCardMinWidth(kHwSimCardMin);
    params()->setPageCardSlots(4);
    {
        // 原「笔画抖动」「随机性」两张卡合并：种子本来就是笔迹随机性的一部分
        auto *card = params()->addCard(HwSimPage::tr("笔画抖动"), kHwSimCardMin);

        perturbX_ = ParamCard::makeSpin(0, 200, kDefPerturbX,
                             HwSimPage::tr("每根笔画左右随机偏移的幅度（像素）；0 = 不偏移"));
        perturbY_ = ParamCard::makeSpin(0, 200, kDefPerturbY,
                             HwSimPage::tr("每根笔画上下随机偏移的幅度（像素）；0 = 不偏移"));
        card->addRow(HwSimPage::tr("水平位移"), perturbX_);
        card->addRow(HwSimPage::tr("竖直位移"), perturbY_);

        perturbTheta_ = new QDoubleSpinBox;
        perturbTheta_->setRange(0.0, 3.14);
        perturbTheta_->setSingleStep(0.01);
        perturbTheta_->setDecimals(2);
        perturbTheta_->setValue(kDefPerturbTheta);
        perturbTheta_->setToolTip(HwSimPage::tr("每根笔画绕自身中心随机旋转的幅度（0~3.14 弧度）。\n"
                                                "0.05 ≈ 3°，是「手写感」的主要来源。"));
        ParamCard::hugSpin(perturbTheta_);   // 0.00～3.14 → 4 个字符宽

        // 种子（0～2000000000，10 位）：hugSpin 按「最长值」给 112 逻辑像素，再用
        // setMinimumWidth() 把下限放开，让它能和「旋转」挤进同一行。
        // ⚠️ 上下箭头去掉：种子是「填一次就不再动」的值（步长 1，想输 12345 得点一万多次），
        //    箭头纯属占地方；去掉后数字区多出约 20 逻辑像素 —— 这一行宽度很紧，
        //    留着箭头只能显示 4 位数字，去掉能显示 7 位。
        // ⚠️ 下限只能到 64：最小窗口（1310）下卡片 222、内容区 195，第二列只剩 67
        //    （195 − 旋转组 94 − 列间隙 6 − 「种子」标签 24 − 组内间距 4 = 67）。
        //    沿用 70 的话种子框会顶破卡片 3px。
        seed_ = new QSpinBox;
        seed_->setRange(0, 2000000000);
        seed_->setValue(0);
        seed_->setToolTip(HwSimPage::tr("0 = 每次生成都不一样；填一个非 0 的数，"
                                        "同样的参数就会得到完全一样的笔迹（便于复现）"));
        seed_->setButtonSymbols(QAbstractSpinBox::NoButtons);
        ParamCard::hugSpin(seed_);
        seed_->setMinimumWidth(64);

        // 「旋转」与「种子」并成**一行两列**（用户要求）。两组都是定宽数字框，严格对半分会把
        // 「旋转」那组（24 + 4 + 66 = 94）挤出半栏（最小窗口下只有 94.5 → 数字框箭头被裁），
        // 所以用 addPairRowContent 按内容分宽。本卡只有这一行是双列行，无需 alignPairColumns()。
        card->addPairRowContent(HwSimPage::tr("旋转"), perturbTheta_,
                                HwSimPage::tr("种子"), seed_);
    }
    {
        // 原「预设」「导出位置」两张卡合并：都只占一行，且都属于「整页级」的存取操作
        auto *card = params()->addCard(HwSimPage::tr("预设与输出"), kHwSimCardMin);

        preset_ = new QComboBox;
        // ⚠️ 不能叫「参数预设」——那是 Tab 的标题，UIA 会先命中 Tab
        preset_->setAccessibleName(HwSimPage::tr("预设列表"));
        preset_->setToolTip(HwSimPage::tr("选中即套用整套参数。\n"
                                          "自己存的预设在 data/hwsim/presets/user。"));
        // 预设名可以很长（「华阳体 A4本子（出厂）」约 144 逻辑像素），窄卡里必须允许压缩，
        // 否则 QComboBox 的 minimumSizeHint 会把卡片撑破。弹层仍按最长条目定宽，展开不裁字。
        preset_->setMinimumWidth(60);
        card->addWidget(preset_);

        // 「另存为…」与「删除」并排成**一行两列**（用户要求）。两列各 (内容区 − 5) / 2：
        // 默认窗口 97、最小窗口 95 —— 而「另存为…」按钮自身只要 85（4 汉字 48 + 图标与内边距 37），
        // 两种宽度下都放得下。
        // ⚠️ 本页卡片宽度已由 setPageCardSlots(4) 钉在 1/4 列宽（226，最小 222）——
        //    从前拆成上下两行是因为「2 卡页会把卡片顶到上限 380 / 或压到 148」，那条前提已不成立。
        auto *saveBtn = Theme::glyphButton(QStringLiteral("save"), HwSimPage::tr("另存为…"));
        saveBtn->setAccessibleName(HwSimPage::tr("另存为预设"));
        saveBtn->setToolTip(HwSimPage::tr("把当前全部参数存成一个命名预设"));

        auto *delBtn = Theme::glyphButton(QStringLiteral("remove"), HwSimPage::tr("删除"));
        delBtn->setAccessibleName(HwSimPage::tr("删除预设"));
        delBtn->setToolTip(HwSimPage::tr("删除当前选中的预设（出厂预设不可删除）"));

        card->addEvenRow({saveBtn, delBtn}, 5);

        connect(saveBtn, &QPushButton::clicked, this, &HwSimPage::onPresetSave);
        connect(delBtn, &QPushButton::clicked, this, &HwSimPage::onPresetDelete);

        outDirBtn_ = Theme::glyphButton(QStringLiteral("folder"),
                                        HwSimPage::tr("输出目录…"));
        outDirBtn_->setAccessibleName(HwSimPage::tr("输出目录"));
        outDirBtn_->setToolTip(HwSimPage::tr("导出图片的存放目录；默认软件目录下的 output"));
        card->addWidget(outDirBtn_);
        connect(outDirBtn_, &QPushButton::clicked, this, [this] {
            const QString dir = ui::pickDirectory(this, HwSimPage::tr("选择输出目录"), outDir_);
            if (dir.isEmpty())
                return;
            outDir_ = dir;
            // ⚠️ 前缀只能是「输出」：syncDirButton 会把按钮文字换成「前缀：目录名」，
            //    而窄卡内容区只有 122 —— 「输出目录：output」（文字 99 + 图标与内边距 37 = 136）
            //    会被裁成「输出目录：outpu」。无障碍名仍是「输出目录」，自动化不受影响。
            ui::syncDirButton(outDirBtn_, dir, HwSimPage::tr("输出"),
                              HwSimPage::tr("输出目录…"));
            saveSettings();
        });
    }
    // ---- 参数 ↔ 持久化 的绑定（key 与 ini / 预设字段一一对应）----
    // 顺序无所谓；出厂默认值来自 captureDefaults()，所以上面每个控件都显式设了初值。
    // 「字体颜色」：界面上是一个下拉 + 一块色块，但**真正的参数是 red / green / blue 三个键**
    // （ini 与 18 行预设格式都要和参考软件一致，不能改成枚举）→ 用 bindValue 接入，
    // 语义与控件绑定完全一致：同样进 defaults_、同样被「参数重置」复位、同样参与预设读写。
    // ⚠️ 出厂默认 = captureDefaults() 抓 getter 那一刻的值，而 inkColor_ 的成员初值就是纯黑，
    //    所以这里不需要（也没法）显式写默认值。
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
    binder_.bind("marginUp", marginUp_);
    binder_.bind("marginLeft", marginLeft_);
    binder_.bind("marginRight", marginRight_);
    binder_.bind("marginDown", marginDown_);
    binder_.bind("perturbX", perturbX_);
    binder_.bind("perturbY", perturbY_);
    binder_.bind("perturbTheta", perturbTheta_);
    binder_.bind("gridLayout", gridLayout_);
    binder_.bind("seed", seed_);

    // 路径类：不进 defaults_，因此「参数重置」不会动它们。
    // 出厂默认指向内置素材，用户从没选过文件时就用它们。
    binder_.bindPath("fontPath", assetPath(kFontSub, QString::fromUtf8(kDefFontFile)));
    binder_.bindPath("bgPath", assetPath(kBgSub, QString::fromUtf8(kDefBgFile)));
    binder_.bindPath("outDir");
}

// ---------------------------------------------------------------- 操作区

void HwSimPage::buildActions()
{
    runBtn_ = addAction(HwSimPage::tr("生成预览"), QStringLiteral("run"),
                        HwSimPage::tr("按当前参数把右侧文字渲染到纸张上（每次结果都不一样）"),
                        /*accent=*/true);

    // 「导出图片」与「打开输出目录」并排成**一行两列**，紧跟主操作（用户要求：左打开、右保存）。
    // ⚠️ 行内每个按钮只有 (156 − 16 − 6) / 2 ≈ 67 逻辑像素，而按钮自身要「文字 + 图标 15 +
    //    图标间距 4 + 内边距 16 + 边框 2」= 文字 + 37 → **文字最多 2 个汉字**（24 + 37 = 61）。
    //    「导出图片」「打开输出目录」原样放进去会被裁掉尾巴，所以文字缩成 2 字，
    //    再用 setAccessibleName() 把无障碍名还原 —— docs/_hwsim_export.ps1 按「导出图片」定位。
    exportBtn_ = addAction(HwSimPage::tr("导出"), QStringLiteral("save"),
                           HwSimPage::tr("把最近一次预览的结果写入输出目录"));
    exportBtn_->setAccessibleName(HwSimPage::tr("导出图片"));

    openDirBtn_ = addOpenOutDirAction(HwSimPage::tr("在资源管理器中打开导出目录"),
                                      [this] { return outDir_; },
                                      HwSimPage::tr("打开"));
    addActionRow(openDirBtn_, exportBtn_);   // 左「打开」右「导出」

    addResetAction(HwSimPage::tr("把本模块的全部参数恢复为软件初始值。\n"
                                 "字体、纸张底图与输出目录会保留。"));

    params()->selectFirst();   // 建页过程中当前页会跟到最后一次 addPage，必须复位到第一个分区
}

// ---------------------------------------------------------------- 工作区

void HwSimPage::buildWorkArea()
{
    // ---- 左：预览画布 ----
    canvas_ = new ImageCanvas;
    auto *pane = makeCanvasPane(HwSimPage::tr("预览"), canvas_);

    hintLabel_ = new QLabel;
    hintLabel_->setObjectName(QStringLiteral("Hint"));
    hintLabel_->setWordWrap(true);
    hintLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    // 页码切换：文字超出一张纸时会续页，默认隐藏
    pageRow_ = new QWidget;
    pageRow_->setObjectName(QStringLiteral("ActionRow"));   // 透明底
    auto *pageBox = new QHBoxLayout(pageRow_);
    pageBox->setContentsMargins(0, 0, 0, 0);
    pageBox->setSpacing(6);
    auto *pageTitle = new QLabel(HwSimPage::tr("页码"));
    pageTitle->setObjectName(QStringLiteral("Hint"));
    pageCombo_ = new QComboBox;
    pageCombo_->setAccessibleName(HwSimPage::tr("预览页码"));
    pageCombo_->setToolTip(HwSimPage::tr("文字超出一张纸时会自动续页，这里切换查看"));
    ParamCard::hugContents(pageCombo_);
    pageBox->addWidget(pageTitle);
    pageBox->addWidget(pageCombo_);
    pageBox->addStretch(1);
    pageRow_->setVisible(false);

    auto *left = new QWidget;
    auto *leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 0, 0);
    leftBox->setSpacing(6);
    leftBox->addWidget(pane, 1);
    leftBox->addWidget(pageRow_);
    leftBox->addWidget(hintLabel_);

    // ---- 右：文字输入 ----
    auto *title = new QLabel(HwSimPage::tr("文字内容"));
    title->setObjectName(QStringLiteral("Hint"));

    countLabel_ = new QLabel;
    countLabel_->setObjectName(QStringLiteral("Hint"));

    auto *headRow = new QHBoxLayout;
    headRow->setContentsMargins(0, 0, 0, 0);
    headRow->addWidget(title);
    headRow->addStretch(1);
    headRow->addWidget(countLabel_);

    text_ = new QPlainTextEdit;
    // ⚠️ 右侧标题标签的文字也叫「文字内容」，若这里同名，UIA 会先命中那个不可聚焦的标签
    text_->setAccessibleName(HwSimPage::tr("文字输入框"));
    text_->setPlaceholderText(HwSimPage::tr("在这里输入或粘贴要手写的内容……\n\n"
                                             "换行 = 换一行；点右侧「生成预览」出图，每次笔迹都不同。"));
    text_->setLineWrapMode(QPlainTextEdit::WidgetWidth);

    auto *right = new QWidget;
    auto *rightBox = new QVBoxLayout(right);
    rightBox->setContentsMargins(0, 0, 0, 0);
    rightBox->setSpacing(6);
    rightBox->addLayout(headRow);
    rightBox->addWidget(text_, 1);

    workArea()->addWidget(makeSplitter({left, right}, {3, 2}, {760, 380}, QStringLiteral("workspace")), 1);
}

void HwSimPage::wireSignals()
{
    // 渲染期间冻结三个动作；本模块没有进度条，也没有左侧目录树
    setBatchTargets(nullptr, {runBtn_, exportBtn_, resetAction()});

    connect(runBtn_, &QPushButton::clicked, this, &HwSimPage::onRender);
    connect(exportBtn_, &QPushButton::clicked, this, &HwSimPage::onExport);
    // 「选择字体」没有独立按钮 —— 它是 fontCombo_ 的最后一项，由 onFontComboChanged 分发
    connect(bgBtn_, &QPushButton::clicked, this, &HwSimPage::onPickBackground);
    connect(inkBtn_, &QPushButton::clicked, this, &HwSimPage::onPickInkColor);
    connect(fontCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::onFontComboChanged);
    connect(bgCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::onBgComboChanged);
    connect(preset_, &QComboBox::currentIndexChanged, this, &HwSimPage::onPresetChanged);
    connect(pageCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::showPage);

    // 拖到画布空态 / 页面任意处 → 第一张当纸张底图：filesDropped → loadInitialFiles
    // 的接线在基类（WorkbenchPage 构造函数）里，这里覆盖了虚函数就自动走自己的语义。

    // 防抖自动预览：参数改动后重画（只在已经出过图之后，避免一进页面就狂算）
    setupParamDebounce(kAutoPreviewMs);
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        if (!hasRendered_ || text_->toPlainText().isEmpty())
            return;
        onRender();
    });

    const auto schedule = [this] {
        if (binder_.isLoading())
            return;
        saveSettings();
        updateDerivedHints();
        touchParams();
    };

    for (QSpinBox *s : {fontSize_, fontSizeSigma_, lineGap_, lineGapSigma_, wordSpacing_,
                        wordSpacingSigma_, marginUp_, marginDown_, marginLeft_, marginRight_,
                        perturbX_, perturbY_, seed_})
        connect(s, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
    connect(perturbTheta_, &QDoubleSpinBox::valueChanged, this, [schedule](double) { schedule(); });
    connect(gridLayout_, &QCheckBox::toggled, this, [schedule](bool) { schedule(); });
    connect(inkCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::onInkComboChanged);

    // 文字只更新字数与状态，不自动重排（整页重排代价不小，交给「生成预览」）
    connect(text_, &QPlainTextEdit::textChanged, this, [this] {
        const QString t = text_->toPlainText();
        int lines = 1;
        for (const QChar &c : t)
            if (c == QLatin1Char('\n'))
                ++lines;
        countLabel_->setText(HwSimPage::tr("%1 字 · %2 行").arg(t.size()).arg(lines));
    });
}

// ---------------------------------------------------------------- 参数映射

hwsim::Params HwSimPage::paramsFromUi() const
{
    hwsim::Params p;
    p.fontSize = fontSize_->value();
    p.lineGap = lineGap_->value();
    p.wordSpacing = wordSpacing_->value();
    p.marginUp = marginUp_->value();
    p.marginDown = marginDown_->value();
    p.marginLeft = marginLeft_->value();
    p.marginRight = marginRight_->value();
    p.fontSizeSigma = fontSizeSigma_->value();
    p.lineGapSigma = lineGapSigma_->value();
    p.wordSpacingSigma = wordSpacingSigma_->value();
    p.perturbXSigma = perturbX_->value();
    p.perturbYSigma = perturbY_->value();
    p.perturbThetaSigma = perturbTheta_->value();
    p.ink = inkColor_;
    p.gridLayout = gridLayout_->isChecked();
    p.seed = quint64(seed_->value());
    return p;
}

void HwSimPage::syncInkSwatch()
{
    if (!inkBtn_)
        return;
    const QColor c = inkColor_;

    // 按钮是**纯图标按钮**（Theme::iconButton，固定 24×24），图标就是当前颜色的 14×14 色块，
    // 紧挨「字体颜色」下拉。⚠️ 这里**绝不能 setText** —— 一旦有文字，
    // setFixedSize(24,24) 就会把文字裁成一条缝（原来是文字按钮，改成色块后已去掉）。
    // 按 devicePixelRatioF() 出图，否则 1.5× 缩放的屏幕上描边会发虚。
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
    inkBtn_->setToolTip(HwSimPage::tr("当前字体颜色 %1；点击打开系统调色板").arg(c.name().toUpper()));
}

// 改墨色的**唯一入口**：下拉选中、色块取色、读 ini / 读预设三条路都汇到这里。
void HwSimPage::setInkColor(const QColor &c)
{
    if (!c.isValid())
        return;
    inkColor_ = c;
    syncInkSwatch();
    syncInkCombo();
}

// 把 inkColor_ 反查回下拉：命中某个常见墨色就选中它，否则停在末项「自定义…」。
// ⚠️ 必须 QSignalBlocker：setCurrentIndex 会发 currentIndexChanged，而 onInkComboChanged
//    对「自定义…」的处理是**弹调色板** —— 读设置时会把启动卡死在取色器上。
void HwSimPage::syncInkCombo()
{
    if (!inkCombo_)
        return;
    const int customIdx = inkCombo_->count() - 1;   // 末项固定是「自定义…」
    int hit = -1;
    for (int i = 0; i < customIdx; ++i) {
        if (inkCombo_->itemData(i).value<QColor>() == inkColor_) {
            hit = i;
            break;
        }
    }
    QSignalBlocker block(inkCombo_);
    inkCombo_->setCurrentIndex(hit >= 0 ? hit : customIdx);
}

// ---------------------------------------------------------------- 素材

void HwSimPage::refreshAssetCombos()
{
    const auto pickCurrent = [](QComboBox *combo, const QString &path) {
        if (!combo)
            return;
        QSignalBlocker block(combo);
        int idx = -1;
        for (int i = 0; i < combo->count(); ++i) {
            // 跳过**动作项**（字体下拉末尾的「选择字体…」，用 UserRole + 1 标记）：它的
            // itemData 是空 QVariant，而 path 为空时 QDir::cleanPath("") == "" 会误命中它，
            // 下拉就会停在「选择字体…」上。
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
        QDir dir(assetPath(kFontSub));
        const QStringList files = dir.entryList({QStringLiteral("*.ttf"), QStringLiteral("*.otf"),
                                                 QStringLiteral("*.ttc")},
                                                QDir::Files, QDir::Name);
        bool bundled = false;
        for (const QString &f : files)
            if (QDir::cleanPath(dir.absoluteFilePath(f)) == QDir::cleanPath(fontPath_))
                bundled = true;
        // 用户自选的外部字体不在素材目录里 → 在首位补一条
        if (!fontPath_.isEmpty() && !bundled)
            fontCombo_->addItem(HwSimPage::tr("（自选）%1").arg(QFileInfo(fontPath_).fileName()),
                                fontPath_);
        for (const QString &f : files)
            fontCombo_->addItem(QFileInfo(f).completeBaseName(), dir.absoluteFilePath(f));
        // 末尾追加**动作项**「选择字体…」（它不是一个字体）：用 UserRole + 1 打标记，
        // onFontComboChanged 见到这个标记就弹文件对话框，而不是去加载字体。
        // ⚠️ 必须排在 pickCurrent() **之前**（否则选中项会被这一项覆盖）。
        fontCombo_->addItem(HwSimPage::tr("选择字体…"), QVariant());
        fontCombo_->setItemData(fontCombo_->count() - 1, true, Qt::UserRole + 1);
        pickCurrent(fontCombo_, fontPath_);
    }

    if (bgCombo_) {
        QSignalBlocker block(bgCombo_);
        bgCombo_->clear();
        const QDir root(assetPath(kBgSub));
        const QStringList filters{QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"),
                                  QStringLiteral("*.png"), QStringLiteral("*.bmp"),
                                  QStringLiteral("*.webp")};
        QStringList items;   // (显示名 \t 路径)
        for (const QString &f : root.entryList(filters, QDir::Files, QDir::Name))
            items << QFileInfo(f).completeBaseName() + QLatin1Char('\t') + root.absoluteFilePath(f);
        // 子目录（桂电 / 西安交大…）里的底图用「目录/名字」显示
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
        pickCurrent(bgCombo_, bgPath_);
    }

    syncAssetComboTips();
}

// 卡片窄（一页 4 张时只有 ~176px）时下拉框放不下长名字会显示省略号，
// 所以把当前项的完整名字放进 tooltip，说明性文字跟在后面。
void HwSimPage::syncAssetComboTips()
{
    if (fontCombo_)
        fontCombo_->setToolTip(HwSimPage::tr("软件自带的手写字体；要换成自己的字体，"
                                             "选列表最后的「选择字体…」\n"
                                             "当前：%1").arg(fontCombo_->currentText()));
    if (bgCombo_)
        bgCombo_->setToolTip(HwSimPage::tr("软件自带的纸张底图；要用自己的图点下面的「选择底图…」\n"
                                            "当前：%1").arg(bgCombo_->currentText()));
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

// 把当前纸张底图铺到预览画布上。
// 用户选中底图（内置下拉 / 选择底图… / 拖进来 / 载入预设）后必须**立刻看见这张纸长什么样** ——
// 原先只有点「生成预览」才会第一次出图，选了什么纸在界面上完全看不出来。
void HwSimPage::syncBackgroundPreview()
{
    if (!canvas_)
        return;

    ++bgGeneration_;   // 换纸了：渲染途中的旧结果（画在旧纸上）作废

    if (background_.isNull()) {
        canvas_->setImage(QImage());
        canvas_->setToolTip(QString());
        return;
    }

    // 上一次的渲染结果是在旧纸上画的，留着会误导 → 一并清掉；
    // 顺带把「导出图片」收回禁用（它的可用性本来就取决于 pages_）。
    pages_.clear();
    previewPage_ = 0;
    if (pageRow_)
        pageRow_->setVisible(false);
    if (exportBtn_)
        exportBtn_->setEnabled(false);

    // ⚠️ 这里**不用**自己 fitView：ImageCanvas::setImage 在「从空到有」或「尺寸变了」时内部会 fit。
    //    底图与渲染结果同尺寸，所以生成结果时不会把用户调好的缩放/平移重置掉。
    canvas_->setImage(background_);
    canvas_->setToolTip(HwSimPage::tr("当前显示的是纸张底图本身；点「生成预览」看手写效果"));
}

void HwSimPage::updateDerivedHints()
{
    if (!hintLabel_)
        return;
    if (background_.isNull()) {
        hintLabel_->setText(HwSimPage::tr("还没有选择纸张底图。"));
        return;
    }
    const hwsim::Params p = paramsFromUi();
    const int lineSpacing = p.lineGap + p.fontSize;
    const int rightMargin = p.marginRight - p.wordSpacing * 2;
    const int span = background_.height() - p.marginDown - p.marginUp - lineSpacing;
    const int lines = lineSpacing > 0 ? qMax(0, span / lineSpacing + 1) : 0;

    QString s = HwSimPage::tr("纸张 %1×%2 px ｜ 行距 %3（竖直间距 %4 + 字号 %5）｜ "
                               "每页约 %6 行 ｜ 行宽 %7 px")
                    .arg(background_.width())
                    .arg(background_.height())
                    .arg(lineSpacing)
                    .arg(p.lineGap)
                    .arg(p.fontSize)
                    .arg(lines)
                    .arg(background_.width() - p.marginLeft - rightMargin);

    QFont probe = renderFont_;
    probe.setPixelSize(qMax(1, p.fontSize));
    const QString problem = hwsim::validate(background_, probe, p);
    if (!problem.isEmpty())
        s += HwSimPage::tr("　⚠ %1").arg(problem);
    hintLabel_->setText(s);
}

// ---------------------------------------------------------------- 预设

QString HwSimPage::presetDir() const
{
    return assetPath(kUserPresetSub);
}

QString HwSimPage::resolveAssetPath(const QString &path) const
{
    if (path.isEmpty())
        return QString();
    if (QFileInfo(path).isAbsolute())
        return path;
    // 预设里写相对路径时，一律相对「手写模拟的素材根目录」解析
    // （<exe>/data/hwsim，所以预设里写 fonts/xxx.ttf、backgrounds/xxx.jpg）
    return AppConfig::moduleDataDir(QString::fromUtf8(kModule)) + QLatin1Char('/') + path;
}

// 与 resolveAssetPath 互逆：文件在素材目录里就写成相对路径，让预设可以随软件搬走。
// 参考软件存的是绝对路径（C:/Users/Administrator/Desktop/...），那种预设仍能读，
// 只是换机器就失效 —— 我们自己另存的一律写相对路径。
static QString portableAssetPath(const QString &path)
{
    if (path.isEmpty())
        return path;
    const QString base = QDir::cleanPath(AppConfig::moduleDataDir(QString::fromUtf8(kModule)));
    const QString clean = QDir::cleanPath(path);
    if (clean == base)
        return QString();
    if (clean.startsWith(base + QLatin1Char('/')))
        return clean.mid(base.size() + 1);
    return path;   // 用户自选的外部文件：只能写绝对路径
}

void HwSimPage::refreshPresets()
{
    if (!preset_)
        return;
    QSignalBlocker block(preset_);
    preset_->clear();
    preset_->addItem(HwSimPage::tr("（未选择）"), QString());

    const QDir userDir(presetDir());
    for (const QString &f : userDir.entryList({QStringLiteral("*.txt")}, QDir::Files, QDir::Name))
        preset_->addItem(QFileInfo(f).completeBaseName(), userDir.absoluteFilePath(f));
    // 出厂预设（随软件分发，只读）
    const QDir factoryDir(assetPath(kPresetSub));
    for (const QString &f : factoryDir.entryList({QStringLiteral("*.txt")}, QDir::Files, QDir::Name))
        preset_->addItem(HwSimPage::tr("%1（出厂）").arg(QFileInfo(f).completeBaseName()),
                         factoryDir.absoluteFilePath(f));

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

    QStringList lines = all.split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    for (QString &s : lines)
        s = s.trimmed();
    if (lines.size() < kPresetFieldCount)
        return false;

    QHash<QString, QVariant> state;
    for (int i = 0; i < kPresetFieldCount; ++i) {
        const QString key = QString::fromLatin1(kPresetKeys[i]);
        if (key == QLatin1String("fontPath") || key == QLatin1String("bgPath"))
            state.insert(key, resolveAssetPath(lines.at(i)));
        else if (key == QLatin1String("perturbTheta"))
            state.insert(key, lines.at(i).toDouble());
        else
            state.insert(key, lines.at(i).toInt());
    }
    // 预设不含网格开关、随机种子与导出目录 → 用当前值补齐
    state.insert(QStringLiteral("gridLayout"), gridLayout_->isChecked());
    state.insert(QStringLiteral("seed"), seed_->value());
    state.insert(QStringLiteral("outDir"), outDir_);

    // applyState 内部由 ParamBinder 的 LoadingGuard 屏蔽期间的一切 save()
    applyState(state);

    refreshAssetCombos();   // 预设里的字体/底图可能不在当前下拉里
    if (!refreshFontFromPath())
        QMessageBox::warning(this, HwSimPage::tr("字体加载失败"),
                             HwSimPage::tr("预设里的字体文件打不开：\n%1").arg(fontPath_));
    if (!refreshBackgroundFromPath())
        QMessageBox::warning(this, HwSimPage::tr("底图读取失败"),
                             HwSimPage::tr("预设里的底图打不开：\n%1").arg(bgPath_));
    syncBackgroundPreview();   // 预设可能换了纸，预览跟着换
    updateDerivedHints();
    saveSettings();
    return true;
}

bool HwSimPage::savePresetFile(const QString &file) const
{
    QStringList out;
    for (int i = 0; i < kPresetFieldCount; ++i) {
        const QString key = QString::fromLatin1(kPresetKeys[i]);
        if (key == QLatin1String("fontPath"))
            out << portableAssetPath(fontPath_);
        else if (key == QLatin1String("bgPath"))
            out << portableAssetPath(bgPath_);
        else if (key == QLatin1String("perturbTheta"))
            out << QString::number(perturbTheta_->value(), 'f', 2);
        else if (key == QLatin1String("red"))
            out << QString::number(inkColor_.red());
        else if (key == QLatin1String("green"))
            out << QString::number(inkColor_.green());
        else if (key == QLatin1String("blue"))
            out << QString::number(inkColor_.blue());
        else {
            // 其余都是整数框，按预设字段顺序取值
            int v = 0;
            if (key == QLatin1String("wordSpacing")) v = wordSpacing_->value();
            else if (key == QLatin1String("wordSpacingSigma")) v = wordSpacingSigma_->value();
            else if (key == QLatin1String("lineGap")) v = lineGap_->value();
            else if (key == QLatin1String("lineGapSigma")) v = lineGapSigma_->value();
            else if (key == QLatin1String("fontSize")) v = fontSize_->value();
            else if (key == QLatin1String("fontSizeSigma")) v = fontSizeSigma_->value();
            else if (key == QLatin1String("perturbX")) v = perturbX_->value();
            else if (key == QLatin1String("perturbY")) v = perturbY_->value();
            else if (key == QLatin1String("marginUp")) v = marginUp_->value();
            else if (key == QLatin1String("marginLeft")) v = marginLeft_->value();
            else if (key == QLatin1String("marginRight")) v = marginRight_->value();
            else if (key == QLatin1String("marginDown")) v = marginDown_->value();
            out << QString::number(v);
        }
    }
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write((out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
    return true;
}

// ---------------------------------------------------------------- 持久化

void HwSimPage::applyState(const QHash<QString, QVariant> &state)
{
    // ⚠️ 路径必须先落地：紧接着 binder_.apply() 会改 SpinBox，触发
    //    valueChanged → schedule() → saveSettings()；那时若 fontPath_/bgPath_/
    //    outDir_ 还是空的，就会把 ini 里的路径清空。
    applyPaths(state);
    // 参数交给 ParamBinder：内部有 LoadingGuard，期间的一切 save() 都会被跳过
    binder_.apply(state);
    syncInkSwatch();
    syncInkCombo();   // 把读到的 red / green / blue 反查回「字体颜色」下拉
}

void HwSimPage::applyPaths(const QHash<QString, QVariant> &state)
{
    // state 里没带的键（loadSettings 只带参数）回退到 binder_ 的路径表；
    // 空串（ini / 预设里被写坏过）一律自愈为出厂素材 —— 否则会出现
    // 「有字体下拉、却一个字体都加载不出来」的状态。
    const auto pick = [&state, this](const char *key) {
        const QString k = QString::fromLatin1(key);
        const QString v = state.contains(k) ? state.value(k).toString() : binder_.path(key);
        return v.isEmpty() ? binder_.path(key) : v;
    };

    // 顺带过一遍 resolveAssetPath：预设 / ini 里写相对路径（手改过）时也能落到素材目录。
    fontPath_ = resolveAssetPath(pick("fontPath"));
    bgPath_ = resolveAssetPath(pick("bgPath"));
    outDir_ = pick("outDir");
    if (outDir_.isEmpty())
        outDir_ = AppConfig::rootDir() + QStringLiteral("/output");

    // ⚠️ 前缀只能是「输出」——理由见「输出目录…」按钮的 clicked 回调：
    //    syncDirButton() 会拼成「前缀：目录名」，窄卡（内容区 122）放不下「输出目录：output」。
    ui::syncDirButton(outDirBtn_, outDir_, HwSimPage::tr("输出"),
                      HwSimPage::tr("输出目录…"));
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
    binder_.save();   // 正在套用设置时自动跳过
}

// ---------------------------------------------------------------- 槽

void HwSimPage::onFontComboChanged(int index)
{
    syncAssetComboTips();
    if (index < 0)
        return;

    // 列表最后一项是**动作项**「选择字体…」（UserRole + 1 标记），不是字体 —— 弹文件对话框。
    // ⚠️ 无论用户选没选成，都要 refreshAssetCombos() 把下拉挪回真实字体：取消对话框时
    //    currentIndex 会停在「选择字体…」上，看起来像「字体变成了选择字体…」。
    if (fontCombo_->itemData(index, Qt::UserRole + 1).toBool()) {
        onPickFont();
        refreshAssetCombos();
        return;
    }

    const QString path = fontCombo_->itemData(index).toString();
    if (path.isEmpty() || QDir::cleanPath(path) == QDir::cleanPath(fontPath_))
        return;
    fontPath_ = path;
    if (!refreshFontFromPath())
        QMessageBox::warning(this, HwSimPage::tr("字体加载失败"),
                             HwSimPage::tr("打不开字体文件：\n%1").arg(path));
    updateDerivedHints();
    saveSettings();
}

void HwSimPage::onBgComboChanged(int index)
{
    syncAssetComboTips();
    if (index < 0)
        return;
    const QString path = bgCombo_->itemData(index).toString();
    if (path.isEmpty() || QDir::cleanPath(path) == QDir::cleanPath(bgPath_))
        return;
    bgPath_ = path;
    if (!refreshBackgroundFromPath())
        QMessageBox::warning(this, HwSimPage::tr("底图读取失败"),
                             HwSimPage::tr("打不开图片：\n%1").arg(path));
    syncBackgroundPreview();   // 选中即上图，不用等「生成预览」
    updateDerivedHints();
    saveSettings();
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
    const QColor c = QColorDialog::getColor(inkColor_, this, HwSimPage::tr("选择字体颜色"));
    if (!c.isValid())
        return;
    setInkColor(c);
    saveSettings();
    updateDerivedHints();
    touchParams();
}

// 「字体颜色」下拉换了一项。
// ⚠️ 「自定义…」的 userData 是一个**无效 QColor**，用「有效 / 无效」区分常见墨色与自定义，
//    比另存一个魔数下标稳（以后往表里加减颜色不用改这里的判断）。
void HwSimPage::onInkComboChanged(int index)
{
    if (index < 0 || binder_.isLoading())
        return;
    const QColor c = inkCombo_->itemData(index).value<QColor>();
    if (!c.isValid()) {
        // 「自定义…」→ 弹系统调色板。用户取消时要把下拉退回「实际颜色」对应的那一项，
        // 否则会错位成「下拉写着自定义、色块却是上一个颜色」。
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
    // 出厂预设随软件分发，不允许删
    if (QFileInfo(file).absolutePath() == QFileInfo(assetPath(kPresetSub)).absoluteFilePath()) {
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
    // 只重置参数，路径类（字体/底图/输出目录）由 ParamBinder 保留
    if (!binder_.reset(this, HwSimPage::tr("手写模拟"),
                       HwSimPage::tr("字号 / 字距 / 行距 / 边距 / 墨色 / 笔画抖动"),
                       HwSimPage::tr("字体、纸张底图与输出目录")))
        return;
    updateDerivedHints();
    params()->selectFirst();
}

// ---------------------------------------------------------------- 渲染

void HwSimPage::onRender()
{
    if (renderRunning_) {   // 同类任务只允许一个在跑，后来的排队（合并成一次）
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

    const QString problem = hwsim::validate(background_, f, p);
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, HwSimPage::tr("参数不合适"), problem);
        return;
    }

    // 记下这次渲染用的是哪一代底图：渲染期间用户若换了纸，结果回来时要丢弃。
    renderGeneration_ = bgGeneration_;
    renderRunning_ = true;
    renderPending_ = false;
    setBusy(true);

    const QString text = raw;
    const QImage bg = background_;
    const QFont font = f;
    // ⚠️ QtConcurrent::run 返回的 future 不可取消；本任务很短（一页几百毫秒），
    //    不提供停止按钮，只保证同一时刻只有一个在跑。
    future_ = QtConcurrent::run([text, bg, font, p] { return hwsim::render(text, bg, font, p); });
    watcher_->setFuture(future_);
}

void HwSimPage::onRenderFinished()
{
    // ⚠️ watcher 被 setFuture 换成新任务后，旧任务的 finished 仍可能迟到；
    //    这里直接 result() 会阻塞 UI 线程去等新任务，所以先确认已经完成。
    if (!future_.isFinished())
        return;

    const hwsim::Result r = future_.result();
    renderRunning_ = false;

    // 渲染途中用户换了纸 → 这份结果是画在**旧纸**上的，直接丢弃（预览留在新的底图上）。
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
    previewPage_ = 0;
    if (!pages_.isEmpty()) {
        hasRendered_ = true;
        // ⚠️ 这里不再手动 fitView：进页面时底图已经 fit 过一次，而渲染结果与底图**同尺寸**，
        //    ImageCanvas::setImage 内部只在「从空到有 / 尺寸变了」时 fit → 不会重置用户调好的视角。
        canvas_->setImage(pages_.first());
        canvas_->setToolTip(pages_.size() > 1
                                ? HwSimPage::tr("文字较长，共 %1 页；导出会写出全部页")
                                      .arg(pages_.size())
                                : QString());
    }

    // 页码切换行：多页时才出现
    {
        QSignalBlocker block(pageCombo_);
        pageCombo_->clear();
        for (int i = 0; i < pages_.size(); ++i)
            pageCombo_->addItem(HwSimPage::tr("第 %1 / %2 页").arg(i + 1).arg(pages_.size()));
        pageCombo_->setCurrentIndex(0);
        ParamCard::hugContents(pageCombo_);
    }
    pageRow_->setVisible(pages_.size() > 1);

    setBusy(false);   // ⚠️ 必须在 pages_ 赋值之后：导出按钮的可用性取决于它

    if (renderPending_)
        onRender();
}

void HwSimPage::onExport()
{
    if (pages_.isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("还没有结果"),
                                 HwSimPage::tr("先点「生成预览」，再导出。"));
        return;
    }
    QDir().mkpath(outDir_);
    int saved = 0;
    for (int i = 0; i < pages_.size(); ++i) {
        const QString file = outDir_ + QStringLiteral("/%1.png").arg(i);
        if (pages_.at(i).save(file, "PNG"))
            ++saved;
    }
    if (saved == 0) {
        QMessageBox::warning(this, HwSimPage::tr("导出失败"),
                             HwSimPage::tr("写不进输出目录：\n%1").arg(outDir_));
        return;
    }
    if (QMessageBox::question(
            this, HwSimPage::tr("导出完成"),
            HwSimPage::tr("已导出 %1 张到：\n%2\n\n要打开这个目录吗？").arg(saved).arg(outDir_))
        == QMessageBox::Yes)
        QDesktopServices::openUrl(QUrl::fromLocalFile(outDir_));
}

// ---------------------------------------------------------------- 杂项

void HwSimPage::setBusy(bool busy)
{
    // 三个动作按钮由基类一起冻结/解冻；本模块只有「导出」多一条判据（得先有图）
    setBatchRunning(busy);
    exportBtn_->setEnabled(!busy && !pages_.isEmpty());
    runBtn_->setText(busy ? HwSimPage::tr("生成中…") : HwSimPage::tr("生成预览"));
}

void HwSimPage::showPage(int index)
{
    if (pages_.isEmpty())
        return;
    previewPage_ = qBound(0, index, pages_.size() - 1);
    canvas_->setImage(pages_.at(previewPage_));
}

void HwSimPage::loadInitialFiles(const QStringList &paths)
{
    // 从外部拖进来的图片当作纸张底图（第一张）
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
