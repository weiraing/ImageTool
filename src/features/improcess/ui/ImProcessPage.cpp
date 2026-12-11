#include "features/improcess/ui/ImProcessPage.h"

#include "features/improcess/ui/ImProcessWatermarkDialog.h"

#include "core/config/AppConfig.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include "core/util/Format.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/CompareCanvas.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>

namespace {

constexpr int kPreviewDebounceMs = 150;
constexpr int kPreviewMaxSide = 2560;   // 预览只按显示尺寸解码，原图 8K 也不吃满内存

struct ImJob {
    QString src;
    QString dst;
    QString archiveName;
    algo::ImProcessParams params;
    qint64 beforeBytes = 0;
    int seq = 1;
    int total = 1;
    bool renameOnly = false;
    bool move = false;
};

// 摘要里的体积增减：只有「省了」才值得给百分比 —— 小图转大图能差出五位数的「增大 25720%」，
// 那种数字除了占地方没有信息量，体积本身已经写在箭头右边了。
QString sizeDelta(qint64 before, qint64 after)
{
    if (before <= 0 || after <= 0)
        return QString();
    const double saved = (1.0 - double(after) / double(before)) * 100.0;
    if (saved >= 0.5)
        return ImProcessPage::tr("（节省 %1%）").arg(qRound(saved));
    if (saved <= -0.5)
        return ImProcessPage::tr("（增大）");
    return ImProcessPage::tr("（体积持平）");
}

} // namespace

ImProcessPage::ImProcessPage(QWidget *parent)
    : SidebarPage(ImProcessPage::tr("图像处理"), parent)
{
    setShellModule(binder_.module());

    buildParamPages();
    buildActions();
    buildWorkArea();
    wireSignals();

    binder_.captureDefaults();
    loadSettings();
}

// 析构落在本 .cpp：QTemporaryDir 是不完整类型，隐式析构在这里才实例化得到。
ImProcessPage::~ImProcessPage() = default;

void ImProcessPage::loadInitialFiles(const QStringList &paths)
{
    files_->addPaths(algo::expandImagePaths(paths));
}

void ImProcessPage::onPageDeactivated()
{
    previewGen_++;   // 切走即作废在途试算
}

// ---------------------------------------------------------------- 操作区

void ImProcessPage::buildActions()
{
    runBtn_ = addAction(ImProcessPage::tr("开始处理"), QStringLiteral("run"),
                        ImProcessPage::tr("按当前参数处理列表里的全部图片"));
    addResetAction(ImProcessPage::tr("把全部参数恢复为出厂值。"));
    requireImagesFor({runBtn_});
}

void ImProcessPage::buildWorkArea()
{
    // 左列三段照超分页版式：① 预览标题行 ② 列表⇄画布 ③ 图片列表标题行 + 信息展示区。
    files_ = new ImageListPanel;
    files_->setScopeSelectorVisible(false);
    // 拖入就加图：列表接住拖放后把路径发过来（面板自己不加）。
    files_->setDropForwarding(true);
    // 列表底色跟预览画布一致（超分等页的紧凑条仍是白底）。
    files_->setCanvasBackground(true);
    // 左栏更宽：卡片放大、标题 11px 两行，选中只换背景、不弹悬浮提示。
    files_->setLargeCards(true);
    // 列表顺序就是输出顺序（ZIP/PDF 按它打包）：长按条目拖到新位置改序。
    files_->setReorderEnabled(true);

    canvas_ = new CompareCanvas;
    // 对比态滚轮缩放当前图（相对倍率，见 CompareCanvas::wheelEvent）。
    canvas_->setZoomEnabled(true);
    canvas_->setFitMargin(0);

    // ② 中部：默认列表；双击某张换成这张的前后对比（关闭键再换回来）。
    leftStack_ = new QStackedWidget;
    leftStack_->setObjectName(QStringLiteral("ImProcessLeftStack"));
    leftStack_->addWidget(files_);
    leftStack_->addWidget(canvas_);

    // ① 预览标题行：口径同超分页预览窗格（kTallPaneHead、12px 内边距、标题墨迹下移 1）。
    previewPane_ = new CanvasPane(ImProcessPage::tr("预览"), leftStack_);
    previewPane_->setZoomControlsVisible(false);
    previewPane_->setHeadHeight(theme::kTallPaneHead);
    previewPane_->setHeadSpacing(0);
    previewPane_->setHeadVShift(1);
    previewPane_->setHeadPadding(12);

    // 视图切换三钮：透镜 / 滑块 / 分屏，口径同超分页预览标题行（ViewModeBtn 30×30、20px 图标、
    // 勾选态强调色底）。用户滚轮在画布上缩放当前图；没有预览时整组置灰。
    viewRow_ = new QWidget;
    viewRow_->setObjectName(QStringLiteral("ActionRow"));
    auto *viewBox = new QHBoxLayout(viewRow_);
    viewBox->setContentsMargins(0, 0, 0, 0);
    viewBox->setSpacing(4);
    auto makeViewBtn = [&](const QString &iconKey, const QString &acc) {
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("ViewModeBtn"));
        // 置灰态：勾选底改浅灰（只加在这组钮上，不动超分页同款钮）；图标颜色由
        // syncViewButtons 按「勾选 / 置灰」现刷 —— 勾选态是强调色实底，图标必须切白。
        b->setProperty("dimWhenDisabled", true);
        b->setProperty("viewIconKey", iconKey);
        b->setIcon(theme::icon(iconKey, 20, QColor(theme::kText)));
        b->setIconSize(QSize(20, 20));
        b->setCheckable(true);
        b->setAccessibleName(acc);
        b->setToolTip(acc);
        b->setFixedSize(30, 30);
        viewBox->addWidget(b);
        viewBox->setAlignment(b, Qt::AlignVCenter);
        return b;
    };
    lensBtn_ = makeViewBtn(QStringLiteral("lens"), ImProcessPage::tr("透镜视图"));
    sliderBtn_ = makeViewBtn(QStringLiteral("slider"), ImProcessPage::tr("滑块视图"));
    sideBtn_ = makeViewBtn(QStringLiteral("sideView"), ImProcessPage::tr("分屏视图"));
    sliderBtn_->setChecked(true);
    // 关闭键单独一组：与三视图钮之间留一个空槽位。⚠️ 不能按「12px 间距」想 ——
    // CanvasPane::normalizeHeadRow() 会把行内任何正间距折成整数个 30px 等宽槽位（空槽），
    // 实际空档 = 30 + 两侧 4px 间隔 = 38。
    viewBox->addSpacing(theme::kHeadSlotWidth);
    previewPane_->addHeadWidget(viewRow_);

    // 关闭预览：与同一行的透镜/滑块/分屏钮同一套观感（viewBtn 30×30、20px 单色字形、
    // 无边框悬停底）；没有预览时置灰并换灰图标。字形用 closeBold（winClose 描边太细）。
    closePreviewBtn_ = new QPushButton;
    closePreviewBtn_->setProperty("viewBtn", true);
    closePreviewBtn_->setIconSize(QSize(20, 20));
    closePreviewBtn_->setFixedSize(30, 30);
    closePreviewBtn_->setToolTip(ImProcessPage::tr("关闭预览，回到图片列表"));
    closePreviewBtn_->setAccessibleName(ImProcessPage::tr("关闭预览"));
    closePreviewBtn_->setCursor(Qt::PointingHandCursor);
    previewPane_->addHeadWidget(closePreviewBtn_);

    // ③ 底部：图片列表标题行（数据钮由面板外置进来）+ 常驻信息展示区。
    // 整块高度钉成超分页那条图片列表条（标题行 + 一行缩略图 + 边框/横滚条）——两页的
    // 横向分割线落在同一条 y 上；用下限而不是定高，超长文件名换行时才不至于被裁掉。
    auto *bottom = new QWidget;
    bottom->setMinimumHeight(files_->compactStripHeight());
    auto *bottomBox = new QVBoxLayout(bottom);
    bottomBox->setContentsMargins(0, 0, 0, 0);
    bottomBox->setSpacing(0);

    auto *listBar = new QWidget;
    listBar->setObjectName(QStringLiteral("ImProcessListBar"));
    listBar->setFixedHeight(theme::kTallPaneHead);
    auto *barRow = new QHBoxLayout(listBar);
    barRow->setContentsMargins(12, 0, 12, 0);
    barRow->setSpacing(8);   // 照超分紧凑条：竖线两侧各 8，按键不挤
    files_->detachToolbarTo(barRow);   // 带上 QLabel 标题、四颗数据钮、视图钮、上下张、计数
    bottomBox->addWidget(listBar);

    auto *infoPane = new QWidget;
    infoPane->setObjectName(QStringLiteral("ImProcessInfo"));
    auto *infoBox = new QVBoxLayout(infoPane);
    infoBox->setContentsMargins(12, 4, 12, 4);
    infoBox->setSpacing(2);

    infoName_ = new QLabel;
    infoName_->setObjectName(QStringLiteral("ImProcessFileName"));
    infoName_->setAccessibleName(ImProcessPage::tr("当前文件名"));
    infoName_->setText(ImProcessPage::tr("尚未选择图片"));
    infoName_->setWordWrap(true);
    infoBox->addWidget(infoName_);

    infoCurrent_ = new QLabel;
    infoCurrent_->setObjectName(QStringLiteral("Hint"));
    infoCurrent_->setAccessibleName(ImProcessPage::tr("当前图片信息"));
    infoCurrent_->setText(ImProcessPage::tr("原图：尚未选择图片"));
    infoCurrent_->setWordWrap(true);
    infoBox->addWidget(infoCurrent_);

    infoOutput_ = new QLabel;
    infoOutput_->setObjectName(QStringLiteral("Hint"));
    infoOutput_->setAccessibleName(ImProcessPage::tr("输出图片信息"));
    infoOutput_->setText(ImProcessPage::tr("输出：—"));
    infoOutput_->setWordWrap(true);
    infoBox->addWidget(infoOutput_);

    infoResult_ = new QLabel;
    infoResult_->setObjectName(QStringLiteral("Hint"));
    infoResult_->setAccessibleName(ImProcessPage::tr("处理结果信息"));
    infoResult_->setTextFormat(Qt::RichText);
    infoResult_->setWordWrap(true);
    infoBox->addWidget(infoResult_);
    bottomBox->addWidget(infoPane);

    auto *left = new QWidget;
    auto *leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 0, 0);
    leftBox->setSpacing(0);
    leftBox->addWidget(previewPane_, 1);
    leftBox->addWidget(bottom);

    buildSinglePaneWorkArea(left, files_);
    setPreviewOpen(false);

    // 状态文字只走主窗口标题（不占行）：空态提示 + 每次处理结果的短摘要。
    statusBar_ = new CanvasInfoBar(ImProcessPage::tr("点「添加图片」或把图片 / 文件夹拖进来"), this);
    statusBar_->hide();
}

void ImProcessPage::setPreviewOpen(bool on)
{
    previewOpen_ = on;
    if (leftStack_)
        leftStack_->setCurrentWidget(on ? static_cast<QWidget *>(canvas_)
                                       : static_cast<QWidget *>(files_));
    if (closePreviewBtn_) {
        closePreviewBtn_->setEnabled(on);
        closePreviewBtn_->setIcon(
            theme::icon(QStringLiteral("closeBold"), 20,
                        QColor(on ? theme::kText : theme::kTextMuted)));
    }
    // 预览态左栏是画布，列表管理钮置灰；左右切换键保留，用来换图。
    files_->setHeaderActionsEnabled(!on);
    files_->balanceHeaderNav();
    syncViewButtons();
}

void ImProcessPage::resizeEvent(QResizeEvent *event)
{
    WorkbenchPage::resizeEvent(event);
    if (files_)
        files_->balanceHeaderNav();
}

void ImProcessPage::syncViewButtons()
{
    // 图标口径与超分/马赛克/拼图页一致：勾选 = 白图标压强调色实底，未勾 = 主文字色，
    // 无预览置灰 = 弱化灰（单色 QIcon 在 setEnabled(false) 后几乎不淡化，必须换图）。
    for (QToolButton *b : {lensBtn_, sliderBtn_, sideBtn_}) {
        if (!b)
            continue;
        b->setEnabled(previewOpen_);
        const QColor c = !previewOpen_ ? QColor(theme::kTextMuted)
                        : b->isChecked() ? QColor(Qt::white) : QColor(theme::kText);
        b->setIcon(theme::icon(b->property("viewIconKey").toString(), 20, c));
    }
}

// ---------------------------------------------------------------- 接线

void ImProcessPage::wireSignals()
{
    setBatchTargets({runBtn_, resetAction()}, files_);
    setupParamSaving();
    setupParamDebounce(kPreviewDebounceMs);
    connect(this, &WorkbenchPage::paramSettled, this, &ImProcessPage::requestPreview);

    // 任何参数一动：按档位置灰、预览随防抖重算（落盘由 touchParams 管）。
    const auto onParamChange = [this] {
        if (binder_.isLoading())
            return;
        applyParamsFromUi();
        refreshEnabled();
        refreshFormatHint();
        touchParams();
    };
    for (QWidget *w : binder_.boundWidgets()) {
        if (auto *c = qobject_cast<QComboBox *>(w))
            connect(c, &QComboBox::currentIndexChanged, this, onParamChange);
        else if (auto *s = qobject_cast<QSpinBox *>(w))
            connect(s, &QSpinBox::valueChanged, this, onParamChange);
        else if (auto *sl = qobject_cast<QSlider *>(w))
            connect(sl, &QSlider::valueChanged, this, onParamChange);
        else if (auto *k = qobject_cast<QCheckBox *>(w))
            connect(k, &QCheckBox::toggled, this, onParamChange);
        else if (auto *e = qobject_cast<QLineEdit *>(w))
            connect(e, &QLineEdit::textChanged, this, onParamChange);
    }
    // 品质/大小、百分比/像素、JPEG/PNG 都是 bindValue 的单选钮（不是绑定控件），信号自己接
    for (QRadioButton *radio : {qualityRadio_, sizeRadio_, unitPercent_, unitPixel_,
                                formatJpeg_, formatPng_})
        connect(radio, &QRadioButton::toggled, this, onParamChange);
    connect(keepDate_, &QCheckBox::toggled, this, onParamChange);

    // 保持宽高比：改一边，另一边按源图比例跟（放在 onParamChange 之后接，参数先按新值回写）
    connect(width_, &QSpinBox::valueChanged, this,
            [this](int) { syncAspect(width_, height_, true); });
    connect(height_, &QSpinBox::valueChanged, this,
            [this](int) { syncAspect(height_, width_, false); });

    connect(action_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        // 每个动作各自记一份「模板命名」：切走先存，切回来再取（没有就取该动作的出厂值）。
        if (mask_ && !binder_.isLoading()) {
            const auto act = algo::ImAction(action_->currentData().toInt());
            const QString cur = mask_->currentText().trimmed();
            if (lastAction_ >= 0)
                maskByAction_.insert(lastAction_, cur);
            const QString next = maskByAction_.value(int(act), algo::maskDefaultFor(act));
            if (next != cur) {
                const QSignalBlocker block(mask_);
                mask_->setEditText(next);
                applyParamsFromUi();
            }
            lastAction_ = int(act);
        }
        refreshActionHelp();
    });
    connect(mask_->lineEdit(), &QLineEdit::textChanged, this, [this] {
        if (binder_.isLoading())
            return;
        applyParamsFromUi();
        touchParams();
        requestPreview();
    });
    connect(watermarkBtn_, &QPushButton::clicked, this, &ImProcessPage::showWatermarkDialog);
    connect(borderBtn_, &QPushButton::clicked, this, &ImProcessPage::showBorderDialog);
    connect(maskHelp_, &QToolButton::clicked, this, &ImProcessPage::showMaskHelp);
    auto *maskF1 = new QShortcut(QKeySequence(Qt::Key_F1), this);
    maskF1->setContext(Qt::WidgetWithChildrenShortcut);
    connect(maskF1, &QShortcut::activated, this, [this] {
        if ((mask_ && mask_->hasFocus()) || (maskHelp_ && maskHelp_->hasFocus()))
            showMaskHelp();
    });
    connect(dest_->lineEdit(), &QLineEdit::textChanged, this, [this] {
        if (binder_.isLoading())
            return;
        const QString text = dest_->currentText();
        if (text == ImProcessPage::tr("自定义目录"))
            return;   // 哨兵只负责开选目录框，不写进参数
        destination_ = text;
        binder_.setPath("destination", destination_);
        applyParamsFromUi();
        touchParams();
        requestPreview();
    });
    connect(dest_, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        if (dest_->itemText(index) == ImProcessPage::tr("自定义目录"))
            chooseDestination();
    });
    connect(closePreviewBtn_, &QPushButton::clicked, this, &ImProcessPage::closePreview);
    // 透镜 / 滑块 / 分屏三钮互斥：一者恒选中，点已勾的那颗不让它灭掉。
    const auto bindView = [this](QToolButton *self, CompareCanvas::View view) {
        connect(self, &QAbstractButton::toggled, this, [this, self, view](bool on) {
            if (!on) {
                if (!lensBtn_->isChecked() && !sliderBtn_->isChecked() && !sideBtn_->isChecked()) {
                    const QSignalBlocker block(self);
                    self->setChecked(true);
                }
                return;
            }
            for (QToolButton *other : {lensBtn_, sliderBtn_, sideBtn_}) {
                if (other == self)
                    continue;
                const QSignalBlocker block(other);
                other->setChecked(false);
            }
            canvas_->setView(view);
            syncViewButtons();   // 勾选态图标切白（与其它模块同款）
        });
    };
    bindView(lensBtn_, CompareCanvas::View::Lens);
    bindView(sliderBtn_, CompareCanvas::View::Slider);
    bindView(sideBtn_, CompareCanvas::View::Side);
    connect(runBtn_, &QPushButton::clicked, this, &ImProcessPage::onRun);

    connect(files_, &ImageListPanel::imagesChanged, this, [this](const QStringList &images) {
        setHasImages(!images.isEmpty());
        refreshActionState();
        if (images.isEmpty()) {
            previewGen_++;
            setPreviewOpen(false);
            canvas_->showSingle(QImage());
            showInfo(QString());
            showOutputInfo(QString());
        }
    });
    connect(files_, &ImageListPanel::imageChanged, this, [this](const QString &) {
        showOutputInfo(QString());
        refreshCurrentInfo();
        onCurrentImageChanged(files_->currentImage());
    });
    // 双击 = 打开这张的预览（单击只改选中，不抢区域）。
    connect(files_, &ImageListPanel::imageActivated, this, &ImProcessPage::openPreview);
    // 拖到画布上也算「拖入本页」：画布自己的投放信号在别页是给空态用的，这里统一进列表。
    connect(canvas_, &CompareCanvas::filesDropped, this, &ImProcessPage::loadInitialFiles);
    // 拖到图片列表里同理（面板接住拖放后把路径发出来，见 ImageListPanel::setDropForwarding）。
    connect(files_, &ImageListPanel::filesDropped, this, &ImProcessPage::loadInitialFiles);

    previewWatcher_ = new QFutureWatcher<PreviewResult>(this);
    connect(previewWatcher_, &QFutureWatcher<PreviewResult>::finished, this,
            &ImProcessPage::finishPreview);

    runWatcher_ = new QFutureWatcher<PreviewResult>(this);
    connect(runWatcher_, &QFutureWatcher<PreviewResult>::resultReadyAt, this, [this](int index) {
        const PreviewResult r = runWatcher_->resultAt(index);
        files_->setStatusColor(r.src, QColor(r.error.isEmpty() ? theme::kSuccess : theme::kDanger));
    });
    connect(runWatcher_, &QFutureWatcher<PreviewResult>::finished, this,
            &ImProcessPage::finishRun);
}

// ---------------------------------------------------------------- 参数

void ImProcessPage::applyParamsFromUi()
{
    params_.unit = unitPercent_->isChecked() ? algo::ImUnit::Percent : algo::ImUnit::Pixel;
    params_.width = width_->value();
    params_.height = height_->value();
    params_.scalePercent = scale_->value();
    params_.fit = algo::ImFitMode(fit_->currentData().toInt());
    params_.policy = algo::ImPolicy(policy_->currentData().toInt());
    params_.filter = algo::ImFilter(filter_->currentData().toInt());

    params_.format = chosenFormat();
    params_.qualityMode = qualityRadio_->isChecked() ? algo::ImQualityMode::Quality
                                                     : algo::ImQualityMode::TargetSize;
    params_.quality = quality_->value();
    params_.targetKb = targetKb_->value();
    params_.keepOriginalQuality = keepQuality_->isChecked();
    params_.progressive = progressive_->isChecked();
    params_.pngOptimize = pngOptimize_->isChecked();
    params_.pngOptimizeLevel = pngOptimizeLevel_->currentData().toInt();
    params_.jpegOptimize = jpegOptimize_->isChecked();

    params_.grayscale = grayscale_->isChecked();
    params_.sepia = sepia_->isChecked();
    params_.invert = invert_->isChecked();
    params_.autoEnhance = autoEnhance_->isChecked();
    params_.adjustLevels = adjustLevels_->isChecked();
    params_.brightness = brightness_->value();
    params_.contrast = contrast_->value();
    // 水印/边框的详细字段由各自的对话框写进 params_，这里只收卡上的开关与圆边值。
    params_.watermarkEnabled = watermarkCheck_ && watermarkCheck_->isChecked()
                               && (params_.watermarkImageOn || params_.watermarkTextOn);
    params_.borderEnabled = borderCheck_ && borderCheck_->isChecked();
    params_.roundEdges = roundSpin_ ? roundSpin_->value() : 0;
    params_.rotateEnabled = rotateEnabled_->isChecked();
    // 原版即使没勾也保留角度便于下次打开；真正生效的角度由勾选框把关。
    params_.rotate = params_.rotateEnabled
                         ? algo::ImRotate(rotate_->currentData().toInt())
                         : algo::ImRotate::None;
    params_.flipHorizontal = flipH_->isChecked();
    params_.flipVertical = flipV_->isChecked();
    params_.flip = params_.flipHorizontal ? algo::ImFlip::Horizontal
                   : params_.flipVertical ? algo::ImFlip::Vertical
                                          : algo::ImFlip::None;

    params_.action = algo::ImAction(action_->currentData().toInt());
    params_.destination = destination_.trimmed();
    params_.nameMask = mask_ ? mask_->currentText().trimmed() : QString();
    params_.keepFileDate = keepDate_ && keepDate_->isChecked();
    params_.outDir = outDir_;
}

algo::ImFormat ImProcessPage::chosenFormat() const
{
    return formatPng_->isChecked() ? algo::ImFormat::Png : algo::ImFormat::Jpeg;
}

void ImProcessPage::syncAspect(QSpinBox *from, QSpinBox *to, bool widthDriven)
{
    if (ratioSync_ || !lockRatio_ || !lockRatio_->isChecked() || !srcSize_.isValid())
        return;
    const int v = from->value();
    if (v <= 0)
        return;   // 0 = 自动（按另一边与源比例推），没有比例可守
    const int derived = widthDriven
                            ? int(std::lround(double(v) * srcSize_.height() / srcSize_.width()))
                            : int(std::lround(double(v) * srcSize_.width() / srcSize_.height()));
    if (derived < 1 || derived == to->value())
        return;
    ratioSync_ = true;
    to->setValue(derived);   // 会顺带触发 to 的 valueChanged（回写参数），反向同步被 ratioSync_ 挡住
    ratioSync_ = false;
}

void ImProcessPage::setQualitySilently(int v)
{
    const QSignalBlocker block(quality_);
    quality_->setValue(v);
    if (qualityValue_)
        qualityValue_->setText(QStringLiteral("%1%").arg(v));
    params_.quality = v;
}

void ImProcessPage::refreshEnabled()
{
    const auto fmt = chosenFormat();
    const bool percent = unitPercent_->isChecked();
    const bool keep = keepQuality_->isChecked();
    const bool byQuality = qualityRadio_->isChecked();

    // 这两档实际都按质量 100 编码（planEncode：keep → 100；PNG 无损 → 100）：
    // 滑块必须跟着搬到 100 并记住原值，否则界面还写着 81% 而落盘按 100 —— 显示与实际不符。
    const bool forceMax = keep || fmt == algo::ImFormat::Png;
    if (forceMax != qualityForced_) {
        qualityForced_ = forceMax;
        if (forceMax) {
            qualityBeforeForce_ = quality_->value();
            setQualitySilently(100);
        } else if (qualityBeforeForce_ > 0) {
            setQualitySilently(qualityBeforeForce_);
            qualityBeforeForce_ = -1;
        }
    }

    width_->setEnabled(!percent);
    height_->setEnabled(!percent);
    lockRatio_->setEnabled(!percent);   // 百分比档用不到宽高，比例钮一起灰
    scale_->setEnabled(percent);
    if (scaleValue_)
        scaleValue_->setEnabled(percent);

    // PNG 无损：没有码率旋钮，品质/大小两档对它都不生效。
    const bool hasRateKnob = fmt != algo::ImFormat::Png;
    const bool knob = hasRateKnob && !keep;   // 「保持原始品质」勾上后整组让位
    qualityRadio_->setEnabled(knob);
    sizeRadio_->setEnabled(knob);
    quality_->setEnabled(knob && byQuality);
    if (qualityValue_)
        qualityValue_->setEnabled(knob && byQuality);
    targetKb_->setEnabled(knob && !byQuality);
    keepQuality_->setEnabled(hasRateKnob);
    progressive_->setEnabled(fmt != algo::ImFormat::Png);   // 只对 JPEG 输出有意义
    // 两档无损优化各管自己的格式：档位下拉只在 OptiPNG 勾上时可用（名称跟着一起灰）。
    const bool pngOn = fmt == algo::ImFormat::Png;
    pngOptimize_->setEnabled(pngOn);
    pngOptimizeLevelLabel_->setEnabled(pngOn && pngOptimize_->isChecked());
    pngOptimizeLevel_->setEnabled(pngOn && pngOptimize_->isChecked());
    jpegOptimize_->setEnabled(fmt == algo::ImFormat::Jpeg);

    // 原版效果页：参数钮随勾选放行（没勾时按钮灰），滑块/角度各由自己的总开关放行。
    if (watermarkBtn_)
        watermarkBtn_->setEnabled(watermarkCheck_ && watermarkCheck_->isChecked());
    if (borderBtn_)
        borderBtn_->setEnabled(borderCheck_ && borderCheck_->isChecked());
    const bool levelsOn = adjustLevels_ && adjustLevels_->isChecked();
    brightness_->setEnabled(levelsOn);
    contrast_->setEnabled(levelsOn);
    if (brightnessValue_)
        brightnessValue_->setEnabled(levelsOn);
    if (contrastValue_)
        contrastValue_->setEnabled(levelsOn);
    rotate_->setEnabled(rotateEnabled_ && rotateEnabled_->isChecked());

    // 原版「替换原件」锁死目标：输出目录整行只读，其余动作都能改。
    const auto act = algo::ImAction(action_->currentData().toInt());
    const bool locked = act == algo::ImAction::Overwrite;
    dest_->setEnabled(!locked);

    // 「重命名」不动图像内容：原版把尺寸/高级整块灰掉，只留定位卡，并多出一行「模板命名」。
    const bool rename = act == algo::ImAction::Rename;
    for (ParamCard *card : processCards_)
        card->setEnabled(!rename);
    if (maskRow_) {
        if (rename && mask_->currentText().trimmed().isEmpty()) {
            const QSignalBlocker block(mask_);
            mask_->setEditText(algo::maskDefaultFor(act));
        }
        maskRow_->setVisible(rename);
    }
    refreshActionHelp();
}

void ImProcessPage::refreshActionHelp()
{
    if (!action_)
        return;
    const QString desc = actionDescription(algo::ImAction(action_->currentData().toInt()));
    // 收起状态下拉只显示条目名：说明得挂在控件本身，悬停才看得到
    action_->setToolTip(desc);
    if (actionHelp_)
        actionHelp_->setToolTip(ImProcessPage::tr("操作将被执行在您的图片上\n") + desc);
}

void ImProcessPage::refreshDestinationItems(const QString &keepText)
{
    if (!dest_)
        return;
    QString current = keepText.isEmpty() ? dest_->currentText() : keepText;
    if (current == QStringLiteral("<与原始文件同目录>")
        || current == QStringLiteral("<Same Folder as Original>")
        || current == QStringLiteral("原图目录"))
        current = ImProcessPage::tr("<与原始文件同目录>");
    if (current == QStringLiteral("<桌面>") || current == QStringLiteral("<Desktop>"))
        current = ImProcessPage::tr("桌面");
    if (current == ImProcessPage::tr("自定义目录"))
        current.clear();
    const QSignalBlocker block(dest_);
    dest_->clear();
    dest_->addItem(ImProcessPage::tr("<与原始文件同目录>"));
    dest_->addItem(ImProcessPage::tr("桌面"));
    dest_->addItem(ImProcessPage::tr("自定义目录"));
    setDestinationText(current);
}

void ImProcessPage::setDestinationText(const QString &text)
{
    if (!dest_)
        return;
    destination_ = text;
    binder_.setPath("destination", text);
    const QSignalBlocker block(dest_->lineEdit());
    dest_->lineEdit()->setText(text);
}

void ImProcessPage::chooseDestination()
{
    const QString start = QFileInfo(destination_).isDir() ? destination_ : outDir_;
    const QString dir = ui::pickDirectory(this, ImProcessPage::tr("选择输出目录"), start);
    if (dir.isEmpty()) {
        setDestinationText(destination_);
        return;
    }
    setDestinationText(dir);
    touchParams();
    requestPreview();
}

void ImProcessPage::showWatermarkDialog()
{
    // 预览按当前选中的图展开标签（%F / %X-* / %I-*），否则用户看到的是裸占位符。
    const QString previewSrc = files_ ? files_->currentImage() : QString();
    const bool enabledByCard = watermarkCheck_ && watermarkCheck_->isChecked();
    if (!improcess_ui::editWatermarkParams(params_, enabledByCard, previewSrc, this))
        return;
    touchParams();
    requestPreview();
}

void ImProcessPage::refreshFormatHint()
{
    if (!formatHint_)
        return;
    switch (chosenFormat()) {
    case algo::ImFormat::Png:
        formatHint_->setText(ImProcessPage::tr("PNG 无损：品质/体积两档对它不生效。"));
        break;
    default:
        formatHint_->setText(ImProcessPage::tr("JPEG 有损，透明区会被垫成白底。"));
        break;
    }
}

algo::ImProcessParams ImProcessPage::collectParams()
{
    applyParamsFromUi();
    return params_;
}

void ImProcessPage::loadSettings()
{
    binder_.apply(binder_.load());
    if (keepDate_) {
        const QSignalBlocker block(keepDate_);
        keepDate_->setChecked(params_.keepFileDate);
    }
    refreshDestinationItems(destination_);
    setDestinationText(destination_);
    applyParamsFromUi();
    lastAction_ = int(params_.action);
    if (mask_) {
        // ini 里存的可能还是别的动作的出厂掩码（各动作默认不同）：是出厂值就换成当前动作的。
        const QString cur = mask_->currentText().trimmed();
        bool factoryValue = cur.isEmpty();
        for (const auto a : {algo::ImAction::Copy, algo::ImAction::Overwrite, algo::ImAction::Move,
                             algo::ImAction::Rename, algo::ImAction::Zip, algo::ImAction::Pdf})
            if (cur == algo::maskDefaultFor(a))
                factoryValue = true;
        if (factoryValue) {
            const QSignalBlocker block(mask_);
            mask_->setEditText(algo::maskDefaultFor(params_.action));
            applyParamsFromUi();
        }
    }
    refreshEnabled();
    refreshFormatHint();
}

void ImProcessPage::saveSettings()
{
    binder_.save();
}

// ---------------------------------------------------------------- 单图试算

void ImProcessPage::openPreview(const QString &path)
{
    if (path.isEmpty())
        return;
    setPreviewOpen(true);
    startPreview(path);
}

void ImProcessPage::closePreview()
{
    previewGen_++;   // 在途结果作废
    setPreviewOpen(false);
    canvas_->showSingle(QImage());
    showInfo(QString());
    showOutputInfo(QString());
    files_->refresh();
}

void ImProcessPage::onCurrentImageChanged(const QString &path)
{
    // 只有预览已经打开时才跟着换图：列表模式下换选中不该把预览区抢出来。
    if (!previewOpen_)
        return;
    if (path.isEmpty()) {
        closePreview();
        return;
    }
    startPreview(path);
}

void ImProcessPage::requestPreview()
{
    if (runActive_ || !previewOpen_)
        return;
    const QString path = files_->currentImage();
    if (path.isEmpty()) {
        previewGen_++;
        canvas_->showSingle(QImage());
        showInfo(QString());
        showOutputInfo(QString());
        return;
    }
    startPreview(path);
}

void ImProcessPage::startPreview(const QString &path)
{
    applyParamsFromUi();
    previewGen_++;
    previewPath_ = path;
    showOutputInfo(ImProcessPage::tr("试算中…"));

    // 先把原图放上去，结果回来再切对比 —— 大图也不至于整块空白等着。
    canvas_->showSingle(algo::loadImageScaled(path, QSize(kPreviewMaxSide, kPreviewMaxSide)));

    const QSize srcSize = algo::imageSize(path);
    if (!srcSize.isValid()) {
        showOutputInfo(ImProcessPage::tr("无法读取原图"));
        showInfo(ImProcessPage::tr("无法读取这张图"));
        return;
    }
    if (!algo::policyAllows(params_, srcSize)) {
        showOutputInfo(ImProcessPage::tr("按原则跳过"));
        showInfo(ImProcessPage::tr("按当前原则会跳过（%1×%2）")
                     .arg(srcSize.width())
                     .arg(srcSize.height()));
        return;
    }
    if (params_.action == algo::ImAction::Rename) {
        const QString dst = algo::resolveConflict(algo::outputPathFor(path, params_),
                                                  params_.conflict);
        if (dst.isEmpty()) {
            showOutputInfo(ImProcessPage::tr("按重名原则跳过"));
            showInfo(ImProcessPage::tr("目标文件已存在，按当前重名原则跳过"));
            return;
        }
        const QImage src = algo::loadImageScaled(path, QSize(kPreviewMaxSide, kPreviewMaxSide));
        canvas_->showCompare(src, src);
        showOutputInfo(ImProcessPage::tr("仅重命名 · %1").arg(QFileInfo(dst).fileName()));
        showInfo(ImProcessPage::tr("仅重命名文件，图像内容不变"));
        return;
    }

    if (!previewDir_ || !previewDir_->isValid()) {
        previewDir_ = std::make_unique<QTemporaryDir>(
            appconfig::cacheDir() + QStringLiteral("/improcess-preview-XXXXXX"));
        if (!previewDir_->isValid()) {
            showOutputInfo(ImProcessPage::tr("无法试算"));
            showInfo(ImProcessPage::tr("无法创建预览临时目录"));
            return;
        }
    }

    const auto plan = algo::planEncode(params_, QFileInfo(path).suffix());
    const QString out = previewDir_->path() + QLatin1Char('/')
                        + QString::number(uint(qHash(path))) + QLatin1Char('.')
                        + algo::formatSuffix(plan.target);
    const auto p = params_;
    const int gen = previewGen_;
    previewClock_.start();
    previewWatcher_->setFuture(QtConcurrent::run([p, path, out, gen] {
        PreviewResult r;
        r.src = path;
        r.dst = out;
        r.gen = gen;
        r.error = algo::processImage(p, path, out);
        if (r.error.isEmpty()) {
            r.dims = algo::imageSize(out);
            r.bytes = QFileInfo(out).size();
        }
        return r;
    }));
}

void ImProcessPage::finishPreview()
{
    const PreviewResult r = previewWatcher_->result();
    if (r.gen != previewGen_)
        return;   // 参数/选图已经变过，这一轮结果作废
    if (!r.error.isEmpty()) {
        showOutputInfo(ImProcessPage::tr("试算失败"));
        showInfo(r.error);
        return;
    }
    const QImage before = algo::loadImageScaled(r.src, QSize(kPreviewMaxSide, kPreviewMaxSide));
    const QImage after = algo::loadImage(r.dst);
    if (after.isNull())
        return;
    canvas_->showCompare(before, after);

    const qint64 beforeBytes = QFileInfo(r.src).size();
    const QString fmt = QFileInfo(r.dst).suffix().toUpper();
    showOutputInfo(ImProcessPage::tr("%1×%2 · %3 · %4%5")
                       .arg(r.dims.width())
                       .arg(r.dims.height())
                       .arg(fmt)
                       .arg(util::humanSize(r.bytes), sizeDelta(beforeBytes, r.bytes)));
    showInfo(ImProcessPage::tr("已按当前参数试算这张图"));
}

// ---------------------------------------------------------------- 批量

void ImProcessPage::onRun()
{
    if (runActive_)
        return;
    applyParamsFromUi();
    const QStringList srcs = files_->currentImages();
    if (srcs.isEmpty())
        return;

    const bool destructive = params_.action == algo::ImAction::Overwrite
                             || params_.action == algo::ImAction::Move
                             || params_.action == algo::ImAction::Rename;
    if (destructive) {
        const auto answer = QMessageBox::warning(
            this, ImProcessPage::tr("确认执行操作"),
            ImProcessPage::tr("当前操作 (%1) 将会永久修改 %2 张图片文件，无法撤销。\n\n是否继续？")
                .arg(action_->currentText(), QString::number(srcs.size())),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }

    archiveMode_ = params_.action == algo::ImAction::Zip
                   || params_.action == algo::ImAction::Pdf;
    archiveAction_ = params_.action;
    archivePath_.clear();
    archiveDir_.reset();
    if (archiveMode_) {
        archivePath_ = algo::resolveConflict(algo::archivePathFor(srcs.first(), params_),
                                             params_.conflict);
        if (archivePath_.isEmpty()) {
            showOutputInfo(ImProcessPage::tr("目标压缩包已存在，按重名原则跳过"));
            showInfo(ImProcessPage::tr("目标压缩包已存在，按当前重名原则跳过"));
            archiveMode_ = false;
            return;
        }
        archiveDir_ = std::make_unique<QTemporaryDir>(
            appconfig::cacheDir() + QStringLiteral("/improcess-archive-XXXXXX"));
        if (!archiveDir_->isValid()) {
            showOutputInfo(ImProcessPage::tr("无法创建临时目录"));
            showInfo(ImProcessPage::tr("无法创建打包临时目录"));
            archiveMode_ = false;
            return;
        }
    }

    QVector<ImJob> jobs;
    QSet<QString> planned;
    QSet<QString> usedNames;
    int skipped = 0;
    for (int i = 0; i < srcs.size(); ++i) {
        const QString &src = srcs.at(i);
        const QSize size = algo::imageSize(src);
        if (!size.isValid() || !algo::policyAllows(params_, size)) {
            ++skipped;
            continue;
        }
        ImJob job;
        job.src = src;
        job.params = params_;
        // 覆盖档必须写回源格式：a.jpg 里塞 PNG 字节就是坏文件。
        if (params_.action == algo::ImAction::Overwrite) {
            const auto fmt = algo::formatOfSuffix(QFileInfo(src).suffix());
            if (!algo::formatWritable(fmt)) {
                ++skipped;
                continue;
            }
            job.params.format = fmt;
        }
        job.renameOnly = job.params.action == algo::ImAction::Rename;
        job.move = job.params.action == algo::ImAction::Move;
        if (archiveMode_) {
            const auto plan = algo::planEncode(job.params, QFileInfo(src).suffix());
            const QString ext = algo::formatSuffix(plan.target);
            const QString base = QFileInfo(src).completeBaseName();
            QString name = base + QLatin1Char('.') + ext;
            for (int n = 2; usedNames.contains(name); ++n)
                name = base + QLatin1Char('_') + QString::number(n) + QLatin1Char('.') + ext;
            usedNames.insert(name);
            job.archiveName = name;
            job.dst = archiveDir_->path() + QLatin1Char('/') + name;
        } else {
            job.dst = algo::resolveConflict(algo::outputPathFor(src, job.params, i + 1,
                                                               srcs.size()),
                                            job.params.conflict);
            if (job.dst.isEmpty() || planned.contains(job.dst)
                || ((job.renameOnly || job.move)
                    && QFileInfo(job.dst).absoluteFilePath()
                           == QFileInfo(src).absoluteFilePath())) {
                ++skipped;   // 冲突档 / 目标撞车 / 原地搬家 = 跳过
                continue;
            }
            planned.insert(job.dst);
        }
        job.beforeBytes = QFileInfo(src).size();
        job.seq = i + 1;
        job.total = srcs.size();
        QDir().mkpath(QFileInfo(job.dst).absolutePath());
        jobs << job;
    }
    if (jobs.isEmpty()) {
        showOutputInfo(ImProcessPage::tr("0 张（跳过 %1 张）").arg(skipped));
        showInfo(ImProcessPage::tr("没有需要处理的图片（%1 张按原则跳过）").arg(skipped));
        return;
    }

    showOutputInfo(ImProcessPage::tr("处理中…"));
    for (const ImJob &job : jobs)
        files_->setStatusColor(job.src, QColor(theme::kWarning));

    runActive_ = true;
    setBatchRunning(true);
    runWatcher_->setFuture(QtConcurrent::mapped(jobs, [](const ImJob &job) {
        PreviewResult r;
        r.src = job.src;
        r.dst = job.dst;
        r.archiveName = job.archiveName;
        r.beforeBytes = job.beforeBytes;
        if (job.renameOnly) {
            // 「仅重命名」= 搬文件，不复制、不重编码；跨盘 rename 失败才退回复制+删源。
            if (!QFile::rename(job.src, job.dst)
                && !(QFile::copy(job.src, job.dst) && QFile::remove(job.src))) {
                r.error = ImProcessPage::tr("重命名失败");
                QFile::remove(job.dst);
            } else {
                r.dims = algo::imageSize(job.dst);
                r.bytes = QFileInfo(job.dst).size();
            }
            return r;
        }
        r.error = algo::processImage(job.params, job.src, job.dst, job.seq, job.total);
        if (r.error.isEmpty()) {
            r.dims = algo::imageSize(job.dst);
            r.bytes = QFileInfo(job.dst).size();
            if (job.move)
                QFile::remove(job.src);
        } else {
            QFile::remove(job.dst);   // 半截文件别留在输出目录
        }
        return r;
    }));
}

void ImProcessPage::finishRun()
{
    runActive_ = false;
    setBatchRunning(false);

    qint64 before = 0, after = 0;
    int okCount = 0, failCount = 0;
    const QList<PreviewResult> results = runWatcher_->future().results();
    for (const PreviewResult &r : results) {
        if (r.error.isEmpty()) {
            ++okCount;
            before += r.beforeBytes;
            after += r.bytes;
        } else {
            ++failCount;
        }
    }
    files_->refresh();

    if (archiveMode_) {
        QStringList images;
        QVector<QPair<QString, QString>> entries;
        // results 与 jobs 同序（mapped 保序）⇒ 打包顺序 / PDF 页序 = 列表顺序
        for (const PreviewResult &r : results) {
            if (r.error.isEmpty() && !r.dst.isEmpty()) {
                images << r.dst;
                entries.append(qMakePair(r.archiveName, r.dst));
            }
        }
        QDir().mkpath(QFileInfo(archivePath_).absolutePath());
        const QString err = archiveAction_ == algo::ImAction::Zip
                                ? algo::writeZipArchive(archivePath_, entries)
                                : algo::writePdfDocument(archivePath_, images);
        if (err.isEmpty()) {
            const QString name = QFileInfo(archivePath_).fileName();
            showOutputInfo(ImProcessPage::tr("%1 · %2 张 · %3")
                               .arg(name)
                               .arg(images.size())
                               .arg(util::humanSize(QFileInfo(archivePath_).size())));
            showInfo(ImProcessPage::tr("已生成 %1").arg(name));
        } else {
            QFile::remove(archivePath_);
            showOutputInfo(ImProcessPage::tr("打包失败"));
            showInfo(err);
        }
        archiveMode_ = false;
        archiveDir_.reset();
        archivePath_.clear();
        return;
    }

    if (okCount == 0) {
        showOutputInfo(ImProcessPage::tr("0 张"));
        showInfo(ImProcessPage::tr("全部失败（%1 张）").arg(failCount));
    } else {
        // 覆盖档源文件已被改写，before 只能取不到 —— 退回只报结果体积。
        showOutputInfo(ImProcessPage::tr("%1 张 · %2%3")
                           .arg(okCount)
                           .arg(util::humanSize(after), sizeDelta(before, after)));
        QString text = ImProcessPage::tr("已处理 %1 张").arg(okCount);
        if (failCount > 0)
            text += ImProcessPage::tr(" · %1 张失败").arg(failCount);
        showInfo(text, ImProcessPage::tr("已处理 %1 张").arg(okCount));
    }

    if (params_.action != algo::ImAction::Copy)
        requestPreview();
}

void ImProcessPage::refreshCurrentInfo()
{
    if (!infoName_ || !infoCurrent_)
        return;
    const QString path = files_->currentImage();
    if (path.isEmpty()) {
        srcSize_ = QSize();
        infoName_->setText(ImProcessPage::tr("尚未选择图片"));
        infoCurrent_->setText(ImProcessPage::tr("原图：—"));
        return;
    }
    const QFileInfo fi(path);
    const QSize size = algo::imageSize(path);
    srcSize_ = size;   // 「保持宽高比」的基准
    infoName_->setText(fi.fileName());
    infoCurrent_->setText(ImProcessPage::tr("原图：%1×%2 · %3 · %4")
                              .arg(size.width())
                              .arg(size.height())
                              .arg(fi.suffix().toUpper())
                              .arg(util::humanSize(fi.size())));
}

void ImProcessPage::showOutputInfo(const QString &detail)
{
    if (!infoOutput_)
        return;
    infoOutput_->setText(detail.isEmpty()
                             ? ImProcessPage::tr("输出：—")
                             : ImProcessPage::tr("输出：%1").arg(detail));
}

void ImProcessPage::showInfo(const QString &text, const QString &status)
{
    if (infoResult_)
        infoResult_->setText(text.isEmpty() ? QString() : QStringLiteral("<b>%1</b>").arg(text.toHtmlEscaped()));
    if (statusBar_)
        statusBar_->setInfo(status.isNull() ? text : status);
}
