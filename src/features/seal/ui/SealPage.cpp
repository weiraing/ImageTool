#include "features/seal/ui/SealPage.h"

#include "core/config/AppConfig.h"
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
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
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {

constexpr int kAutoPreviewMs = 500;
// 右侧参数区固定宽（同 EditPage 的控制区思路：固定宽不让预览被挤）。
// 360 而非 EditPage 的 300：本页参数多是成对 spinbox 同行，取原分栏初始宽度。
constexpr int kControlWidth = 360;
constexpr int kCardMinWidth = 280;   // 卡片最小宽 = 控制区宽 - 区块左右边距，兜住最挤的成对行

// ── 常量契约表（改任何一张表前先读注释）──────────────────

// 常见印章色。末项「自定义…」的 data 是空串 —— 用「空 / 非空」区分预设与自定义（表里加减颜色不用改判断）。
struct ColorPreset {
    const char *name;
    const char *hex;
};
constexpr ColorPreset kColorPresets[] = {
    {"红", "#E60012"}, {"蓝", "#0070C0"}, {"绿", "#00B050"}, {"紫", "#7030A0"},
};
constexpr int kColorPresetCount = 4;
constexpr const char *kColorCustomLabel = QT_TRANSLATE_NOOP("SealPage", "自定义…");

// 中心图案预设名（贴图从原工具 ImageList 提取，resources/seal/patterns/p00..p24）。
// ⚠️ 顺序即贴图索引即 ini 契约（= 原工具下拉顺序，已用原软件逐项选中截图核对），只许在表尾追加。
// 0 号 = 实心五角星（原工具出厂默认），24 号 = 空白贴图（即「无图案」）。
constexpr const char *kPatternNames[] = {
    QT_TRANSLATE_NOOP("SealPage", "五角星·实心"),
    QT_TRANSLATE_NOOP("SealPage", "圆形徽章·一"),
    QT_TRANSLATE_NOOP("SealPage", "圆形徽章·二"),
    QT_TRANSLATE_NOOP("SealPage", "圆形徽章·三"),
    QT_TRANSLATE_NOOP("SealPage", "花环徽·一"),
    QT_TRANSLATE_NOOP("SealPage", "齿轮徽"),
    QT_TRANSLATE_NOOP("SealPage", "花环徽·二"),
    QT_TRANSLATE_NOOP("SealPage", "中国地图"),
    QT_TRANSLATE_NOOP("SealPage", "圆环徽·一"),
    QT_TRANSLATE_NOOP("SealPage", "圆环徽·二"),
    QT_TRANSLATE_NOOP("SealPage", "五角星·描边"),
    QT_TRANSLATE_NOOP("SealPage", "翼形徽"),
    QT_TRANSLATE_NOOP("SealPage", "星形徽·一"),
    QT_TRANSLATE_NOOP("SealPage", "星形徽·二"),
    QT_TRANSLATE_NOOP("SealPage", "圆形徽章·四"),
    QT_TRANSLATE_NOOP("SealPage", "圆形徽章·五"),
    QT_TRANSLATE_NOOP("SealPage", "团花徽·一"),
    QT_TRANSLATE_NOOP("SealPage", "团花徽·二"),
    QT_TRANSLATE_NOOP("SealPage", "团花徽·三"),
    QT_TRANSLATE_NOOP("SealPage", "镰刀锤子·一"),
    QT_TRANSLATE_NOOP("SealPage", "镰刀锤子·二"),
    QT_TRANSLATE_NOOP("SealPage", "镰刀锤子·三"),
    QT_TRANSLATE_NOOP("SealPage", "镰刀锤子·四"),
    QT_TRANSLATE_NOOP("SealPage", "镰刀锤子·五"),
    QT_TRANSLATE_NOOP("SealPage", "无图案"),
};
constexpr int kPatternCount = 25;
constexpr int kPatternBlank = 24;            // 空白贴图 = 「无图案」
constexpr int kPatternImageSentinel = 100;   // 「自定义图片」项的 combo data

// ── 控件构建辅助 ──────────────────────────────────────────

// 首项「默认字体」= 空族名（走应用默认字体）。⚠️ 出厂默认必须钉在这项：字体枚举随机器/
// 平台变化（offscreen 下 families() 可能只有 1 项甚至名字是乱码），按枚举结果选默认会让
// paramgate 契约不稳定；宋体等留给用户自选并持久化。
void fillFontCombo(QComboBox *combo)
{
    combo->addItem(SealPage::tr("默认字体"), QString());
    for (const QString &family : QFontDatabase::families())
        combo->addItem(family, family);
    combo->setCurrentIndex(0);
}

void makeComboCompact(QComboBox *combo, int minW)
{
    ParamCard::hugContents(combo);
    combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    combo->setMinimumWidth(minW);
}

// 全局 WheelGuard 对「有焦点的下拉」放行，本页要求一律不靠滚轮换项
class ComboWheelGuard : public QObject {
protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel)
            return false;
        auto *w = qobject_cast<QWidget *>(watched);
        if (!w)
            return false;
        for (QWidget *p = w->parentWidget(); p; p = p->parentWidget()) {
            if (auto *area = qobject_cast<QAbstractScrollArea *>(p)) {
                QCoreApplication::sendEvent(area->viewport(), event);
                break;
            }
        }
        return true;
    }
};
ComboWheelGuard g_comboWheelGuard;

void guardComboWheels(QWidget *root)
{
    for (QComboBox *combo : root->findChildren<QComboBox *>())
        combo->installEventFilter(&g_comboWheelGuard);
}

// 颜色下拉 + 色块钮（hwsim 的「墨色」行同款）：预设项点选即换色，「自定义…」/点色块弹取色器。
void addColorRow(ParamCard *card, QComboBox *combo, QPushButton **btn,
                 const QString &accessName)
{
    combo->setAccessibleName(accessName);
    combo->setToolTip(SealPage::tr("精确取色选「自定义…」，或点右边色块"));
    for (int i = 0; i < kColorPresetCount; ++i)
        combo->addItem(SealPage::tr(kColorPresets[i].name), QString::fromLatin1(kColorPresets[i].hex));
    combo->addItem(SealPage::tr(kColorCustomLabel), QString());
    makeComboCompact(combo, 64);

    *btn = Theme::iconButton(QStringLiteral("image"),
                             SealPage::tr("当前印章颜色；点击打开取色器"), 24);
    (*btn)->setAccessibleName(accessName + SealPage::tr("色块"));
    card->addInlineRow({new QLabel(SealPage::tr("颜色")), combo, *btn});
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
// 显示顺序沿用参考站（圆形/椭圆/方形/私章）；枚举序 paramgate 契约尾部追加（0圆 1方 2椭圆 3私章）。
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
    guardComboWheels(this);
    wireSignals();

    renderJob_.setOnFinished([this] { onRenderFinished(); });

    binder_.captureDefaults();
    loadSettings();

    syncColorSwatch();
    syncColorCombo();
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
    // 版式：顶部类型标签栏 + 左侧预览（buildWorkArea）+ 右侧固定宽参数区。
    // 基类骨架的顶部参数行（ParamTabs）本页不用 —— 收起（空的无页签控件不占高度）。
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
}

// 站方篆隶书法字体（resources/seal/fonts → data/seal/fonts，POST_BUILD 同步）：
// 逐个 addApplicationFont 注册进应用字体表。⚠️ 必须在 buildParamPages 之前调用 ——
// 注册后 QFontDatabase::families() 才能看到它们，四个 tab 的字体下拉才能枚举到。
void SealPage::loadBundledFonts()
{
    personalFonts_.clear();
    const QDir dir(AppConfig::moduleDataDir(QStringLiteral("seal")) + QStringLiteral("/fonts"));
    for (const QFileInfo &fi : dir.entryInfoList({QStringLiteral("*.ttf"), QStringLiteral("*.otf")},
                                                 QDir::Files, QDir::Name)) {
        const int id = QFontDatabase::addApplicationFont(fi.absoluteFilePath());
        if (id < 0)
            continue;
        const QStringList families = QFontDatabase::applicationFontFamilies(id);
        if (families.isEmpty())
            continue;
        personalFonts_.append({fi.completeBaseName(), families.first()});
    }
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
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("印章文字"));

        mainText_ = new QLineEdit(SealPage::tr("某某有限公司"));
        mainText_->setAccessibleName(SealPage::tr("主文字"));
        mainText_->setToolTip(SealPage::tr("沿上弧排布的文字"));
        bottomText_ = new QLineEdit;
        bottomText_->setAccessibleName(SealPage::tr("下弧文字"));
        bottomText_->setToolTip(SealPage::tr("印章下部的横排文字，常配「对比线」使用"));
        card->addEvenLabeledRow({SealPage::tr("印章正文"), SealPage::tr("下弧文字")},
                                {mainText_, bottomText_});

        // 对比线：下弧文字两侧的横线（复刻原版「对比线/平行线 + 线长/线宽 + 上下移」组）
        guideLines_ = ParamCard::makeCheck(SealPage::tr("对比线"),
                                           SealPage::tr("在下弧文字两侧画横线"));
        guideShift_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("对比线下移（正）/上移（负）的像素"));
        guideShift_->setEnabled(false);
        card->addInlineRow({guideLines_, new QLabel(SealPage::tr("线位移")), guideShift_});

        guideLineLength_ = ParamCard::makeSpin(0, 300, 70, SealPage::tr("对比线线长（像素，0 = 不画）"));
        guideLineWidth_ = ParamCard::makeSpin(1, 20, 2, SealPage::tr("对比线线宽（像素）"));
        guideLineLength_->setEnabled(false);   // 出厂未勾选，勾上后由 toggled 联动启用
        guideLineWidth_->setEnabled(false);
        card->addPairRowContent(SealPage::tr("线长"), guideLineLength_,
                                SealPage::tr("线宽"), guideLineWidth_);
        card->alignPairColumns();

        card->addSeparator();

        rider1_ = new QLineEdit(SealPage::tr("附文一"));
        rider1_->setAccessibleName(SealPage::tr("附文一"));
        rider2_ = new QLineEdit(SealPage::tr("附文二"));
        rider2_->setAccessibleName(SealPage::tr("附文二"));
        card->addEvenLabeledRow({SealPage::tr("附文一"), SealPage::tr("附文二")},
                                {rider1_, rider2_});

        rider3_ = new QLineEdit(SealPage::tr("公司财务章"));
        rider3_->setAccessibleName(SealPage::tr("附文三"));
        innerText_ = new QLineEdit(SealPage::tr("版权所有"));
        innerText_->setAccessibleName(SealPage::tr("内环文字"));
        innerText_->setToolTip(SealPage::tr("沿内环排布的文字，勾「内环」后才显示"));
        card->addEvenLabeledRow({SealPage::tr("附文三"), SealPage::tr("内环文字")},
                                {rider3_, innerText_});
    }
    {
        auto *card = addStackCard(box, SealPage::tr("字体与排版"));

        fontCombo_ = new QComboBox;
        fontCombo_->setAccessibleName(SealPage::tr("印章字体"));
        fontCombo_->setToolTip(SealPage::tr("列出系统已安装的字体"));
        fillFontCombo(fontCombo_);
        makeComboCompact(fontCombo_, 60);
        riderCharWidth_ = ParamCard::makeSpin(50, 200, 100, SealPage::tr("附文字符宽度（% 字形横向拉伸）"));
        card->addPairRowContent(SealPage::tr("印章字体"), fontCombo_,
                                SealPage::tr("附文字宽"), riderCharWidth_);

        fontSize_ = ParamCard::makeSpin(8, 200, 44, SealPage::tr("正文字号（像素）"));
        charSpacing_ = ParamCard::makeSpin(0, 40, 2, SealPage::tr("相邻两字之间的额外空隙（像素）"));
        card->addPairRowContent(SealPage::tr("正文尺寸"), fontSize_, SealPage::tr("字距"), charSpacing_);

        charWidth_ = ParamCard::makeSpin(50, 200, 100, SealPage::tr("主文字字符宽度（% 字形横向拉伸）"));
        arcAngle_ = ParamCard::makeSpin(30, 360, 240, SealPage::tr("主文字弧覆盖的总角度"));
        arcAngle_->setSuffix(QStringLiteral("°"));
        card->addPairRowContent(SealPage::tr("字符宽"), charWidth_, SealPage::tr("夹角"), arcAngle_);

        arcOffset_ = ParamCard::makeSpin(-40, 40, 0, SealPage::tr("整段弧顺时针旋转的角度"));
        shiftX_ = ParamCard::makeSpin(-200, 200, 0, SealPage::tr("主文字右移（正）/左移（负）的像素"));
        card->addPairRowContent(SealPage::tr("偏移"), arcOffset_, SealPage::tr("水平移"), shiftX_);

        shiftY_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("主文字整体下移（正）/上移（负）的像素"));
        riderLayout_ = new QComboBox;
        riderLayout_->setAccessibleName(SealPage::tr("附文排列"));
        riderLayout_->addItem(SealPage::tr("平行线"), int(seal::RiderLayout::Parallel));
        riderLayout_->addItem(SealPage::tr("弧形"), int(seal::RiderLayout::Arc));
        makeComboCompact(riderLayout_, 64);
        card->addPairRowContent(SealPage::tr("上下移"), shiftY_, SealPage::tr("附文排列"), riderLayout_);

        card->addSeparator();

        // 附文排版（附文一/二/三的文字内容在「印章文字」卡）
        rider1Size_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("附文一的字号（像素）"));
        rider1Shift_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("附文一下移（正）/上移（负），平行排列时生效"));
        card->addPairRowContent(SealPage::tr("附一字号"), rider1Size_,
                                SealPage::tr("下移"), rider1Shift_);

        rider2Size_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("附文二的字号（像素）"));
        rider2Shift_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("附文二下移（正）/上移（负），平行排列时生效"));
        card->addPairRowContent(SealPage::tr("附二字号"), rider2Size_,
                                SealPage::tr("下移"), rider2Shift_);

        rider3Size_ = ParamCard::makeSpin(8, 100, 24, SealPage::tr("附文三的字号（像素）"));
        rider3Shift_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("附文三下移（正）/上移（负），平行排列时生效"));
        card->addPairRowContent(SealPage::tr("附三字号"), rider3Size_,
                                SealPage::tr("下移"), rider3Shift_);
        card->alignPairColumns();

        card->addSeparator();

        // 内环组（复刻原版「内环/间隔/厚度 + 内环文字字符宽度/加粗/夹角/偏移」）
        innerRing_ = ParamCard::makeCheck(SealPage::tr("内环"), SealPage::tr("在主文字内侧加一圈细环"));
        innerRingWidth_ = ParamCard::makeSpin(1, 20, 2, SealPage::tr("内环环线的粗细（像素）"));
        card->addPairRowContent(SealPage::tr("内环厚度"), innerRingWidth_, QString(), innerRing_);

        innerFontSize_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("内环文字字号（像素）"));
        innerBold_ = ParamCard::makeCheck(SealPage::tr("加粗"), SealPage::tr("内环文字加粗"));
        card->addPairRowContent(SealPage::tr("内环字号"), innerFontSize_, QString(), innerBold_);

        innerArcAngle_ = ParamCard::makeSpin(30, 360, 240, SealPage::tr("内环文字弧覆盖的总角度"));
        innerArcAngle_->setSuffix(QStringLiteral("°"));
        innerArcOffset_ = ParamCard::makeSpin(-40, 40, 0, SealPage::tr("内环文字整段弧顺时针旋转的角度"));
        card->addPairRowContent(SealPage::tr("内环夹角"), innerArcAngle_,
                                SealPage::tr("偏移"), innerArcOffset_);
        card->alignPairColumns();

        innerRing_->setObjectName(QStringLiteral("SealInnerRing"));
        innerRingWidth_->setObjectName(QStringLiteral("SealInnerRingWidth"));
        innerFontSize_->setObjectName(QStringLiteral("SealInnerFontSize"));
        innerBold_->setObjectName(QStringLiteral("SealInnerBold"));
        innerArcAngle_->setObjectName(QStringLiteral("SealInnerArcAngle"));
        innerArcOffset_->setObjectName(QStringLiteral("SealInnerArcOffset"));
        innerText_->setObjectName(QStringLiteral("SealInnerText"));
    }
    {
        auto *card = addStackCard(box, SealPage::tr("图案与样式"));

        addColorRow(card, colorCombo_ = new QComboBox, &colorBtn_, SealPage::tr("印章颜色"));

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
        // 出厂默认 = 首项实心五角星（与原工具默认一致）
        centerCombo_->setCurrentIndex(centerCombo_->findData(0));
        makeComboCompact(centerCombo_, 64);

        centerSize_ = ParamCard::makeSpin(10, 100, 50, SealPage::tr("中心图案占印章半径的比例（%）"));
        // 中心图案与它的大小参数同占一行（输出行统一挪到卡尾，见下）
        card->addInlineRow({new QLabel(SealPage::tr("中心图案")), centerCombo_,
                            new QLabel(SealPage::tr("图案大小")), centerSize_});

        centerImgBtn_ = Theme::glyphButton(QStringLiteral("image"), SealPage::tr("导入图片…"));
        centerImgBtn_->setAccessibleName(SealPage::tr("导入中心图片"));
        centerImgBtn_->setToolTip(SealPage::tr("选「自定义图片」后导入中心图"));
        clearImgBtn_ = Theme::glyphButton(QStringLiteral("clear"), SealPage::tr("删除导入"),
                                          SealPage::tr("清掉已导入的中心图片"));
        clearImgBtn_->setAccessibleName(SealPage::tr("删除中心图片"));
        card->addEvenRow({centerImgBtn_, clearImgBtn_}, 5);
        refreshCenterImageEnabled();

        card->addSeparator();

        ringWidth_ = ParamCard::makeSpin(1, 30, 6, SealPage::tr("外环的线宽（像素）"));
        doubleRing_ = ParamCard::makeCheck(SealPage::tr("双外环"), SealPage::tr("外环再加一圈细环"));
        card->addPairRowContent(SealPage::tr("印章厚度"), ringWidth_, QString(), doubleRing_);

        roundW_ = ParamCard::makeSpin(20, 100, 100, SealPage::tr("印章宽度（% 画布，小于 100 = 椭圆章）"));
        roundH_ = ParamCard::makeSpin(20, 100, 100, SealPage::tr("印章高度（% 画布，小于 100 = 椭圆章）"));
        card->addPairRowContent(SealPage::tr("印章宽度"), roundW_,
                                SealPage::tr("印章高度"), roundH_);

        // 输出行统一口径（与方形章同款）：一行三组；去箭头的贴合宽度数字框（键入/上下键调值）
        rWidth_ = ParamCard::makeSpin(100, 2000, 420, SealPage::tr("输出图片宽度（像素）"));
        rHeight_ = ParamCard::makeSpin(100, 2000, 420, SealPage::tr("输出图片高度（像素）"));
        rDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("写入 PNG 的 DPI，Word 按物理尺寸插入用"));
        ParamCard::hugSpinBare(rWidth_);
        ParamCard::hugSpinBare(rHeight_);
        ParamCard::hugSpinBare(rDpi_);
        card->addEvenLabeledRow({SealPage::tr("宽度"), SealPage::tr("高度"), SealPage::tr("输出 DPI")},
                                {rWidth_, rHeight_, rDpi_});

    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

void SealPage::buildSquareCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("印章正文"));

        sqText_ = new QLineEdit(SealPage::tr("某某公司"));
        sqText_->setAccessibleName(SealPage::tr("方形章正文"));
        sqText_->setToolTip(SealPage::tr("从最右列开始竖排，每列字数见下行"));
        card->addRow(SealPage::tr("正文"), sqText_);

        sqCharsPerCol_ = ParamCard::makeSpin(1, 6, 2, SealPage::tr("每一列排几个字"));
        sqCharSpacing_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("字与字之间的空隙（像素）"));
        card->addPairRowContent(SealPage::tr("每列字数"), sqCharsPerCol_, SealPage::tr("间隔"), sqCharSpacing_);

        sqFontSize_ = ParamCard::makeSpin(8, 300, 120, SealPage::tr("正文字号（像素）；放不下时网格自动收缩步距"));
        sqBold_ = new QComboBox;
        sqBold_->setAccessibleName(SealPage::tr("字体加粗"));
        sqBold_->addItem(SealPage::tr("常规"), 0);
        sqBold_->addItem(SealPage::tr("粗体"), 1);
        makeComboCompact(sqBold_, 48);
        card->addPairRowContent(SealPage::tr("字号"), sqFontSize_, SealPage::tr("加粗"), sqBold_);

        sqCharWidth_ = ParamCard::makeSpin(50, 200, 100, SealPage::tr("字符宽度（% 字形横向拉伸）"));
        sqFontCombo_ = new QComboBox;
        sqFontCombo_->setAccessibleName(SealPage::tr("方形章字体"));
        fillFontCombo(sqFontCombo_);
        makeComboCompact(sqFontCombo_, 60);
        card->addPairRowContent(SealPage::tr("字符宽"), sqCharWidth_,
                                SealPage::tr("印章字体"), sqFontCombo_);

        addColorRow(card, sqColorCombo_ = new QComboBox, &sqColorBtn_, SealPage::tr("方形章颜色"));
    }
    {
        auto *card = addStackCard(box, SealPage::tr("边框与尺寸"));

        sqFrameWidth_ = ParamCard::makeSpin(0, 40, 5, SealPage::tr("外框线宽（像素，0 = 无框）"));
        card->addRow(SealPage::tr("框厚度"), sqFrameWidth_);

        card->addSeparator();

        sqPadTop_ = ParamCard::makeSpin(-100, 300, 0, SealPage::tr("上边文字内缩（正）/外扩（负）的像素"));
        sqPadBottom_ = ParamCard::makeSpin(-100, 300, 0, SealPage::tr("下边文字内缩（正）/外扩（负）的像素"));
        card->addPairRowContent(SealPage::tr("上边微调"), sqPadTop_, SealPage::tr("下边"), sqPadBottom_);
        sqPadLeft_ = ParamCard::makeSpin(-100, 300, 0, SealPage::tr("左边文字内缩（正）/外扩（负）的像素"));
        sqPadRight_ = ParamCard::makeSpin(-100, 300, 0, SealPage::tr("右边文字内缩（正）/外扩（负）的像素"));
        card->addPairRowContent(SealPage::tr("左边微调"), sqPadLeft_, SealPage::tr("右边"), sqPadRight_);
        card->alignPairColumns();

        // 输出行统一口径（与圆形章同款）
        sqWidth_ = ParamCard::makeSpin(100, 2000, 420, SealPage::tr("输出图片宽度（像素）"));
        sqHeight_ = ParamCard::makeSpin(100, 2000, 420, SealPage::tr("输出图片高度（像素）"));
        sqDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("写入 PNG 的 DPI，Word 按物理尺寸插入用"));
        ParamCard::hugSpinBare(sqWidth_);
        ParamCard::hugSpinBare(sqHeight_);
        ParamCard::hugSpinBare(sqDpi_);
        card->addEvenLabeledRow({SealPage::tr("宽度"), SealPage::tr("高度"), SealPage::tr("输出 DPI")},
                                {sqWidth_, sqHeight_, sqDpi_});

    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

void SealPage::buildEllipseCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("外圈与中心"));

        eCompany_ = new QLineEdit(SealPage::tr("上海科技有限责任公司"));
        eCompany_->setAccessibleName(SealPage::tr("椭圆章外圈文字"));
        eCompany_->setToolTip(SealPage::tr("沿椭圆弧排布，建议不超过 12 字"));
        card->addRow(SealPage::tr("公司名称"), eCompany_);

        eCompanySize_ = ParamCard::makeSpin(8, 100, 26, SealPage::tr("外圈文字字号（像素）"));
        eCompanySpacing_ = ParamCard::makeSpin(0, 60, 18, SealPage::tr("外圈文字间距（像素）"));
        eCompanyMargin_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("文字弧相对外环的内缩（像素）"));
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字间距"), SealPage::tr("边距")},
                                {eCompanySize_, eCompanySpacing_, eCompanyMargin_});

        card->addSeparator();

        eCenterType_ = new QComboBox;
        eCenterType_->setAccessibleName(SealPage::tr("椭圆章中心内容"));
        eCenterType_->addItem(SealPage::tr("★ 五角星"), int(seal::EllipseCenter::Star));
        eCenterType_->addItem(SealPage::tr("自定义文字"), int(seal::EllipseCenter::Text));
        eCenterType_->addItem(SealPage::tr("无"), int(seal::EllipseCenter::None));
        makeComboCompact(eCenterType_, 64);
        eCenterSize_ = ParamCard::makeSpin(10, 100, 50, SealPage::tr("中心内容大小（五角星半径 = 大小×0.5）"));
        card->addPairRowContent(SealPage::tr("中心内容"), eCenterType_,
                                SealPage::tr("大小"), eCenterSize_);

        eCenterText_ = new QLineEdit;
        eCenterText_->setAccessibleName(SealPage::tr("椭圆章中心文字"));
        eCenterText_->setPlaceholderText(SealPage::tr("选「自定义文字」后填写"));
        eCenterText_->setEnabled(false);
        card->addRow(SealPage::tr("中心文字"), eCenterText_);

        eCenterOffsetY_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("中心内容下移（正）/上移（负）的像素"));
        eCenterOffsetX_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("中心内容右移（正）/左移（负）的像素"));
        card->addPairRowContent(SealPage::tr("上下偏移"), eCenterOffsetY_,
                                SealPage::tr("左右偏移"), eCenterOffsetX_);
        card->alignPairColumns();
    }
    {
        auto *card = addStackCard(box, SealPage::tr("章名与防伪码"));

        eStampName_ = new QLineEdit(SealPage::tr("发票专用章"));
        eStampName_->setAccessibleName(SealPage::tr("椭圆章章名"));
        eStampName_->setToolTip(SealPage::tr("中部水平文字，留空则不显示"));
        card->addRow(SealPage::tr("章名"), eStampName_);

        eStampNameSize_ = ParamCard::makeSpin(8, 100, 20, SealPage::tr("章名字号（像素）"));
        eStampNameOffsetY_ = ParamCard::makeSpin(-100, 100, 40, SealPage::tr("章名下移（正）/上移（负）的像素"));
        eStampNameOffsetX_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("章名右移（正）/左移（负）的像素"));
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("上下"), SealPage::tr("左右")},
                                {eStampNameSize_, eStampNameOffsetY_, eStampNameOffsetX_});

        card->addSeparator();

        eSecurity_ = new QLineEdit(SealPage::tr("01234567890"));
        eSecurity_->setAccessibleName(SealPage::tr("椭圆章防伪码"));
        eSecurity_->setToolTip(SealPage::tr("底部弧排数字，留空则不显示"));
        card->addRow(SealPage::tr("防伪码"), eSecurity_);

        eSecuritySize_ = ParamCard::makeSpin(8, 60, 14, SealPage::tr("防伪码字号（像素）"));
        eSecuritySpacing_ = ParamCard::makeSpin(0, 40, 2, SealPage::tr("防伪码间距（像素）"));
        eSecurityMargin_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("防伪码弧的内缩（像素）"));
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("间距"), SealPage::tr("边距")},
                                {eSecuritySize_, eSecuritySpacing_, eSecurityMargin_});
        card->alignPairColumns();
    }
    {
        auto *card = addStackCard(box, SealPage::tr("边线与输出"));

        eOuterBorder_ = ParamCard::makeSpin(1, 30, 8, SealPage::tr("外边线宽（像素）"));
        eShowInner_ = ParamCard::makeCheck(SealPage::tr("显示内边线"), SealPage::tr("外环内侧再加一圈细线"));
        card->addPairRowContent(SealPage::tr("外边线"), eOuterBorder_, QString(), eShowInner_);

        eInnerBorder_ = ParamCard::makeSpin(1, 20, 1, SealPage::tr("内边线宽（像素）"));
        eBorderGap_ = ParamCard::makeSpin(0, 60, 6, SealPage::tr("内边线相对外环的间距（像素）"));
        eInnerBorder_->setEnabled(false);
        eBorderGap_->setEnabled(false);
        card->addPairRowContent(SealPage::tr("内边线"), eInnerBorder_, SealPage::tr("间距"), eBorderGap_);
        card->alignPairColumns();

        card->addSeparator();

        addColorRow(card, eColorCombo_ = new QComboBox, &eColorBtn_, SealPage::tr("椭圆章颜色"));

        eAging_ = ParamCard::makeCheck(SealPage::tr("老化"), SealPage::tr("随机噪点模拟油墨脱落与石刻残破"));
        eAging_->setChecked(true);   // 站方椭圆章出厂即开老化
        eAgingLevel_ = ParamCard::makeSpin(0, 100, 50, SealPage::tr("老化强度（0~100，越高越残破）"));
        card->addInlineRow({eAging_, new QLabel(SealPage::tr("强度")), eAgingLevel_});

        // 输出行统一口径（与圆形/方形章同款）
        eWidth_ = ParamCard::makeSpin(100, 2000, 320, SealPage::tr("输出图片宽度（像素）"));
        eHeight_ = ParamCard::makeSpin(100, 2000, 236, SealPage::tr("输出图片高度（像素）"));
        eDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("写入 PNG 的 DPI，Word 按物理尺寸插入用"));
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
            QT_TRANSLATE_NOOP("SealPage", "001 随形白文"), QT_TRANSLATE_NOOP("SealPage", "002 八角单框"),
            QT_TRANSLATE_NOOP("SealPage", "003 随形单框"), QT_TRANSLATE_NOOP("SealPage", "004 窄身随形"),
            QT_TRANSLATE_NOOP("SealPage", "005 整面白文"), QT_TRANSLATE_NOOP("SealPage", "006 四格白文"),
            QT_TRANSLATE_NOOP("SealPage", "007 单框朱文"), QT_TRANSLATE_NOOP("SealPage", "008 双框四格"),
            QT_TRANSLATE_NOOP("SealPage", "009 椭圆白文"), QT_TRANSLATE_NOOP("SealPage", "010 随形云纹"),
            QT_TRANSLATE_NOOP("SealPage", "011 长条叶形"), QT_TRANSLATE_NOOP("SealPage", "012 圆环朱文"),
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
        // 出厂钉「默认字体」第一项（paramgate 契约稳定，见 fillFontCombo 注释）；
        // 打包字体按站方下拉顺序列出（缺文件的自动不出现），文件名茎 = 站方显示名。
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
        makeComboCompact(pFontCombo_, 60);
        pFontSize_ = ParamCard::makeSpin(8, 200, 55, SealPage::tr("印章文字字号（像素）"));
        card->addPairRowContent(SealPage::tr("字体"), pFontCombo_, SealPage::tr("字号"), pFontSize_);

        pSpacingX_ = ParamCard::makeSpin(-50, 100, 0, SealPage::tr("文字左右间距（像素，正 = 拉开列距）"));
        pSpacingY_ = ParamCard::makeSpin(-50, 100, 10, SealPage::tr("文字上下间距（像素，正 = 拉开行距）"));
        card->addPairRowContent(SealPage::tr("左右间距"), pSpacingX_, SealPage::tr("上下间距"), pSpacingY_);
        card->alignPairColumns();

        addColorRow(card, pColorCombo_ = new QComboBox, &pColorBtn_, SealPage::tr("私章颜色"));

        // 尺寸档位（站方 180~400px 下拉）：画布 = 尺寸+24（印蜕四周 12px 呼吸边），与宽高双向联动
        pSize_ = new QComboBox;
        pSize_->setAccessibleName(SealPage::tr("私章尺寸"));
        pSize_->setToolTip(SealPage::tr("印面本体基准尺寸；画布 = 尺寸 + 24"));
        pSize_->addItem(SealPage::tr("自定义"), -1);
        for (int size : {180, 200, 220, 240, 280, 320, 400})
            pSize_->addItem(SealPage::tr("%1 px").arg(size), size);
        pSize_->setCurrentIndex(pSize_->findData(220));   // 出厂 = 220（站方默认）
        makeComboCompact(pSize_, 64);
        card->addRow(SealPage::tr("尺寸"), pSize_);

        card->addSeparator();

        pWidth_ = ParamCard::makeSpin(100, 2000, 244, SealPage::tr("输出图片宽度（像素）"));
        pHeight_ = ParamCard::makeSpin(100, 2000, 244, SealPage::tr("输出图片高度（像素）"));
        pDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("写入 PNG 的 DPI，Word 按物理尺寸插入用"));
        ParamCard::hugSpinBare(pWidth_);
        ParamCard::hugSpinBare(pHeight_);
        ParamCard::hugSpinBare(pDpi_);
        card->addEvenLabeledRow({SealPage::tr("宽度"), SealPage::tr("高度"), SealPage::tr("输出 DPI")},
                                {pWidth_, pHeight_, pDpi_});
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
        {seal::Shape::Round, "circle"},
        {seal::Shape::Ellipse, "ellipse"},
        {seal::Shape::Square, "square"},
        {seal::Shape::Personal, "sealScript"},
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
    // ⚠️ barAction 必须赶在第一次 polish 之前（构造期）设好；barAction 底色透明，
    // accentButton 的白图标看不见 ⇒ 换 iconDual（无效色 = 语义色表自动取强调蓝）。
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
    // 预览固定整章取景：滚轮缩放关掉（fitView 自动取景不受此开关限制），
    // 标题行的缩放按键（适应窗口/1:1）随 zoomControls 一并收掉。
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

    // 左预览右参数：固定宽控制区（不再可拖；EditPage 同款三区骨架）。
    // 标签栏占了根布局第 0 行且全宽出血，这里的边距补回页四周留白（原基类根边距）。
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

    connect(colorBtn_, &QPushButton::clicked, this, &SealPage::onPickColor);
    connect(sqColorBtn_, &QPushButton::clicked, this, &SealPage::onPickColor);
    connect(centerImgBtn_, &QPushButton::clicked, this, &SealPage::onPickCenterImage);
    connect(clearImgBtn_, &QPushButton::clicked, this, [this] {
        if (centerImagePath_.isEmpty())
            return;
        centerImagePath_.clear();
        refreshCenterImageEnabled();
        touchParams();
        saveSettings();
    });

    // 标签即形状开关：按钮 id = Shape 枚举值（持久化键 shapePage 存枚举序）。
    // ⚠️ idClicked 只在用户点击时发，恢复路径的 setChecked 不会走到这里。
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

    for (QSpinBox *s : {fontSize_, charSpacing_, charWidth_, arcAngle_, arcOffset_, shiftX_,
                        shiftY_, rider1Size_, rider2Size_, rider3Size_, rider1Shift_,
                        rider2Shift_, rider3Shift_, riderCharWidth_, innerRingWidth_,
                        innerFontSize_, innerArcAngle_, innerArcOffset_, centerSize_,
                        ringWidth_, roundW_, roundH_, rWidth_, rHeight_, rDpi_,
                        sqCharsPerCol_, sqCharSpacing_, sqCharWidth_, sqFontSize_,
                        sqFrameWidth_, sqPadTop_, sqPadBottom_, sqPadLeft_, sqPadRight_,
                        sqWidth_, sqHeight_, sqDpi_, guideLineLength_, guideLineWidth_,
                        guideShift_,
                        eCompanySize_, eCompanySpacing_, eCompanyMargin_, eCenterSize_,
                        eCenterOffsetY_, eCenterOffsetX_, eStampNameSize_, eStampNameOffsetY_,
                        eStampNameOffsetX_, eSecuritySize_, eSecuritySpacing_, eSecurityMargin_,
                        eOuterBorder_, eInnerBorder_, eBorderGap_, eAgingLevel_,
                        eWidth_, eHeight_, eDpi_,
                        pFontSize_, pSpacingX_, pSpacingY_, pWidth_, pHeight_, pDpi_})
        connect(s, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });

    for (QLineEdit *e : {mainText_, bottomText_, rider1_, rider2_, rider3_, innerText_, sqText_,
                         eCompany_, eCenterText_, eStampName_, eSecurity_, pText_})
        connect(e, &QLineEdit::textChanged, this, [schedule] { schedule(); });

    for (QComboBox *c : {fontCombo_, riderLayout_, centerCombo_, sqFontCombo_, sqBold_,
                         eCenterType_, pFontCombo_})
        connect(c, &QComboBox::currentIndexChanged, this, [schedule](int) { schedule(); });

    connect(colorCombo_, &QComboBox::currentIndexChanged, this, &SealPage::onColorComboChanged);
    connect(sqColorCombo_, &QComboBox::currentIndexChanged, this, &SealPage::onColorComboChanged);
    connect(eColorCombo_, &QComboBox::currentIndexChanged, this, &SealPage::onColorComboChanged);
    connect(pColorCombo_, &QComboBox::currentIndexChanged, this, &SealPage::onColorComboChanged);
    const auto syncInnerEnabled = [this](bool on) {
        innerRingWidth_->setEnabled(on);
        innerFontSize_->setEnabled(on);
        innerBold_->setEnabled(on);
        innerArcAngle_->setEnabled(on);
        innerArcOffset_->setEnabled(on);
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
    connect(eAging_, &QCheckBox::toggled, this, [this, schedule](bool on) {
        eAgingLevel_->setEnabled(on);
        schedule();
    });

    // 私章印面模板：点缩略钮切模板（按钮 id 0..11 = 模板号-1，paramsFromUi 读 checkedId）
    connect(pTemplateGroup_, &QButtonGroup::idClicked, this, [this](int) {
        if (binder_.isLoading())
            return;
        touchParams();
        saveSettings();
    });

    // 私章尺寸档位：选档 → 宽高 = 尺寸+24（站方画布口径）；手动改宽高 → 回写档位/自定义。
    // ⚠️ 下标 0 = 自定义（data -1），选它不改动宽高
    connect(pSize_, &QComboBox::currentIndexChanged, this, [this](int index) {
        const int size = pSize_->itemData(index).toInt();
        if (size <= 0 || binder_.isLoading())
            return;
        pWidth_->setValue(size + 24);
        pHeight_->setValue(size + 24);
    });
    const auto syncPSizeCombo = [this] {
        // 宽高不成对 / 对不上任何档位都落「自定义」（qMax 兜住 findData 的 -1，
        // 否则 setCurrentIndex(-1) 会让下拉变成无选中态，下次 +1 还停在空档）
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

// binder 键表 = ini 契约（45 r* + 16 s* + 27 e* + 11 p* + shapePage + 2 path）。
// 顺序无关，但必须在 loadSettings 之前建好；⚠️ 只增不减——删键/改键要重冻 paramgate 基线。
void SealPage::bindParams()
{
    binder_.bind("rMainText", mainText_);
    binder_.bind("rBottomText", bottomText_);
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
    binder_.bind("rRider1Shift", rider1Shift_);
    binder_.bind("rRider2Shift", rider2Shift_);
    binder_.bind("rRider3Shift", rider3Shift_);
    binder_.bind("rRiderCharWidth", riderCharWidth_);
    binder_.bind("rInnerText", innerText_);
    binder_.bind("rFont", fontCombo_);
    binder_.bind("rFontSize", fontSize_);
    binder_.bind("rCharSpacing", charSpacing_);
    binder_.bind("rCharWidth", charWidth_);
    binder_.bind("rArcAngle", arcAngle_);
    binder_.bind("rArcOffset", arcOffset_);
    binder_.bind("rShiftX", shiftX_);
    binder_.bind("rShiftY", shiftY_);
    binder_.bind("rRiderLayout", riderLayout_);
    binder_.bind("rInnerRing", innerRing_);
    binder_.bind("rInnerRingWidth", innerRingWidth_);
    binder_.bind("rInnerTextSize", innerFontSize_);
    binder_.bind("rInnerBold", innerBold_);
    binder_.bind("rInnerArcAngle", innerArcAngle_);
    binder_.bind("rInnerArcOffset", innerArcOffset_);
    binder_.bind("rColor", colorCombo_);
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
    binder_.bind("sCharsPerCol", sqCharsPerCol_);
    binder_.bind("sCharSpacing", sqCharSpacing_);
    binder_.bind("sCharWidth", sqCharWidth_);
    binder_.bind("sFontSize", sqFontSize_);
    binder_.bind("sBold", sqBold_);
    binder_.bind("sFont", sqFontCombo_);
    binder_.bind("sColor", sqColorCombo_);
    binder_.bind("sFrameWidth", sqFrameWidth_);
    binder_.bind("sPadTop", sqPadTop_);
    binder_.bind("sPadBottom", sqPadBottom_);
    binder_.bind("sPadLeft", sqPadLeft_);
    binder_.bind("sPadRight", sqPadRight_);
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
    binder_.bind("eColor", eColorCombo_);
    binder_.bind("eAging", eAging_);
    binder_.bind("eAgingLevel", eAgingLevel_);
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
    binder_.bind("pColor", pColorCombo_);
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
    p.round.arcOffset = arcOffset_->value();
    p.round.shiftX = shiftX_->value();
    p.round.shiftY = shiftY_->value();
    p.round.fontSize = fontSize_->value();
    p.round.charSpacing = charSpacing_->value();
    p.round.charWidth = charWidth_->value();
    p.round.bottomText = bottomText_->text();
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
    p.round.rider1Shift = rider1Shift_->value();
    p.round.rider2Shift = rider2Shift_->value();
    p.round.rider3Shift = rider3Shift_->value();
    p.round.riderCharWidth = riderCharWidth_->value();
    p.round.riderLayout = seal::RiderLayout(riderLayout_->currentData().toInt());
    p.round.innerRing = innerRing_->isChecked();
    p.round.innerRingWidth = innerRingWidth_->value();
    p.round.innerText = innerText_->text();
    p.round.innerFontSize = innerFontSize_->value();
    p.round.innerBold = innerBold_->isChecked();
    p.round.innerArcAngle = innerArcAngle_->value();
    p.round.innerArcOffset = innerArcOffset_->value();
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

    // 方形章有自己的颜色/字体/尺寸（复刻原工具两页各管各的）
    p.square.text = sqText_->text();
    p.square.charsPerCol = sqCharsPerCol_->value();
    p.square.charSpacing = sqCharSpacing_->value();
    p.square.charWidth = sqCharWidth_->value();
    p.square.fontSize = sqFontSize_->value();
    p.square.bold = sqBold_->currentData().toInt() != 0;
    p.square.frameWidth = sqFrameWidth_->value();
    p.square.padTop = sqPadTop_->value();
    p.square.padBottom = sqPadBottom_->value();
    p.square.padLeft = sqPadLeft_->value();
    p.square.padRight = sqPadRight_->value();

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
    p.ellipse.aging = eAging_->isChecked();
    p.ellipse.agingLevel = eAgingLevel_->value();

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

void SealPage::syncColorSwatch()
{
    struct Swatch {
        QPushButton *btn;
        QColor color;
    };
    const Swatch swatches[] = {{colorBtn_, color_}, {sqColorBtn_, sqColor_},
                               {eColorBtn_, eColor_}, {pColorBtn_, pColor_}};
    for (const Swatch &s : swatches) {
        if (!s.btn)
            continue;
        const QColor c = s.color;
        // 纯图标按钮：图标就是当前颜色的色块（hwsim 墨色块同款，绝不能 setText）。
        constexpr int kSide = 14;
        const qreal dpr = s.btn->devicePixelRatioF();
        QPixmap pm(qRound(kSide * dpr), qRound(kSide * dpr));
        pm.setDevicePixelRatio(dpr);
        pm.fill(c);
        QPainter pnt(&pm);
        pnt.setPen(QColor(0, 0, 0, 70));
        pnt.setBrush(Qt::NoBrush);
        pnt.drawRect(QRectF(0.5, 0.5, kSide - 1.0, kSide - 1.0));
        pnt.end();
        s.btn->setIcon(QIcon(pm));
        s.btn->setIconSize(QSize(kSide, kSide));
        s.btn->setToolTip(SealPage::tr("当前印章颜色 %1；点击打开取色器").arg(c.name().toUpper()));
    }
}

// 反查语义：命中预设 ⇒ 选中它，并把「自定义…」项的 data 还原成空；否则选中「自定义…」并把它的 data 记成当前色。
void SealPage::syncColorCombo()
{
    struct Sync {
        QComboBox *combo;
        QColor color;
    };
    const Sync syncs[] = {{colorCombo_, color_}, {sqColorCombo_, sqColor_},
                          {eColorCombo_, eColor_}, {pColorCombo_, pColor_}};
    for (const Sync &s : syncs) {
        if (!s.combo)
            continue;
        const int customIdx = s.combo->count() - 1;
        int hit = -1;
        for (int i = 0; i < customIdx; ++i) {
            if (QColor(s.combo->itemData(i).toString()) == s.color) {
                hit = i;
                break;
            }
        }
        QSignalBlocker block(s.combo);
        if (hit >= 0) {
            s.combo->setItemData(customIdx, QString());
            s.combo->setCurrentIndex(hit);
        } else {
            s.combo->setItemData(customIdx, s.color.name());
            s.combo->setCurrentIndex(customIdx);
        }
    }
}

// 颜色的「界面真源」是下拉；binder 加载/重置走 loading 守卫时 onColorComboChanged 被跳过，
// 颜色成员必须从下拉回读（自定义项 = 色值，预设项 = 预设色；空 = 没选过回出厂红）。
void SealPage::readColorsFromCombos()
{
    const QColor r = QColor(colorCombo_->currentData().toString());
    color_ = r.isValid() ? r : QColor(0xE6, 0x00, 0x12);
    const QColor s = QColor(sqColorCombo_->currentData().toString());
    sqColor_ = s.isValid() ? s : QColor(0xE6, 0x00, 0x12);
    const QColor e = QColor(eColorCombo_->currentData().toString());
    eColor_ = e.isValid() ? e : QColor(0xE6, 0x00, 0x12);
    const QColor pc = QColor(pColorCombo_->currentData().toString());
    pColor_ = pc.isValid() ? pc : QColor(0xE6, 0x00, 0x12);
}

void SealPage::onColorComboChanged(int index)
{
    auto *combo = qobject_cast<QComboBox *>(sender());
    if (!combo || index < 0 || binder_.isLoading())
        return;
    const QString hex = combo->itemData(index).toString();
    QColor &target = combo == colorCombo_ ? color_
        : combo == sqColorCombo_ ? sqColor_
        : combo == eColorCombo_ ? eColor_
        : pColor_;
    if (hex.isEmpty()) {
        onPickColor();
        syncColorCombo();
        return;
    }
    target = QColor(hex);
    syncColorSwatch();
    touchParams();
}

void SealPage::onPickColor()
{
    QPushButton *btn = qobject_cast<QPushButton *>(sender());
    QColor &target = btn == sqColorBtn_ ? sqColor_
        : btn == eColorBtn_ ? eColor_
        : btn == pColorBtn_ ? pColor_
        : color_;
    const QColor c = ColorPickerDialog::getColor(target, this, SealPage::tr("选择印章颜色"));
    if (!c.isValid())
        return;
    target = c;
    syncColorSwatch();
    syncColorCombo();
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

    readColorsFromCombos();
    refreshCenterImageEnabled();
}

void SealPage::saveSettings()
{
    binder_.setPath("centerImagePath", centerImagePath_);
    binder_.setPath("outDir", outDir_);
    binder_.save();
}
