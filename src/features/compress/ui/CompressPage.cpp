#include "features/compress/ui/CompressPage.h"

#include "core/io/FileScan.h"
#include "core/config/AppConfig.h"

#include "ui/Theme.h"
#include "core/io/ImageIO.h"
#include "core/util/Format.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/OutputCard.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"

#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QFontMetrics>
#include <QImageReader>
#include <QProgressBar>
#include <QPushButton>
#include <QSemaphore>
#include <QSharedPointer>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kMaxParallel = 4;

class ResultItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        QTreeWidget *tree = treeWidget();
        const int col = tree ? tree->sortColumn() : 0;
        if (col >= 1 && col <= 3) {
            const QVariant a = data(col, Qt::UserRole);
            const QVariant b = other.data(col, Qt::UserRole);
            if (a.isValid() && b.isValid())
                return a.toDouble() < b.toDouble();
        }
        return QTreeWidgetItem::operator<(other);
    }
};

void revealInExplorer(const QString &path)
{
    if (path.isEmpty() || !QFileInfo::exists(path))
        return;
#ifdef Q_OS_WIN
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,") + QDir::toNativeSeparators(path)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

} // namespace

CompressPage::CompressPage(QWidget *parent)
    : WorkbenchPage(CompressPage::tr("批量压缩与格式转换"), parent)
{
    setShellModule(binder_.module());

    buildParamPages();
    buildActions();
    buildWorkArea();
    // ⚠️ 「处理范围」下拉在左栏图片列表（ImageListPanel）标题行里：必须先建面板
    binder_.bind("scope", files_->scopeCombo());
    binder_.captureDefaults();
    refreshRunTip();
    wireSignals();

    loadSettings();
    params()->selectFirst();
    onFormatChanged(format_->currentIndex());
    showWorkList(collectWorkSet());
}

CompressPage::~CompressPage()
{
    // 参数落盘不在这里做：已收进基类的 setupParamSaving()（300ms 防抖 + closeEvent 兜底），
    // 全模块同一口径。析构里再存一次只会重复写盘。
}


// 上方参数控制区：单功能模块只有一个分区、4 张卡片。
void CompressPage::buildParamPages()
{
    addParamPage(CompressPage::tr("压缩设置"));

    {
        auto *card = params()->addCard(CompressPage::tr("压缩参数"));

        format_ = new QComboBox;
        format_->addItems({CompressPage::tr("保持原格式"), QStringLiteral("JPEG"),
                           QStringLiteral("PNG"), QStringLiteral("WebP")});
        format_->setAccessibleName(CompressPage::tr("输出格式"));
        format_->setToolTip(CompressPage::tr("保持原格式时只做重新编码压缩"));
        ParamCard::hugContents(format_);
        {
            auto *row = card->addRowLayout(4);
            row->addWidget(new QLabel(CompressPage::tr("格式")));
            row->addWidget(format_);
            row->addStretch(1);
        }

        const auto qrow = card->addSlider(CompressPage::tr("质量"), 10, 100, 80,
                                          [this](int) { applyParamsFromUi(); });
        quality_ = qrow.slider;
        quality_->setAccessibleName(CompressPage::tr("压缩质量"));
        qualityValue_ = qrow.valueLabel;

        estimateLabel_ = new QLabel(CompressPage::tr("预计：—"));
        estimateLabel_->setObjectName(QStringLiteral("Hint"));
        estimateLabel_->setWordWrap(true);
        card->addWidget(estimateLabel_);
    }

    {
        auto *card = params()->addCard(CompressPage::tr("缩放"));

        const auto srow = card->addSlider(CompressPage::tr("缩放"), 20, 200, 100,
                                          [this](int v) { onScaleChanged(v); });
        scale_ = srow.slider;
        scaleValue_ = srow.valueLabel;
        scale_->setAccessibleName(CompressPage::tr("缩放比例"));
        scale_->setToolTip(CompressPage::tr("每张各自等比缩放；统一尺寸填宽或高"));
        scale_->setSingleStep(5);
        scale_->setPageStep(20);
        scaleValue_->setFixedWidth(
            QFontMetrics(scaleValue_->font()).horizontalAdvance(QStringLiteral("200%")) + 2);
        updateScaleLabel();
        connect(scale_, &QSlider::valueChanged, this, [this](int) { updateScaleLabel(); });

        const auto halves = card->addHalfRow(6);

        // ⚠️ 两个数字框必须用可伸缩的裸 QSpinBox + stretch，不能用 ParamCard::makeSpin：
        const auto makeSizeSpin = [](const QString &tip) {
            auto *spin = new QSpinBox;
            spin->setRange(0, 30000);
            spin->setValue(0);
            spin->setSpecialValueText(CompressPage::tr("—"));
            spin->setToolTip(tip);
            return spin;
        };

        // ⚠️ 行名必须用一字「宽」「高」：两字名会挤得数字框放不下上限 30000（末位被裁）。
        halves.first->addWidget(new QLabel(CompressPage::tr("宽")));
        outWidth_ = makeSizeSpin(CompressPage::tr(
            "统一输出宽度，高度按各图比例"));
        outWidth_->setAccessibleName(CompressPage::tr("输出宽度"));
        halves.first->addWidget(outWidth_, 1);

        halves.second->addWidget(new QLabel(CompressPage::tr("高")));
        outHeight_ = makeSizeSpin(CompressPage::tr(
            "统一输出高度，宽度按各图比例"));
        outHeight_->setAccessibleName(CompressPage::tr("输出高度"));
        halves.second->addWidget(outHeight_, 1);

        outWidth_->setKeyboardTracking(false);
        outHeight_->setKeyboardTracking(false);
        connect(outWidth_, &QSpinBox::valueChanged, this, &CompressPage::onOutWidthChanged);
        connect(outHeight_, &QSpinBox::valueChanged, this, &CompressPage::onOutHeightChanged);

        // 缩放算法：只影响观感，不影响输出尺寸。条目顺序必须与 algo::ScaleAlgo 一致
        scaleAlgo_ = card->addComboRow(CompressPage::tr("缩放算法"),
                                       {CompressPage::tr("自动（推荐）"),
                                        CompressPage::tr("面积平均"),
                                        CompressPage::tr("双三次"),
                                        QStringLiteral("Lanczos"),
                                        CompressPage::tr("最近邻")});
        scaleAlgo_->setToolTip(CompressPage::tr("缩小抗锯齿、放大保细节，一般用自动"));
    }

    {
        auto *card = params()->addCard(CompressPage::tr("编码选项"));

        quantize_ = new QCheckBox(CompressPage::tr("调色板量化"));
        quantize_->setChecked(true);
        quantize_->setToolTip(CompressPage::tr("仅 PNG 可用；降低颜色数以减小体积"));
        const auto row = card->addSliderWith(quantize_, 8, 256, 256,
                                             [this](int) { applyParamsFromUi(); });
        colors_ = row.slider;
        colorsValue_ = row.valueLabel;

        lossless_ = ParamCard::makeCheck(CompressPage::tr("WebP 无损"), CompressPage::tr("仅输出格式为 WebP 时可用；无损模式忽略质量滑块"));
        card->addInlineRow({lossless_}, 0);
    }

    // 整张卡交给五个页面共用的 ui::OutputCard，这里只填本页特有配置（档位/后缀/文案/提示）。
    {
        ui::OutputSpec spec;
        spec.cardTitle = CompressPage::tr("输出");
        // 输出方式：三选一。条目顺序必须与 algo::OutputMode 一致（没设 userData → 按下标存）。
        spec.modeLabel = CompressPage::tr("输出方式");
        spec.modes = {{CompressPage::tr("覆盖原图片"), false},
                      {CompressPage::tr("原路径重命名"), false},
                      {CompressPage::tr("指定路径"), true}};
        // 出厂默认「原路径重命名」：结果落在源图旁边、不动原文件，也不要求先选目录。
        // ⚠️ 第 0 项不是想要的默认 → 必须显式给 defaultMode（captureDefaults 只认控件当时的值）。
        spec.defaultMode = int(algo::OutputMode::RenameInPlace);
        spec.suffixLabel = CompressPage::tr("后缀");
        spec.suffixDefault = QStringLiteral("_min");
        spec.suffixAccessibleName = CompressPage::tr("文件名后缀");
        spec.dirAccessibleName = CompressPage::tr("输出目录");
        spec.dirFallbackName = CompressPage::tr("压缩输出");
        spec.syncDirButton = [](QPushButton *btn, bool pick, const QString &dir) {
            // 非「指定路径」档固定显示「源目录」，免得灰按钮误导结果位置。
            if (pick)
                ui::syncDirButton(btn, dir, CompressPage::tr("输出"),
                                  CompressPage::tr("源目录/压缩输出"));
            else
                ui::syncDirButton(btn, QString(), CompressPage::tr("输出"),
                                  CompressPage::tr("源目录"));
        };
        // ⚠️ 每档文案 ≤16 汉字，否则会在卡内折成两行。
        spec.hintText = [](int mode, const QString &sfx, bool) {
            if (mode == int(algo::OutputMode::Overwrite))
                return CompressPage::tr("直接写回源文件，不可撤销");
            if (mode == int(algo::OutputMode::PickDir))
                return CompressPage::tr("写到上面选的目录，原图不动");
            // 说明用用户当前填的后缀，比「原名 + 后缀」直观。
            // ⚠️ 后缀为空时输出路径 = 源文件本身（a.jpg → a.jpg），等于绕过确认框覆盖源图，onRun 还会再拦一道。
            return sfx.isEmpty() ? CompressPage::tr("后缀为空 → 会覆盖源文件")
                                 : CompressPage::tr("写在源图旁：a.jpg → a%1.jpg").arg(sfx);
        };

        outCard_ = std::make_unique<ui::OutputCard>(params(), spec);

        outCard_->modeCombo()->setToolTip(CompressPage::tr("覆盖原图不可撤销；其余写到原位或所选目录"));
        outCard_->suffixEdit()->setToolTip(CompressPage::tr("追加在输出文件名后，覆盖原图时不生效"));
        outCard_->dirButton()->setToolTip(
            CompressPage::tr("仅「指定路径」可用，未选时写到「压缩输出」"));

        outCard_->setOnChanged([this] { onFormatChanged(format_->currentIndex()); });
    }

    // 参数 → 绑定表。键名就是 ini 里的键（与老配置保持一致，不要随手改名）。
    binder_.bind("format", format_);
    binder_.bind("quality", quality_);
    binder_.bind("pngQuantize", quantize_);
    binder_.bind("pngColors", colors_);
    binder_.bind("webpLossless", lossless_);
    binder_.bind("scalePercent", scale_);
    binder_.bind("outWidth", outWidth_);
    binder_.bind("outHeight", outHeight_);
    binder_.bind("scaleAlgo", scaleAlgo_);
    binder_.bindValue("sizeMode",
                      [this] { return int(sizeMode_); },
                      [this](const QVariant &v) { sizeMode_ = algo::SizeMode(v.toInt()); });
    binder_.bind("suffix", outCard_->suffixEdit());
    binder_.bind("outMode", outCard_->modeCombo());
    binder_.bindPath("outDir", outCard_->pickedDirPtr());
}

void CompressPage::buildActions()
{
    runBtn_ = addAction(CompressPage::tr("开始压缩"), QStringLiteral("run"),
                        QString(),
                        /*accent=*/true);
    addOpenOutDirAction(CompressPage::tr("在资源管理器中打开压缩结果所在目录"),
                        [this] { return outputDir(); });

    addResetAction(CompressPage::tr("把处理范围与除输出目录外的全部参数恢复为软件初始值。"));
    requireImagesFor({runBtn_});
}

// 主操作的悬停提示随「范围」变 —— 只压一张和压整列表是两件完全不同的事。
// ⚠️ 必须在 buildWorkArea()（建 files_）之后调；buildActions() 里调会空指针。
void CompressPage::refreshRunTip()
{
    runBtn_->setToolTip(files_->scopeAll()
                            ? CompressPage::tr("压缩列表里的所有图片")
                            : CompressPage::tr("只压缩当前选中的图片"));
}

void CompressPage::buildWorkArea()
{
    files_ = new ImageListPanel;
    setFilePanel(files_);

    auto *center = new QWidget;
    auto *centerBox = new QVBoxLayout(center);
    centerBox->setContentsMargins(0, 0, 0, 0);
    centerBox->setSpacing(8);

    canvas_ = new ImageCanvas;
    auto *pane = makeCanvasPane(CompressPage::tr("预览"), canvas_);

    results_ = new QTreeWidget;
    results_->setHeaderLabels({CompressPage::tr("文件"), CompressPage::tr("原始"),
                               CompressPage::tr("输出"), CompressPage::tr("节省")});
    results_->setRootIsDecorated(false);
    results_->setAlternatingRowColors(true);
    results_->setColumnWidth(0, 240);
    results_->setMinimumHeight(110);
    results_->header()->setStretchLastSection(true);
    results_->setSortingEnabled(true);
    results_->sortByColumn(0, Qt::AscendingOrder);
    results_->setContextMenuPolicy(Qt::CustomContextMenu);

    auto *split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    split->addWidget(pane);
    split->addWidget(results_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    split->setSizes({480, 180});
    centerBox->addWidget(split, 1);

    canvasBar_ = new CanvasInfoBar(CompressPage::tr("在左侧照片列表中选择图片"));

    progress_ = pane->progressBar();

    totalLabel_ = new QLabel(CompressPage::tr("尚未处理"));
    totalLabel_->setObjectName(QStringLiteral("Hint"));

    // 画布信息条与批处理汇总合并到同一行（左信息 / 右状态）。
    auto *bottomRow = new QHBoxLayout;
    bottomRow->setContentsMargins(0, 0, 0, 0);
    bottomRow->setSpacing(10);
    bottomRow->addWidget(canvasBar_, 1);
    bottomRow->addWidget(totalLabel_);
    centerBox->addLayout(bottomRow);

    workArea()->addWidget(makeSplitter({files_, center}, {0, 1}, {kFileColumnWidth, 910},
                                       QStringLiteral("workspace")), 1);
}

void CompressPage::wireSignals()
{
    // 跑批时冻结：进度条宿主 + 单张动作（「开始压缩」「参数重置」）+ 左侧照片列表。
    // 「打开输出目录」不在名单里 —— 跑批中途看一眼产物是正常需求，它不写文件。
    setBatchTargets(progress_, {runBtn_, resetAction()}, files_);

    // 「范围」变了 → 主操作提示换口径，并立刻落盘（它也是 binder 的键）。
    connect(files_, &ImageListPanel::scopeChanged, this, [this] {
        refreshRunTip();
        saveSettings();
    });

    estimateWatcher_ = new QFutureWatcher<EstimateResult>(this);
    connect(estimateWatcher_, &QFutureWatcher<EstimateResult>::finished, this, [this] {
        // 防抖重入时旧任务的 finished 会迟到，直接 result() 会在 UI 线程上阻塞
        if (estimateWatcher_->isCanceled() || !estimateWatcher_->isFinished())
            return;
        // 解码结果按路径缓存住：同一张图反复调参数估大小，只有第一次真解码
        estimateImg_ = estimateWatcher_->result().img;
        const qint64 est = estimateWatcher_->result().bytes;
        // 按**这次估算的**那张图算原大小 —— curPath_ 可能已经切到别的图上了。
        if (estimatePath_.isEmpty())
            return;
        const qint64 orig = QFileInfo(estimatePath_).size();
        if (est < 0) {
            estimateLabel_->setText(CompressPage::tr("预计：无法读取该图片"));
            return;
        }
        const double ratio = orig > 0 ? (1.0 - double(est) / double(orig)) * 100.0 : 0.0;
        estimateLabel_->setText(CompressPage::tr("预计：%1（原 %2，%3 %4%）")
                                    .arg(util::humanSize(est), util::humanSize(orig),
                                         ratio >= 0 ? CompressPage::tr("节省") : CompressPage::tr("增大"),
                                         QString::number(std::abs(ratio), 'f', 1)));
    });

    previewWatcher_ = new QFutureWatcher<QImage>(this);
    connect(previewWatcher_, &QFutureWatcher<QImage>::finished, this, [this] {
        if (previewWatcher_->isCanceled() || !previewWatcher_->isFinished())
            return;
        const QImage out = previewWatcher_->result();
        if (out.isNull() || curPath_.isEmpty() || thumb_.isNull())
            return;
        canvas_->setImage(out);
        updateCanvasInfo(true);
    });

    // 一次防抖同时驱动「预计大小」与「压缩预览」—— 两者都要跑一遍编码，节奏保持一致。
    // 落盘走基类的统一口径（300ms 防抖 + 退出兜底），与预览这条链路分开。
    setupParamDebounce(260);
    setupParamSaving();
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        scheduleEstimate();
        schedulePreview();
    });

    batchWatcher_ = new QFutureWatcher<algo::CompressResult>(this);
    connect(batchWatcher_, &QFutureWatcher<algo::CompressResult>::resultReadyAt, this,
            [this](int index) {
                addResultRow(batchWatcher_->resultAt(index));
                progress_->setValue(progress_->value() + 1);
            });
    connect(batchWatcher_, &QFutureWatcher<algo::CompressResult>::finished, this,
            &CompressPage::finishBatch);

    connect(files_, &ImageListPanel::imageChanged, this, &CompressPage::onImageChanged);
    connect(files_, &ImageListPanel::imagesChanged, this, &CompressPage::onImagesChanged);

    connect(format_, &QComboBox::currentIndexChanged, this, &CompressPage::onFormatChanged);
    connect(quantize_, &QCheckBox::toggled, this,
            [this] { onFormatChanged(format_->currentIndex()); });
    connect(lossless_, &QCheckBox::toggled, this, [this] { applyParamsFromUi(); });
    // 缩放算法只影响观感（不影响输出尺寸），但预览要重跑一遍才看得出差别
    connect(scaleAlgo_, &QComboBox::currentIndexChanged, this,
            [this] { applyParamsFromUi(); });
    // 输出方式/后缀的 connect 已收在 ui::OutputCard 里，本页只在 setOnChanged() 补本页刷新链路。
    connect(outCard_->dirButton(), &QPushButton::clicked, this, [this] {
        const QString dir = ui::pickDirectory(this, CompressPage::tr("选择输出目录"), outputDir());
        if (!dir.isEmpty())
            setOutDir(dir);
    });
    connect(runBtn_, &QPushButton::clicked, this, &CompressPage::onRun);

    connect(results_, &QTreeWidget::customContextMenuRequested, this, &CompressPage::onResultMenu);
    connect(results_, &QTreeWidget::itemDoubleClicked, this, [](QTreeWidgetItem *item, int) {
        if (item)
            revealInExplorer(item->data(0, Qt::UserRole).toString());
    });
}

// 行为门禁缝（tools/paramgate.cpp）：applyParamsFromUi 就是压缩页「控件→引擎参数」的
algo::CompressParams CompressPage::collectParams()
{
    applyParamsFromUi();
    return params_;
}


void CompressPage::onImageChanged(const QString &path)
{
    curPath_ = path;
    thumb_ = QImage();   // 换图 → 旧缩略图立即作废，防止旧预览被当成新图
    if (path.isEmpty()) {
        canvas_->setImage({});
        estimateLabel_->setText(CompressPage::tr("预计：—"));
        baseW_ = baseH_ = 0;
        return;
    }

    // 输出尺寸联动的换算基准：读文件头拿**原图**尺寸（不解码像素，很快）。
    // 注意不能拿预览缩略图（被限制在 1400 内），否则「填 800 宽」会按缩略图的比例去算。
    const QSize native = algo::imageSize(path);
    baseW_ = native.width();
    baseH_ = native.height();
    updateSizeFieldsFromMode();

    // 异步读缩略图：用于显示并缓存给预览复用；读出后重启防抖，保证到点时 thumb_ 就绪。
    // 解不出来也要走这一步（img 为空），否则画布停在旧图、预计栏不提示。
    ui::requestThumbnail(path, QSize(1400, 1400), this, [this, path](const QImage &img) {
        if (curPath_ != path)
            return;
        thumb_ = img;
        canvas_->setImage(img);
        updateCanvasInfo(false);
        touchParams();
    });
}

void CompressPage::updateCanvasInfo(bool compressed)
{
    if (curPath_.isEmpty() || thumb_.isNull()) {
        canvasBar_->setInfo(QString());
        return;
    }
    // ⚠️ 尺寸必须用 baseW_/baseH_（读文件头拿到的**原图**尺寸），不能用 thumb_ 的尺寸：
    const int w = baseW_ > 0 ? baseW_ : thumb_.width();
    const int h = baseH_ > 0 ? baseH_ : thumb_.height();
    QString text = QStringLiteral("%1   %2 × %3 px")
                       .arg(QFileInfo(curPath_).fileName())
                       .arg(w)
                       .arg(h);
    if (compressed) {
        // 画布上画的已经是**压缩后**的像素，把输出尺寸一并标出来 —— 拖「缩放」时一眼看到差别
        const QImage &shown = canvas_->image();
        text += CompressPage::tr("   · 压缩预览 %1 × %2 px")
                    .arg(shown.width())
                    .arg(shown.height());
    }
    canvasBar_->setInfo(text);
}

void CompressPage::schedulePreview()
{
    if (thumb_.isNull() || curPath_.isEmpty())
        return;
    if (previewWatcher_->isRunning())
        previewWatcher_->cancel();

    const QImage src = thumb_;
    const algo::CompressParams params = params_;
    const QString suffix = QFileInfo(curPath_).suffix().toLower();
    previewWatcher_->setFuture(QtConcurrent::run([src, suffix, params] {
        return algo::compressForPreview(src, params.format, suffix, params);
    }));
}

void CompressPage::onImagesChanged()
{
    const int count = files_->currentImages().size();
    if (curPath_.isEmpty())
        canvasBar_->setInfo(count > 0
                                ? CompressPage::tr("列表内 %1 张图片，点击图片预览").arg(count)
                                : CompressPage::tr("列表里还没有图片"));
    if (!running_)
        showWorkList(collectWorkSet());
}

void CompressPage::scheduleEstimate()
{
    if (curPath_.isEmpty())
        return;
    if (estimateWatcher_->isRunning())
        estimateWatcher_->cancel();

    // 换图 → 上一张的解码缓存作废
    if (estimatePath_ != curPath_) {
        estimatePath_ = curPath_;
        estimateImg_ = QImage();
    }
    const QString path = curPath_;
    const QImage cached = estimateImg_;
    const algo::CompressParams params = params_;
    estimateWatcher_->setFuture(QtConcurrent::run([path, params, cached]() -> EstimateResult {
        // 有缓存就不再解码（大 JPEG 解码 0.5~2s，调一次滑块解一次完全不值得）
        const QImage img = !cached.isNull() ? cached : algo::loadImage(path);
        if (img.isNull())
            return {QImage(), qint64(-1)};
        return {img, algo::estimateSize(img, params.format,
                                        QFileInfo(path).suffix().toLower(), params)};
    }));
}

// ⚠️ 换算基准是选中图的原始尺寸 baseW_/baseH_（非缩略图）；没选图时基准为 0，只记 sizeMode_。

void CompressPage::updateScaleLabel()
{
    scaleValue_->setText(QStringLiteral("%1%").arg(scale_->value()));
}

void CompressPage::syncSizeFieldsFromPercent()
{
    if (baseW_ <= 0 || baseH_ <= 0)
        return;
    const double k = scale_->value() / 100.0;
    QSignalBlocker bw(outWidth_);
    QSignalBlocker bh(outHeight_);
    outWidth_->setValue(qRound(baseW_ * k));
    outHeight_->setValue(qRound(baseH_ * k));
}

void CompressPage::onScaleChanged(int)
{
    if (binder_.isLoading() || syncingSize_)
        return;
    sizeMode_ = algo::SizeMode::Percent;
    syncSizeFieldsFromPercent();
    applyParamsFromUi();
}

void CompressPage::onOutWidthChanged(int width)
{
    if (binder_.isLoading() || syncingSize_ || baseW_ <= 0)
        return;
    sizeMode_ = algo::SizeMode::Width;
    const double k = double(width) / baseW_;

    syncingSize_ = true;
    {
        QSignalBlocker b(scale_);
        scale_->setValue(qBound(scale_->minimum(), qRound(k * 100), scale_->maximum()));
        updateScaleLabel();
    }
    if (baseH_ > 0) {
        QSignalBlocker b(outHeight_);
        outHeight_->setValue(qRound(baseH_ * k));
    }
    syncingSize_ = false;
    applyParamsFromUi();
}

void CompressPage::onOutHeightChanged(int height)
{
    if (binder_.isLoading() || syncingSize_ || baseH_ <= 0)
        return;
    sizeMode_ = algo::SizeMode::Height;
    const double k = double(height) / baseH_;

    syncingSize_ = true;
    {
        QSignalBlocker b(scale_);
        scale_->setValue(qBound(scale_->minimum(), qRound(k * 100), scale_->maximum()));
        updateScaleLabel();
    }
    if (baseW_ > 0) {
        QSignalBlocker b(outWidth_);
        outWidth_->setValue(qRound(baseW_ * k));
    }
    syncingSize_ = false;
    applyParamsFromUi();
}

void CompressPage::updateSizeFieldsFromMode()
{
    // 没选图 → 没基准：宽高框保留 ini 里的目标值（别清 0），选了图再派生。
    if (baseW_ <= 0 || baseH_ <= 0)
        return;

    // 主值是宽/高但为 0（配置损坏或未设置）→ 退回比例模式，否则按 1px 反算会带偏控件。
    if (sizeMode_ == algo::SizeMode::Width && outWidth_->value() <= 0)
        sizeMode_ = algo::SizeMode::Percent;
    if (sizeMode_ == algo::SizeMode::Height && outHeight_->value() <= 0)
        sizeMode_ = algo::SizeMode::Percent;

    syncingSize_ = false;   // 下面借回调做联动，先确保不在同步中
    if (sizeMode_ == algo::SizeMode::Width) {
        onOutWidthChanged(outWidth_->value());
    } else if (sizeMode_ == algo::SizeMode::Height) {
        onOutHeightChanged(outHeight_->value());
    } else {
        // Percent / None：比例是主，宽高按比例派生（None 恒 100 → 显示原尺寸）。
        syncSizeFieldsFromPercent();
    }
}

void CompressPage::onFormatChanged(int index)
{
    // 覆盖原图片 → 输出路径就是源文件：格式必须保持原格式、后缀不生效，两者一起禁用。
    const algo::OutputMode mode = outMode();
    const bool overwrite = algo::overwritesSource(mode);
    format_->setEnabled(!overwrite);
    outCard_->suffixEdit()->setEnabled(!overwrite);
    outCard_->refresh();

    const int effective = overwrite
        ? int(algo::formatOfSuffix(QFileInfo(curPath_).suffix().toLower()))
        : index;

    const bool png = effective == 2 || effective == 0;
    quantize_->setEnabled(png);
    const bool qualityUsed = effective != 2 || !quantize_->isChecked();
    quality_->setEnabled(qualityUsed);
    qualityValue_->setEnabled(qualityUsed);
    colors_->setEnabled(png && quantize_->isChecked());
    colorsValue_->setEnabled(png && quantize_->isChecked());
    lossless_->setEnabled(effective == 3);
    applyParamsFromUi();
}

void CompressPage::applyParamsFromUi()
{
    params_.format = algo::OutFormat(format_->currentIndex());
    params_.quality = quality_->value();
    params_.pngQuantize = quantize_->isChecked();
    params_.pngColors = colors_->value();
    params_.webpLossless = lossless_->isChecked();
    params_.suffix = outCard_->suffixEdit()->text();
    params_.outputMode = outMode();
    // 输出尺寸：三种模式互斥，取「最后一次操作的那个控件」对应的语义（见 sizeMode_ 的说明）
    params_.sizeMode = sizeMode_;
    params_.scalePercent = scale_->value();
    params_.outWidth = outWidth_->value();
    params_.outHeight = outHeight_->value();
    params_.scaleAlgo = algo::ScaleAlgo(scaleAlgo_->currentIndex());
    touchParams();
}

void CompressPage::setOutDir(const QString &dir)
{
    outCard_->setPickedDir(dir);
    saveSettings();
}

// 三档输出方式取目录的唯一出口：覆盖/重命名档返回源图所在目录；指定路径档用所选目录，
// 没选时由 ui::OutputCard::outputDir() 回退「源目录/压缩输出」（基准差异见那里的注释）。
QString CompressPage::outputDir() const
{
    const QString base = curPath_.isEmpty() ? files_->currentFolder() : curPath_;
    return outCard_->outputDir(base, curPath_);
}

algo::OutputMode CompressPage::outMode() const
{
    return algo::OutputMode(outCard_->modeIndex());
}

// loadSettings 与「参数重置」都以其为准（初始值只有一个来源）；绑定表在 buildParamPages()。

void CompressPage::loadSettings()
{
    binder_.apply(binder_.load());

    // 旧配置迁移：outputMode → outMode（避免升级后输出方式被重置），读完删旧键。
    {
        QSettings s = AppConfig::settings(binder_.module());
        if (!s.contains(QStringLiteral("outMode")) && s.contains(QStringLiteral("outputMode"))) {
            outCard_->modeCombo()->setCurrentIndex(s.value(QStringLiteral("outputMode")).toInt());
            s.remove(QStringLiteral("outputMode"));
            s.sync();
        }
    }

    outCard_->refresh();

    onFormatChanged(format_->currentIndex());
    updateSizeFieldsFromMode();
}

void CompressPage::saveSettings()
{
    binder_.save();
}

void CompressPage::onResetParams()
{
    if (!binder_.reset(this, CompressPage::tr("批量压缩"),
                       CompressPage::tr("处理范围 / 压缩参数 / 缩放 / 编码选项 / 输出"),
                       CompressPage::tr("输出目录")))
        return;
    refreshRunTip();

    onFormatChanged(format_->currentIndex());
    updateSizeFieldsFromMode();
    params()->selectFirst();
}


QStringList CompressPage::collectWorkSet() const
{
    const algo::OutputMode mode = outMode();
    QStringList base = files_->currentImages();

    // 剔掉上一轮产物，否则 a.jpg → a_min.jpg → a_min_min.jpg 越滚越多。
    // ⚠️ 不能改用「排除输出目录」——重命名档的输出目录就是源目录本身，会把工作集清空。
    if (mode == algo::OutputMode::RenameInPlace)
        base = algo::filterOutSuffixedProducts(base, {outCard_->suffixEdit()->text()});
    return base;
}

void CompressPage::showWorkList(const QStringList &paths)
{
    results_->setSortingEnabled(false);
    results_->clear();
    workRows_.clear();

    qint64 total = 0;
    for (const QString &path : paths) {
        const QFileInfo fi(path);
        const qint64 size = fi.size();
        total += size;

        auto *entry = new ResultItem(results_);
        entry->setText(0, fi.fileName());
        entry->setData(0, Qt::UserRole, path);
        entry->setToolTip(0, path);
        entry->setText(1, util::humanSize(size));
        entry->setData(1, Qt::UserRole, double(size));
        entry->setText(2, QStringLiteral("—"));
        entry->setText(3, QStringLiteral("—"));
        workRows_.insert(path, entry);
    }
    results_->setSortingEnabled(true);

    totalLabel_->setText(paths.isEmpty()
                             ? CompressPage::tr("清单为空")
                             : CompressPage::tr("待处理 %1 张 · 共 %2 · 点「开始压缩」")
                                   .arg(paths.size())
                                   .arg(util::humanSize(total)));
}

void CompressPage::addResultRow(const algo::CompressResult &res)
{
    // 结果填回待处理清单对应行；没有才另插一行（跑的过程中换目录时兜底）。
    QTreeWidgetItem *entry = workRows_.value(res.srcPath);
    if (!entry)
        entry = new ResultItem(results_);
    const double saved = res.before > 0
        ? (1.0 - double(res.after) / double(res.before)) * 100.0 : 0.0;

    entry->setText(0, QFileInfo(res.srcPath).fileName());
    entry->setData(0, Qt::UserRole, res.outPath);
    entry->setToolTip(0, res.outPath);

    entry->setText(1, util::humanSize(res.before));
    entry->setData(1, Qt::UserRole, double(res.before));

    if (res.ok) {
        entry->setText(2, util::humanSize(res.after));
        entry->setData(2, Qt::UserRole, double(res.after));
        entry->setText(3, QStringLiteral("%1%2%")
                              .arg(saved >= 0 ? CompressPage::tr("节省 ") : CompressPage::tr("增大 "))
                              .arg(QString::number(std::abs(saved), 'f', 1)));
        entry->setData(3, Qt::UserRole, saved);
        entry->setForeground(3, QColor(saved >= 0 ? Theme::kSuccess : Theme::kWarning));
    } else {
        entry->setText(2, res.error);
        entry->setForeground(2, QColor(Theme::kWarning));
    }
}

void CompressPage::onRun()
{
    if (running_)
        return;
    // 「范围」决定压哪些图：列表全部 → collectWorkSet()（已剔上一轮产物）；当前图片 → 只压那张，
    // 不再过滤产物后缀 —— 用户自己点的那张，哪怕是上一轮的产物也照压。
    QStringList paths;
    if (files_->scopeAll()) {
        paths = collectWorkSet();
    } else {
        const QString cur = files_->currentImage();
        if (!cur.isEmpty())
            paths << cur;
    }
    if (paths.isEmpty())
        return;
    applyParamsFromUi();

    // 覆盖原图片不可撤销 → 批量执行前必须确认一次
    if (algo::overwritesSource(params_.outputMode)) {
        const auto answer = QMessageBox::warning(
            this, CompressPage::tr("确认覆盖源文件"),
            CompressPage::tr("将直接用压缩结果覆盖 %1 张源文件，此操作不可撤销。\n\n是否继续？")
                .arg(paths.size()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }
    // ⚠️ 「原路径重命名」+ 空后缀 → 输出路径就是源文件本身（a.jpg → a.jpg），
    //    等于绕开上面那个确认框去覆盖源图。这不是用户会想要的结果，直接拦掉而不是默默覆盖。
    if (params_.outputMode == algo::OutputMode::RenameInPlace && params_.suffix.isEmpty()) {
        QMessageBox::warning(this, CompressPage::tr("后缀不能为空"),
                             CompressPage::tr("「原路径重命名」必须有文件名后缀，否则输出文件会与源文件同名、"
                                              "直接覆盖原图。\n\n请填一个后缀，或改用「覆盖原图片」。"));
        return;
    }

    // 只有「指定路径」需要（也才该）建目录：另两档的输出目录就是源图所在目录，早就存在
    if (params_.outputMode == algo::OutputMode::PickDir)
        QDir().mkpath(outputDir());

    running_ = true;
    showWorkList(paths);
    results_->setSortingEnabled(false);    // 填充期间关排序，否则每填一行都要重排
    progress_->setRange(0, paths.size());
    progress_->setValue(0);
    setBatchRunning(true);
    batchTimer_.start();

    const algo::CompressParams params = params_;
    const QString outDir = outputDir();
    // 限流：编码内存开销大（QSharedPointer 保证信号量活得比所有任务久）。
    auto gate = QSharedPointer<QSemaphore>::create(kMaxParallel);

    batchWatcher_->setFuture(QtConcurrent::mapped(
        paths, [gate, params, outDir](const QString &p) {
            gate->acquire();
            algo::CompressResult r = algo::compressFile(p, outDir, params);
            gate->release();
            return r;
        }));
}

void CompressPage::finishBatch()
{
    running_ = false;
    setBatchRunning(false);
    results_->setSortingEnabled(true);

    qint64 sumBefore = 0, sumAfter = 0;
    int failed = 0, done = 0;
    const int total = batchWatcher_->future().resultCount();
    for (int i = 0; i < total; ++i) {
        const algo::CompressResult r = batchWatcher_->resultAt(i);
        if (!r.ok) {
            ++failed;
        } else {
            ++done;
            sumBefore += r.before;
            sumAfter += r.after;
        }
    }

    const double saved = sumBefore > 0 ? (1.0 - double(sumAfter) / double(sumBefore)) * 100.0 : 0.0;
    const QString text = CompressPage::tr("总计 %1 → %2，%3%4%（%5 张，耗时 %6 s）")
                       .arg(util::humanSize(sumBefore), util::humanSize(sumAfter))
                       .arg(saved >= 0 ? CompressPage::tr("节省 ") : CompressPage::tr("增大 "))
                       .arg(qAbs(saved), 0, 'f', 1)
                       .arg(done)
                       .arg(batchTimer_.elapsed() / 1000.0, 0, 'f', 1);
    totalLabel_->setText(text);

    if (failed > 0)
        QMessageBox::warning(this, CompressPage::tr("压缩完成"),
                             CompressPage::tr("有 %1 张处理失败").arg(failed));

    if (algo::overwritesSource(params_.outputMode) && !curPath_.isEmpty())
        onImageChanged(curPath_);
}

void CompressPage::onResultMenu(const QPoint &pos)
{
    QTreeWidgetItem *item = results_->itemAt(pos);
    if (!item)
        return;
    const QString path = item->data(0, Qt::UserRole).toString();

    QMenu menu(this);
    QAction *openAct = menu.addAction(CompressPage::tr("打开文件"));
    QAction *revealAct = menu.addAction(CompressPage::tr("在资源管理器中定位"));
    menu.addSeparator();
    QAction *copyAct = menu.addAction(CompressPage::tr("复制路径"));

    const bool exists = QFileInfo::exists(path);
    openAct->setEnabled(exists);
    revealAct->setEnabled(exists);
    copyAct->setEnabled(!path.isEmpty());

    QAction *chosen = menu.exec(results_->viewport()->mapToGlobal(pos));
    if (chosen == openAct)
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    else if (chosen == revealAct)
        revealInExplorer(path);
    else if (chosen == copyAct)
        QGuiApplication::clipboard()->setText(path);
}
