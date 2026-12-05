#include "features/docclean/ui/DocCleanPage.h"

#include "ui/Theme.h"
#include "core/image/Filters.h"
#include "core/config/AppConfig.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include "features/docclean/DocDetect.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/OutputCard.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QTransform>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <algorithm>

// 漂白页卡片/骨架装配（buildWorkArea / buildParamPages / 色调·漂白·矫正·输出·文件五卡 / buildActions）：
// 自 DocCleanPage.cpp 分片拆出（MosaicPageCards 同款范式）。装配段对页面匿名 ns 零依赖，
// 状态/预览/工具/输出/持久化主干仍在 DocCleanPage.cpp，成员与接线契约不变。

void DocCleanPage::buildWorkArea()
{
    files_ = new ImageListPanel;
    // 底部横条口径（与超分/马赛克页一致）：工具条并入标题行，高度全部让给缩略图。
    files_->setCompactToolbar(true);
    files_->setScopeSelectorVisible(false);

    srcCanvas_ = new ImageCanvas;
    srcCanvas_->setObjectName(QStringLiteral("SrcCanvas"));
    // 固定取景：滚轮 / 1:1 / 拖拽平移全部失效；换图与改窗口仍自动适应，图片始终完整可见。
    srcCanvas_->setZoomEnabled(false);

    auto *center = new QWidget;
    auto *centerBox = new QVBoxLayout(center);
    centerBox->setContentsMargins(0, 0, 0, 0);
    centerBox->setSpacing(6);

    auto *pane = makeCanvasPane(DocCleanPage::tr("工作区"), srcCanvas_);
    pane->setZoomControlsVisible(false);
    // 与右栏操作带、底部列表标题行统一成 40 高标题带。
    pane->setHeadHeight(theme::kTallPaneHead);
    pane->setHeadSpacing(0);
    pane->setHeadVShift(1);
    pane->setHeadPadding(12);

    // 标题行工具钮（2026-11-28 风格与超分预览标题行统一：viewBtn 平底 30×30、20px 图标、
    // 无边框悬停底；原 glyphButton 文字钮 + 分隔条撤掉）。裁剪与取消裁剪合并成一颗开关钮：
    // 点亮进裁剪，再点（或 Esc）= 取消本次裁剪（不写回）；写回只走「确认裁剪」。
    // accessibleName 保持原动作名（zoomprobe 按「裁剪 / 确认裁剪 / 橡皮」定位）。
    const auto makeHeadTool = [pane](const QString &acc, const QString &tip) {
        auto *b = new QPushButton(pane);
        b->setProperty("viewBtn", true);
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(30, 30);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        b->setAccessibleName(acc);
        return b;
    };
    cropBtn_ = makeHeadTool(DocCleanPage::tr("裁剪"),
                            DocCleanPage::tr("点亮进入裁剪；再点或 Esc 取消"));
    cropBtn_->setCheckable(true);
    finishCropBtn_ = makeHeadTool(DocCleanPage::tr("确认裁剪"),
                                  DocCleanPage::tr("拉正并只留框内"));
    eraserBtn_ = makeHeadTool(DocCleanPage::tr("橡皮"),
                              DocCleanPage::tr("滚轮调半径，Esc 退出"));
    eraserBtn_->setCheckable(true);
    // 三态换图（常态主文字色 / 禁用灰 / 勾选白压强调底）走事件过滤器换图 —— QSS 接管后
    // QIcon::Mode 不生效，见 paintIconOnState。本页没有 QSignalBlocker 回填 checked 的
    // 路径，靠 toggled 换图安全。
    ui::paintIconOnState(cropBtn_, QStringLiteral("crop"), 20,
                         QColor(theme::kText), QColor(theme::kTextMuted), QColor(Qt::white));
    ui::paintIconOnState(finishCropBtn_, QStringLiteral("confirm"), 20,
                         QColor(theme::kText), QColor(theme::kTextMuted), QColor());
    ui::paintIconOnState(eraserBtn_, QStringLiteral("eraser"), 20,
                         QColor(theme::kText), QColor(theme::kTextMuted), QColor(Qt::white));

    auto *toolRow = new QWidget(pane);
    toolRow->setObjectName(QStringLiteral("ActionRow"));
    auto *toolBox = new QHBoxLayout(toolRow);
    toolBox->setContentsMargins(0, 0, 0, 0);
    toolBox->setSpacing(4);
    toolBox->addWidget(cropBtn_, 0, Qt::AlignVCenter);
    toolBox->addWidget(finishCropBtn_, 0, Qt::AlignVCenter);
    // 橡皮与左边裁剪组隔一个钮位（2026-11-28，同超分行组间距口径）。
    toolBox->addSpacing(30);
    toolBox->addWidget(eraserBtn_, 0, Qt::AlignVCenter);
    pane->addHeadWidget(toolRow);

    connect(cropBtn_, &QPushButton::toggled, this, [this](bool) { onCropToggle(); });
    connect(finishCropBtn_, &QPushButton::clicked, this, &DocCleanPage::onFinishCrop);
    // 取消裁剪 = 再点一次「裁剪」或 Esc（cancelCrop），不再有独立按钮（2026-11-28 合并）。
    // 裁剪框上按 Enter = 点「确认裁剪」（画布在 QuadCrop 模式吃 Return/Enter）。
    connect(srcCanvas_, &ImageCanvas::cropConfirmed, this, &DocCleanPage::onFinishCrop);
    connect(eraserBtn_, &QPushButton::toggled, this, &DocCleanPage::onEraserToggled);
    connect(srcCanvas_, &ImageCanvas::brushStroke,
            this, &DocCleanPage::onBrushStroke);
    connect(srcCanvas_, &ImageCanvas::brushRadiusChanged, this, [this](int r) {
        eraserRadius_ = r;
        if (erasing_)
            canvasBar_->setInfo(DocCleanPage::tr("橡皮  R=%1 px（滚轮调节）").arg(r));
    });

    centerBox->addWidget(pane, 1);
    // 状态文字改由主窗口标题显示，不再占一行。
    canvasBar_ = new CanvasInfoBar(DocCleanPage::tr("在左侧照片列表中选择图片"), this);
    canvasBar_->hide();
    syncToolEnabled();

    // 左列竖向分栏（上工作区 / 下图片列表）+ 右参数区，版式细节见 SidebarPage。
    buildSidebarWorkArea(center, files_);
}

void DocCleanPage::buildParamPages()
{
    addControlTab(DocCleanPage::tr("参数"));
    buildToneCard();
    buildBleachCard();
    buildCorrectionCard();
    buildOutputCard();
    buildFileCard();
}

void DocCleanPage::buildToneCard()
{
    auto *card = addCard(DocCleanPage::tr("图像调整"));
    auto *rotL = theme::iconButton(QStringLiteral("rotateL"), DocCleanPage::tr("左旋 90°"), 24);
    auto *rotR = theme::iconButton(QStringLiteral("rotateR"), DocCleanPage::tr("右旋 90°"), 24);
    auto *invBtn = theme::iconButton(QStringLiteral("invert"), DocCleanPage::tr("反色"), 24);
    // 一行三个动作按钮 → 三等分铺满整行（用户确认「按钮行也等分」）；iconButton 默认固定 24×24，这里放开宽度只锁高度。
    for (auto *b : {rotL, rotR, invBtn}) {
        b->setMinimumWidth(0);
        b->setMaximumWidth(QWIDGETSIZE_MAX);
        b->setFixedHeight(24);
    }
    card->addEvenRow({rotL, rotR, invBtn}, 5);

    const auto tone = card->addSliderPair(
        DocCleanPage::tr("对比度"), -100, 100, 0,
        [this](int v) { params_.contrast = v; onParamChanged(); },
        DocCleanPage::tr("伽马"), 2, 50, 10,
        [this](int v) { params_.gamma = v / 10.0; onParamChanged(); },
        1.0, 10.0);
    contrast_ = tone.sliderA;
    gamma_ = tone.sliderB;
    contrast_->setToolTip(DocCleanPage::tr("负柔正硬"));
    gamma_->setToolTip(DocCleanPage::tr("越大越亮"));

    autoQuant_ = ParamCard::makeCheck(DocCleanPage::tr("自动色阶"), DocCleanPage::tr("按百分位拉黑白场"));
    sharpen_ = new QCheckBox(DocCleanPage::tr("锐化"));
    {
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(autoQuant_);
        halves.second->addWidget(sharpen_);
    }

    const auto noise = card->addSliderPair(
        DocCleanPage::tr("灰度增强"), 0, 100, 0,
        [this](int v) { params_.grayEnhanceStrength = v; onParamChanged(); },
        DocCleanPage::tr("降噪"), 0, 100, 0,
        [this](int v) { params_.reduceNoiseStrength = v; onParamChanged(); });
    grayEnhStrength_ = noise.sliderA;
    reduceNoiseStrength_ = noise.sliderB;
    grayEnhStrength_->setAccessibleName(DocCleanPage::tr("灰度增强强度"));
    grayEnhStrength_->setToolTip(DocCleanPage::tr("S 形拉伸，灰字更实"));
    reduceNoiseStrength_->setAccessibleName(DocCleanPage::tr("降噪强度"));
    reduceNoiseStrength_->setToolTip(DocCleanPage::tr("3×3 中值滤波压噪点"));

    connect(rotL, &QPushButton::clicked, this, &DocCleanPage::onRotateLeft);
    connect(rotR, &QPushButton::clicked, this, &DocCleanPage::onRotateRight);
    connect(invBtn, &QPushButton::clicked, this, &DocCleanPage::onInvert);
    connect(autoQuant_, &QCheckBox::toggled, this,
            [this](bool on) { params_.autoQuantize = on; onParamChanged(); });
    connect(sharpen_, &QCheckBox::toggled, this,
            [this](bool on) { params_.sharpenOn = on; onParamChanged(); });
}

void DocCleanPage::buildBleachCard()
{
    auto *card = addCard(DocCleanPage::tr("漂白"));
    bleachOn_ = new QCheckBox(DocCleanPage::tr("启用漂白"));
    bleachOn_->setChecked(true);
    bleachMode_ = new QComboBox;
    bleachMode_->addItems({DocCleanPage::tr("黑白"), DocCleanPage::tr("彩色")});
    bleachMode_->setAccessibleName(DocCleanPage::tr("漂白方式"));
    bleachMode_->setToolTip(DocCleanPage::tr("保留红蓝笔迹公章"));
    ParamCard::hugContents(bleachMode_);
    // 「开关+方式+算法」压成一行（三者都是漂白模式选择）。⚠️ 下拉宽度取决于最长条目：「自适应阈值」会顶破这行（实测超约 11px），缩成「自适应」。
    bleachAlgo_ = new QComboBox;
    bleachAlgo_->addItems({DocCleanPage::tr("实时"), DocCleanPage::tr("快速"),
                           DocCleanPage::tr("自适应")});
    bleachAlgo_->setAccessibleName(DocCleanPage::tr("算法"));
    ParamCard::hugContents(bleachAlgo_);
    card->addEvenLabeledRow({QString(), DocCleanPage::tr("方式"), DocCleanPage::tr("算法")},
                            {bleachOn_, bleachMode_, bleachAlgo_});

    strength_ = card->addSlider(DocCleanPage::tr("强度"), 0, 100, 60,
                                [this](int v) { params_.strength = v; onParamChanged(); }).slider;
    strength_->setToolTip(DocCleanPage::tr("越大越干净"));

    const auto detail = card->addSliderPair(
        DocCleanPage::tr("深度"), 0, 100, 60,
        [this](int v) { params_.depth = v; onParamChanged(); },
        DocCleanPage::tr("彩色保留"), 0, 100, 35,
        [this](int v) { params_.colorThreshold = v; onParamChanged(); });
    depth_ = detail.sliderA;
    colorThr_ = detail.sliderB;
    depth_->setToolTip(DocCleanPage::tr("越大越暗"));
    colorThr_->setToolTip(DocCleanPage::tr("高于此值保留原色"));

    auto *presetLabel = new QLabel(DocCleanPage::tr("强度预设"));
    auto *presetS = new QPushButton(DocCleanPage::tr("小"));
    auto *presetM = new QPushButton(DocCleanPage::tr("中"));
    auto *presetL = new QPushButton(DocCleanPage::tr("大"));
    for (auto *b : {presetS, presetM, presetL})
        b->setCursor(Qt::PointingHandCursor);
    presetS->setToolTip(DocCleanPage::tr("强度30/深度30"));
    presetM->setToolTip(DocCleanPage::tr("强度60/深度60"));
    presetL->setToolTip(DocCleanPage::tr("强度90/深度90"));
    {
        auto *row = card->addRowLayout(4);
        row->addWidget(presetLabel);
        for (auto *b : {presetS, presetM, presetL}) {
            b->setSizePolicy(QSizePolicy::Ignored, b->sizePolicy().verticalPolicy());
            row->addWidget(b, 1);
        }
    }
    const auto applyPreset = [this](int v) {
        if (strength_)
            strength_->setValue(v);
        if (depth_)
            depth_->setValue(v);
    };
    connect(presetS, &QPushButton::clicked, this, [applyPreset] { applyPreset(30); });
    connect(presetM, &QPushButton::clicked, this, [applyPreset] { applyPreset(60); });
    connect(presetL, &QPushButton::clicked, this, [applyPreset] { applyPreset(90); });

    connect(bleachOn_, &QCheckBox::toggled, this,
            [this](bool on) { params_.bleachOn = on; onParamChanged(); });
    connect(bleachMode_, &QComboBox::currentIndexChanged, this, [this](int i) {
        params_.bleachMode = i == 0 ? algo::BleachMode::BlackWhite : algo::BleachMode::Color;
        onParamChanged();
    });
    connect(bleachAlgo_, &QComboBox::currentIndexChanged, this, [this](int i) {
        params_.bleachAlgo = algo::BleachAlgo(i);
        onParamChanged();
    });
}

void DocCleanPage::buildCorrectionCard()
{
    auto *card = addCard(DocCleanPage::tr("其他操作"));

    cropMode_ = new QComboBox;
    cropMode_->addItems({DocCleanPage::tr("切除"), DocCleanPage::tr("留白")});
    cropMode_->setCurrentIndex(0);
    cropMode_->setAccessibleName(DocCleanPage::tr("裁切方式"));
    cropMode_->setToolTip(DocCleanPage::tr("切除=只留框内"));
    ParamCard::hugContents(cropMode_);
    transparent_ = ParamCard::makeCheck(DocCleanPage::tr("透明 PNG"), DocCleanPage::tr("把漂白后的白底变成透明"));
    {
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(new QLabel(DocCleanPage::tr("裁切方式")));
        halves.first->addWidget(cropMode_, 1);
        halves.second->addWidget(transparent_);
        halves.second->addStretch(1);
    }

    despeckle_ = ParamCard::makeCheck(DocCleanPage::tr("去麻点"), DocCleanPage::tr("抹掉孤立的深色小点"));
    despeckleRadius_ = card->addSliderWith(despeckle_, 1, 4, 2,
                                           [this](int v) {
                                               params_.despeckleRadius = v;
                                               onParamChanged();
                                           }).slider;
    despeckleRadius_->setAccessibleName(DocCleanPage::tr("去麻点半径"));
    despeckleRadius_->setToolTip(DocCleanPage::tr("勾选「去麻点」后才生效"));

    connect(cropMode_, &QComboBox::currentIndexChanged, this, [this](int i) {
        params_.cropMode = i == 0 ? algo::CropMode::Clip : algo::CropMode::LeaveBlank;
        // ⚠️ bind() 只登记键↔控件，不负责保存：必须另接 onParamChanged()（防抖重算预览 + 落盘）。
        onParamChanged();
    });
    connect(despeckle_, &QCheckBox::toggled, this,
            [this](bool on) { params_.despeckleOn = on; onParamChanged(); });
    connect(transparent_, &QCheckBox::toggled, this,
            [this](bool on) { params_.transparentOn = on; onParamChanged(); });
}

void DocCleanPage::buildOutputCard()
{
    auto *card = addCard(DocCleanPage::tr("输出规格"));
    paper_ = new QComboBox;
    paper_->addItems({DocCleanPage::tr("按原图"), DocCleanPage::tr("A4 规格化"),
                      DocCleanPage::tr("B5 规格化")});
    paper_->setAccessibleName(DocCleanPage::tr("页面规格"));
    paper_->setToolTip(DocCleanPage::tr("规格化按 DPI 居中"));
    ParamCard::hugContents(paper_);
    landscape_ = new QCheckBox(DocCleanPage::tr("横向"));
    landscape_->setToolTip(DocCleanPage::tr("仅 A4/B5"));
    {
        const auto halves = card->addHalfRow(8);
        auto *paperLabel = new QLabel(DocCleanPage::tr("规格"));
        halves.first->addWidget(paperLabel);
        halves.first->addWidget(paper_);
        halves.first->addStretch(1);
        halves.second->addWidget(landscape_);
    }

    dpi_ = new QSpinBox;
    dpi_->setRange(72, 1200);
    dpi_->setValue(300);
    dpi_->setAccessibleName(DocCleanPage::tr("输出 DPI"));
    dpi_->setToolTip(DocCleanPage::tr("仅规格化生效"));
    ParamCard::hugSpin(dpi_);
    outFormat_ = new QComboBox;
    outFormat_->addItems({QStringLiteral("PNG"), QStringLiteral("JPG")});
    outFormat_->setAccessibleName(DocCleanPage::tr("输出格式"));
    outFormat_->setToolTip(DocCleanPage::tr("仅规格化生效"));
    ParamCard::hugContents(outFormat_);
    {
        const auto halves = card->addHalfRow(8);
        auto *dpiLabel = new QLabel(QStringLiteral("DPI"));
        halves.first->addWidget(dpiLabel);
        halves.first->addWidget(dpi_);
        halves.first->addStretch(1);

        auto *formatLabel = new QLabel(DocCleanPage::tr("格式"));
        halves.second->addWidget(formatLabel);
        halves.second->addWidget(outFormat_);
        halves.second->addStretch(1);
    }

    // 无效即灰显：横向 / DPI / 格式都只作用于「规格化」输出，「按原图」时控件留着但置灰；JPG 质量不设滑块，保存一律用最好档（见 PaperOutput.h）。
    const auto updateSpecEnabled = [this] {
        const bool normalize = params_.paper != algo::PaperSize::Original;
        landscape_->setEnabled(normalize);
        dpi_->setEnabled(normalize);
        outFormat_->setEnabled(normalize);
    };
    connect(paper_, &QComboBox::currentIndexChanged, this, [this, updateSpecEnabled](int i) {
        params_.paper = algo::PaperSize(i);
        updateSpecEnabled();
        onParamChanged();
    });
    connect(landscape_, &QCheckBox::toggled, this,
            [this](bool on) { params_.landscape = on; onParamChanged(); });
    connect(dpi_, &QSpinBox::valueChanged, this,
            [this](int v) { params_.dpi = v; onParamChanged(); });
    // 输出格式只影响保存，不参与预览 → 同样走防抖，保证被强杀也不丢
    connect(outFormat_, &QComboBox::currentIndexChanged, this, [this, updateSpecEnabled] {
        updateSpecEnabled();
        onParamChanged();
    });
    updateSpecEnabled();
}

void DocCleanPage::buildFileCard()
{
    // 三方式的目录口径（「子目录」档不走模块默认口径 → dirOverride 整条接管）。
    ui::OutputSpec spec;
    spec.cardTitle = DocCleanPage::tr("文件输出");
    spec.modeLabel = DocCleanPage::tr("输出方式");
    spec.modes = {{DocCleanPage::tr("子目录"), false},
                  {DocCleanPage::tr("原路径重命名"), false},
                  {DocCleanPage::tr("指定路径"), true}};
    spec.suffixLabel = DocCleanPage::tr("后缀");
    spec.suffixDefault = DocCleanPage::tr("_漂白");
    spec.suffixAccessibleName = DocCleanPage::tr("文件名后缀");
    spec.dirAccessibleName = DocCleanPage::tr("输出目录");
    spec.dirFallbackName = DocCleanPage::tr("漂白输出");
    spec.syncDirButton = [](QPushButton *btn, bool pick, const QString &dir) {
        // 非「指定路径」档固定显示「源目录」—— 免得灰按钮上写着「输出目录：漂白输出」让人以为结果真会落到那儿。
        if (pick)
            ui::syncDirButton(btn, dir, DocCleanPage::tr("输出目录"),
                              DocCleanPage::tr("输出目录：漂白输出"));
        else
            ui::syncDirButton(btn, QString(), DocCleanPage::tr("输出目录"),
                              DocCleanPage::tr("源目录"));
    };
    // 三种方式用具体文件名写清差别（≤16 汉字不折行，口径同图像处理页）；「原路径重命名」后缀为空 = 输出就是源文件本身，必须把危险写在脸上。
    spec.hintText = [](int mode, const QString &sfx, bool dirSet) {
        switch (mode) {
        case DocCleanPage::OutModeRenameInPlace:
            return sfx.isEmpty() ? DocCleanPage::tr("为空会覆盖源文件")
                                 : DocCleanPage::tr("写在源图旁：a.jpg → a%1.jpg").arg(sfx);
        case DocCleanPage::OutModePickDir:
            return dirSet
                       ? DocCleanPage::tr("写到所选目录")
                       : DocCleanPage::tr("未选时写到「漂白输出」");
        default:
            return DocCleanPage::tr("写在源图旁子目录：a.jpg → 漂白输出/a%1.jpg").arg(sfx);
        }
    };
    // ⚠️ modeRowLayout 分支里 OutputCard 不再设下拉的无障碍名 → 这里必须补（自动化按它定位）。
    spec.modeRowLayout = [](ParamCard *card, QComboBox *mode, QLineEdit *suffix) {
        mode->setAccessibleName(DocCleanPage::tr("输出方式"));
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(new QLabel(DocCleanPage::tr("输出方式")));
        halves.first->addWidget(mode, 1);
        halves.second->addWidget(new QLabel(DocCleanPage::tr("后缀")));
        halves.second->addWidget(suffix, 1);
    };
    // 目录口径：三档里有两档不是模块默认口径（「子目录」档建源图旁子目录、「指定路径」档未选目录也回退该子目录）→ 整条覆盖掉。
    spec.dirOverride = [this](const QString &sourcePath) {
        switch (outMode()) {
        case DocCleanPage::OutModeRenameInPlace: {   // 原路径重命名：源图所在目录（批处理的是同一个目录的图）
            return sourcePath.isEmpty() ? QDir::currentPath()
                                        : QFileInfo(sourcePath).absolutePath();
        }
        case DocCleanPage::OutModePickDir:     // 指定路径：没选过目录时回退到「子目录」档（口径同图像处理页）
            if (!outCard_->pickedDir().isEmpty())
                return outCard_->pickedDir();
            return ui::defaultOutputDir(QString(), curPath_, DocCleanPage::tr("漂白输出"));
        default:    // 子目录（出厂）：源图目录 / 运行目录下的「漂白输出」，不再受所选目录影响
            return ui::defaultOutputDir(QString(), curPath_, DocCleanPage::tr("漂白输出"));
        }
    };

    auto *card = addCard(spec.cardTitle);
    outCard_ = std::make_unique<ui::OutputCard>(card, spec);

    outCard_->modeCombo()->setToolTip(DocCleanPage::tr("输出位置"));
    outCard_->dirButton()->setToolTip(
        DocCleanPage::tr("未选时写到「漂白输出」"));

    outCard_->setOnChanged([this] { onParamChanged(); });

    connect(outCard_->dirButton(), &QPushButton::clicked, this, &DocCleanPage::onPickOutDir);
}


void DocCleanPage::buildActions()
{
    saveBtn_ = addAction(DocCleanPage::tr("保存"), QStringLiteral("save"),
                         DocCleanPage::tr("按当前参数写入输出目录"));
    auto *printBtn = addAction(DocCleanPage::tr("打印"), QStringLiteral("print"),
                               DocCleanPage::tr("居中打印当前漂白结果"));
    batchBtn_ = addAction(DocCleanPage::tr("批处理"), QStringLiteral("run"),
                          DocCleanPage::tr("逐张处理并保存全部图片"));
    // 右栏操作带三键等宽横排（SidebarPage 统一口径）。

    addResetAction(DocCleanPage::tr("把参数恢复为软件初始值。\n"
                                    "输出目录会保留。"));

    // 单张动作：批量运行期间必须一起禁用，否则会与后台线程写同一个输出文件。
    setBatchTargets({saveBtn_, printBtn, batchBtn_, resetAction()}, files_);
    requireImagesFor({saveBtn_, printBtn, batchBtn_});

    connect(batchBtn_, &QPushButton::clicked, this, &DocCleanPage::onBatchRun);
    connect(saveBtn_, &QPushButton::clicked, this, &DocCleanPage::onSaveOne);
    connect(printBtn, &QPushButton::clicked, this, &DocCleanPage::onPrint);
}
