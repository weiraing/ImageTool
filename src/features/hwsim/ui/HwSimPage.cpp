#include "features/hwsim/ui/HwSimPage.h"

#include "core/util/Format.h"

#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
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

QString assetPath(const char *sub, const QString &name = QString())
{
    QString dir = AppConfig::moduleDataDir(QString::fromUtf8(kModule))
                  + QLatin1Char('/') + QString::fromUtf8(sub);
    return name.isEmpty() ? dir : dir + QLatin1Char('/') + name;
}

} // namespace

// ---------------------------------------------------------------- 构造

HwSimPage::HwSimPage(QWidget *parent)
    : WorkbenchPage(HwSimPage::tr("手写模拟"),
               HwSimPage::tr("把文字用手写体渲染到纸张底图上，模拟真人手写"), parent)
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

    // ================= Tab 1 · 字体与纸张 =================
    // 本页只放 3 张卡（原来 4 张）——字体 / 字号 / 墨色都是「笔」本身的属性，合成「字体与墨色」。
    // ⚠️ 卡片宽度 = qBound(176, 可用宽 / 卡数, 380)，卡数直接决定宽度：
    //    4 张卡时每张只有 ~224px（1333 逻辑宽的窗口），「字号波动」这类 4 字标签 + 固定 68px 的
    //    数字框会顶出卡片右边框（数字框的上下箭头被裁掉，Qt 不报错）；
    //    3 张卡时每张 ~302px，成对行才放得下。docclean 的每个 Tab 也是 3 张卡。
    addParamPage(HwSimPage::tr("字体与纸张"));
    {
        auto *card = params()->addCard(HwSimPage::tr("字体与墨色"), 176);

        fontCombo_ = new QComboBox;
        fontCombo_->setAccessibleName(HwSimPage::tr("内置字体"));
        fontCombo_->setToolTip(HwSimPage::tr("软件自带的手写字体；要用自己的字体点下面的「选择字体文件…」。"));
        ParamCard::hugContents(fontCombo_);
        card->addInlineRow({new QLabel(HwSimPage::tr("内置")), fontCombo_});

        fontBtn_ = Theme::glyphButton(QStringLiteral("font"), HwSimPage::tr("选择字体文件…"));
        fontBtn_->setAccessibleName(HwSimPage::tr("选择字体文件"));
        fontBtn_->setToolTip(HwSimPage::tr("也可以使用任意 TTF / OTF 字体文件"));
        card->addWidget(fontBtn_);

        fontSize_ = ParamCard::makeSpin(1, 2000, kDefFontSize,
                             HwSimPage::tr("字的基础大小（像素）；行距 = 字竖直间距 + 本值"));
        fontSizeSigma_ = ParamCard::makeSpin(0, 200, 0,
                                  HwSimPage::tr("每个字的字号随机浮动幅度（0 = 大小完全一致）"));
        card->addPairRow(HwSimPage::tr("字号"), fontSize_,
                         HwSimPage::tr("字号波动"), fontSizeSigma_);

        // 墨色压成一行：三个数字框 + 一块「当前墨色」色块按钮。
        // 色块做成**纯图标按钮**（Theme::iconButton）而不是原来的「调色板…」文字按钮 ——
        // 文字按钮和三个数字框挤不进一行；色块紧挨 B 也比一行文字更直观。
        // 数字框宽度交给 hugSpin（0～255 → 3 位数正好 62）；这一行**不放「墨色」行首标签**
        // ——卡片标题已经叫「字体与墨色」，再放就顶破卡片了。
        // 用户确认：本行是「三个数字框 + 一个额外按钮」，不套用「三参数等分」，保持左对齐紧排。
        // 三个数字框右边就有 R/G/B 标签、下方还有说明行，再挂「红/绿/蓝」提示是重复
        inkR_ = ParamCard::makeSpin(0, 255, 0, QString());
        inkG_ = ParamCard::makeSpin(0, 255, 0, QString());
        inkB_ = ParamCard::makeSpin(0, 255, 0, QString());
        inkBtn_ = Theme::iconButton(QStringLiteral("image"),
                                    HwSimPage::tr("打开系统调色板选一个墨色，会同步左边的 R/G/B"),
                                    24);
        inkBtn_->setAccessibleName(HwSimPage::tr("选择墨色"));
        card->addInlineRow({new QLabel(QStringLiteral("R")), inkR_,
                            new QLabel(QStringLiteral("G")), inkG_,
                            new QLabel(QStringLiteral("B")), inkB_,
                            inkBtn_}, 5);

        card->addHint(HwSimPage::tr("R/G/B 各 0～255，默认纯黑。"));
    }
    {
        auto *card = params()->addCard(HwSimPage::tr("纸张底图"), 176);

        bgCombo_ = new QComboBox;
        bgCombo_->setAccessibleName(HwSimPage::tr("内置底图"));
        bgCombo_->setToolTip(HwSimPage::tr("软件自带的纸张底图；要用自己的图点下面的「选择底图…」。"));
        ParamCard::hugContents(bgCombo_);
        card->addInlineRow({new QLabel(HwSimPage::tr("内置")), bgCombo_});

        bgBtn_ = Theme::glyphButton(QStringLiteral("image"), HwSimPage::tr("选择底图…"));
        bgBtn_->setAccessibleName(HwSimPage::tr("选择底图"));
        bgBtn_->setToolTip(HwSimPage::tr("也可以使用任意图片作为纸张；成品尺寸 = 底图尺寸"));
        card->addWidget(bgBtn_);

        card->addHint(HwSimPage::tr("成品尺寸就是底图尺寸，\n边距按底图像素计算。"));
    }
    {
        // 原「预设」「导出位置」两张卡合并：都只占一行，且都属于「整页级」的存取操作
        auto *card = params()->addCard(HwSimPage::tr("预设与输出"), 176);

        preset_ = new QComboBox;
        // ⚠️ 不能叫「参数预设」——那是 Tab 的标题，UIA 会先命中 Tab
        preset_->setAccessibleName(HwSimPage::tr("预设列表"));
        preset_->setToolTip(HwSimPage::tr("选中即套用整套参数。\n"
                                          "自己存的预设在 data/hwsim/presets/user。"));
        card->addWidget(preset_);

        auto *saveBtn = Theme::glyphButton(QStringLiteral("save"), HwSimPage::tr("另存为…"));
        saveBtn->setAccessibleName(HwSimPage::tr("另存为预设"));
        saveBtn->setToolTip(HwSimPage::tr("把当前全部参数存成一个命名预设"));
        auto *delBtn = Theme::glyphButton(QStringLiteral("remove"), HwSimPage::tr("删除"));
        delBtn->setAccessibleName(HwSimPage::tr("删除预设"));
        delBtn->setToolTip(HwSimPage::tr("删除当前选中的预设（出厂预设不可删除）"));
        card->addEvenRow({saveBtn, delBtn});   // 两个短按钮并排，省掉一整行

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
            ui::syncDirButton(outDirBtn_, dir, HwSimPage::tr("输出目录"),
                              HwSimPage::tr("输出目录…"));
            saveSettings();
        });

        card->addHint(HwSimPage::tr("导出为 0.png、1.png…（文字超出一张纸时续页）。"));
    }

    // ================= Tab 2 · 排版与笔迹 =================
    addParamPage(HwSimPage::tr("排版与笔迹"));
    {
        auto *card = params()->addCard(HwSimPage::tr("字距与行距"), 176);

        wordSpacing_ = ParamCard::makeSpin(-500, 2000, kDefWordSpacing,
                                HwSimPage::tr("相邻两字之间额外留出的空隙（像素）"));
        wordSpacingSigma_ = ParamCard::makeSpin(0, 200, 0,
                                     HwSimPage::tr("字距随机浮动幅度（0 = 字距完全一致）"));
        // ⚠️ 名称要短：3 卡时每半栏约 139px，4 汉字标签 + 68px 数字框刚好卡满；
        //    曾用「字水平间距」「行位置波动」→ 4 卡（每半 100px）时右边缘被裁成「字水平间」「行位置波」
        card->addPairRow(HwSimPage::tr("字距"), wordSpacing_,
                         HwSimPage::tr("字距波动"), wordSpacingSigma_);

        lineGap_ = ParamCard::makeSpin(0, 2000, kDefLineGap,
                            HwSimPage::tr("两行之间的空隙；实际行距 = 本值 + 字号"));
        lineGapSigma_ = ParamCard::makeSpin(0, 200, 0,
                                 HwSimPage::tr("每行上下随机浮动幅度（0 = 行绝对水平）"));
        card->addPairRow(HwSimPage::tr("行距"), lineGap_,
                         HwSimPage::tr("行距波动"), lineGapSigma_);

        // 原「换行」卡并入本卡：按格子排版时每格步进 = 字距 + 字号，本来就跟字距绑在一起
        gridLayout_ = new QCheckBox(HwSimPage::tr("按格子排版"));
        gridLayout_->setToolTip(HwSimPage::tr("勾选后每个字占据固定格子（步进 = 字距 + 字号），"
                                               "适合作文格纸；不勾选则按字宽自然推进（默认）"));
        card->addInlineRow({gridLayout_}, 0);

        card->addHint(HwSimPage::tr("按格子排版时步进 = 字距 + 字号；\n"
                                     "行尾遇到「，。」会自动提前换行，避免标点悬挂出界。"));
    }
    {
        auto *card = params()->addCard(HwSimPage::tr("页边距"), 176);

        marginUp_ = ParamCard::makeSpin(-5000, 20000, kDefMarginUp,
                             HwSimPage::tr("首行上方的留白（像素），可为负"));
        marginDown_ = ParamCard::makeSpin(-5000, 20000, kDefMarginDown,
                               HwSimPage::tr("末行下方的留白（像素），可为负"));
        card->addPairRow(HwSimPage::tr("上"), marginUp_, HwSimPage::tr("下"), marginDown_);

        marginLeft_ = ParamCard::makeSpin(-5000, 20000, kDefMarginLeft,
                               HwSimPage::tr("每行左侧留白（像素），可为负"));
        marginRight_ = ParamCard::makeSpin(-5000, 20000, kDefMarginRight,
                                HwSimPage::tr("每行右侧留白（像素），可为负；"
                                               "实际右边距还要减去 2 倍字水平间距（与参考软件一致）"));
        card->addPairRow(HwSimPage::tr("左"), marginLeft_, HwSimPage::tr("右"), marginRight_);

        card->addHint(HwSimPage::tr("单位都是底图像素。"));
    }
    {
        // 原「笔画抖动」「随机性」两张卡合并：种子本来就是笔迹随机性的一部分
        auto *card = params()->addCard(HwSimPage::tr("笔画抖动"), 176);

        perturbX_ = ParamCard::makeSpin(0, 200, kDefPerturbX,
                             HwSimPage::tr("每根笔画左右随机偏移的幅度（像素）；0 = 不偏移"));
        perturbY_ = ParamCard::makeSpin(0, 200, kDefPerturbY,
                             HwSimPage::tr("每根笔画上下随机偏移的幅度（像素）；0 = 不偏移"));
        card->addPairRow(HwSimPage::tr("水平位移"), perturbX_,
                         HwSimPage::tr("竖直位移"), perturbY_);

        perturbTheta_ = new QDoubleSpinBox;
        perturbTheta_->setRange(0.0, 3.14);
        perturbTheta_->setSingleStep(0.01);
        perturbTheta_->setDecimals(2);
        perturbTheta_->setValue(kDefPerturbTheta);
        perturbTheta_->setToolTip(HwSimPage::tr("每根笔画绕自身中心随机旋转的幅度（0~3.14 弧度）。\n"
                                                "0.05 ≈ 3°，是「手写感」的主要来源。"));
        ParamCard::hugSpin(perturbTheta_);   // 0.00～3.14 → 4 个字符宽
        card->addInlineRow({new QLabel(HwSimPage::tr("旋转")), perturbTheta_});

        // 种子最大 2000000000（10 位）→ 由 hugSpin 按「最长值」自动定宽（约 110），
        // 名称缩成 2 字腾出空间。写死宽度会随取值域变化而裁字，故不再硬编码。
        seed_ = ParamCard::makeSpin(0, 2000000000, 0,
                         HwSimPage::tr("0 = 每次生成都不一样；填一个非 0 的数，"
                                        "同样的参数就会得到完全一样的笔迹（便于复现）"));
        card->addInlineRow({new QLabel(HwSimPage::tr("种子")), seed_});

        card->addHint(HwSimPage::tr("笔画 = 文字的 4 连通区域；σ 越大越潦草。\n"
                                     "种子非 0 时，同参数可复现同一份笔迹。"));
    }

    // ---- 参数 ↔ 持久化 的绑定（key 与 ini / 预设字段一一对应）----
    // 顺序无所谓；出厂默认值来自 captureDefaults()，所以上面每个控件都显式设了初值。
    binder_.bind("red", inkR_);
    binder_.bind("green", inkG_);
    binder_.bind("blue", inkB_);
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

    exportBtn_ = addAction(HwSimPage::tr("导出图片"), QStringLiteral("save"),
                           HwSimPage::tr("把最近一次预览的结果写入输出目录"));

    addResetAction(HwSimPage::tr("把本模块的全部参数恢复为软件初始值。\n"
                                 "字体、纸张底图与输出目录会保留。"));

    addOpenOutDirAction(HwSimPage::tr("在资源管理器中打开导出目录"),
                        [this] { return outDir_; });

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
    connect(fontBtn_, &QPushButton::clicked, this, &HwSimPage::onPickFont);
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
    for (QSpinBox *s : {inkR_, inkG_, inkB_})
        connect(s, &QSpinBox::valueChanged, this, [this, schedule](int) {
            syncInkSwatch();
            schedule();
        });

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
    p.ink = QColor(inkR_->value(), inkG_->value(), inkB_->value());
    p.gridLayout = gridLayout_->isChecked();
    p.seed = quint64(seed_->value());
    return p;
}

void HwSimPage::syncInkSwatch()
{
    if (!inkBtn_)
        return;
    const QColor c(inkR_->value(), inkG_->value(), inkB_->value());

    // 按钮是**纯图标按钮**（Theme::iconButton，固定 24×24），图标就是当前墨色的 14×14 色块，
    // 紧挨 R/G/B 三个数字框。⚠️ 这里**绝不能 setText** —— 一旦有文字，
    // setFixedSize(24,24) 就会把文字裁成一条缝（原来是文字按钮，改成色块后已去掉）。
    QPixmap pm(14, 14);
    pm.fill(c);
    QPainter p(&pm);
    p.setPen(QColor(0, 0, 0, 70));
    p.setBrush(Qt::NoBrush);
    p.drawRect(0, 0, pm.width() - 1, pm.height() - 1);
    p.end();

    inkBtn_->setIcon(QIcon(pm));
    inkBtn_->setIconSize(QSize(14, 14));
    inkBtn_->setToolTip(HwSimPage::tr("当前墨色 %1；点击打开系统调色板").arg(c.name().toUpper()));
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
        fontCombo_->setToolTip(HwSimPage::tr("软件自带的手写字体；要用自己的字体点下面的「选择字体文件…」\n"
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
            out << QString::number(inkR_->value());
        else if (key == QLatin1String("green"))
            out << QString::number(inkG_->value());
        else if (key == QLatin1String("blue"))
            out << QString::number(inkB_->value());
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

    ui::syncDirButton(outDirBtn_, outDir_, HwSimPage::tr("输出目录"),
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
    refreshAssetCombos();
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
    updateDerivedHints();
    saveSettings();
}

void HwSimPage::onPickInkColor()
{
    const QColor c = QColorDialog::getColor(QColor(inkR_->value(), inkG_->value(), inkB_->value()),
                                            this, HwSimPage::tr("选择墨色"));
    if (!c.isValid())
        return;
    inkR_->setValue(c.red());
    inkG_->setValue(c.green());
    inkB_->setValue(c.blue());
    syncInkSwatch();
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
        const bool first = !hasRendered_;
        hasRendered_ = true;
        canvas_->setImage(pages_.first());
        if (first)
            canvas_->fitView();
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
            updateDerivedHints();
            saveSettings();
        }
        break;
    }
}
