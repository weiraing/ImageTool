#include "features/idphoto/ui/IdPhotoPage.h"

#include "core/io/ImageIO.h"
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/FolderTreePanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

// ---------------------------------------------------------------------------
// 预览链路：任何参数/裁剪框变化 → onParamChanged()（防抖 240ms）→ schedulePreview()
// 后台跑 algo::runIdPipeline，完成后落图到成品画布（带「抠图是否生效」标志）。
// 流水线唯一真源在 algo::runIdPipeline（预览 = 保存 = 排版 = coretest）。
// ---------------------------------------------------------------------------

namespace {

const algo::IdSpec &currentSpec(const QString &id)
{
    static const algo::IdSpec kFallback = algo::allSpecs().first();
    const algo::IdSpec *s = algo::specById(id);
    return s ? *s : kFallback;
}

QRect pixelRect(const QRectF &r)
{
    return QRect(qRound(r.left()), qRound(r.top()), qRound(r.width()), qRound(r.height()));
}

// 底色快捷色板（与国内证件照常用底色对齐）。
// ⚠️ name 存中文原文：它同时是规格表 bgHint 的**查表键**（bgPresetByName 按原文匹配），
//    所以只有显示出去的场合才过翻译。
struct BgPreset {
    const char *name;
    QRgb rgb;
};

const BgPreset kBgPresets[] = {
    {QT_TRANSLATE_NOOP("IdPhotoPage", "白"),   qRgb(255, 255, 255)},
    {QT_TRANSLATE_NOOP("IdPhotoPage", "蓝"),   qRgb(0x43, 0x8E, 0xDB)},
    {QT_TRANSLATE_NOOP("IdPhotoPage", "红"),   qRgb(0xBE, 0x00, 0x11)},
    {QT_TRANSLATE_NOOP("IdPhotoPage", "深蓝"), qRgb(0x2C, 0x4A, 0x80)},
    {QT_TRANSLATE_NOOP("IdPhotoPage", "灰"),   qRgb(0xDC, 0xDC, 0xDC)},
};

QString bgPresetDisplayName(const BgPreset &p)
{
    return IdPhotoPage::tr(p.name);
}

QRgb bgPresetByName(const QString &name)
{
    for (const BgPreset &p : kBgPresets)
        if (name == QString::fromUtf8(p.name))
            return p.rgb;
    return 0;
}

// 「常用底色：白/蓝/红」→ 带色块的富文本，规格要求一眼可读
QString bgHintChips(const char *hint)
{
    QStringList chips;
    const QStringList parts = QString::fromUtf8(hint).split(u'/');
    for (const QString &part : parts) {
        const QString raw = part.trimmed();
        const QRgb rgb = bgPresetByName(raw);
        const QString color = rgb != 0 ? QColor(rgb).name()
                                       : QColor(Theme::kTextMuted).name();
        chips << QStringLiteral("<span style='color:%1'>■</span>%2")
                     .arg(color, IdPhotoPage::tr(raw.toUtf8().constData()));
    }
    return chips.join(u' ');
}

} // namespace

IdPhotoPage::IdPhotoPage(QWidget *parent)
    : WorkbenchPage(IdPhotoPage::tr("证件照制作"), parent)
{
    setShellModule(binder_.module());

    // ---------- 左：目录树 ----------
    files_ = new FolderTreePanel;
    setFilePanel(files_);
    files_->setLegend(IdPhotoPage::tr("<span style='color:%1'>选择人像照片目录</span>")
                          .arg(QColor(Theme::kTextMuted).name()));

    // ---------- 中：画布 ----------
    // 原图不挂标尺：源图分辨率任意，毫米刻度没有物理意义只会密成一团；
    // 成品严格是「规格像素 @ 规格 dpi」，毫米标尺才准（dpi 在 updateSpecUi 里给）。
    srcCanvas_ = new ImageCanvas;
    resCanvas_ = new ImageCanvas;
    resCanvas_->setRulerUnit(ImageCanvas::RulerUnit::Mm);
    // 「成品」装的是产物：空态不给「点击或拖入图片」入口（那是在邀请一个没意义的动作）
    resCanvas_->setDropZoneEnabled(false);
    srcPane_ = makeCanvasPane(IdPhotoPage::tr("原图 · 裁剪"), srcCanvas_);
    resPane_ = makeCanvasPane(IdPhotoPage::tr("成品"), resCanvas_);

    buildParamPages();
    bindParams();

    // 裁剪框变化：存回条目 → 更新辅助线 → 防抖预览
    connect(srcCanvas_, &ImageCanvas::cropChanged, this, &IdPhotoPage::onCropChanged);

    // ---------- 预览调度 ----------
    connect(&previewWatcher_, &QFutureWatcher<QPair<QImage, bool>>::finished, this, [this] {
        const QPair<QImage, bool> out = previewWatcher_.result();
        if (out.first.isNull())
            return;
        resCanvas_->setImage(out.first);
        // 首次落图 / 换图后「适应窗口」一次。延后一拍：首张预览落地时初始布局
        // 可能还没稳定（分割条仍在分配宽度），立即 fit 会拿旧尺寸算出错误的缩放
        if (resNeedsFit_) {
            resNeedsFit_ = false;
            QTimer::singleShot(120, this, [this] { resCanvas_->fitView(); });
        }
        QString title = resTitleBase_;
        if (mattingOn_->isChecked() && !out.second)
            title += IdPhotoPage::tr(" · 背景未抠净（调大容差或换纯色原图）");
        resPane_->setTitle(title);
    });
    setupParamDebounce(240);
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        schedulePreview();
        saveSettings();
    });

    // ---------- 目录树 ----------
    connect(files_, &FolderTreePanel::imageChanged, this, &IdPhotoPage::onImageChanged);

    workArea()->addWidget(makeSplitter({files_, srcPane_, resPane_}, {0, 1, 1}, {250, 560, 560}, QStringLiteral("workspace")), 1);

    // ---------- 参数持久化：先登记绑定，再抓出厂默认，最后读 ini ----------
    binder_.captureDefaults();
    loadSettings();
}

// ---------------------------------------------------------------- 参数区构建

void IdPhotoPage::buildParamPages()
{
    buildSpecPage();
    buildColorOutputPage();
    buildActions();

    params()->selectFirst();   // 建页过程中当前分区会跟到最后一次 addPage，复位到第一个
}

// 「规格与抠图」页：规格模板 / 抠图 / 背景 三卡（原「裁剪定位」卡只剩两句提示，
// 并进规格模板卡，省一张卡的壳）
void IdPhotoPage::buildSpecPage()
{
    addParamPage(IdPhotoPage::tr("规格与抠图"));

    // ---- 规格模板 ----
    auto *cardSpec = params()->addCard(IdPhotoPage::tr("规格模板"), 265);
    category_ = cardSpec->addComboRow(IdPhotoPage::tr("分类"), {});
    for (const algo::IdCategory &c : algo::idCategories())
        category_->addItem(algo::categoryDisplayName(c), QString::fromLatin1(c.key));
    // 先填条目再接信号：构造期不触发 onCategoryChanged（spec_ 还没建）
    connect(category_, &QComboBox::currentIndexChanged, this, &IdPhotoPage::onCategoryChanged);

    spec_ = new QComboBox;
    ParamCard::hugContents(spec_);
    spec_->setAccessibleName(IdPhotoPage::tr("规格"));
    connect(spec_, &QComboBox::currentIndexChanged, this, &IdPhotoPage::onSpecChanged);
    cardSpec->addRow(IdPhotoPage::tr("规格"), spec_);

    specInfo_ = new QLabel;
    specInfo_->setTextFormat(Qt::RichText);
    specInfo_->setWordWrap(true);
    specInfo_->setStyleSheet(QStringLiteral("color:%1").arg(QColor(Theme::kTextSecondary).name()));
    cardSpec->addWidget(specInfo_);

    // 裁剪动作放在规格卡里（离模板辅助线最近），操作区只留全流程动作
    auto *autoCropBtn = Theme::glyphButton(QStringLiteral("corners"), IdPhotoPage::tr("智能裁剪"),
                                           IdPhotoPage::tr("按肤色+头发估计头部位置，自动摆放裁剪框"));
    cropShow_ = new QCheckBox(IdPhotoPage::tr("显示裁剪框"));
    cropShow_->setChecked(true);
    connect(cropShow_, &QCheckBox::toggled, this, &IdPhotoPage::onCropToggle);
    connect(autoCropBtn, &QPushButton::clicked, this, &IdPhotoPage::onAutoCrop);
    cardSpec->addEvenRow({autoCropBtn, cropShow_});
    cardSpec->addHint(IdPhotoPage::tr("裁剪框按规格锁定比例：拖手柄或用方向键（Shift 大步）"
                                     "让头顶线、眼线对齐模板位置。"));

    // ---- 抠图 ----
    auto *cardMatting = params()->addCard(IdPhotoPage::tr("抠图"), 250);
    mattingOn_ = new QCheckBox(IdPhotoPage::tr("自动抠图（纯色背景）"));
    mattingOn_->setChecked(true);
    connect(mattingOn_, &QCheckBox::toggled, this, &IdPhotoPage::onParamChanged);
    cardMatting->addWidget(mattingOn_);
    tolerance_ = cardMatting->addSlider(IdPhotoPage::tr("容差"), 8, 120, 40,
                                        [this](int) { onParamChanged(); }).slider;
    auto fsPair = cardMatting->addSliderPair(IdPhotoPage::tr("边缘羽化"), 0, 8, 2,
                                             [this](int) { onParamChanged(); },
                                             IdPhotoPage::tr("收缩"), -10, 10, 0,
                                             [this](int) { onParamChanged(); });
    feather_ = fsPair.sliderA;
    maskShift_ = fsPair.sliderB;
    maskShift_->setToolTip(IdPhotoPage::tr("边缘收缩：正数把人像边缘往里收，负数扩张"));
    cardMatting->addHint(IdPhotoPage::tr("容差越小抠得越保守；背景有阴影/渐变时适当加大。"
                                        "发丝边缘自动去色晕，换底后不带原背景的色边。"));

    // ---- 背景 ----
    auto *cardBg = params()->addCard(IdPhotoPage::tr("背景"), 250);
    bgKind_ = cardBg->addComboRow(IdPhotoPage::tr("类型"),
                                  {IdPhotoPage::tr("纯色"), IdPhotoPage::tr("渐变"), IdPhotoPage::tr("图片")});
    bgKind_->setItemData(0, int(algo::IdBgKind::Color));
    bgKind_->setItemData(1, int(algo::IdBgKind::Gradient));
    bgKind_->setItemData(2, int(algo::IdBgKind::Image));
    connect(bgKind_, &QComboBox::currentIndexChanged, this, &IdPhotoPage::onParamChanged);

    // 底色快捷色板：常用证件底色一键切换，末尾「自定义…」开调色板
    auto *swRow = cardBg->addRowLayout(6);
    for (const BgPreset &p : kBgPresets) {
        auto *sw = new QPushButton;
        sw->setFixedSize(26, 22);
        sw->setToolTip(IdPhotoPage::tr("底色：%1").arg(bgPresetDisplayName(p)));
        sw->setAccessibleName(IdPhotoPage::tr("底色%1").arg(bgPresetDisplayName(p)));
        connect(sw, &QPushButton::clicked, this, [this, rgb = p.rgb] {
            bgColor_ = rgb;
            syncBgButtons();
            onParamChanged();
        });
        bgSwatches_ << qMakePair(p.rgb, sw);
        swRow->addWidget(sw);
    }
    bgColorBtn_ = new QPushButton(IdPhotoPage::tr("自定义…"));
    bgColorBtn_->setAccessibleName(IdPhotoPage::tr("背景颜色"));
    connect(bgColorBtn_, &QPushButton::clicked, this, &IdPhotoPage::onPickBgColor);
    swRow->addWidget(bgColorBtn_);
    swRow->addStretch(1);

    bgColor2Btn_ = new QPushButton(IdPhotoPage::tr("浅蓝"));
    bgColor2Btn_->setAccessibleName(IdPhotoPage::tr("渐变颜色"));
    connect(bgColor2Btn_, &QPushButton::clicked, this, &IdPhotoPage::onPickBgColor2);
    bgHorizontal_ = ParamCard::makeCheck(IdPhotoPage::tr("横向"), IdPhotoPage::tr("渐变方向：勾选为横向，否则上下渐变"));
    connect(bgHorizontal_, &QCheckBox::toggled, this, &IdPhotoPage::onParamChanged);
    cardBg->addPairRow(IdPhotoPage::tr("渐变至"), bgColor2Btn_, IdPhotoPage::tr("方向"), bgHorizontal_);

    bgImageBtn_ = new QPushButton(IdPhotoPage::tr("选择…"));
    bgImageBtn_->setAccessibleName(IdPhotoPage::tr("背景图"));
    bgImageBtn_->setToolTip(IdPhotoPage::tr("选择背景图文件（自动等比铺满居中裁切）"));
    connect(bgImageBtn_, &QPushButton::clicked, this, &IdPhotoPage::onPickBgImage);
    cardBg->addRow(IdPhotoPage::tr("背景图"), bgImageBtn_);
    cardBg->addHint(IdPhotoPage::tr("「图片」背景自动铺满居中裁切，其余背景取「颜色」。"));
}

// 「色彩与输出」页：色彩优化 / 排版 / 输出 三卡
void IdPhotoPage::buildColorOutputPage()
{
    addParamPage(IdPhotoPage::tr("色彩与输出"));

    // ---- 色彩优化 ----
    auto *cardColor = params()->addCard(IdPhotoPage::tr("色彩优化"), 300);
    autoWb_ = new QCheckBox(IdPhotoPage::tr("自动白平衡"));
    connect(autoWb_, &QCheckBox::toggled, this, &IdPhotoPage::onParamChanged);
    cardColor->addWidget(autoWb_);
    auto bcPair = cardColor->addSliderPair(IdPhotoPage::tr("亮度"), -100, 100, 0,
                                           [this](int) { onParamChanged(); },
                                           IdPhotoPage::tr("对比度"), -100, 100, 0,
                                           [this](int) { onParamChanged(); });
    brightness_ = bcPair.sliderA;
    contrast_ = bcPair.sliderB;
    auto ssPair = cardColor->addSliderPair(IdPhotoPage::tr("饱和度"), -100, 100, 0,
                                           [this](int) { onParamChanged(); },
                                           IdPhotoPage::tr("色温"), -100, 100, 0,
                                           [this](int) { onParamChanged(); });
    saturation_ = ssPair.sliderA;
    temperature_ = ssPair.sliderB;
    auto msPair = cardColor->addSliderPair(IdPhotoPage::tr("磨皮"), 0, 100, 0,
                                           [this](int) { onParamChanged(); },
                                           IdPhotoPage::tr("锐化"), 0, 100, 0,
                                           [this](int) { onParamChanged(); });
    smooth_ = msPair.sliderA;
    sharpen_ = msPair.sliderB;
    cardColor->addHint(IdPhotoPage::tr("磨皮只作用于肤色区域，头发与衣服保持锐利；"
                                      "色彩调整不会染到换上去的纯色背景。"));

    // ---- 排版 ----
    auto *cardSheet = params()->addCard(IdPhotoPage::tr("排版"), 300);
    // addComboRow 会把下拉框挂进卡片 —— 要与「方向」并排，这里手动建、交给下面的 pair 行
    paper_ = new QComboBox;
    ParamCard::hugContents(paper_);
    paper_->addItems({IdPhotoPage::tr("六寸相纸"), QStringLiteral("A4"), QStringLiteral("A5")});
    paper_->setItemData(0, int(algo::SheetPaper::Photo6in));
    paper_->setItemData(1, int(algo::SheetPaper::A4));
    paper_->setItemData(2, int(algo::SheetPaper::A5));
    connect(paper_, &QComboBox::currentIndexChanged, this, &IdPhotoPage::onParamChanged);

    landscape_ = ParamCard::makeCheck(IdPhotoPage::tr("横放"), IdPhotoPage::tr("纸张方向：勾选为横放，否则竖放"));
    landscape_->setChecked(true);
    connect(landscape_, &QCheckBox::toggled, this, &IdPhotoPage::onParamChanged);
    cardSheet->addPairRow(IdPhotoPage::tr("纸张"), paper_, IdPhotoPage::tr("方向"), landscape_);

    cols_ = new QSpinBox;
    cols_->setRange(1, 20);
    cols_->setValue(4);
    cols_->setPrefix(IdPhotoPage::tr("列 "));
    connect(cols_, &QSpinBox::valueChanged, this, &IdPhotoPage::onParamChanged);
    rows_ = new QSpinBox;
    rows_->setRange(1, 20);
    rows_->setValue(2);
    rows_->setPrefix(IdPhotoPage::tr("行 "));
    connect(rows_, &QSpinBox::valueChanged, this, &IdPhotoPage::onParamChanged);
    cardSheet->addEvenRow({cols_, rows_});

    autoFill_ = ParamCard::makeCheck(IdPhotoPage::tr("自动排满"), IdPhotoPage::tr("按纸面能力铺到最多（忽略下面的行列数）"));
    connect(autoFill_, &QCheckBox::toggled, this, [this](bool on) {
        cols_->setEnabled(!on);
        rows_->setEnabled(!on);
        onParamChanged();
    });
    cutLines_ = ParamCard::makeCheck(IdPhotoPage::tr("裁切线"), IdPhotoPage::tr("打印时在每张照片四周画裁切虚线"));
    cutLines_->setChecked(true);
    connect(cutLines_, &QCheckBox::toggled, this, &IdPhotoPage::onParamChanged);
    cardSheet->addEvenRow({autoFill_, cutLines_});

    gap_ = cardSheet->addSlider(IdPhotoPage::tr("间距"), 0, 8, 2,
                                [this](int) { onParamChanged(); }).slider;

    caption_ = new QLineEdit;
    caption_->setPlaceholderText(IdPhotoPage::tr("证件号码（如 110101199001011234）"));
    caption_->setClearButtonEnabled(true);
    connect(caption_, &QLineEdit::textChanged, this, &IdPhotoPage::onParamChanged);
    cardSheet->addRow(IdPhotoPage::tr("号码"), caption_);

    // ---- 输出（与马赛克输出卡同口径：【方式 | 后缀】→【格式 | 质量】→ 目录按钮 → 一行示例）----
    auto *cardOut = params()->addCard(IdPhotoPage::tr("输出"), 300);

    outMode_ = new QComboBox;
    outMode_->addItems({IdPhotoPage::tr("原路径重命名"), IdPhotoPage::tr("指定路径")});
    ParamCard::hugContents(outMode_);
    outMode_->setAccessibleName(IdPhotoPage::tr("输出方式"));
    // 出厂默认「原路径重命名」：结果落在源图旁边，不要求先选目录（口径同马赛克/批量压缩）。
    outMode_->setToolTip(IdPhotoPage::tr(
        "结果写到哪里：\n"
        "· 原路径重命名 —— 写在源图所在目录，文件名 = 原名_规格名 + 后缀；\n"
        "· 指定路径 —— 写到下面选的目录，未选时写到源图旁的「证件照」。"));
    connect(outMode_, &QComboBox::currentIndexChanged, this, [this] {
        refreshOutDirButton();
        updateOutputHint();
        onParamChanged();
    });

    // 后缀出厂值 = 规格模板的规格字段（换规格时空着或仍是别的规格名时自动跟随，见 updateSpecUi）
    outSuffix_ = new QLineEdit(QStringLiteral("_") + QString::fromUtf8(currentSpec(specId_).name));
    outSuffix_->setAccessibleName(IdPhotoPage::tr("文件名后缀"));
    outSuffix_->setToolTip(IdPhotoPage::tr("追加在源文件名后：a.jpg → a%1.jpg（默认 = 规格名）；"
                                           "输出写入规格 dpi 元数据"));
    connect(outSuffix_, &QLineEdit::textChanged, this, [this] {
        updateOutputHint();
        onParamChanged();
    });

    // 【方式 | 后缀】一行两列（各占一半）
    {
        const auto halves = cardOut->addHalfRow(8);
        halves.first->addWidget(new QLabel(IdPhotoPage::tr("方式")));
        halves.first->addWidget(outMode_, 1);
        halves.second->addWidget(new QLabel(IdPhotoPage::tr("后缀")));
        halves.second->addWidget(outSuffix_, 1);
    }

    // 格式 | 质量：一行两列（左右各占 50%）
    outFormat_ = new QComboBox;
    outFormat_->addItems({QStringLiteral("JPG"), QStringLiteral("PNG")});
    ParamCard::hugContents(outFormat_);
    outFormat_->setAccessibleName(IdPhotoPage::tr("输出格式"));
    connect(outFormat_, &QComboBox::currentIndexChanged, this, [this] {
        updateOutputHint();
        onParamChanged();
    });
    quality_ = nullptr;
    {
        const auto halves = cardOut->addHalfRow(8);
        halves.first->addWidget(new QLabel(IdPhotoPage::tr("格式")));
        halves.first->addWidget(outFormat_);
        halves.first->addStretch(1);
        halves.second->addWidget(new QLabel(IdPhotoPage::tr("质量")));
        quality_ = cardOut->appendSlider(halves.second, 60, 100, 92,
                                         [this](int) { onParamChanged(); }).slider;
    }

    outDirBtn_ = Theme::glyphButton(QStringLiteral("folder"),
                                    IdPhotoPage::tr("输出目录：证件照"));
    outDirBtn_->setAccessibleName(IdPhotoPage::tr("输出目录"));
    outDirBtn_->setToolTip(IdPhotoPage::tr("「保存成品」的默认目录（默认在源图旁的「证件照」），点击可另选"));
    cardOut->addWidget(outDirBtn_);
    connect(outDirBtn_, &QPushButton::clicked, this, [this] {
        const QString dir = ui::pickDirectory(this, IdPhotoPage::tr("选择输出目录"), outputDir());
        if (!dir.isEmpty()) {
            outDir_ = dir;
            refreshOutDirButton();
            updateOutputHint();
            binder_.save();
        }
    });

    // 实时示例说明行（口径同批量压缩页）：「保存成品」的落点与建议名，提前写在卡片上
    outputHint_ = new QLabel;
    outputHint_->setObjectName(QStringLiteral("Hint"));
    outputHint_->setWordWrap(true);
    cardOut->addWidget(outputHint_);

}

// 操作区：与其他模块同宽（156 单列），只留全流程动作；裁剪相关动作在规格模板卡。
void IdPhotoPage::buildActions()
{
    auto *oneBtn = addAction(IdPhotoPage::tr("一键完成"), QStringLiteral("run"),
                             IdPhotoPage::tr("智能裁剪 + 自动白平衡 + 抠图换底，按规格一步到位"), true);
    connect(oneBtn, &QPushButton::clicked, this, &IdPhotoPage::onOneClick);
    saveBtn_ = addAction(IdPhotoPage::tr("保存成品"), QStringLiteral("save"),
                         IdPhotoPage::tr("把成品按输出设置保存为图片"));
    connect(saveBtn_, &QPushButton::clicked, this, &IdPhotoPage::onSave);
    auto *sheetBtn = addAction(IdPhotoPage::tr("排版打印"), QStringLiteral("print"),
                               IdPhotoPage::tr("排版预览、打印与保存整版图"));
    connect(sheetBtn, &QPushButton::clicked, this, &IdPhotoPage::onSheetDialog);
    addResetAction(IdPhotoPage::tr("全部参数恢复为软件初始值（背景图路径会保留）"));
}

void IdPhotoPage::bindParams()
{
    binder_.bind("category", category_);
    binder_.bind("bgKind", bgKind_);
    binder_.bind("mattingOn", mattingOn_);
    binder_.bind("tolerance", tolerance_);
    binder_.bind("feather", feather_);
    binder_.bind("maskShift", maskShift_);
    binder_.bind("bgHorizontal", bgHorizontal_);
    binder_.bind("autoWb", autoWb_);
    binder_.bind("brightness", brightness_);
    binder_.bind("contrast", contrast_);
    binder_.bind("saturation", saturation_);
    binder_.bind("temperature", temperature_);
    binder_.bind("smooth", smooth_);
    binder_.bind("sharpen", sharpen_);
    binder_.bind("paper", paper_);
    binder_.bind("landscape", landscape_);
    binder_.bind("autoFill", autoFill_);
    binder_.bind("cols", cols_);
    binder_.bind("rows", rows_);
    binder_.bind("gap", gap_);
    binder_.bind("cutLines", cutLines_);
    binder_.bind("caption", caption_);
    binder_.bind("outMode", outMode_);
    binder_.bind("outSuffix", outSuffix_);
    binder_.bindPath("outDir", &outDir_);
    binder_.bind("outFormat", outFormat_);
    binder_.bind("quality", quality_);
    // 规格 id 没有独立控件：用一对回调接进绑定表（进出 defaults_、可被重置）
    binder_.bindValue("spec", [this] { return specId_; },
                      [this](const QVariant &v) {
                          const QString id = v.toString();
                          const int idx = spec_->findData(id);
                          if (idx >= 0)
                              spec_->setCurrentIndex(idx);
                          else
                              specId_ = id;
                      });
    // 背景色由色板/调色板对话框改（控件只是入口），用回调接入
    binder_.bindValue("bgColor",
                      [this] { return QVariant::fromValue<uint>(bgColor_); },
                      [this](const QVariant &v) { bgColor_ = QRgb(v.toUInt()); });
    binder_.bindValue("bgColor2",
                      [this] { return QVariant::fromValue<uint>(bgColor2_); },
                      [this](const QVariant &v) { bgColor2_ = QRgb(v.toUInt()); });
    // 背景图路径属于「用户选的路径」→ 重置时保留
    binder_.bindPath("bgImage", &bgImagePath_);
}

// ---------------------------------------------------------------- 参数持久化

void IdPhotoPage::loadSettings()
{
    const QHash<QString, QVariant> state = binder_.load();
    binder_.apply(state);   // 期间 LoadingGuard 挡住 save

    // QHash 无序，「分类」与「规格」的恢复顺序不保证 → 显式重放一遍（先分类后规格）
    const QString cat = state.value(QStringLiteral("category")).toString();
    int catIdx = category_->findData(cat);
    if (catIdx < 0) {
        // 老版本存的是中文显示名。按**原文**比对再换成键查，不能 findText：
        // 界面切成别的语言后条目文字已经变了，那样就恢复不上了。
        for (const algo::IdCategory &c : algo::idCategories()) {
            if (cat != QString::fromUtf8(c.name))
                continue;
            catIdx = category_->findData(QString::fromLatin1(c.key));
            break;
        }
    }
    if (catIdx >= 0)
        category_->setCurrentIndex(catIdx);
    onCategoryChanged();
    const QString spec = state.value(QStringLiteral("spec")).toString();
    if (!spec.isEmpty() && spec_->findData(spec) >= 0)
        spec_->setCurrentIndex(spec_->findData(spec));
    // 一致性兜底：恢复值解析不了（旧版本 ini / 乱码 key）时，以下拉当前项为准，
    // 否则会出现「下拉显示 A 规格、实际按 B 规格出图」的错位（踩过）
    const QString shown = spec_->currentData().toString();
    if (!shown.isEmpty() && spec_->findData(specId_) < 0)
        specId_ = shown;
    updateSpecUi();

    // 行列输入框的可用性跟随「自动排满」（apply 恢复的勾选态不会触发 toggled 链）
    cols_->setEnabled(!autoFill_->isChecked());
    rows_->setEnabled(!autoFill_->isChecked());
    syncBgButtons();
    refreshOutDirButton();
    updateOutputHint();
}

void IdPhotoPage::saveSettings()
{
    binder_.save();   // 正在套用设置时自动跳过
}

void IdPhotoPage::onResetParams()
{
    if (!binder_.reset(this, IdPhotoPage::tr("证件照制作"),
                       IdPhotoPage::tr("规格 / 抠图与背景 / 色彩 / 排版输出里的全部参数"),
                       IdPhotoPage::tr("背景图路径")))
        return;
    onCategoryChanged();
    updateSpecUi();
    onParamChanged();
}

// ---------------------------------------------------------------- 模型

IdPhotoPage::Item &IdPhotoPage::item(const QString &path)
{
    auto it = items_.find(path);
    if (it == items_.end()) {
        Item fresh;
        fresh.path = path;
        it = items_.insert(path, fresh);
    }
    return it.value();
}

const IdPhotoPage::Item &IdPhotoPage::item(const QString &path) const
{
    static const Item kEmpty;
    return items_.contains(path) ? items_.constFind(path).value() : kEmpty;
}

QString IdPhotoPage::outputDir() const
{
    // 「原路径重命名」：源图所在目录（口径同马赛克 / 批量压缩）
    if (outMode() == 0) {
        const QString base = curPath_.isEmpty() ? files_->currentFolder() : curPath_;
        return base.isEmpty() ? QDir::currentPath() : QFileInfo(base).absolutePath();
    }
    // 「指定路径」：选过则用所选目录，未选时落到源图旁的「证件照」子目录
    return ui::defaultOutputDir(outDir_, curPath_, IdPhotoPage::tr("证件照"));
}

// 目录按钮的文字 / 可用性随输出方式变：只有「指定路径」需要选目录（口径同批量压缩页）。
void IdPhotoPage::refreshOutDirButton()
{
    const bool pick = outMode() == 1;
    outDirBtn_->setEnabled(pick);
    if (pick)
        ui::syncDirButton(outDirBtn_, outDir_, IdPhotoPage::tr("输出目录"),
                          IdPhotoPage::tr("输出目录：证件照"));
    else
        ui::syncDirButton(outDirBtn_, QString(), IdPhotoPage::tr("输出目录"),
                          IdPhotoPage::tr("源目录"));
}

int IdPhotoPage::outMode() const
{
    return outMode_ ? outMode_->currentIndex() : 0;
}

// 成品文件主干：原名 + 后缀（后缀默认 = 规格名，规格名留在文件名里，冲印/归档一眼可辨）
QString IdPhotoPage::productStem() const
{
    return QFileInfo(curPath_).completeBaseName() + effectiveSuffix();
}

// 后缀的生效值：用户没填时回落到「_规格名」，保证输出永远不会顶掉源文件
QString IdPhotoPage::effectiveSuffix() const
{
    const QString sfx = outSuffix_ ? outSuffix_->text() : QString();
    return sfx.isEmpty() ? QStringLiteral("_") + QString::fromUtf8(currentSpec(specId_).name) : sfx;
}

QImage IdPhotoPage::croppedSource() const
{
    if (curPath_.isEmpty())
        return {};
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return {};
    if (it.crop.isEmpty())
        return it.base;
    const QRect cr = pixelRect(it.crop).intersected(it.base.rect());
    if (cr.isEmpty())
        return it.base;
    return it.base.copy(cr);
}

algo::IdPhotoParams IdPhotoPage::pipelineParams() const
{
    const algo::IdSpec &spec = currentSpec(specId_);
    algo::IdPhotoParams p;
    p.outPx = algo::specPixelSize(spec);
    p.mattingOn = mattingOn_->isChecked();
    p.matting.tolerance = tolerance_->value();
    p.matting.edgeFeather = feather_->value();
    p.matting.maskShift = maskShift_->value();
    switch (bgKind_->currentData().toInt()) {
    case int(algo::IdBgKind::Gradient): p.bg.kind = algo::IdBgKind::Gradient; break;
    case int(algo::IdBgKind::Image):    p.bg.kind = algo::IdBgKind::Image; break;
    default:                            p.bg.kind = algo::IdBgKind::Color; break;
    }
    p.bg.color = bgColor_;
    p.bg.color2 = bgColor2_;
    p.bg.horizontal = bgHorizontal_->isChecked();
    p.bg.imagePath = p.bg.kind == algo::IdBgKind::Image ? bgImagePath_ : QString();
    p.adjust.autoWb = autoWb_->isChecked();
    p.adjust.brightness = brightness_->value();
    p.adjust.contrast = contrast_->value();
    p.adjust.saturation = saturation_->value();
    p.adjust.temperature = temperature_->value();
    p.adjust.smooth = smooth_->value();
    p.adjust.sharpen = sharpen_->value();
    return p;
}

algo::SheetParams IdPhotoPage::sheetParams() const
{
    algo::SheetParams s;
    switch (paper_->currentData().toInt()) {
    case int(algo::SheetPaper::A4): s.paper = algo::SheetPaper::A4; break;
    case int(algo::SheetPaper::A5): s.paper = algo::SheetPaper::A5; break;
    default: s.paper = algo::SheetPaper::Photo6in; break;
    }
    s.landscape = landscape_->isChecked();
    s.cols = cols_->value();
    s.rows = rows_->value();
    s.autoFill = autoFill_->isChecked();
    s.gapMm = gap_->value();
    s.cutLines = cutLines_->isChecked();
    s.caption = caption_->text().trimmed();
    return s;
}

// ---------------------------------------------------------------- 画布与规格

void IdPhotoPage::applyCurrentToCanvas()
{
    if (curPath_.isEmpty()) {
        srcCanvas_->setImage({});
        resCanvas_->setImage({});
        return;
    }
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;   // base 还在后台解码（见 onImageChanged）；解码完成会回到这里摆图
    // 先 updateSpecUi 把裁剪比例/标题落好，再摆裁剪框 ——
    // 默认框的宽高比来自 cropAspect，顺序反了首张图会没有框（踩过）
    updateSpecUi();
    srcCanvas_->setImage(it.base);
    if (cropShow_->isChecked()) {
        srcCanvas_->setEditMode(ImageCanvas::EditMode::Crop);
        ensureDefaultCrop();
        updateGuides();
    } else {
        srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
        srcCanvas_->setCropRect({});
        srcCanvas_->clearOverlayLines();
    }
    resNeedsFit_ = true;
    schedulePreview();
}

void IdPhotoPage::onImageChanged(const QString &path)
{
    // 释放上一张的原图缓存（大图省内存）
    if (!curPath_.isEmpty() && curPath_ != path) {
        auto it = items_.find(curPath_);
        if (it != items_.end())
            it.value().base = {};
    }
    curPath_ = path;
    baseLoading_.clear();
    if (!item(path).base.isNull()) {
        applyCurrentToCanvas();
        return;
    }
    // 后台解码：全分辨率原图同步解码要 0.5~2s，点一下图就冻住不可接受。
    baseLoading_ = path;
    const QPointer<IdPhotoPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QImage img = algo::loadImage(path);
        QMetaObject::invokeMethod(self.data(), [self, path, img] {
            if (!self)
                return;
            if (self->baseLoading_ == path)
                self->baseLoading_.clear();
            if (self->curPath_ != path)
                return;   // 期间用户已经点了别的图
            if (img.isNull())
                return;   // 画布保持空态；规格与裁剪逻辑对空图一律早退
            self->item(path).base = img;
            self->applyCurrentToCanvas();
        }, Qt::QueuedConnection);
    });
}

void IdPhotoPage::updateSpecUi()
{
    const algo::IdSpec &spec = currentSpec(specId_);
    const QSize px = algo::specPixelSize(spec);
    specInfo_->setText(IdPhotoPage::tr("%1 × %2 mm · %3 × %4 px @%5dpi<br>常用底色：%6")
                           .arg(spec.wMm)
                           .arg(spec.hMm)
                           .arg(px.width())
                           .arg(px.height())
                           .arg(spec.dpi)
                           .arg(bgHintChips(spec.bgHint)));
    resTitleBase_ = IdPhotoPage::tr("成品 · %1  %2 × %3 px")
                        .arg(algo::specDisplayName(spec))
                        .arg(px.width())
                        .arg(px.height());
    resPane_->setTitle(resTitleBase_);
    // 裁剪比例锁定：换规格立刻生效；成品标尺按规格 dpi 换算毫米
    if (px.height() > 0)
        srcCanvas_->setCropAspect(double(px.width()) / px.height());
    resCanvas_->setDpi(spec.dpi);
    syncRowColLimits();
    // 后缀跟随规格：空着、或仍是某个规格的默认值时，换成当前规格名；
    // 用户手改过的自定义后缀不动（口径同超分「后缀跟随模式」）。
    {
        const QString cur = outSuffix_->text();
        bool isSpecDefault = cur.isEmpty();
        if (!isSpecDefault) {
            for (const algo::IdCategory &cat : algo::idCategories()) {
                for (const algo::IdSpec &s : algo::specsInCategory(QString::fromLatin1(cat.key))) {
                    if (cur == QStringLiteral("_") + QString::fromUtf8(s.name))
                        isSpecDefault = true;
                }
            }
        }
        if (isSpecDefault)
            outSuffix_->setText(QStringLiteral("_") + QString::fromUtf8(spec.name));
    }
    updateOutputHint();
}

void IdPhotoPage::onCategoryChanged()
{
    if (!spec_ || !category_)
        return;
    const QString saved = specId_;
    const QSignalBlocker block(spec_);
    spec_->clear();
    for (const algo::IdSpec &s : algo::specsInCategory(category_->currentData().toString()))
        spec_->addItem(algo::specDisplayName(s), QString::fromUtf8(s.id));
    const int idx = spec_->findData(saved);
    spec_->setCurrentIndex(idx >= 0 ? idx : 0);
}

void IdPhotoPage::onSpecChanged()
{
    const QString id = spec_->currentData().toString();
    if (id.isEmpty() || id == specId_)
        return;
    specId_ = id;
    updateSpecUi();
    if (curPath_ != QString() && cropShow_->isChecked()) {
        // 换规格后旧裁剪框的比例失效 → 重新摆默认框
        item(curPath_).crop = {};
        ensureDefaultCrop();
        updateGuides();
    }
    onParamChanged();
}

void IdPhotoPage::ensureDefaultCrop()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    if (it.base.isNull() || !it.crop.isEmpty())
        return;
    const QImage &img = it.base;
    const double aspect = srcCanvas_->cropAspect();
    if (img.isNull() || aspect <= 0)
        return;
    // 居中默认框：高度吃满（留 4% 边距），水平居中，垂直略偏上（头顶留白少一点）
    double h = img.height() * 0.96;
    double w = h * aspect;
    if (w > img.width() * 0.96) {
        w = img.width() * 0.96;
        h = w / aspect;
    }
    const double left = (img.width() - w) / 2.0;
    const double top = (img.height() - h) * 0.42;
    it.crop = QRectF(left, top, w, h);
    srcCanvas_->setCropRect(it.crop);
}

void IdPhotoPage::updateGuides()
{
    if (curPath_.isEmpty() || !cropShow_->isChecked()) {
        srcCanvas_->clearOverlayLines();
        return;
    }
    const QRectF crop = item(curPath_).crop;
    if (crop.isEmpty()) {
        srcCanvas_->clearOverlayLines();
        return;
    }
    const algo::IdSpec &spec = currentSpec(specId_);
    QVector<QLineF> lines;
    if (spec.headTopPct > 0 && spec.eyePct > spec.headTopPct) {
        const double yTop = crop.top() + crop.height() * spec.headTopPct / 100.0;
        const double yEye = crop.top() + crop.height() * spec.eyePct / 100.0;
        // 辅助线略越过裁剪框左右缘，方便在框外看清位置
        lines << QLineF(crop.left() - 12, yTop, crop.right() + 12, yTop);
        lines << QLineF(crop.left() - 12, yEye, crop.right() + 12, yEye);
    }
    srcCanvas_->setOverlayLines(lines);
}

void IdPhotoPage::onCropToggle()
{
    if (curPath_.isEmpty())
        return;
    if (cropShow_->isChecked()) {
        srcCanvas_->setEditMode(ImageCanvas::EditMode::Crop);
        ensureDefaultCrop();
    } else {
        srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
    }
    updateGuides();
}

void IdPhotoPage::onCropChanged(const QRectF &rect)
{
    if (curPath_.isEmpty())
        return;
    item(curPath_).crop = rect;
    updateGuides();
    onParamChanged();
}

void IdPhotoPage::onAutoCrop()
{
    if (curPath_.isEmpty() || item(curPath_).base.isNull())
        return;
    Item &it = item(curPath_);
    const algo::IdSpec &spec = currentSpec(specId_);
    const double aspect = srcCanvas_->cropAspect();
    const QRectF est = algo::estimateHeadCrop(it.base, aspect, spec.headTopPct, spec.eyePct);
    it.crop = est.isEmpty() ? it.crop : est;
    if (it.crop.isEmpty())
        ensureDefaultCrop();
    else
        srcCanvas_->setCropRect(it.crop);
    if (!cropShow_->isChecked())
        cropShow_->setChecked(true);
    updateGuides();
    onParamChanged();
}

void IdPhotoPage::onOneClick()
{
    if (curPath_.isEmpty()) {
        QMessageBox::information(this, IdPhotoPage::tr("一键完成"),
                                 IdPhotoPage::tr("请先在左侧选择人像照片"));
        return;
    }
    // 一键 = 智能裁剪 + 自动白平衡 + 默认容差抠图 + 规格默认底色
    autoWb_->setChecked(true);
    mattingOn_->setChecked(true);
    tolerance_->setValue(40);
    feather_->setValue(2);
    bgKind_->setCurrentIndex(0);   // 纯色
    bgColor_ = QColor(QString::fromUtf8(currentSpec(specId_).bgDefault)).rgb();
    syncBgButtons();
    onAutoCrop();
    onParamChanged();
}

// ---------------------------------------------------------------- 参数变化与预览

// 「输出」卡底部的实时示例：把「保存成品」对话框会预填的建议名提前写在卡片上
// （口径同批量压缩页的 outputHint_）。规格名与格式一变就要重算。
void IdPhotoPage::updateOutputHint()
{
    if (!outputHint_)
        return;
    const QString ext = outFormat_ ? outFormat_->currentText().toLower() : QStringLiteral("jpg");
    outputHint_->setText(outMode() == 0
        ? IdPhotoPage::tr("写在源图旁：a.jpg → a%1.%2").arg(effectiveSuffix(), ext)
        : IdPhotoPage::tr("写到上面选的目录，原图不动"));
}

void IdPhotoPage::onParamChanged()
{
    touchParams();
    syncRowColLimits();
}

void IdPhotoPage::schedulePreview()
{
    if (curPath_.isEmpty())
        return;
    const QImage cropped = croppedSource();
    if (cropped.isNull())
        return;
    const algo::IdPhotoParams p = pipelineParams();
    previewWatcher_.setFuture(QtConcurrent::run([cropped, p] {
        bool applied = false;
        return qMakePair(algo::runIdPipeline(cropped, p, &applied), applied);
    }));
}

void IdPhotoPage::syncRowColLimits()
{
    if (!cols_ || !rows_ || !gap_ || !landscape_ || !paper_)
        return;
    const algo::IdSpec &spec = currentSpec(specId_);
    const QSize cell = algo::specPixelSize(spec);
    const QSize paper = algo::paperPixelSize(sheetParams().paper, landscape_->isChecked(), spec.dpi);
    const QSize grid = algo::maxGrid(paper, cell, qMax(0, qRound(gap_->value() * spec.dpi / 25.4)));
    cols_->setMaximum(qMin(20, grid.width()));
    rows_->setMaximum(qMin(20, grid.height()));
}

void IdPhotoPage::syncBgButtons()
{
    // 色板高亮当前色（2px 强调色边框），渐变端按钮显示自己的颜色
    if (bgColor2Btn_)
        bgColor2Btn_->setText(QColor(bgColor2_).name());
    for (const auto &sw : bgSwatches_) {
        const bool on = sw.first == bgColor_;
        sw.second->setStyleSheet(QStringLiteral(
            "QPushButton{background:%1;border:%2px solid %3;border-radius:4px;}")
            .arg(QColor(sw.first).name())
            .arg(on ? 2 : 1)
            .arg(on ? QColor(Theme::kAccent).name() : QColor(Theme::kBorderStrong).name()));
    }
}

// ---------------------------------------------------------------- 背景/保存/排版

void IdPhotoPage::onPickBgColor()
{
    const QColor c = QColorDialog::getColor(bgColor_, this, IdPhotoPage::tr("背景颜色"));
    if (!c.isValid())
        return;
    bgColor_ = c.rgb();
    syncBgButtons();
    onParamChanged();
}

void IdPhotoPage::onPickBgColor2()
{
    const QColor c = QColorDialog::getColor(bgColor2_, this, IdPhotoPage::tr("渐变颜色"));
    if (!c.isValid())
        return;
    bgColor2_ = c.rgb();
    syncBgButtons();
    onParamChanged();
}

void IdPhotoPage::onPickBgImage()
{
    const QString path = QFileDialog::getOpenFileName(
        this, IdPhotoPage::tr("选择背景图"), bgImagePath_,
        IdPhotoPage::tr("图片文件 (%1)").arg(algo::supportedReadFilters().join(u' ')));
    if (path.isEmpty())
        return;
    bgImagePath_ = path;   // 绑在成员上，saveSettings 时由 binder 现读
    bgKind_->setCurrentIndex(2);   // 图片
    onParamChanged();
}

void IdPhotoPage::onSave()
{
    if (curPath_.isEmpty()) {
        QMessageBox::information(this, IdPhotoPage::tr("保存成品"),
                                 IdPhotoPage::tr("请先在左侧选择人像照片"));
        return;
    }
    const QImage cropped = croppedSource();
    if (cropped.isNull())
        return;
    QImage photo = algo::runIdPipeline(cropped, pipelineParams());
    if (photo.isNull()) {
        QMessageBox::warning(this, IdPhotoPage::tr("保存成品"), IdPhotoPage::tr("成品生成失败"));
        return;
    }
    // 写入规格 dpi 元数据：PS / 冲印机按物理尺寸打开就是对的
    const algo::IdSpec &spec = currentSpec(specId_);
    const int dpm = qRound(spec.dpi / 0.0254);
    photo.setDotsPerMeterX(dpm);
    photo.setDotsPerMeterY(dpm);

    const QString ext = outFormat_->currentText().toLower();
    QDir().mkpath(outputDir());
    const QString stem = productStem();
    const int quality = ext == QStringLiteral("jpg") ? quality_->value() : -1;

    // 两种输出方式都是直接写入（不弹对话框），同名自动加 _2、_3（口径同马赛克的「新建文件」档）
    QString path = QStringLiteral("%1/%2.%3").arg(outputDir(), stem, ext);
    for (int n = 2; n < 1000 && QFileInfo::exists(path); ++n)
        path = QStringLiteral("%1/%2_%3.%4").arg(outputDir(), stem).arg(n).arg(ext);
    if (!algo::saveImage(photo, path, quality))
        QMessageBox::warning(this, IdPhotoPage::tr("保存失败"), path);
    files_->setStatusColor(curPath_, QColor(Theme::kSuccess));
}

void IdPhotoPage::onSheetDialog()
{
    if (curPath_.isEmpty()) {
        QMessageBox::information(this, IdPhotoPage::tr("排版打印"),
                                 IdPhotoPage::tr("请先在左侧选择人像照片"));
        return;
    }
    const QImage cropped = croppedSource();
    if (cropped.isNull())
        return;
    const algo::IdSpec &spec = currentSpec(specId_);
    const QImage photo = algo::runIdPipeline(cropped, pipelineParams());
    const QImage sheet = algo::layoutSheet(photo, sheetParams(), spec.dpi);
    if (sheet.isNull())
        return;

    QDialog dialog(this);
    dialog.setWindowTitle(IdPhotoPage::tr("排版打印"));
    auto *lay = new QVBoxLayout(&dialog);
    auto *preview = new QLabel;
    preview->setAlignment(Qt::AlignCenter);
    preview->setPixmap(QPixmap::fromImage(sheet).scaledToWidth(
        std::min(760, QGuiApplication::primaryScreen()
                          ? int(QGuiApplication::primaryScreen()->availableGeometry().width() * 0.6)
                          : 760),
        Qt::SmoothTransformation));
    lay->addWidget(preview);

    auto *btns = new QDialogButtonBox;
    auto *printBtn = btns->addButton(IdPhotoPage::tr("打印"), QDialogButtonBox::AcceptRole);
    auto *saveSheetBtn = btns->addButton(IdPhotoPage::tr("保存排版图"), QDialogButtonBox::ActionRole);
    btns->addButton(QDialogButtonBox::Close);
    connect(btns, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    lay->addWidget(btns);

    connect(printBtn, &QPushButton::clicked, &dialog, [&sheet, &dialog] {
        ui::printImageCentered(&dialog, sheet, IdPhotoPage::tr("打印排版"));
    });
    connect(saveSheetBtn, &QPushButton::clicked, &dialog, [&sheet, &dialog, &spec] {
        const QString path = QFileDialog::getSaveFileName(
            &dialog, IdPhotoPage::tr("保存排版图"),
            QDir::toNativeSeparators(IdPhotoPage::tr("证件照排版_%1.png").arg(QString::fromUtf8(spec.name))),
            IdPhotoPage::tr("PNG 图片 (*.png);;JPG 图片 (*.jpg)"));
        if (path.isEmpty())
            return;
        if (!sheet.save(path))
            QMessageBox::warning(&dialog, IdPhotoPage::tr("保存失败"), path);
    });

    dialog.exec();
}