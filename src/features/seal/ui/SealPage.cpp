#include "features/seal/ui/SealPage.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/ui/SwatchStyle.h"   // 色块尺寸/样式与手写「墨色」行/证件照「背景」卡同源
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QAbstractScrollArea>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFileInfo>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {

constexpr int kAutoPreviewMs = 500;
// 右侧参数区固定宽（同 EditPage 的控制区思路：固定宽不让预览被挤）；360 而非 EditPage 的 300：本页参数多是成对 spinbox 同行，取原分栏初始宽度。
constexpr int kControlWidth = 360;
constexpr int kCardMinWidth = 280;   // 卡片最小宽 = 控制区宽 - 区块左右边距，兜住最挤的成对行
// 数字框统一宽：hugSpin 贴值域宽对 1~2 位上限的框太窄（外边线/内边线等），全卡钉同一宽才齐
constexpr int kSpinWidth = 72;

// ── 常量契约表（改任何一张表前先读注释）──────────────────

// 常见印章色。末项「自定义…」的 data 是空串 —— 用「空 / 非空」区分预设与自定义（表里加减颜色不用改判断）。
struct ColorPreset {
    const char *name;
    const char *hex;
};
constexpr ColorPreset kColorPresets[] = {
    {"深红", "#cc0000"}, {"红", "#E60012"}, {"蓝", "#0070C0"}, {"绿", "#00B050"}, {"紫", "#7030A0"},
};
constexpr int kColorPresetCount = 5;
constexpr const char *kColorCustomLabel = "自定义…";

// 中心图案预设名（贴图从原工具 ImageList 提取，resources/seal/patterns/p00..p24）；0 号 = 实心五角星（原工具出厂默认），
// 24 号 = 空白贴图（即「无图案」）。⚠️ 顺序即贴图索引即 ini 契约（= 原工具下拉顺序，已用原软件逐项选中截图核对），只许在表尾追加。
constexpr const char *kPatternNames[] = {
    "五角星·实心",
    "圆形徽章·一",
    "圆形徽章·二",
    "圆形徽章·三",
    "花环徽·一",
    "齿轮徽",
    "花环徽·二",
    "中国地图",
    "圆环徽·一",
    "圆环徽·二",
    "五角星·描边",
    "翼形徽",
    "星形徽·一",
    "星形徽·二",
    "圆形徽章·四",
    "圆形徽章·五",
    "团花徽·一",
    "团花徽·二",
    "团花徽·三",
    "镰刀锤子·一",
    "镰刀锤子·二",
    "镰刀锤子·三",
    "镰刀锤子·四",
    "镰刀锤子·五",
    "无图案",
};
constexpr int kPatternCount = 25;
constexpr int kPatternBlank = 24;            // 空白贴图 = 「无图案」
constexpr int kPatternImageSentinel = 100;   // 「自定义图片」项的 combo data

// ── 控件构建辅助 ──────────────────────────────────────────

// 首项「默认字体」= 空族名（走应用默认字体）。⚠️ 出厂默认必须钉在这项：字体枚举随机器/平台变化
// （offscreen 下 families() 可能只有 1 项甚至名字是乱码），按枚举结果选默认会让 paramgate 契约不稳定；宋体等留给用户自选并持久化。
void fillFontCombo(QComboBox *combo,
                   const QVector<QPair<QString, QString>> &bundled)
{
    combo->addItem(SealPage::tr("默认字体"), QString());
    for (const QString &family : QFontDatabase::families())
        combo->addItem(family, family);
    // 打包字体不再构造期注册进 QFontDatabase（启动内存优化，见 loadBundledFonts），
    // families() 里看不到它们 —— 显式按扫描结果补在列表尾部（与旧版 families() 把
    // 应用字体追加在系统字体之后的顺序一致，paramgate 的下拉序契约不变）。
    for (const auto &pf : bundled) {
        if (combo->findData(pf.second) < 0)
            combo->addItem(pf.first, pf.second);
    }
    combo->setCurrentIndex(0);
}

// 等分行（addEvenLabeledRow）里的数字框：解锁 hugSpin 的钉宽 —— 数字框跟随
// 本格宽度（格宽 = 等分宽 − 对齐后的标签宽）。⚠️ 不要再钉下限：标签宽的格子会溢出被裁。
static void sealStretchSpin(QSpinBox *spin)
{
    spin->setMaximumWidth(QWIDGETSIZE_MAX);
}

// 颜色 ⇄ ini 串：命中预设返回表内 hex（与旧颜色下拉的 data 完全一致），自定义返回 name()
//（小写，与旧「自定义…」项回填的 data 一致）—— 颜色键改 bindValue 后键名与取值格式不变。
QString sealColorState(const QColor &c)
{
    for (const ColorPreset &p : kColorPresets)
        if (QColor(QLatin1String(p.hex)) == c)
            return QString::fromLatin1(p.hex);
    return c.name();
}

// 颜色行：一行平铺「仿真印章色」预设色块，末位「自定义」开取色器（hwsim「墨色」行同款，
// cardSwatchStyle 与证件照「背景」卡同源）。色块不进 binder —— 颜色键走 bindValue（成员
// QColor ⇄ 上面 sealColorState 的串格式），键名与取值格式与旧下拉时代一致。
void addSealColorRow(ParamCard *card, QVector<QPushButton *> &swatches,
                     const QString &accessPrefix, int shapeIdx,
                     const std::function<void(int, int)> &onPick)
{
    auto *row = card->addRowLayout(6);
    row->addWidget(new QLabel(SealPage::tr("颜色")));
    for (int i = 0; i <= kColorPresetCount; ++i) {
        auto *sw = new QPushButton;
        sw->setFixedSize(cardSwatchSize());
        sw->setCheckable(true);
        sw->setFocusPolicy(Qt::NoFocus);
        sw->setCursor(Qt::PointingHandCursor);
        const bool preset = i < kColorPresetCount;
        sw->setStyleSheet(cardSwatchStyle(preset ? QColor(QLatin1String(kColorPresets[i].hex)).rgba()
                                                 : QRgb(0),
                                         preset, false));
        sw->setToolTip(preset
                           ? SealPage::tr("印章颜色：%1（%2）").arg(
                                 SealPage::tr(kColorPresets[i].name),
                                 QColor(QLatin1String(kColorPresets[i].hex)).name().toUpper())
                           : SealPage::tr("自定义颜色…；点击打开取色器"));
        sw->setAccessibleName(preset
                                  ? accessPrefix + SealPage::tr(" %1").arg(SealPage::tr(kColorPresets[i].name))
                                  : accessPrefix + SealPage::tr(" 自定义"));
        QObject::connect(sw, &QPushButton::clicked, sw,
                         [onPick, shapeIdx, i] { onPick(shapeIdx, i); });
        row->addWidget(sw);
        swatches.append(sw);
    }
    row->addStretch(1);
}

// 页签页竖排卡片 → 套滚动区兜住超长内容（页签内容高度 > 右栏可用高度）。
QScrollArea *wrapScroll(QWidget *page)
{
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    return scroll;
}

// 竖排参数面板里的一张卡：宽度交给面板（拉伸填满），不再由 ParamTabs 统一定宽。
ParamCard *addStackCard(QVBoxLayout *box, const QString &title)
{
    auto *card = new ParamCard(title);
    card->setMinimumWidth(kCardMinWidth);
    box->addWidget(card);
    return card;
}

// ── 类型标签 ⇄ 形状映射 ──
// 显示顺序沿用参考站（圆形/椭圆/方形/私章）；枚举序 paramgate 契约尾部追加（0圆 1方 2椭圆 3私章）；
// ⚠️ typeGroup_ 按钮 id = Shape 枚举值 = ini 的 shapePage（旧值 0/1 语义不变），栈页号 = 显示序。
constexpr seal::Shape kTypeOrder[] = {
    seal::Shape::Round, seal::Shape::Ellipse, seal::Shape::Square, seal::Shape::Personal,
};

int stackIndexFor(seal::Shape s)
{
    for (int i = 0; i < 4; ++i)
        if (kTypeOrder[i] == s)
            return i;
    return 0;
}

// 右栏标题 / 另存为默认文件名用
QString shapeTitle(seal::Shape s)
{
    switch (s) {
    case seal::Shape::Round: return SealPage::tr("圆形章");
    case seal::Shape::Ellipse: return SealPage::tr("椭圆章");
    case seal::Shape::Square: return SealPage::tr("方形章");
    case seal::Shape::Personal: return SealPage::tr("私章篆刻");
    }
    return SealPage::tr("圆形章");
}

QString shapeShortName(seal::Shape s)
{
    switch (s) {
    case seal::Shape::Round: return SealPage::tr("圆形");
    case seal::Shape::Ellipse: return SealPage::tr("椭圆");
    case seal::Shape::Square: return SealPage::tr("方形");
    case seal::Shape::Personal: return SealPage::tr("私章");
    }
    return SealPage::tr("圆形");
}

} // namespace

SealPage::SealPage(QWidget *parent)
    : WorkbenchPage(SealPage::tr("电子印章制作"), parent)
{
    setShellModule(binder_.module());
    patternDir_ = AppConfig::moduleDataDir(QStringLiteral("seal")) + QStringLiteral("/patterns");
    shapesDir_ = AppConfig::moduleDataDir(QStringLiteral("seal")) + QStringLiteral("/shapes");
    loadBundledFonts();

    buildParamPages();
    buildWorkArea();
    Theme::applyStrictComboWheelGuard(this);
    wireSignals();

    renderJob_.setOnFinished([this] { onRenderFinished(); });

    binder_.captureDefaults();
    loadSettings();

    syncSealSwatches();
    // loadSettings 回填的字体选择此刻才驻留（扫描期只留了家族名，见 loadBundledFonts）
    ensureSelectedBundledFonts();
    onRender();
}

SealPage::~SealPage()
{
    renderJob_.setOnFinished(nullptr);
    renderJob_.waitForFinished();
}

// ── 布局构建 ──────────────────────────────────────────────

void SealPage::buildParamPages()
{
    // 版式：顶部类型标签栏 + 左侧预览（buildWorkArea）+ 右侧固定宽参数区；基类骨架的顶部参数行（ParamTabs）本页不用 —— 收起（空的无页签控件不占高度）。
    params()->hide();

    // 基类根布局的页边距让位给全宽出血的标签栏（同 EditPage），下方内容边距由 workArea 补回。
    if (auto *root = qobject_cast<QVBoxLayout *>(layout())) {
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(0);
    }

    buildControlArea();
    buildRoundCards();
    buildEllipseCards();    // ⚠️ 栈页添加顺序 = kTypeOrder 显示顺序（圆/椭/方/私），别按枚举序
    buildSquareCards();
    buildPersonalCards();
    buildTypeBar();
    buildAgingCards();      // 三印章各一套做旧卡（三个 box 已捕获）
}

// 站方篆隶书法字体（resources/seal/fonts → data/seal/fonts，POST_BUILD 同步）。
// ⚠️ 这里只**扫家族名**，不驻留字体：14 个字体 ~86MB，全部 addApplicationFont 会让
// Qt freetype 把数据整个读进内存（实测启动 +200MB 级私有内存）。注册挪到
// ensureSelectedBundledFonts —— 谁被选中（含渲染前兜底）才注册谁，家族名 → 文件路径
// 在扫描期记进 bundledFontPaths_，之后照常注册。
// ⚠️ 必须在 buildParamPages 之前调用 —— 字体下拉要按 personalFonts_ 的家族名枚举。
void SealPage::loadBundledFonts()
{
    personalFonts_.clear();
    bundledFontPaths_.clear();
    const QDir dir(AppConfig::moduleDataDir(QStringLiteral("seal")) + QStringLiteral("/fonts"));
    for (const QFileInfo &fi : dir.entryInfoList({QStringLiteral("*.ttf"), QStringLiteral("*.otf")},
                                                 QDir::Files, QDir::Name)) {
        const int id = QFontDatabase::addApplicationFont(fi.absoluteFilePath());
        if (id < 0)
            continue;
        const QStringList families = QFontDatabase::applicationFontFamilies(id);
        // 家族名取到即刻注销：只留名字，不留字体数据（QFontDatabase 按 id 摘除）。
        QFontDatabase::removeApplicationFont(id);
        if (families.isEmpty())
            continue;
        personalFonts_.append({fi.completeBaseName(), families.first()});
        bundledFontPaths_.insert(families.first(), fi.absoluteFilePath());
    }
}

// 三个字体下拉（圆章 fontCombo_ / 方章 sqFontCombo_ / 私章 pFontCombo_）当前选中的
// 打包字体确保已注册；系统字体（宋体楷体黑体等）直接跳过。
void SealPage::ensureSelectedBundledFonts()
{
    for (const QComboBox *c : {fontCombo_, sqFontCombo_, pFontCombo_}) {
        if (c)
            ensureBundledFontLoaded(c->currentData().toString());
    }
}

void SealPage::ensureBundledFontLoaded(const QString &family)
{
    if (family.isEmpty() || bundledFontIds_.contains(family))
        return;
    const QString path = bundledFontPaths_.value(family);
    if (path.isEmpty())
        return;   // 系统字体或未打包的家族名，不是我们要管的事
    const int id = QFontDatabase::addApplicationFont(path);
    if (id >= 0)
        bundledFontIds_.insert(family, id);
}

void SealPage::buildControlArea()
{
    // 右侧参数区：标题 + 参数页栈（同 EditPage 控制区）。
    controlArea_ = new QWidget;
    controlArea_->setObjectName(QStringLiteral("SealControlArea"));
    controlArea_->setFixedWidth(kControlWidth);
    auto *controlBox = new QVBoxLayout(controlArea_);
    // ⚠️ 上边距 0：右栏标题行与左栏 CanvasPane 的标题行（PanelTitle，24px）从同一条顶线开始。
    controlBox->setContentsMargins(10, 0, 10, 8);
    controlBox->setSpacing(Theme::kPaneSpacing);

    controlTitle_ = new QLabel(SealPage::tr("圆形章"));
    controlTitle_->setObjectName(QStringLiteral("PanelTitle"));
    controlTitle_->setFixedHeight(Theme::kHeadButtonHeight);
    controlBox->addWidget(controlTitle_);

    typeStack_ = new QStackedWidget;
    controlBox->addWidget(typeStack_, 1);
}

void SealPage::buildRoundCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    roundBox_ = box;    // 共享「做旧设置」卡的 reparent 目标
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("主体设置"));

        // 印章正文小类：正文文字/字体/排版参数，只作用于上弧主文字
        mainText_ = new QLineEdit(SealPage::tr("某某有限公司"));
        mainText_->setAccessibleName(SealPage::tr("主文字"));
        mainText_->setToolTip(SealPage::tr("沿上弧排布的文字"));
        card->addRow(SealPage::tr("印章正文"), mainText_);

        // 选择字体独占一行（拉伸填满，私章卡同款）
        fontCombo_ = new QComboBox;
        fontCombo_->setAccessibleName(SealPage::tr("印章字体"));
        fontCombo_->setToolTip(SealPage::tr("列出系统已安装的字体"));
        fillFontCombo(fontCombo_, personalFonts_);
        card->addRow(SealPage::tr("选择字体"), fontCombo_);

        fontSize_ = ParamCard::makeSpin(8, 200, 44, SealPage::tr("正文字号（像素）"));
        sealStretchSpin(fontSize_);
        charSpacing_ = ParamCard::makeSpin(0, 40, 2, SealPage::tr("相邻两字之间的额外空隙（像素）"));
        sealStretchSpin(charSpacing_);
        card->addEvenLabeledRow({SealPage::tr("正文尺寸"), SealPage::tr("字距")},
                                {fontSize_, charSpacing_});

        // 字符宽是百分比 ⇒ 滑杆（全宽伸缩，与椭圆章老化强度同款）
        auto *charWRow = card->addRowLayout(6);
        charWRow->addWidget(new QLabel(SealPage::tr("字符宽")));
        const ParamSliderRow charW = card->appendSlider(charWRow, 50, 200, 100, nullptr);
        charWidth_ = charW.slider;
        charWidth_->setAccessibleName(SealPage::tr("主文字字符宽度"));
        charWidth_->setToolTip(SealPage::tr("主文字字符宽度（% 字形横向拉伸）"));

        // 夹角 | 边距（主文字到外环圈的距离）两等分；原版 偏移/水平移/上下移 三参数已按用户要求拆除
        arcAngle_ = ParamCard::makeSpin(30, 360, 240, SealPage::tr("主文字弧覆盖的总角度"));
        arcAngle_->setSuffix(QStringLiteral("°"));
        sealStretchSpin(arcAngle_);
        textMargin_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("边距（像素，主文字到外环圈的距离）"));
        sealStretchSpin(textMargin_);
        card->addEvenLabeledRow({SealPage::tr("夹角"), SealPage::tr("边距")},
                                {arcAngle_, textMargin_});

        card->addSeparator();

        // 下弧文字小类：文字独占一行 + 字号|字距|字宽 三等分 + 中心位移半行（与附文同
        // 像素口径）；位置锚定环底内侧，不随附文堆叠或正文参数移动
        bottomText_ = new QLineEdit;
        bottomText_->setAccessibleName(SealPage::tr("下弧文字"));
        bottomText_->setToolTip(SealPage::tr("印章下部的横排文字，常配「对比线」使用"));
        card->addRow(SealPage::tr("下弧文字"), bottomText_);
        bottomSize_ = ParamCard::makeSpin(8, 100, 20, SealPage::tr("下弧文字字号（像素）"));
        sealStretchSpin(bottomSize_);
        bottomSpacing_ = ParamCard::makeSpin(-20, 60, 0, SealPage::tr("下弧文字字距（像素，字间空隙，0 = 紧排，负 = 收紧重叠）"));
        sealStretchSpin(bottomSpacing_);
        bottomCharWidth_ = ParamCard::makeSpin(20, 400, 100, SealPage::tr("下弧文字字符宽度（% 字形横向拉伸）"));
        sealStretchSpin(bottomCharWidth_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("字宽")},
                                {bottomSize_, bottomSpacing_, bottomCharWidth_});
        bottomDist_ = ParamCard::makeSpin(0, 460, 150, SealPage::tr("下弧文字中心位移（像素，文字行中心到章心的距离，0~章半径）"));
        sealStretchSpin(bottomDist_);
        const auto bottomHalf = card->addSplitHalfRow(true, 8);
        bottomHalf.first->addWidget(new QLabel(SealPage::tr("中心位移")));
        bottomHalf.first->addWidget(bottomDist_, 1);

        card->addSeparator();

        // 对比线小类：贴着下弧文字行两侧（线位移相对其微调），下弧文字为空时按默认间距画
        guideLines_ = ParamCard::makeCheck(SealPage::tr("对比线"),
                                           SealPage::tr("在下弧文字两侧画横线"));
        guideShift_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("对比线下移（正）/上移（负）的像素"));
        guideShift_->setEnabled(false);
        sealStretchSpin(guideShift_);
        card->addEvenLabeledRow({QString(), SealPage::tr("线位移")},
                                {guideLines_, guideShift_});

        guideLineLength_ = ParamCard::makeSpin(0, 300, 70, SealPage::tr("对比线线长（像素，0 = 不画）"));
        guideLineWidth_ = ParamCard::makeSpin(1, 20, 2, SealPage::tr("对比线线宽（像素）"));
        guideLineLength_->setEnabled(false);   // 出厂未勾选，勾上后由 toggled 联动启用
        guideLineWidth_->setEnabled(false);
        sealStretchSpin(guideLineLength_);
        sealStretchSpin(guideLineWidth_);
        card->addEvenLabeledRow({SealPage::tr("线长"), SealPage::tr("线宽")},
                                {guideLineLength_, guideLineWidth_});
    }
    {
        // 附文设置卡：附文一/二/三逐条独立参数，与主体/内环互不影响
        auto *card = addStackCard(box, SealPage::tr("附文设置"));

        // 附文一/二/三各自成块（逐条独立参数）：行1 附文N ☐ + 内容（不等分：开关窄、内容拉伸）；
        // 行2 字号|字距|字宽 三等分；行3 排列（弧形/水平，独立容器保证三组互斥）| 中心位移 两等分。
        // 开关未勾 ⇒ 该块全部置灰且不渲染
        rider1On_ = ParamCard::makeCheck(SealPage::tr("附文一"), SealPage::tr("启用附文一"));
        rider1On_->setChecked(true);
        rider1_ = new QLineEdit(SealPage::tr("附文一"));
        rider1_->setAccessibleName(SealPage::tr("附文一"));
        {
            auto *row = card->addRowLayout(6);
            row->addWidget(rider1On_);
            row->addWidget(new QLabel(SealPage::tr("内容")));
            row->addWidget(rider1_, 1);
        }
        rider1Size_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("附文一的字号（像素）"));
        sealStretchSpin(rider1Size_);
        rider1Spacing_ = ParamCard::makeSpin(-20, 60, 0, SealPage::tr("附文一文字字距（像素，字间空隙，0 = 紧排，负 = 收紧重叠）"));
        sealStretchSpin(rider1Spacing_);
        rider1CharWidth_ = ParamCard::makeSpin(20, 400, 100, SealPage::tr("附文一字符宽度（% 字形横向拉伸）"));
        sealStretchSpin(rider1CharWidth_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("字宽")},
                                {rider1Size_, rider1Spacing_, rider1CharWidth_});

        rider1Arc_ = new QRadioButton(SealPage::tr("弧形"));
        rider1Parallel_ = new QRadioButton(SealPage::tr("水平"));
        rider1Parallel_->setChecked(true);   // 出厂 = 水平（原版渲染口径）
        auto *rider1Lay = new QWidget;       // 独立父级 ⇒ 三个附文的单选各自成组
        auto *rider1LayL = new QHBoxLayout(rider1Lay);
        rider1LayL->setContentsMargins(0, 0, 0, 0);
        rider1LayL->setSpacing(4);
        rider1LayL->addWidget(rider1Arc_);
        rider1LayL->addWidget(rider1Parallel_);
        rider1LayL->addStretch(1);
        rider1Dist_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("附文一中心位移（像素，弧形 = 半径偏移、水平 = 上下移，正 = 远离章心）"));
        sealStretchSpin(rider1Dist_);
        const auto halves1 = card->addSplitHalfRow(true, 8);
        halves1.first->addWidget(new QLabel(SealPage::tr("排列")));
        halves1.first->addWidget(rider1Lay, 1);
        halves1.second->addWidget(new QLabel(SealPage::tr("中心位移")));
        halves1.second->addWidget(rider1Dist_, 1);

        card->addSeparator();

        rider2On_ = ParamCard::makeCheck(SealPage::tr("附文二"), SealPage::tr("启用附文二"));
        rider2On_->setChecked(true);
        rider2_ = new QLineEdit(SealPage::tr("附文二"));
        rider2_->setAccessibleName(SealPage::tr("附文二"));
        {
            auto *row = card->addRowLayout(6);
            row->addWidget(rider2On_);
            row->addWidget(new QLabel(SealPage::tr("内容")));
            row->addWidget(rider2_, 1);
        }
        rider2Size_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("附文二的字号（像素）"));
        sealStretchSpin(rider2Size_);
        rider2Spacing_ = ParamCard::makeSpin(-20, 60, 0, SealPage::tr("附文二文字字距（像素，字间空隙，0 = 紧排，负 = 收紧重叠）"));
        sealStretchSpin(rider2Spacing_);
        rider2CharWidth_ = ParamCard::makeSpin(20, 400, 100, SealPage::tr("附文二字符宽度（% 字形横向拉伸）"));
        sealStretchSpin(rider2CharWidth_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("字宽")},
                                {rider2Size_, rider2Spacing_, rider2CharWidth_});

        rider2Arc_ = new QRadioButton(SealPage::tr("弧形"));
        rider2Parallel_ = new QRadioButton(SealPage::tr("水平"));
        rider2Parallel_->setChecked(true);   // 出厂 = 水平（原版渲染口径）
        auto *rider2Lay = new QWidget;       // 独立父级 ⇒ 三个附文的单选各自成组
        auto *rider2LayL = new QHBoxLayout(rider2Lay);
        rider2LayL->setContentsMargins(0, 0, 0, 0);
        rider2LayL->setSpacing(4);
        rider2LayL->addWidget(rider2Arc_);
        rider2LayL->addWidget(rider2Parallel_);
        rider2LayL->addStretch(1);
        rider2Dist_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("附文二中心位移（像素，弧形 = 半径偏移、水平 = 上下移，正 = 远离章心）"));
        sealStretchSpin(rider2Dist_);
        const auto halves2 = card->addSplitHalfRow(true, 8);
        halves2.first->addWidget(new QLabel(SealPage::tr("排列")));
        halves2.first->addWidget(rider2Lay, 1);
        halves2.second->addWidget(new QLabel(SealPage::tr("中心位移")));
        halves2.second->addWidget(rider2Dist_, 1);

        card->addSeparator();

        rider3On_ = ParamCard::makeCheck(SealPage::tr("附文三"), SealPage::tr("启用附文三"));
        rider3On_->setChecked(true);
        rider3_ = new QLineEdit(SealPage::tr("公司财务章"));
        rider3_->setAccessibleName(SealPage::tr("附文三"));
        {
            auto *row = card->addRowLayout(6);
            row->addWidget(rider3On_);
            row->addWidget(new QLabel(SealPage::tr("内容")));
            row->addWidget(rider3_, 1);
        }
        rider3Size_ = ParamCard::makeSpin(8, 100, 24, SealPage::tr("附文三的字号（像素）"));
        sealStretchSpin(rider3Size_);
        rider3Spacing_ = ParamCard::makeSpin(-20, 60, 0, SealPage::tr("附文三文字字距（像素，字间空隙，0 = 紧排，负 = 收紧重叠）"));
        sealStretchSpin(rider3Spacing_);
        rider3CharWidth_ = ParamCard::makeSpin(20, 400, 100, SealPage::tr("附文三字符宽度（% 字形横向拉伸）"));
        sealStretchSpin(rider3CharWidth_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("字宽")},
                                {rider3Size_, rider3Spacing_, rider3CharWidth_});

        rider3Arc_ = new QRadioButton(SealPage::tr("弧形"));
        rider3Parallel_ = new QRadioButton(SealPage::tr("水平"));
        rider3Parallel_->setChecked(true);   // 出厂 = 水平（原版渲染口径）
        auto *rider3Lay = new QWidget;       // 独立父级 ⇒ 三个附文的单选各自成组
        auto *rider3LayL = new QHBoxLayout(rider3Lay);
        rider3LayL->setContentsMargins(0, 0, 0, 0);
        rider3LayL->setSpacing(4);
        rider3LayL->addWidget(rider3Arc_);
        rider3LayL->addWidget(rider3Parallel_);
        rider3LayL->addStretch(1);
        rider3Dist_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("附文三中心位移（像素，弧形 = 半径偏移、水平 = 上下移，正 = 远离章心）"));
        sealStretchSpin(rider3Dist_);
        const auto halves3 = card->addSplitHalfRow(true, 8);
        halves3.first->addWidget(new QLabel(SealPage::tr("排列")));
        halves3.first->addWidget(rider3Lay, 1);
        halves3.second->addWidget(new QLabel(SealPage::tr("中心位移")));
        halves3.second->addWidget(rider3Dist_, 1);
    }
    {
        // 内环设置卡（用户版式）：内环文字整行；内环 ☐|厚度|距离 与 字号|字距|加粗 两个
        // 三等分行；旋转角度占半行（0~180°，整段文字绕章心旋转）。距离 = 文字中心到章心的
        // 距离（绝对量，与下弧中心位移同口径），跨度按字宽自动推导——不设夹角/偏移参数
        auto *card = addStackCard(box, SealPage::tr("内环设置"));

        innerText_ = new QLineEdit(SealPage::tr("版权所有"));
        innerText_->setAccessibleName(SealPage::tr("内环文字"));
        innerText_->setToolTip(SealPage::tr("沿内环排布的文字，勾「内环」后才显示"));
        innerText_->setObjectName(QStringLiteral("SealInnerText"));
        card->addRow(SealPage::tr("内环文字"), innerText_);

        innerRing_ = ParamCard::makeCheck(QString(), SealPage::tr("在主文字内侧加一圈细环"));
        innerRingWidth_ = ParamCard::makeSpin(1, 20, 2, SealPage::tr("内环环线的粗细（像素）"));
        sealStretchSpin(innerRingWidth_);
        innerRadius_ = ParamCard::makeSpin(0, 460, 71, SealPage::tr("内环半径（像素，内环圆圈的半径大小，0~章半径）"));
        sealStretchSpin(innerRadius_);
        card->addEvenLabeledRow({SealPage::tr("内环"), SealPage::tr("厚度"), SealPage::tr("半径")},
                                {innerRing_, innerRingWidth_, innerRadius_});

        innerFontSize_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("内环文字字号（像素）"));
        sealStretchSpin(innerFontSize_);
        innerSpacing_ = ParamCard::makeSpin(-20, 60, 2, SealPage::tr("内环文字字距（像素，字间空隙，0 = 紧排，负 = 收紧重叠）"));
        sealStretchSpin(innerSpacing_);
        innerBold_ = ParamCard::makeCheck(QString(), SealPage::tr("内环文字加粗"));
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("加粗")},
                                {innerFontSize_, innerSpacing_, innerBold_});

        // 位置（内环内上弧/下弧，独立父级成组，出厂下弧）| 距离（距心距离）两等分
        innerPosTop_ = new QRadioButton(SealPage::tr("上弧"));
        innerPosBottom_ = new QRadioButton(SealPage::tr("下弧"));
        innerPosBottom_->setChecked(true);
        innerPosBox_ = new QWidget;
        auto *posLay = new QHBoxLayout(innerPosBox_);
        posLay->setContentsMargins(0, 0, 0, 0);
        posLay->setSpacing(4);
        posLay->addWidget(innerPosTop_);
        posLay->addWidget(innerPosBottom_);
        posLay->addStretch(1);
        const auto posHalf = card->addSplitHalfRow(true, 8);
        posHalf.first->addWidget(new QLabel(SealPage::tr("位置")));
        posHalf.first->addWidget(innerPosBox_, 1);
        innerDist_ = ParamCard::makeSpin(0, 460, 60, SealPage::tr("内环距离（像素，文字中心到章心的距离，0~章半径）"));
        sealStretchSpin(innerDist_);
        posHalf.second->addWidget(new QLabel(SealPage::tr("距离")));
        posHalf.second->addWidget(innerDist_, 1);

        // 门禁按 objectName 找内环依赖控件（sealwiregate F 节），重排后仍要挂上
        innerRing_->setObjectName(QStringLiteral("SealInnerRing"));
        innerRingWidth_->setObjectName(QStringLiteral("SealInnerRingWidth"));
        innerFontSize_->setObjectName(QStringLiteral("SealInnerFontSize"));
        innerBold_->setObjectName(QStringLiteral("SealInnerBold"));
        innerSpacing_->setObjectName(QStringLiteral("SealInnerSpacing"));
        innerPosBox_->setObjectName(QStringLiteral("SealInnerPosition"));
        innerDist_->setObjectName(QStringLiteral("SealInnerDist"));
    }
    {
        auto *card = addStackCard(box, SealPage::tr("图案与样式"));

        addSealColorRow(card, rColorSwatches_, SealPage::tr("印章颜色"),
                        int(seal::Shape::Round), [this](int shapeIdx, int i) { onSealColorClicked(shapeIdx, i); });

        // 中心图案（下拉）| 图案大小（% 滑杆）两等分
        centerCombo_ = new QComboBox;
        centerCombo_->setAccessibleName(SealPage::tr("中心图案"));
        centerCombo_->setToolTip(SealPage::tr("图案贴图按印章色自动染色"));
        centerCombo_->setIconSize(QSize(24, 24));
        for (int i = 0; i < kPatternCount; ++i) {
            centerCombo_->addItem(SealPage::tr(kPatternNames[i]), i);
            const QString file = QStringLiteral("%1/p%2.png")
                                     .arg(patternDir_)
                                     .arg(i, 2, 10, QLatin1Char('0'));
            if (QFileInfo::exists(file)) {
                // 下拉图标染成经典红（原工具红色 ImageList 的观感）；预览按当前印章色实时染
                const QImage tile(file);
                if (!tile.isNull())
                    centerCombo_->setItemIcon(
                        i, QPixmap::fromImage(
                               seal::tintPatternTile(tile, QColor(0xE6, 0x00, 0x12))));
            }
        }
        centerCombo_->addItem(SealPage::tr("自定义图片"), kPatternImageSentinel);
        centerCombo_->setCurrentIndex(centerCombo_->findData(0));   // 出厂默认 = 首项实心五角星
        ui::hugCombo(centerCombo_, 64);

        // 图案大小滑杆 + 值标签包一层透明容器再进等分行（collect/几何断言按行收集）
        auto *sizeBox = new QWidget;
        sizeBox->setObjectName(QStringLiteral("ActionRow"));
        auto *sizeLay = new QHBoxLayout(sizeBox);
        sizeLay->setContentsMargins(0, 0, 0, 0);
        sizeLay->setSpacing(4);
        const ParamSliderRow centerSz = card->appendSlider(sizeLay, 10, 100, 50, nullptr);
        centerSize_ = centerSz.slider;
        centerSize_->setAccessibleName(SealPage::tr("中心图案大小"));
        centerSize_->setToolTip(SealPage::tr("中心图案占印章半径的比例（%）"));
        card->addEvenLabeledRow({SealPage::tr("中心图案"), SealPage::tr("图案大小")},
                                {centerCombo_, sizeBox});

        centerImgBtn_ = Theme::glyphButton(QStringLiteral("image"), SealPage::tr("导入图片…"));
        centerImgBtn_->setAccessibleName(SealPage::tr("导入中心图片"));
        centerImgBtn_->setToolTip(SealPage::tr("选「自定义图片」后导入中心图"));
        clearImgBtn_ = Theme::glyphButton(QStringLiteral("clear"), SealPage::tr("删除导入"),
                                          SealPage::tr("清掉已导入的中心图片"));
        clearImgBtn_->setAccessibleName(SealPage::tr("删除中心图片"));
        card->addEvenRow({centerImgBtn_, clearImgBtn_}, 5);
        refreshCenterImageEnabled();

        card->addSeparator();

        // 印章厚度 | 双外环 两等分（左半厚度、右半开关）
        ringWidth_ = ParamCard::makeSpin(1, 30, 6, SealPage::tr("外环的线宽（像素）"));
        sealStretchSpin(ringWidth_);
        doubleRing_ = ParamCard::makeCheck(SealPage::tr("双外环"), SealPage::tr("外环再加一圈细环"));
        card->addEvenLabeledRow({SealPage::tr("印章厚度"), QString()},
                                {ringWidth_, doubleRing_});

        // 印章宽度|高度（% 画布，小于 100 = 椭圆章）两等分
        roundW_ = ParamCard::makeSpin(20, 100, 100, SealPage::tr("印章宽度（% 画布，小于 100 = 椭圆章）"));
        sealStretchSpin(roundW_);
        roundH_ = ParamCard::makeSpin(20, 100, 100, SealPage::tr("印章高度（% 画布，小于 100 = 椭圆章）"));
        sealStretchSpin(roundH_);
        card->addEvenLabeledRow({SealPage::tr("印章宽度"), SealPage::tr("印章高度")},
                                {roundW_, roundH_});

        // 输出行统一口径：一行三组
        rWidth_ = ParamCard::makeSpin(100, 2000, 420, SealPage::tr("输出图片宽度（像素）"));
        sealStretchSpin(rWidth_);
        rHeight_ = ParamCard::makeSpin(100, 2000, 420, SealPage::tr("输出图片高度（像素）"));
        sealStretchSpin(rHeight_);
        rDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("写入 PNG 的 DPI，Word 按物理尺寸插入用"));
        sealStretchSpin(rDpi_);
        card->addEvenLabeledRow({SealPage::tr("宽度"), SealPage::tr("高度"), SealPage::tr("输出 DPI")},
                                {rWidth_, rHeight_, rDpi_});

    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

// 圆/椭/方各建一套独立「做旧设置」卡：参数互不共享，切 tab 各读各的值。
// 老化（applyAging：油墨擦除/加深 + 空白噪渍 + 噪线）与斑点腐蚀（applySpotAging
// drawstamp maker 口径圆形擦除斑）两效果可叠加；开关置灰联动。
void SealPage::buildAgingCards()
{
    buildAgingCard(aging_[0]);   // 圆
    buildAgingCard(aging_[2]);   // 椭
    buildAgingCard(aging_[1]);   // 方
    roundBox_->insertWidget(roundBox_->count() - 1, aging_[0].card);
    ellipseBox_->insertWidget(ellipseBox_->count() - 1, aging_[2].card);
    squareBox_->insertWidget(squareBox_->count() - 1, aging_[1].card);
}

void SealPage::buildAgingCard(AgingWidgets &w)
{
    // mm 精度小数框（drawstamp 参数口径：宽度/长度/概率都是小数滑杆）。
    // ⚠️ 不钉宽：等分行三等分后输入框填满本格（与附文/下弧行的 spin 同口径），钉宽必越邻格。
    const auto makeDSpin = [](double lo, double hi, double val, int dec, double step,
                              const QString &tip) {
        auto *spin = new QDoubleSpinBox;
        spin->setRange(lo, hi);
        spin->setValue(val);
        spin->setDecimals(dec);
        spin->setSingleStep(step);
        spin->setToolTip(tip);
        return spin;
    };

    w.card = new ParamCard(SealPage::tr("做旧设置"));
    w.card->setMinimumWidth(kCardMinWidth);

    // 老化（applyAging 站方 applyRoughEffect 口径）与斑点（applySpotAging drawstamp 口径）
    w.aging = ParamCard::makeCheck(SealPage::tr("老化"), SealPage::tr("油墨擦除加深 + 空白噪渍 + 噪线侵蚀"));
    w.level = ParamCard::makeSpin(0, 100, 55, SealPage::tr("老化强度（0~100，越高越残破）"));
    sealStretchSpin(w.level);
    w.card->addEvenLabeledRow({QString(), SealPage::tr("强度")}, {w.aging, w.level});

    w.spot = ParamCard::makeCheck(SealPage::tr("斑点"), SealPage::tr("圆形腐蚀斑（drawstamp maker 口径）"));
    w.spotLevel = ParamCard::makeSpin(0, 100, 50, SealPage::tr("斑点强度（0~100，越高斑越密越狠）"));
    sealStretchSpin(w.spotLevel);
    w.card->addEvenLabeledRow({QString(), SealPage::tr("强度")}, {w.spot, w.spotLevel});

    w.card->addSeparator();

    // 毛边（applyRoughEdge drawstamp 口径）：边界擦除斑 —— 开关|宽度|高度 + 概率|偏移|点数
    w.rough = ParamCard::makeCheck(SealPage::tr("毛边"), SealPage::tr("沿印章边界撒擦除圆斑咬出缺口"));
    w.roughWidth = makeDSpin(0.05, 0.5, 0.2, 2, 0.05, SealPage::tr("毛边宽度（mm，基础斑径）"));
    w.roughHeight = makeDSpin(0.1, 5.0, 5.0, 1, 0.1, SealPage::tr("毛边高度（次级随机深度系数）"));
    w.card->addEvenLabeledRow({QString(), SealPage::tr("宽度"), SealPage::tr("高度")},
                              {w.rough, w.roughWidth, w.roughHeight});
    w.roughProb = makeDSpin(0.0, 1.0, 0.3, 2, 0.05, SealPage::tr("毛边概率（站方口径：值越大缺口越少）"));
    w.roughShift = makeDSpin(-10.0, 10.0, 0.0, 1, 0.5, SealPage::tr("毛边偏移（px，沿边界法线，0 = 贴边界咬半齿，正 = 向外）"));
    w.roughPoints = ParamCard::makeSpin(100, 1000, 360, SealPage::tr("毛边点数（沿边界等分的采样位数量）"));
    sealStretchSpin(w.roughPoints);
    w.card->addEvenLabeledRow({SealPage::tr("概率"), SealPage::tr("偏移"), SealPage::tr("点数")},
                              {w.roughProb, w.roughShift, w.roughPoints});

    w.card->addSeparator();

    // 防伪纹路（applySecurityPattern drawstamp 口径）：环切向擦除短线 = 刻痕断口
    w.sec = ParamCard::makeCheck(SealPage::tr("纹路"), SealPage::tr("环线上刻痕断口（防伪特征）"));
    w.secCount = ParamCard::makeSpin(1, 50, 5, SealPage::tr("纹路数量"));
    sealStretchSpin(w.secCount);
    w.secLength = makeDSpin(0.5, 8.0, 3.0, 1, 0.5, SealPage::tr("纹路长度（mm）"));
    w.card->addEvenLabeledRow({QString(), SealPage::tr("数量"), SealPage::tr("长度")},
                              {w.sec, w.secCount, w.secLength});
    w.secWidth = makeDSpin(0.05, 1.0, 0.15, 2, 0.05, SealPage::tr("纹路宽度（mm，擦除线粗细）"));
    w.secAngle = makeDSpin(0.0, 90.0, 40.0, 0, 5.0, SealPage::tr("角度范围（°，纹路相对环切向的抖动幅度）"));
    w.card->addEvenLabeledRow({SealPage::tr("纹路宽度"), SealPage::tr("角度范围")},
                              {w.secWidth, w.secAngle});
}

AgingWidgets &SealPage::agingFor(seal::Shape shape)
{
    switch (shape) {
    case seal::Shape::Round: return aging_[0];
    case seal::Shape::Square: return aging_[1];
    default: return aging_[2];   // Ellipse（私章无做旧）
    }
}

const AgingWidgets &SealPage::agingFor(seal::Shape shape) const
{
    return const_cast<SealPage *>(this)->agingFor(shape);
}

void SealPage::buildSquareCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    squareBox_ = box;    // 共享「做旧设置」卡的 reparent 目标
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("印章正文"));

        sqText_ = new QLineEdit(SealPage::tr("特普朗印"));
        sqText_->setAccessibleName(SealPage::tr("方形章正文"));
        sqText_->setToolTip(SealPage::tr("按字数自动分格：2~4 字两列、5~9 字三列，每行右→左"));
        card->addRow(SealPage::tr("印章文字"), sqText_);

        sqFontSize_ = ParamCard::makeSpin(0, 200, 0, SealPage::tr("字号（像素），0 = 按格子自动适配"));
        sqFontSize_->setFixedWidth(kSpinWidth);
        sqFontCombo_ = new QComboBox;
        sqFontCombo_->setAccessibleName(SealPage::tr("方形章字体"));
        // 站方方形章字体单：系统四体钉头 + 打包书法/篆隶按站方下拉顺序（缺文件的自动不出现）
        sqFontCombo_->addItem(SealPage::tr("宋体"), QStringLiteral("宋体"));
        sqFontCombo_->addItem(SealPage::tr("楷体"), QStringLiteral("楷体"));
        sqFontCombo_->addItem(SealPage::tr("黑体"), QStringLiteral("黑体"));
        sqFontCombo_->addItem(SealPage::tr("仿宋"), QStringLiteral("仿宋"));
        static constexpr const char *kSquareFontOrder[] = {
            "马善政楷书", "刘建毛草", "龙藏行书", "志莽行草", "峄山碑篆", "青柳隶书",
            "崇羲小篆", "说文解字篆", "中山王篆", "霞鹜篆书",
            "ZCOOL小薇体", "KleeOne手写体", "Shippori古典明朝体", "ZenAntique古印刷体",
        };
        QVector<bool> used(personalFonts_.size(), false);
        for (const char *name : kSquareFontOrder) {
            for (int i = 0; i < personalFonts_.size(); ++i) {
                if (!used[i] && personalFonts_[i].first == QLatin1String(name)) {
                    used[i] = true;
                    sqFontCombo_->addItem(personalFonts_[i].first, personalFonts_[i].second);
                }
            }
        }
        for (int i = 0; i < personalFonts_.size(); ++i) {
            if (!used[i])
                sqFontCombo_->addItem(personalFonts_[i].first, personalFonts_[i].second);
        }
        sqFontCombo_->setCurrentIndex(0);   // 出厂钉「宋体」（站方默认，paramgate 契约稳定）
        ui::hugCombo(sqFontCombo_, 60);
        card->addPairRowContent(SealPage::tr("字号"), sqFontSize_, SealPage::tr("字体"), sqFontCombo_);

        addSealColorRow(card, sqColorSwatches_, SealPage::tr("方形章颜色"),
                        int(seal::Shape::Square), [this](int shapeIdx, int i) { onSealColorClicked(shapeIdx, i); });
    }
    {
        auto *card = addStackCard(box, SealPage::tr("边框与输出"));

        // 边框组一行三等分 + 尺寸|输出 DPI 一行两等分（用户版式；双线边框开关独行行首）
        sqDouble_ = ParamCard::makeCheck(SealPage::tr("双线边框"), SealPage::tr("外边线内再加一圈内边线"));
        sqDouble_->setChecked(true);
        {
            auto *dblRow = card->addRowLayout(6);
            dblRow->addWidget(sqDouble_);
        }
        sqOuter_ = ParamCard::makeSpin(1, 10, 4, SealPage::tr("外边线宽（像素）"));
        sealStretchSpin(sqOuter_);
        sqInner_ = ParamCard::makeSpin(0, 5, 1, SealPage::tr("内边线宽（像素，0 = 不画内线）"));
        sealStretchSpin(sqInner_);
        sqGap_ = ParamCard::makeSpin(0, 30, 3, SealPage::tr("内边线与外边线的间距（像素）"));
        sealStretchSpin(sqGap_);
        card->addEvenLabeledRow({SealPage::tr("外边线"), SealPage::tr("内边线"), SealPage::tr("双线间距")},
                                {sqOuter_, sqInner_, sqGap_});

        // 尺寸档位（站方 180~400px 下拉）：画布 = 尺寸+20（印面四周 10px 透明 padding）。
        // 与私章同款：宽高 spin 隐藏保活喂 binder（ini 契约键不减），挂到页上不进布局
        sqSize_ = new QComboBox;
        sqSize_->setAccessibleName(SealPage::tr("方形章尺寸"));
        sqSize_->setToolTip(SealPage::tr("印面本体边长；画布 = 尺寸 + 20"));
        sqSize_->addItem(SealPage::tr("自定义"), -1);
        for (int size : {180, 200, 220, 240, 280, 320, 400})
            sqSize_->addItem(SealPage::tr("%1 px").arg(size), size);
        sqSize_->setCurrentIndex(sqSize_->findData(240));   // 出厂 = 240（站方表单默认）
        ui::hugCombo(sqSize_, 64);
        sqWidth_ = ParamCard::makeSpin(100, 2000, 260, SealPage::tr("输出图片宽度（像素）"));
        sqHeight_ = ParamCard::makeSpin(100, 2000, 260, SealPage::tr("输出图片高度（像素）"));
        sqWidth_->setParent(this);
        sqHeight_->setParent(this);
        sqWidth_->hide();
        sqHeight_->hide();

        sqDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("写入 PNG 的 DPI，Word 按物理尺寸插入用"));
        sealStretchSpin(sqDpi_);
        card->addEvenLabeledRow({SealPage::tr("尺寸"), SealPage::tr("输出 DPI")}, {sqSize_, sqDpi_});
    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

void SealPage::buildEllipseCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    ellipseBox_ = box;    // 共享「做旧设置」卡的 reparent 目标
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("外圈与中心"));

        eCompany_ = new QLineEdit(SealPage::tr("上海科技有限责任公司"));
        eCompany_->setAccessibleName(SealPage::tr("椭圆章外圈文字"));
        eCompany_->setToolTip(SealPage::tr("沿椭圆弧排布，建议不超过 12 字"));
        card->addRow(SealPage::tr("公司名称"), eCompany_);

        eCompanySize_ = ParamCard::makeSpin(8, 100, 26, SealPage::tr("外圈文字字号（像素）"));
        sealStretchSpin(eCompanySize_);
        eCompanySpacing_ = ParamCard::makeSpin(0, 60, 18, SealPage::tr("外圈文字间距（像素）"));
        sealStretchSpin(eCompanySpacing_);
        eCompanyMargin_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("文字弧相对外环的内缩（像素）"));
        sealStretchSpin(eCompanyMargin_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字间距"), SealPage::tr("边距")},
                                {eCompanySize_, eCompanySpacing_, eCompanyMargin_});

        card->addSeparator();

        eCenterType_ = new QComboBox;
        eCenterType_->setAccessibleName(SealPage::tr("椭圆章中心内容"));
        eCenterType_->addItem(SealPage::tr("★ 五角星"), int(seal::EllipseCenter::Star));
        eCenterType_->addItem(SealPage::tr("自定义文字"), int(seal::EllipseCenter::Text));
        eCenterType_->addItem(SealPage::tr("无"), int(seal::EllipseCenter::None));
        ui::hugCombo(eCenterType_, 64);
        eCenterSize_ = ParamCard::makeSpin(10, 100, 50, SealPage::tr("中心内容大小（五角星半径 = 大小×0.5）"));
        sealStretchSpin(eCenterSize_);
        card->addEvenLabeledRow({SealPage::tr("中心内容"), SealPage::tr("大小")},
                                {eCenterType_, eCenterSize_});

        eCenterText_ = new QLineEdit;
        eCenterText_->setAccessibleName(SealPage::tr("椭圆章中心文字"));
        eCenterText_->setPlaceholderText(SealPage::tr("选「自定义文字」后填写"));
        eCenterText_->setEnabled(false);
        card->addRow(SealPage::tr("中心文字"), eCenterText_);

        eCenterOffsetY_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("中心内容下移（正）/上移（负）的像素"));
        sealStretchSpin(eCenterOffsetY_);
        eCenterOffsetX_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("中心内容右移（正）/左移（负）的像素"));
        sealStretchSpin(eCenterOffsetX_);
        card->addEvenLabeledRow({SealPage::tr("上下偏移"), SealPage::tr("左右偏移")},
                                {eCenterOffsetY_, eCenterOffsetX_});
    }
    {
        auto *card = addStackCard(box, SealPage::tr("章名与防伪码"));

        eStampName_ = new QLineEdit(SealPage::tr("发票专用章"));
        eStampName_->setAccessibleName(SealPage::tr("椭圆章章名"));
        eStampName_->setToolTip(SealPage::tr("中部水平文字，留空则不显示"));
        card->addRow(SealPage::tr("章名"), eStampName_);

        eStampNameSize_ = ParamCard::makeSpin(8, 100, 20, SealPage::tr("章名字号（像素）"));
        sealStretchSpin(eStampNameSize_);
        eStampNameOffsetY_ = ParamCard::makeSpin(-100, 100, 40, SealPage::tr("章名下移（正）/上移（负）的像素"));
        sealStretchSpin(eStampNameOffsetY_);
        eStampNameOffsetX_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("章名右移（正）/左移（负）的像素"));
        sealStretchSpin(eStampNameOffsetX_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("上下"), SealPage::tr("左右")},
                                {eStampNameSize_, eStampNameOffsetY_, eStampNameOffsetX_});

        card->addSeparator();

        eSecurity_ = new QLineEdit(SealPage::tr("01234567890"));
        eSecurity_->setAccessibleName(SealPage::tr("椭圆章防伪码"));
        eSecurity_->setToolTip(SealPage::tr("底部弧排数字，留空则不显示"));
        card->addRow(SealPage::tr("防伪码"), eSecurity_);

        eSecuritySize_ = ParamCard::makeSpin(8, 60, 14, SealPage::tr("防伪码字号（像素）"));
        sealStretchSpin(eSecuritySize_);
        eSecuritySpacing_ = ParamCard::makeSpin(0, 40, 2, SealPage::tr("防伪码间距（像素）"));
        sealStretchSpin(eSecuritySpacing_);
        eSecurityMargin_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("防伪码弧的内缩（像素）"));
        sealStretchSpin(eSecurityMargin_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("间距"), SealPage::tr("边距")},
                                {eSecuritySize_, eSecuritySpacing_, eSecurityMargin_});
    }
    {
        auto *card = addStackCard(box, SealPage::tr("边线与输出"));

        // 一行两参数 = 严格两等分（空名称 = 该半栏只有控件，如「显示内边线」开关）
        eOuterBorder_ = ParamCard::makeSpin(1, 30, 8, SealPage::tr("外边线宽（像素）"));
        sealStretchSpin(eOuterBorder_);
        eShowInner_ = ParamCard::makeCheck(SealPage::tr("显示内边线"), SealPage::tr("外环内侧再加一圈细线"));
        card->addEvenLabeledRow({SealPage::tr("外边线"), QString()},
                                {eOuterBorder_, eShowInner_});

        eInnerBorder_ = ParamCard::makeSpin(1, 20, 1, SealPage::tr("内边线宽（像素）"));
        sealStretchSpin(eInnerBorder_);
        eBorderGap_ = ParamCard::makeSpin(0, 60, 6, SealPage::tr("内边线相对外环的间距（像素）"));
        sealStretchSpin(eBorderGap_);
        eInnerBorder_->setEnabled(false);
        eBorderGap_->setEnabled(false);
        card->addEvenLabeledRow({SealPage::tr("内边线"), SealPage::tr("间距")},
                                {eInnerBorder_, eBorderGap_});

        card->addSeparator();

        addSealColorRow(card, eColorSwatches_, SealPage::tr("椭圆章颜色"),
                        int(seal::Shape::Ellipse), [this](int shapeIdx, int i) { onSealColorClicked(shapeIdx, i); });

        // 输出行统一口径（与圆形/方形章同款）
        eWidth_ = ParamCard::makeSpin(100, 2000, 320, SealPage::tr("输出图片宽度（像素）"));
        sealStretchSpin(eWidth_);
        eHeight_ = ParamCard::makeSpin(100, 2000, 236, SealPage::tr("输出图片高度（像素）"));
        sealStretchSpin(eHeight_);
        eDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("写入 PNG 的 DPI，Word 按物理尺寸插入用"));
        sealStretchSpin(eDpi_);
        ParamCard::hugSpinBare(eWidth_);
        ParamCard::hugSpinBare(eHeight_);
        ParamCard::hugSpinBare(eDpi_);
        card->addEvenLabeledRow({SealPage::tr("宽度"), SealPage::tr("高度"), SealPage::tr("输出 DPI")},
                                {eWidth_, eHeight_, eDpi_});
    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

void SealPage::buildPersonalCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("印面与输出"));

        // 印面模板：4×3 缩略钮阵列（站方同款矩形预览选块，非长条下拉）。
        // ⚠️ 按钮 id 0..11 = 模板号 1..12 = shapes/s01..s12.png（ini 键 pTemplate 语义不变），只许尾部追加。
        static constexpr const char *kTemplateNames[] = {
            "001 随形白文", "002 八角单框",
            "003 随形单框", "004 窄身随形",
            "005 整面白文", "006 四格白文",
            "007 单框朱文", "008 双框四格",
            "009 椭圆白文", "010 随形云纹",
            "011 长条叶形", "012 圆环朱文",
        };
        auto *gridWrap = new QWidget;
        gridWrap->setObjectName(QStringLiteral("ActionRow"));   // 裸容器别吃全局灰底
        auto *grid = new QGridLayout(gridWrap);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(6);
        pTemplateGroup_ = new QButtonGroup(gridWrap);
        pTemplateGroup_->setExclusive(true);
        for (int i = 0; i < 12; ++i) {
            auto *btn = new QPushButton;
            btn->setCheckable(true);
            btn->setChecked(i == 9);   // 出厂 = 010 随形云纹（站方默认）
            btn->setProperty("sealTemplate", true);
            btn->setIconSize(QSize(44, 44));
            btn->setFixedSize(56, 56);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setToolTip(SealPage::tr(kTemplateNames[i]));
            btn->setAccessibleName(SealPage::tr("印面模板 %1").arg(i + 1, 3, 10, QLatin1Char('0')));
            const QString file = QStringLiteral("%1/s%2.png")
                                     .arg(shapesDir_)
                                     .arg(i + 1, 2, 10, QLatin1Char('0'));
            const QImage tile(file);
            if (!tile.isNull()) {
                // 2× 超采样图标（88 画 44），印蜕纹理缩到拇指大小仍可辨
                btn->setIcon(QPixmap::fromImage(
                    tile.scaled(88, 88, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
            } else {
                btn->setText(SealPage::tr("%1").arg(i + 1, 3, 10, QLatin1Char('0')));   // 无资源环境兜底显示编号
            }
            pTemplateGroup_->addButton(btn, i);
            grid->addWidget(btn, i / 4, i % 4);
        }
        card->addRow(SealPage::tr("印面模板"), gridWrap);

        pText_ = new QLineEdit(SealPage::tr("金恩正印"));
        pText_->setAccessibleName(SealPage::tr("私章文字"));
        pText_->setToolTip(SealPage::tr("姓名/闲章内容，最多 4 字，按行右起排布"));
        card->addRow(SealPage::tr("印章文字"), pText_);

        pFontCombo_ = new QComboBox;
        pFontCombo_->setAccessibleName(SealPage::tr("私章字体"));
        pFontCombo_->setToolTip(SealPage::tr("篆隶书法为随软件打包字体（data/seal/fonts），可自行增删文件"));
        // 出厂钉「默认字体」第一项（paramgate 契约稳定，见 fillFontCombo 注释）；打包字体按站方下拉顺序列出（缺文件的自动不出现），文件名茎 = 站方显示名。
        pFontCombo_->addItem(SealPage::tr("默认字体"), QString());
        static constexpr const char *kSiteFontOrder[] = {
            "崇羲小篆", "说文解字篆", "峄山碑篆", "中山王篆", "青柳隶书",
            "马善政楷书", "刘建毛草", "龙藏行书", "志莽行草", "霞鹜篆书",
        };
        QVector<bool> used(personalFonts_.size(), false);
        for (const char *name : kSiteFontOrder) {
            for (int i = 0; i < personalFonts_.size(); ++i) {
                if (!used[i] && personalFonts_[i].first == QLatin1String(name)) {
                    used[i] = true;
                    pFontCombo_->addItem(personalFonts_[i].first, personalFonts_[i].second);
                }
            }
        }
        for (int i = 0; i < personalFonts_.size(); ++i) {
            if (!used[i])
                pFontCombo_->addItem(personalFonts_[i].first, personalFonts_[i].second);
        }
        pFontCombo_->addItem(SealPage::tr("楷体"), QStringLiteral("楷体"));
        pFontCombo_->addItem(SealPage::tr("宋体"), QStringLiteral("宋体"));
        pFontCombo_->addItem(SealPage::tr("黑体"), QStringLiteral("黑体"));
        pFontCombo_->setCurrentIndex(0);
        // 选择字体独占一行（不 hug，拉伸填满整行，站方字体名较长）；其后参数两列等分
        card->addRow(SealPage::tr("选择字体"), pFontCombo_);

        // 文字排版一行三等分 + 尺寸|输出 DPI 一行两等分（用户版式；钉宽全去掉防越邻格）
        pFontSize_ = ParamCard::makeSpin(8, 200, 55, SealPage::tr("印章文字字号（像素）"));
        sealStretchSpin(pFontSize_);
        pSpacingX_ = ParamCard::makeSpin(-50, 100, 0, SealPage::tr("文字左右间距（像素，正 = 拉开列距）"));
        sealStretchSpin(pSpacingX_);
        pSpacingY_ = ParamCard::makeSpin(-50, 100, 10, SealPage::tr("文字上下间距（像素，正 = 拉开行距）"));
        sealStretchSpin(pSpacingY_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("左右间距"), SealPage::tr("上下间距")},
                                {pFontSize_, pSpacingX_, pSpacingY_});

        // 尺寸档位（站方 180~400px 下拉）：画布 = 尺寸+24（印蜕四周 12px 呼吸边）。选档即定画布，
        // 宽高不再外露；pWidth_/pHeight_ 两个 spin 保活喂 binder（ini 契约键不减）与渲染，挂到页上不进布局
        pSize_ = new QComboBox;
        pSize_->setAccessibleName(SealPage::tr("私章尺寸"));
        pSize_->setToolTip(SealPage::tr("印面本体基准尺寸；画布 = 尺寸 + 24"));
        pSize_->addItem(SealPage::tr("自定义"), -1);
        for (int size : {180, 200, 220, 240, 280, 320, 400})
            pSize_->addItem(SealPage::tr("%1 px").arg(size), size);
        pSize_->setCurrentIndex(pSize_->findData(220));   // 出厂 = 220（站方默认）
        ui::hugCombo(pSize_, 64);
        pWidth_ = ParamCard::makeSpin(100, 2000, 244, SealPage::tr("输出图片宽度（像素）"));
        pHeight_ = ParamCard::makeSpin(100, 2000, 244, SealPage::tr("输出图片高度（像素）"));
        pWidth_->setParent(this);
        pHeight_->setParent(this);
        pWidth_->hide();
        pHeight_->hide();

        pDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("写入 PNG 的 DPI，Word 按物理尺寸插入用"));
        sealStretchSpin(pDpi_);
        card->addEvenLabeledRow({SealPage::tr("尺寸"), SealPage::tr("输出 DPI")}, {pSize_, pDpi_});

        // 颜色单独一行（平铺色块，末位「自定义」开取色器）——色块行占宽超过半栏，不塞进两列等分
        addSealColorRow(card, pColorSwatches_, SealPage::tr("私章颜色"),
                        int(seal::Shape::Personal),
                        [this](int shapeIdx, int i) { onSealColorClicked(shapeIdx, i); });
    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

void SealPage::applyTypeUi(seal::Shape shape)
{
    typeStack_->setCurrentIndex(stackIndexFor(shape));
    controlTitle_->setText(shapeTitle(shape));
}

void SealPage::buildTypeBar()
{
    // 顶部类型标签栏：QButtonGroup 互斥 tab（复用 EditPage 的 toolTab 样式）+ 右端保存。
    // ⚠️ 按钮 id = Shape 枚举值 = ini 的 shapePage；显示顺序走 kTypeOrder，栈页号 = 显示序。
    toolBar_ = new QWidget;
    toolBar_->setObjectName(QStringLiteral("SealToolBar"));
    auto *barRow = new QHBoxLayout(toolBar_);
    barRow->setContentsMargins(10, 8, 10, 8);   // 与 EditToolBar 逐项一致（含 QSS 的 toolTab 尺寸）
    barRow->setSpacing(6);

    struct TypeDef { seal::Shape shape; const char *glyph; };
    const TypeDef types[] = {
        {seal::Shape::Round, "stampRound"},
        {seal::Shape::Ellipse, "stampEllipse"},
        {seal::Shape::Square, "stampSquare"},
        {seal::Shape::Personal, "stampPersonal"},
    };
    typeGroup_ = new QButtonGroup(toolBar_);
    typeGroup_->setExclusive(true);
    for (const TypeDef &def : types) {
        auto *btn = new QPushButton(shapeTitle(def.shape));
        btn->setCheckable(true);
        btn->setChecked(def.shape == seal::Shape::Round);
        btn->setProperty("toolTab", true);
        btn->setIconSize(QSize(20, 20));
        // 彩色图标走语义色表；选中态不换色，toolTab 的勾选高亮足够表意（同 EditPage）
        btn->setIcon(Theme::icon(QString::fromLatin1(def.glyph), 20));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QString());   // 外观交给 QSS（toolTab）
        btn->setAccessibleName(shapeTitle(def.shape));
        typeGroup_->addButton(btn, int(def.shape));
        barRow->addWidget(btn);
    }
    barRow->addStretch(1);

    saveBtn_ = Theme::accentButton(QStringLiteral("save"), SealPage::tr("保存印章"),
                                   SealPage::tr("把当前预览的印章另存为透明 PNG"));
    // ⚠️ barAction 必须赶在第一次 polish 之前（构造期）设好；barAction 底色透明，accentButton 的白图标看不见 ⇒ 换 iconDual（无效色 = 语义色表自动取强调蓝）。
    saveBtn_->setIcon(Theme::iconDual(QStringLiteral("save"), 15, QColor(),
                                      QColor(Theme::kTextMuted)));
    saveBtn_->setAccessibleName(SealPage::tr("保存印章"));
    saveBtn_->setProperty("barAction", true);
    connect(saveBtn_, &QPushButton::clicked, this, &SealPage::onSaveAs);
    barRow->addWidget(saveBtn_);

    // 全宽出血：插到基类根布局第 0 行（ParamTabs 已隐藏不占位）
    if (auto *root = qobject_cast<QVBoxLayout *>(layout()))
        root->insertWidget(0, toolBar_);
}

void SealPage::buildWorkArea()
{
    canvas_ = new ImageCanvas;
    // 预览固定整章取景：滚轮缩放关掉（fitView 自动取景不受此开关限制），标题行的缩放按键（适应窗口/1:1）随 zoomControls 一并收掉。
    canvas_->setZoomEnabled(false);
    // 适应窗口时四周各留 32px 呼吸边（fitMargin 是总量 64）——用户反馈预览贴边太满
    canvas_->setFitMargin(64);
    auto *pane = makeCanvasPane(SealPage::tr("印章预览"), canvas_);
    pane->setZoomControlsVisible(false);   // 「适应窗口 / 1:1」两个缩放按键不要

    hintLabel_ = new QLabel(SealPage::tr("透明背景 PNG，可直接插入 Word / WPS；中心图案选「自定义图片」后可导入图。"));
    hintLabel_->setObjectName(QStringLiteral("Hint"));
    hintLabel_->setWordWrap(true);

    auto *left = new QWidget;
    auto *leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 0, 0);
    leftBox->setSpacing(6);
    leftBox->addWidget(pane, 1);
    leftBox->addWidget(hintLabel_);

    // 左预览右参数：固定宽控制区（不再可拖；EditPage 同款三区骨架）；标签栏占了根布局第 0 行且全宽出血，这里的边距补回页四周留白（原基类根边距）。
    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(10);
    body->addWidget(left, 1);
    body->addWidget(controlArea_);
    workArea()->setContentsMargins(10, 7, 10, 8);
    workArea()->addLayout(body, 1);
}

void SealPage::wireSignals()
{
    setBatchTargets(nullptr, {saveBtn_});

    connect(centerImgBtn_, &QPushButton::clicked, this, &SealPage::onPickCenterImage);
    connect(clearImgBtn_, &QPushButton::clicked, this, [this] {
        if (centerImagePath_.isEmpty())
            return;
        centerImagePath_.clear();
        refreshCenterImageEnabled();
        touchParams();
        saveSettings();
    });

    // 标签即形状开关：按钮 id = Shape 枚举值（持久化键 shapePage 存枚举序）；⚠️ idClicked 只在用户点击时发，恢复路径的 setChecked 不会走到这里。
    connect(typeGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        shape_ = seal::Shape(qBound(0, id, 3));
        applyTypeUi(shape_);
        if (binder_.isLoading())
            return;
        touchParams();
        saveSettings();
    });

    const auto schedule = [this] {
        if (binder_.isLoading())
            return;
        touchParams();
    };

    for (QSpinBox *s : {fontSize_, charSpacing_, arcAngle_, textMargin_,
                        bottomSize_, bottomSpacing_, bottomCharWidth_, bottomDist_,
                        rider1Size_, rider2Size_, rider3Size_,
                        rider1Spacing_, rider2Spacing_, rider3Spacing_,
                        rider1CharWidth_, rider2CharWidth_, rider3CharWidth_,
                        rider1Dist_, rider2Dist_, rider3Dist_, innerRingWidth_,
                        innerFontSize_, innerSpacing_, innerRadius_, innerDist_,
                        ringWidth_, roundW_, roundH_, rWidth_, rHeight_, rDpi_,
                        sqOuter_, sqInner_, sqGap_,
                        sqFontSize_,
                        sqWidth_, sqHeight_, sqDpi_, guideLineLength_, guideLineWidth_,
                        guideShift_,
                        eCompanySize_, eCompanySpacing_, eCompanyMargin_, eCenterSize_,
                        eCenterOffsetY_, eCenterOffsetX_, eStampNameSize_, eStampNameOffsetY_,
                        eStampNameOffsetX_, eSecuritySize_, eSecuritySpacing_, eSecurityMargin_,
                        eOuterBorder_, eInnerBorder_, eBorderGap_,
                        eWidth_, eHeight_, eDpi_,
                        pFontSize_, pSpacingX_, pSpacingY_, pWidth_, pHeight_, pDpi_})
        connect(s, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });

    for (QLineEdit *e : {mainText_, bottomText_, rider1_, rider2_, rider3_, innerText_, sqText_,
                         eCompany_, eCenterText_, eStampName_, eSecurity_, pText_})
        connect(e, &QLineEdit::textChanged, this, [schedule] { schedule(); });

    for (QComboBox *c : {fontCombo_, centerCombo_, sqFontCombo_, sqSize_,
                         eCenterType_, pFontCombo_})
        connect(c, &QComboBox::currentIndexChanged, this, [schedule](int) { schedule(); });

    // 百分比滑杆（字符宽/图案大小）：值标签由 appendSlider 自刷新，这里只挂重渲调度
    for (QSlider *sl : {charWidth_, centerSize_})
        connect(sl, &QSlider::valueChanged, this, [schedule](int) { schedule(); });

    const auto syncInnerEnabled = [this](bool on) {
        innerRingWidth_->setEnabled(on);
        innerRadius_->setEnabled(on);
        innerDist_->setEnabled(on);
        innerFontSize_->setEnabled(on);
        innerSpacing_->setEnabled(on);
        innerBold_->setEnabled(on);
        innerPosBox_->setEnabled(on);
        innerText_->setEnabled(on);
    };
    syncInnerEnabled(innerRing_->isChecked());
    connect(innerRing_, &QCheckBox::toggled, this,
            [this, schedule, syncInnerEnabled](bool on) {
                syncInnerEnabled(on);
                schedule();
            });
    connect(doubleRing_, &QCheckBox::toggled, this, [schedule](bool) { schedule(); });
    connect(innerBold_, &QCheckBox::toggled, this, [schedule](bool) { schedule(); });
    // 三个 spin 各自都要进重渲触发，漏一个就是「调了不生效」
    connect(guideLines_, &QCheckBox::toggled, this, [this, schedule](bool on) {
        guideLineLength_->setEnabled(on);
        guideLineWidth_->setEnabled(on);
        guideShift_->setEnabled(on);
        schedule();
    });
    connect(centerCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        refreshCenterImageEnabled();
    });

    // 椭圆章中心内容联动：自定义文字模式才启用文字框与偏移（站方口径：五角星定死中心）
    const auto syncEllipseCenterEnabled = [this](int index) {
        const bool textMode = index == int(seal::EllipseCenter::Text);
        eCenterText_->setEnabled(textMode);
        eCenterOffsetY_->setEnabled(textMode);
        eCenterOffsetX_->setEnabled(textMode);
    };
    syncEllipseCenterEnabled(eCenterType_->currentIndex());
    connect(eCenterType_, &QComboBox::currentIndexChanged, this, syncEllipseCenterEnabled);

    // 椭圆章内边线：未勾选置灰（同内环/对比线口径）
    const auto syncInnerLineEnabled = [this](bool on) {
        eInnerBorder_->setEnabled(on);
        eBorderGap_->setEnabled(on);
    };
    syncInnerLineEnabled(eShowInner_->isChecked());
    connect(eShowInner_, &QCheckBox::toggled, this, [this, schedule, syncInnerLineEnabled](bool on) {
        syncInnerLineEnabled(on);
        schedule();
    });

    // 附文启用开关：未勾 ⇒ 文字/字号/位移整块置灰且不渲染（渲染层按 riderNOn 门控）
    const auto syncRiderOn = [this](QCheckBox *on, std::initializer_list<QWidget *> block) {
        const bool enabled = on->isChecked();
        for (QWidget *w : block)
            w->setEnabled(enabled);
    };
    connect(rider1On_, &QCheckBox::toggled, this, [this, schedule, syncRiderOn](bool) {
        syncRiderOn(rider1On_, {rider1_, rider1Size_, rider1Spacing_, rider1CharWidth_,
                                rider1Arc_, rider1Parallel_, rider1Dist_});
        schedule();
    });
    connect(rider2On_, &QCheckBox::toggled, this, [this, schedule, syncRiderOn](bool) {
        syncRiderOn(rider2On_, {rider2_, rider2Size_, rider2Spacing_, rider2CharWidth_,
                                rider2Arc_, rider2Parallel_, rider2Dist_});
        schedule();
    });
    connect(rider3On_, &QCheckBox::toggled, this, [this, schedule, syncRiderOn](bool) {
        syncRiderOn(rider3On_, {rider3_, rider3Size_, rider3Spacing_, rider3CharWidth_,
                                rider3Arc_, rider3Parallel_, rider3Dist_});
        schedule();
    });
    // 下弧/内环「距心距离」量程 = 章半径（画布/印章厚度变化时重设，越界值由 spin 自动钳回）
    const auto updateRadialDistRanges = [this] {
        const qreal rad = qMin(rWidth_->value(), rHeight_->value()) / 2.0 * 0.86
                          - ringWidth_->value() / 2.0;
        const int maxR = qMax(1, qRound(rad));
        bottomDist_->setRange(0, maxR);
        innerDist_->setRange(0, maxR);
        innerRadius_->setRange(0, maxR);
    };
    for (QSpinBox *s2 : {rWidth_, rHeight_, ringWidth_})
        connect(s2, &QSpinBox::valueChanged, this, updateRadialDistRanges);
    updateRadialDistRanges();

    // 排列单选与中心位移影响渲染：用户点选时重渲（程序化 setChecked 不发 clicked，载入态安全）
    for (QRadioButton *r : {rider1Arc_, rider1Parallel_, rider2Arc_, rider2Parallel_,
                            rider3Arc_, rider3Parallel_, innerPosTop_, innerPosBottom_})
        connect(r, &QRadioButton::clicked, this, [schedule] { schedule(); });

    // 方形章双线边框：未勾选置灰内边线/双线间距（站方 updateInnerBorderState 同款）
    const auto syncSquareInnerEnabled = [this](bool on) {
        sqInner_->setEnabled(on);
        sqGap_->setEnabled(on);
    };
    // 三印章各一套做旧卡：开关置灰联动 + 参数重渲；四效果渲染层依次叠加，套与套互不干扰。
    for (const AgingWidgets &w : aging_) {
        connect(w.aging, &QCheckBox::toggled, this, [this, schedule, w](bool on) {
            w.level->setEnabled(on);
            schedule();
        });
        connect(w.level, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
        connect(w.spot, &QCheckBox::toggled, this, [this, schedule, w](bool on) {
            w.spotLevel->setEnabled(on);
            schedule();
        });
        connect(w.spotLevel, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
        w.level->setEnabled(w.aging->isChecked());
        w.spotLevel->setEnabled(w.spot->isChecked());
        connect(w.rough, &QCheckBox::toggled, this, [this, schedule, w](bool on) {
            w.roughWidth->setEnabled(on);
            w.roughHeight->setEnabled(on);
            w.roughProb->setEnabled(on);
            w.roughShift->setEnabled(on);
            w.roughPoints->setEnabled(on);
            schedule();
        });
        for (QDoubleSpinBox *d : {w.roughWidth, w.roughHeight, w.roughProb, w.roughShift,
                                  w.secLength, w.secWidth, w.secAngle})
            connect(d, &QDoubleSpinBox::valueChanged, this, [schedule](double) { schedule(); });
        for (QSpinBox *s2 : {w.roughPoints, w.secCount})
            connect(s2, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
        connect(w.sec, &QCheckBox::toggled, this, [this, schedule, w](bool on) {
            w.secCount->setEnabled(on);
            w.secLength->setEnabled(on);
            w.secWidth->setEnabled(on);
            w.secAngle->setEnabled(on);
            schedule();
        });
        w.roughWidth->setEnabled(w.rough->isChecked());
        w.roughHeight->setEnabled(w.rough->isChecked());
        w.roughProb->setEnabled(w.rough->isChecked());
        w.roughShift->setEnabled(w.rough->isChecked());
        w.roughPoints->setEnabled(w.rough->isChecked());
        w.secCount->setEnabled(w.sec->isChecked());
        w.secLength->setEnabled(w.sec->isChecked());
        w.secWidth->setEnabled(w.sec->isChecked());
        w.secAngle->setEnabled(w.sec->isChecked());
    }

    syncSquareInnerEnabled(sqDouble_->isChecked());
    connect(sqDouble_, &QCheckBox::toggled, this, [this, schedule, syncSquareInnerEnabled](bool on) {
        syncSquareInnerEnabled(on);
        schedule();
    });
    // 方形章尺寸档位：选档 → 宽高 = 尺寸+20（站方画布口径）；宽高 spin 已隐藏（仅 ini 加载可能改值），
    // 宽高不成对 / 对不上档位仍落「自定义」兜底（与私章同款，qMax 兜 findData 的 -1）
    connect(sqSize_, &QComboBox::currentIndexChanged, this, [this](int index) {
        const int size = sqSize_->itemData(index).toInt();
        if (size <= 0 || binder_.isLoading())
            return;
        sqWidth_->setValue(size + 20);
        sqHeight_->setValue(size + 20);
    });
    const auto syncSqSizeCombo = [this] {
        if (sqWidth_->value() != sqHeight_->value())
            sqSize_->setCurrentIndex(0);
        else
            sqSize_->setCurrentIndex(qMax(0, sqSize_->findData(sqWidth_->value() - 20)));
    };
    syncSqSizeCombo();
    connect(sqWidth_, &QSpinBox::valueChanged, sqSize_, [syncSqSizeCombo](int) { syncSqSizeCombo(); });
    connect(sqHeight_, &QSpinBox::valueChanged, sqSize_, [syncSqSizeCombo](int) { syncSqSizeCombo(); });

    // 私章印面模板：点缩略钮切模板（按钮 id 0..11 = 模板号-1，paramsFromUi 读 checkedId）
    connect(pTemplateGroup_, &QButtonGroup::idClicked, this, [this](int) {
        if (binder_.isLoading())
            return;
        touchParams();
        saveSettings();
    });

    // 私章尺寸档位：选档 → 宽高 = 尺寸+24（站方画布口径）；宽高 spin 已隐藏（仅 ini 加载可能改值），
    // 宽高不成对 / 对不上档位仍落「自定义」兜底。⚠️ 下标 0 = 自定义（data -1），选它不改动宽高
    connect(pSize_, &QComboBox::currentIndexChanged, this, [this](int index) {
        const int size = pSize_->itemData(index).toInt();
        if (size <= 0 || binder_.isLoading())
            return;
        pWidth_->setValue(size + 24);
        pHeight_->setValue(size + 24);
    });
    const auto syncPSizeCombo = [this] {
        // 宽高不成对 / 对不上任何档位都落「自定义」（qMax 兜住 findData 的 -1，否则 setCurrentIndex(-1) 会让下拉变成无选中态，下次 +1 还停在空档）
        if (pWidth_->value() != pHeight_->value())
            pSize_->setCurrentIndex(0);
        else
            pSize_->setCurrentIndex(qMax(0, pSize_->findData(pWidth_->value() - 24)));
    };
    syncPSizeCombo();
    connect(pWidth_, &QSpinBox::valueChanged, pSize_, [syncPSizeCombo](int) { syncPSizeCombo(); });
    connect(pHeight_, &QSpinBox::valueChanged, pSize_, [syncPSizeCombo](int) { syncPSizeCombo(); });

    setupParamDebounce(kAutoPreviewMs);
    setupParamSaving();
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        if (hasRendered_)
            onRender();
    });

    bindParams();
}

// binder 键表 = ini 契约（49 r* + 12 s* + 25 e* + 11 p* + 3×15 做旧独立 + shapePage + 2 path）；顺序无关，但必须在 loadSettings 之前建好；
// ⚠️ 只增不减——删键/改键要重冻 paramgate 基线。
void SealPage::bindParams()
{
    binder_.bind("rMainText", mainText_);
    binder_.bind("rBottomText", bottomText_);
    binder_.bind("rBottomSize", bottomSize_);
    binder_.bind("rBottomSpacing", bottomSpacing_);
    binder_.bind("rBottomCharWidth", bottomCharWidth_);
    binder_.bind("rBottomCenterDist", bottomDist_);   // 旧 rBottomDist 曾是环底偏移语义，改名弃旧值
    binder_.bind("rGuideLines", guideLines_);
    binder_.bind("rGuideLineLength", guideLineLength_);
    binder_.bind("rGuideLineWidth", guideLineWidth_);
    binder_.bind("rGuideShift", guideShift_);
    binder_.bind("rRider1", rider1_);
    binder_.bind("rRider2", rider2_);
    binder_.bind("rRider3", rider3_);
    binder_.bind("rRider1Size", rider1Size_);
    binder_.bind("rRider2Size", rider2Size_);
    binder_.bind("rRider3Size", rider3Size_);
    binder_.bind("rRider1Spacing", rider1Spacing_);
    binder_.bind("rRider2Spacing", rider2Spacing_);
    binder_.bind("rRider3Spacing", rider3Spacing_);
    binder_.bind("rRider1CharWidth", rider1CharWidth_);
    binder_.bind("rRider2CharWidth", rider2CharWidth_);
    binder_.bind("rRider3CharWidth", rider3CharWidth_);
    binder_.bind("rRider1Dist", rider1Dist_);
    binder_.bind("rRider2Dist", rider2Dist_);
    binder_.bind("rRider3Dist", rider3Dist_);
    binder_.bind("rRider1On", rider1On_);
    binder_.bind("rRider2On", rider2On_);
    binder_.bind("rRider3On", rider3On_);
    // 做旧按印章独立（圆 r* / 方 s* / 椭 e* 各一套 15 键；私章无做旧）
    const auto bindAging = [this](const char *p, const AgingWidgets &w) {
        const QByteArray pre(p);
        binder_.bind((pre + "Aging").constData(), w.aging);
        binder_.bind((pre + "AgingLevel").constData(), w.level);
        binder_.bind((pre + "Spot").constData(), w.spot);
        binder_.bind((pre + "SpotLevel").constData(), w.spotLevel);
        binder_.bind((pre + "RoughEdge").constData(), w.rough);
        binder_.bind((pre + "RoughEdgeWidth").constData(), w.roughWidth);
        binder_.bind((pre + "RoughEdgeHeight").constData(), w.roughHeight);
        binder_.bind((pre + "RoughEdgeProbability").constData(), w.roughProb);
        binder_.bind((pre + "RoughEdgeOffset").constData(), w.roughShift);
        binder_.bind((pre + "RoughEdgePoints").constData(), w.roughPoints);
        binder_.bind((pre + "SecurityPattern").constData(), w.sec);
        binder_.bind((pre + "SecurityPatternCount").constData(), w.secCount);
        binder_.bind((pre + "SecurityPatternLength").constData(), w.secLength);
        binder_.bind((pre + "SecurityPatternWidth").constData(), w.secWidth);
        binder_.bind((pre + "SecurityPatternAngleRange").constData(), w.secAngle);
    };
    bindAging("r", aging_[0]);
    bindAging("s", aging_[1]);
    bindAging("e", aging_[2]);
    binder_.bind("rInnerText", innerText_);
    binder_.bind("rFont", fontCombo_);
    binder_.bind("rFontSize", fontSize_);
    binder_.bind("rCharSpacing", charSpacing_);
    binder_.bind("rCharWidth", charWidth_);
    binder_.bind("rArcAngle", arcAngle_);
    binder_.bind("rTextMargin", textMargin_);

    // 附文排列改单选对（逐条独立）：bindValue 手写读写，写侧程序化 setChecked 不发 clicked
    const auto bindRiderLayout = [this](const char *key, QRadioButton *arc,
                                        QRadioButton *parallel) {
        binder_.bindValue(key,
                          [arc] {
                              return QVariant(arc->isChecked()
                                                  ? int(seal::RiderLayout::Arc)
                                                  : int(seal::RiderLayout::Parallel));
                          },
                          [arc, parallel](const QVariant &v) {
                              const bool isArc = v.toInt() == int(seal::RiderLayout::Arc);
                              arc->setChecked(isArc);
                              parallel->setChecked(!isArc);
                          });
    };
    bindRiderLayout("rRider1Layout", rider1Arc_, rider1Parallel_);
    bindRiderLayout("rRider2Layout", rider2Arc_, rider2Parallel_);
    bindRiderLayout("rRider3Layout", rider3Arc_, rider3Parallel_);
    binder_.bind("rInnerRing", innerRing_);
    binder_.bind("rInnerRingWidth", innerRingWidth_);
    binder_.bind("rInnerTextSize", innerFontSize_);
    binder_.bind("rInnerBold", innerBold_);
    binder_.bind("rInnerSpacing", innerSpacing_);
    binder_.bind("rInnerRadius", innerRadius_);
    binder_.bind("rInnerDist", innerDist_);
    binder_.bindValue("rInnerPos",
                      [this] {
                          return QVariant(innerPosBottom_->isChecked()
                                              ? int(seal::InnerPos::Bottom)
                                              : int(seal::InnerPos::Top));
                      },
                      [this](const QVariant &v) {
                          const bool top = v.toInt() == int(seal::InnerPos::Top);
                          innerPosTop_->setChecked(top);
                          innerPosBottom_->setChecked(!top);
                      });
    // 颜色键走 bindValue（成员 QColor ⇄ sealColorState 的串格式）：键名与取值格式与旧下拉时代一致，
    // ini 旧值无损加载，paramgate 基线字节不变；写回后色块行要回填选中态。
    binder_.bindValue("rColor",
                      [this] { return QVariant(sealColorState(color_)); },
                      [this](const QVariant &v) {
                          const QColor c(v.toString());
                          if (c.isValid()) {
                              color_ = c;
                              syncSealSwatches();
                          }
                      });
    binder_.bind("rCenter", centerCombo_);
    binder_.bind("rCenterSize", centerSize_);
    binder_.bind("rDoubleRing", doubleRing_);
    binder_.bind("rRingWidth", ringWidth_);
    binder_.bind("rRoundW", roundW_);
    binder_.bind("rRoundH", roundH_);
    binder_.bind("rWidth", rWidth_);
    binder_.bind("rHeight", rHeight_);
    binder_.bind("rDpi", rDpi_);

    binder_.bind("sText", sqText_);
    binder_.bind("sFontSize", sqFontSize_);
    binder_.bind("sFont", sqFontCombo_);
    binder_.bindValue("sColor",
                      [this] { return QVariant(sealColorState(sqColor_)); },
                      [this](const QVariant &v) {
                          const QColor c(v.toString());
                          if (c.isValid()) {
                              sqColor_ = c;
                              syncSealSwatches();
                          }
                      });
    binder_.bind("sDoubleBorder", sqDouble_);
    binder_.bind("sOuterBorder", sqOuter_);
    binder_.bind("sInnerBorder", sqInner_);
    binder_.bind("sBorderGap", sqGap_);
    binder_.bind("sSize", sqSize_);
    binder_.bind("sWidth", sqWidth_);
    binder_.bind("sHeight", sqHeight_);
    binder_.bind("sDpi", sqDpi_);

    // 椭圆章（e*，27 键）
    binder_.bind("eCompany", eCompany_);
    binder_.bind("eCompanySize", eCompanySize_);
    binder_.bind("eCompanySpacing", eCompanySpacing_);
    binder_.bind("eCompanyMargin", eCompanyMargin_);
    binder_.bind("eCenterType", eCenterType_);
    binder_.bind("eCenterText", eCenterText_);
    binder_.bind("eCenterSize", eCenterSize_);
    binder_.bind("eCenterOffsetY", eCenterOffsetY_);
    binder_.bind("eCenterOffsetX", eCenterOffsetX_);
    binder_.bind("eStampName", eStampName_);
    binder_.bind("eStampNameSize", eStampNameSize_);
    binder_.bind("eStampNameOffsetY", eStampNameOffsetY_);
    binder_.bind("eStampNameOffsetX", eStampNameOffsetX_);
    binder_.bind("eSecurity", eSecurity_);
    binder_.bind("eSecuritySize", eSecuritySize_);
    binder_.bind("eSecuritySpacing", eSecuritySpacing_);
    binder_.bind("eSecurityMargin", eSecurityMargin_);
    binder_.bind("eOuterBorder", eOuterBorder_);
    binder_.bind("eShowInner", eShowInner_);
    binder_.bind("eInnerBorder", eInnerBorder_);
    binder_.bind("eBorderGap", eBorderGap_);
    binder_.bindValue("eColor",
                      [this] { return QVariant(sealColorState(eColor_)); },
                      [this](const QVariant &v) {
                          const QColor c(v.toString());
                          if (c.isValid()) {
                              eColor_ = c;
                              syncSealSwatches();
                          }
                      });
    binder_.bind("eWidth", eWidth_);
    binder_.bind("eHeight", eHeight_);
    binder_.bind("eDpi", eDpi_);

    // 私章（p*，11 键；pTemplate 存按钮 id 0..11 = 模板号-1，paramsFromUi 里 +1）
    binder_.bindValue("pTemplate", [this] { return pTemplateGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          const int i = qBound(0, v.toInt(), 11);
                          QSignalBlocker block(pTemplateGroup_);
                          if (auto *btn = pTemplateGroup_->button(i))
                              btn->setChecked(true);
                      });
    binder_.bind("pText", pText_);
    binder_.bind("pFont", pFontCombo_);
    binder_.bind("pFontSize", pFontSize_);
    binder_.bind("pSpacingX", pSpacingX_);
    binder_.bind("pSpacingY", pSpacingY_);
    binder_.bindValue("pColor",
                      [this] { return QVariant(sealColorState(pColor_)); },
                      [this](const QVariant &v) {
                          const QColor c(v.toString());
                          if (c.isValid()) {
                              pColor_ = c;
                              syncSealSwatches();
                          }
                      });
    binder_.bind("pSize", pSize_);
    binder_.bind("pWidth", pWidth_);
    binder_.bind("pHeight", pHeight_);
    binder_.bind("pDpi", pDpi_);

    // shapePage 存 Shape 枚举序（旧 ini 0=圆/1=方语义不变；2=椭圆 3=私章 为新增值）
    binder_.bindValue("shapePage", [this] { return typeGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          const int s = qBound(0, v.toInt(), 3);
                          // 自己的 QButtonGroup 没有 ParamTabs 的挂载依赖，可以直接挡信号；
                          // idClicked 只发在用户点击上，setChecked 本身就不会触发切换槽。
                          QSignalBlocker block(typeGroup_);
                          if (auto *btn = typeGroup_->button(s))
                              btn->setChecked(true);
                          shape_ = seal::Shape(s);
                          applyTypeUi(shape_);
                      });

    binder_.bindPath("centerImagePath");
    binder_.bindPath("outDir");
}

// ── 参数读取（控件 → seal::Params）────────────────────────

seal::Params SealPage::paramsFromUi() const
{
    seal::Params p;
    p.shape = shape_;
    p.color = color_;
    p.fontFamily = fontCombo_ ? fontCombo_->currentData().toString() : QString();
    p.width = rWidth_->value();
    p.height = rHeight_->value();
    p.dpi = rDpi_->value();

    p.round.mainText = mainText_->text();
    p.round.arcAngle = arcAngle_->value();
    p.round.textMargin = textMargin_->value();
    p.round.fontSize = fontSize_->value();
    p.round.charSpacing = charSpacing_->value();
    p.round.charWidth = charWidth_->value();
    p.round.bottomText = bottomText_->text();
    p.round.bottomSize = bottomSize_->value();
    p.round.bottomSpacing = bottomSpacing_->value();
    p.round.bottomCharWidth = bottomCharWidth_->value();
    p.round.bottomDist = bottomDist_->value();
    p.round.guideLines = guideLines_->isChecked();
    p.round.guideLineLength = guideLineLength_->value();
    p.round.guideLineWidth = guideLineWidth_->value();
    p.round.guideShift = guideShift_->value();
    p.round.rider1 = rider1_->text();
    p.round.rider2 = rider2_->text();
    p.round.rider3 = rider3_->text();
    p.round.rider1Size = rider1Size_->value();
    p.round.rider2Size = rider2Size_->value();
    p.round.rider3Size = rider3Size_->value();
    p.round.rider1Spacing = rider1Spacing_->value();
    p.round.rider2Spacing = rider2Spacing_->value();
    p.round.rider3Spacing = rider3Spacing_->value();
    p.round.rider1CharWidth = rider1CharWidth_->value();
    p.round.rider2CharWidth = rider2CharWidth_->value();
    p.round.rider3CharWidth = rider3CharWidth_->value();
    p.round.rider1Layout = rider1Arc_->isChecked() ? seal::RiderLayout::Arc
                                                   : seal::RiderLayout::Parallel;
    p.round.rider2Layout = rider2Arc_->isChecked() ? seal::RiderLayout::Arc
                                                   : seal::RiderLayout::Parallel;
    p.round.rider3Layout = rider3Arc_->isChecked() ? seal::RiderLayout::Arc
                                                   : seal::RiderLayout::Parallel;
    p.round.rider1Dist = rider1Dist_->value();
    p.round.rider2Dist = rider2Dist_->value();
    p.round.rider3Dist = rider3Dist_->value();
    p.round.rider1On = rider1On_->isChecked();
    p.round.rider2On = rider2On_->isChecked();
    p.round.rider3On = rider3On_->isChecked();
    p.round.innerRing = innerRing_->isChecked();
    p.round.innerRingWidth = innerRingWidth_->value();
    p.round.innerText = innerText_->text();
    p.round.innerFontSize = innerFontSize_->value();
    p.round.innerBold = innerBold_->isChecked();
    p.round.innerSpacing = innerSpacing_->value();
    p.round.innerRadius = innerRadius_->value();
    p.round.innerDist = innerDist_->value();
    p.round.innerPos = innerPosBottom_->isChecked() ? seal::InnerPos::Bottom
                                                    : seal::InnerPos::Top;
    p.round.doubleRing = doubleRing_->isChecked();
    p.round.ringWidth = ringWidth_->value();
    p.round.roundW = roundW_->value();
    p.round.roundH = roundH_->value();
    const int rawCenter = centerCombo_->currentData().toInt();
    if (rawCenter == kPatternImageSentinel) {
        p.round.center = seal::CenterPattern::Image;
        p.round.imagePath = centerImagePath_;
    } else {
        p.round.center = seal::CenterPattern::Preset;
        p.round.centerPreset = qBound(0, rawCenter, kPatternCount - 1);
    }
    p.round.centerSize = centerSize_->value();
    p.patternDir = patternDir_;
    p.shapesDir = shapesDir_;

    // 方形章（站方口径：字号 0=自动、双线边框组、老化；颜色/字体/尺寸各管各的）
    p.square.text = sqText_->text();
    p.square.fontSize = sqFontSize_->value();
    p.square.doubleBorder = sqDouble_->isChecked();
    p.square.outerBorder = sqOuter_->value();
    p.square.innerBorder = sqInner_->value();
    p.square.borderGap = sqGap_->value();
    // 每枚印章的做旧参数各读各的一套控件，互不串扰。
    const auto fillAging = [](auto &dst, const AgingWidgets &w) {
        dst.edge.roughEdge = w.rough->isChecked();
        dst.edge.roughEdgeWidth = w.roughWidth->value();
        dst.edge.roughEdgeHeight = w.roughHeight->value();
        dst.edge.roughEdgeProbability = w.roughProb->value();
        dst.edge.roughEdgeShift = w.roughShift->value();
        dst.edge.roughEdgePoints = w.roughPoints->value();
        dst.edge.securityPattern = w.sec->isChecked();
        dst.edge.securityPatternCount = w.secCount->value();
        dst.edge.securityPatternLength = w.secLength->value();
        dst.edge.securityPatternWidth = w.secWidth->value();
        dst.edge.securityPatternAngleRange = w.secAngle->value();
        dst.aging = w.aging->isChecked();
        dst.agingLevel = w.level->value();
        dst.spotAging = w.spot->isChecked();
        dst.spotLevel = w.spotLevel->value();
    };
    fillAging(p.round, aging_[0]);
    fillAging(p.square, aging_[1]);
    fillAging(p.ellipse, aging_[2]);

    // 椭圆章（复刻 raybyte 椭圆章：本体 = 输出尺寸 - 20 padding，几何在算法层）
    p.ellipse.company = eCompany_->text();
    p.ellipse.companySize = eCompanySize_->value();
    p.ellipse.companySpacing = eCompanySpacing_->value();
    p.ellipse.companyMargin = eCompanyMargin_->value();
    p.ellipse.centerType = seal::EllipseCenter(eCenterType_->currentData().toInt());
    p.ellipse.centerText = eCenterText_->text();
    p.ellipse.centerSize = eCenterSize_->value();
    p.ellipse.centerOffsetY = eCenterOffsetY_->value();
    p.ellipse.centerOffsetX = eCenterOffsetX_->value();
    p.ellipse.stampName = eStampName_->text();
    p.ellipse.stampNameSize = eStampNameSize_->value();
    p.ellipse.stampNameOffsetY = eStampNameOffsetY_->value();
    p.ellipse.stampNameOffsetX = eStampNameOffsetX_->value();
    p.ellipse.security = eSecurity_->text();
    p.ellipse.securitySize = eSecuritySize_->value();
    p.ellipse.securitySpacing = eSecuritySpacing_->value();
    p.ellipse.securityMargin = eSecurityMargin_->value();
    p.ellipse.outerBorder = eOuterBorder_->value();
    p.ellipse.showInner = eShowInner_->isChecked();
    p.ellipse.innerBorder = eInnerBorder_->value();
    p.ellipse.borderGap = eBorderGap_->value();

    // 私章篆刻（模板按钮 id +1 = 模板号；字体沿用系统字体下拉口径）
    p.personal.templateId = pTemplateGroup_->checkedId() + 1;
    p.personal.text = pText_->text();
    p.personal.fontSize = pFontSize_->value();
    p.personal.spacingX = pSpacingX_->value();
    p.personal.spacingY = pSpacingY_->value();

    // 各类型页各管各的颜色/尺寸（椭圆章字体沿用「字体与排版」卡的印章字体）
    switch (shape_) {
    case seal::Shape::Round:
        break;
    case seal::Shape::Square:
        p.color = sqColor_;
        p.fontFamily = sqFontCombo_->currentData().toString();
        p.width = sqWidth_->value();
        p.height = sqHeight_->value();
        p.dpi = sqDpi_->value();
        break;
    case seal::Shape::Ellipse:
        p.color = eColor_;
        p.width = eWidth_->value();
        p.height = eHeight_->value();
        p.dpi = eDpi_->value();
        break;
    case seal::Shape::Personal:
        p.color = pColor_;
        p.fontFamily = pFontCombo_->currentData().toString();
        p.width = pWidth_->value();
        p.height = pHeight_->value();
        p.dpi = pDpi_->value();
        break;
    }
    return p;
}

// ── 颜色与中心图案 ────────────────────────────────────────

// 四个 tab 的颜色平铺色块按成员色回填选中态：命中预设高亮该块，未命中高亮末位「自定义」。
void SealPage::syncSealSwatches()
{
    struct Row {
        const QVector<QPushButton *> *swatches;
        const QColor *color;
    };
    const Row rows[] = {{&rColorSwatches_, &color_}, {&sqColorSwatches_, &sqColor_},
                        {&eColorSwatches_, &eColor_}, {&pColorSwatches_, &pColor_}};
    for (const Row &r : rows) {
        int hit = kColorPresetCount;
        for (int i = 0; i < kColorPresetCount; ++i) {
            if (QColor(QLatin1String(kColorPresets[i].hex)) == *r.color) {
                hit = i;
                break;
            }
        }
        for (int i = 0; i <= kColorPresetCount; ++i) {
            QPushButton *sw = r.swatches->at(i);
            const bool on = i == hit;
            const bool preset = i < kColorPresetCount;
            sw->setChecked(on);
            sw->setStyleSheet(cardSwatchStyle(preset ? QColor(QLatin1String(kColorPresets[i].hex)).rgba()
                                                     : QRgb(0),
                                             preset, on));
        }
    }
}

// 颜色色块点击（shapeIdx = Shape 序，index = 色块位；末位 = 自定义开取色器）。
void SealPage::onSealColorClicked(int shapeIdx, int index)
{
    QColor &target = shapeIdx == int(seal::Shape::Square) ? sqColor_
        : shapeIdx == int(seal::Shape::Ellipse) ? eColor_
        : shapeIdx == int(seal::Shape::Personal) ? pColor_
        : color_;
    if (index == kColorPresetCount) {
        // 末位「自定义」：开取色器；用户取消的话没有赋值，回填选中态恢复高亮
        const QColor c = ColorPickerDialog::getColor(target, this, SealPage::tr("选择印章颜色"));
        if (c.isValid()) {
            target = c;
            touchParams();
            saveSettings();
        }
        syncSealSwatches();
        return;
    }
    target = QColor(QLatin1String(kColorPresets[index].hex));
    syncSealSwatches();
    touchParams();
    saveSettings();
}

void SealPage::refreshCenterImageEnabled()
{
    if (!centerCombo_ || !centerImgBtn_)
        return;
    const bool imageMode = centerCombo_->currentData().toInt() == kPatternImageSentinel;
    centerImgBtn_->setEnabled(imageMode);
    if (clearImgBtn_)
        clearImgBtn_->setEnabled(imageMode && !centerImagePath_.isEmpty());
}

void SealPage::onPickCenterImage()
{
    const QString path = QFileDialog::getOpenFileName(
        this, SealPage::tr("选择中心图片"), QFileInfo(centerImagePath_).absolutePath(),
        SealPage::tr("图片 (*.jpg *.jpeg *.png *.bmp *.webp);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    centerImagePath_ = path;
    touchParams();
    saveSettings();
}

// ── 渲染与保存 ────────────────────────────────────────────

void SealPage::onRender()
{
    // 渲染前兜底：预设回填/程序改选字体可能被 QSignalBlocker 挡掉换选钩子，这里补注册
    ensureSelectedBundledFonts();
    if (renderRunning_) {
        renderPending_ = true;
        return;
    }

    const seal::Params p = paramsFromUi();
    const QString problem = seal::validate(p);
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, SealPage::tr("参数不合适"), problem);
        return;
    }

    renderRunning_ = true;
    renderPending_ = false;
    setBusy(true);

    // ⚠️ 本任务很短（一次几百毫秒），不提供停止按钮，只保证同一时刻只有一个在跑
    renderJob_.start([p] { return seal::render(p); });
}

void SealPage::onRenderFinished()
{
    seal::Result r;
    if (renderJob_.resultCount() > 0)
        r = renderJob_.result();
    else
        r.error = SealPage::tr("渲染过程发生异常");
    renderRunning_ = false;

    if (!r.error.isEmpty()) {
        setBusy(false);
        QMessageBox::warning(this, SealPage::tr("生成失败"), r.error);
        if (renderPending_)
            onRender();
        return;
    }

    preview_ = r.image;
    hasRendered_ = true;
    canvas_->setImage(preview_);
    setBusy(false);

    if (renderPending_)
        onRender();
}

void SealPage::onSaveAs()
{
    // 预览尚未生成时（极端情况：进页即点保存）当场同步渲一次——单章渲染几百毫秒内，可接受
    if (preview_.isNull()) {
        const seal::Result r = seal::render(paramsFromUi());
        if (!r.error.isEmpty()) {
            QMessageBox::warning(this, SealPage::tr("生成失败"), r.error);
            return;
        }
        preview_ = r.image;
    }
    const QString base = QStringLiteral("印章-%1").arg(shapeShortName(shape_));
    const QString def = outDir_ + QLatin1Char('/') + base + QStringLiteral(".png");
    const QString file = QFileDialog::getSaveFileName(this, SealPage::tr("保存印章"), def,
                                                      SealPage::tr("PNG 图片 (*.png)"));
    if (file.isEmpty())
        return;
    if (!preview_.save(file, "PNG")) {
        QMessageBox::warning(this, SealPage::tr("保存失败"),
                             SealPage::tr("写不进这个文件：\n%1").arg(file));
        return;
    }
    // 记住这次存的目录，下次另存为默认落在这
    outDir_ = QFileInfo(file).absolutePath();
    saveSettings();
}

void SealPage::setBusy(bool busy)
{
    setBatchRunning(busy);
}

// ── 状态持久化 ────────────────────────────────────────────

void SealPage::applyState(const QHash<QString, QVariant> &state)
{
    binder_.apply(state);
    shape_ = seal::Shape(qBound(0, typeGroup_->checkedId(), 3));
}

void SealPage::loadSettings()
{
    applyState(binder_.load());

    centerImagePath_ = binder_.path("centerImagePath");
    outDir_ = binder_.path("outDir");
    if (outDir_.isEmpty())
        outDir_ = AppConfig::rootDir() + QStringLiteral("/output");

    refreshCenterImageEnabled();
}

void SealPage::saveSettings()
{
    binder_.setPath("centerImagePath", centerImagePath_);
    binder_.setPath("outDir", outDir_);
    binder_.save();
}
