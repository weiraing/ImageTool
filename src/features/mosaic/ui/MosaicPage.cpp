#include "features/mosaic/ui/MosaicPage.h"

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
#include "ui/widgets/RunOverlay.h"
#include "features/mosaic/ui/MosaicPageKit.h"
#include "features/mosaic/MosaicInfoFormat.h"
#include "features/mosaic/MosaicMask.h"
#include "features/mosaic/MosaicOutput.h"
#include "features/mosaic/MosaicPreset.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
// ⚠️ QSplitter 不是死 include：它是 MosaicPage.h 前置声明的成员类型
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTextStream>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

// 进程优先级：只声明用到的两个 kernel32 导出函数，避免 windows.h 的宏与 Qt 头文件打架。
#ifdef Q_OS_WIN
extern "C" __declspec(dllimport) void *__stdcall GetCurrentProcess();
extern "C" __declspec(dllimport) int __stdcall SetPriorityClass(void *hProcess,
                                                               unsigned long dwPriorityClass);
#endif

using namespace mosaicui;

namespace {

constexpr int kPreviewDebounceMs = 700;

constexpr int kPreviewMaxEdge = 1600;

constexpr int kMaxTiles = 4000;

constexpr qint64 kLibraryMaxBytes = 1024LL * 1024 * 1024;

int libraryTileLimit(const QSize &tileSize)
{
    const qint64 perTile = qint64(tileSize.width()) * tileSize.height() * 4;
    if (perTile <= 0)
        return kMaxTiles;
    return int(qBound(qint64(64), kLibraryMaxBytes / perTile, qint64(kMaxTiles)));
}

// 进程优先级（参考软件的 Advanced.Options.Priority）
void applyProcessPriority(algo::ProcPriority p)
{
#ifdef Q_OS_WIN
    unsigned long cls = 0x00000040UL;
    switch (p) {
    case algo::ProcPriority::Lowest:  cls = 0x00000040UL; break;
    case algo::ProcPriority::VeryLow: cls = 0x00000040UL; break;
    case algo::ProcPriority::Low:     cls = 0x00004000UL; break;
    case algo::ProcPriority::Lower:   cls = 0x00004000UL; break;
    case algo::ProcPriority::Normal:  cls = 0x00000020UL; break;
    case algo::ProcPriority::High:    cls = 0x00008000UL; break;
    case algo::ProcPriority::Higher:  cls = 0x00008000UL; break;
    case algo::ProcPriority::Highest: cls = 0x00000080UL; break;
    }
    SetPriorityClass(GetCurrentProcess(), cls);
#else
    Q_UNUSED(p);
#endif
}

// 出厂预设目录（随软件分发、只读）：<exe>/data/mosaic/presets/system，复刻原版「载入/保存设置」
// 下拉里 6 项图片预设，格式与「另存为…」一致；⚠️ 目录/列出顺序/读写合并规则都收在 algo::mosaicPreset*（门禁 mosaicpresetgate）。

} // namespace

MosaicPage::MosaicPage(QWidget *parent)
    : WorkbenchPage(MosaicPage::tr("马赛克拼图"), parent)
{
    setShellModule(binder_.module());

    buildParamPages();
    buildActions();
    buildWorkArea();
    // 马赛克只拼当前选中的那张源图：左栏图片列表标题行上的「处理范围」下拉收起（全项目共用一份控件）。
    files_->setScopeSelectorVisible(false);
    binder_.captureDefaults();
    wireSignals();

    loadSettings();
    syncBorderSwatch();
    params()->selectFirst();
    applyProcessPriority(params_.priority);
    syncEnabledState();
    applyParamsFromUi();
    updateInfo();
}

MosaicPage::~MosaicPage()
{
    // 页面销毁时把两个后台任务都掐掉（协作式取消位），否则线程会继续跑。
    // ⚠️ 两个后台 lambda 都不捕获 this、句柄随页面析构 ⇒ 不必等收尾（等全尺寸生成会卡住界面）。
    libJob_.setOnFinished(nullptr);
    libJob_.requestCancel();
    buildJob_.setOnFinished(nullptr);
    buildJob_.requestCancel();
    // 参数落盘已收进基类的 setupParamSaving()（300ms 防抖 + closeEvent 兜底），这里不再重复写盘
}


void MosaicPage::buildParamPages()
{

    // 参数密集 → 一律 3 张卡片/行（4 张/行会裁字）；分页：最常用在前、同类合并、同页行数接近。
    addParamPage(MosaicPage::tr("画布与镶元"));
    buildCanvasCard();
    buildTileCard();
    buildPresetCard();

    // 分区② 匹配与颜色 3 卡（原「匹配与变形」+「颜色与边框」两页合并）。
    // ⚠️ 一个分区内所有卡片都在同一水平布局中（一行 3 张、等高）→ 原 5 张卡必须整理成 3 张。
    addParamPage(MosaicPage::tr("匹配与颜色"));
    buildVariantCard();
    buildMatchCard();
    buildColorCard();

    addParamPage(MosaicPage::tr("输出与高级"));
    buildExtraCard();
    buildPerfCard();
    buildOutputCard();

    binder_.bindPath("tileDir", &tileDir_);
    binder_.bindPath("outDir", outCard_->pickedDirPtr());
    binder_.bindPath("maskPath");

    binder_.bindValue("borderCustom",
                      [this] { return QVariant::fromValue(borderCustom_); },
                      [this](const QVariant &v) {
                          borderCustom_ = v.value<QColor>();
                          syncBorderSwatch();
                      });
    binder_.bindValue("excludeDirs",
                      [this] { return QVariant::fromValue(excludeDirs_); },
                      [this](const QVariant &v) {
                          excludeDirs_ = v.toStringList();
                          syncExcludeDirsButton();
                      });
    binder_.bindValue("showGrid", &showGrid_);
    // 「实时预览」：默认关 —— 配好参数只有点「生成马赛克」才出图，勾上才停手 700ms 自动重算。
    binder_.bindValue("livePreview", &livePreview_);
}


void MosaicPage::buildActions()
{
    runBtn_ = addAction(MosaicPage::tr("生成马赛克"), QStringLiteral("run"),
                        MosaicPage::tr("按当前参数为当前选中的源图拼出全尺寸马赛克"),
                        /*accent=*/true);
    saveBtn_ = addAction(MosaicPage::tr("保存结果"), QStringLiteral("save"),
                         MosaicPage::tr("把马赛克写入输出目录（只有预览时会先做一次全尺寸生成）"));

    addActionGap(10);
    // 「实时预览 [开关]」替代「打开输出目录」按钮：默认不勾 —— 配好参数只有点「生成马赛克」
    // 才出图；勾上才停手 700ms 自动重算预览（行样式同超分页「自动保存」的 ActionRow）。
    auto *liveRow = new QWidget;
    liveRow->setObjectName(QStringLiteral("ActionRow"));
    auto *liveBox = new QHBoxLayout(liveRow);
    liveBox->setContentsMargins(0, 0, 0, 0);
    liveBox->setSpacing(4);
    auto *liveLabel = new QLabel(MosaicPage::tr("实时预览"));
    liveLabel->setToolTip(MosaicPage::tr("勾选后，改动参数停手 0.7 秒自动重算预览；不勾则只有点「生成马赛克」才出图"));
    liveBox->addWidget(liveLabel);
    liveToggle_ = new QCheckBox;
    liveToggle_->setChecked(livePreview_);
    liveToggle_->setToolTip(liveLabel->toolTip());
    liveToggle_->setAccessibleName(MosaicPage::tr("实时预览"));
    liveBox->addWidget(liveToggle_);
    liveBox->addStretch(1);
    addActionWidget(liveRow);

    // 不提供「停止」按钮：本地纯 CPU 任务中断价值低；后台取消标志仍保留（析构/重新开始时用）。

    addResetAction(MosaicPage::tr("把全部参数恢复为软件初始值。\n"
                                  "素材目录 / 输出目录 / 蒙板图路径会保留。"));
    requireImagesFor({runBtn_});
}

void MosaicPage::buildWorkArea()
{
    files_ = new ImageListPanel;
    setFilePanel(files_);

    auto *center = new QWidget;
    auto *box = new QVBoxLayout(center);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(8);

    canvas_ = new ImageCanvas;
    auto *pane = makeCanvasPane(MosaicPage::tr("预览"), canvas_);
    box->addWidget(pane, 1);

    // 马赛克图信息：两列表格，行数固定，避免生成前后高度跳动；右上角显示单位下拉（原版同款）。
    infoLabel_ = new QLabel;
    infoLabel_->setObjectName(QStringLiteral("Hint"));
    infoLabel_->setTextFormat(Qt::RichText);

    infoUnit_ = new QComboBox;
    infoUnit_->addItem(MosaicPage::tr("像素"), int(algo::LenUnit::Pixel));
    infoUnit_->addItem(MosaicPage::tr("英寸"), int(algo::LenUnit::Inch));
    infoUnit_->addItem(MosaicPage::tr("厘米"), int(algo::LenUnit::Cm));
    infoUnit_->addItem(MosaicPage::tr("块镶元"), int(algo::LenUnit::Tiles));
    infoUnit_->setAccessibleName(MosaicPage::tr("信息显示单位"));
    infoUnit_->setToolTip(MosaicPage::tr("信息区尺寸的显示单位"));
    ParamCard::hugContents(infoUnit_);

    {
        auto *infoRow = new QHBoxLayout;
        infoRow->setContentsMargins(0, 0, 0, 0);
        infoRow->setSpacing(6);
        infoRow->addWidget(infoLabel_, 1);
        infoRow->addWidget(infoUnit_, 0, Qt::AlignTop);
        box->addLayout(infoRow);
    }

    canvasBar_ = new CanvasInfoBar(MosaicPage::tr("在左侧选一张源图，并在「画布与镶元」里选择素材目录"));
    box->addWidget(canvasBar_);

    // 处理进度不再摆页头进度条：盖超分页同款 RunOverlay（转圈 + 百分比）在预览上。
    // 马赛克页不提供「停止」入口（本地纯 CPU 任务中断价值低，见 onRun 的接线注释），遮罩里的停止钮藏掉。
    runOverlay_ = new RunOverlay(canvas_);
    runOverlay_->setStopVisible(false);

    // 「网格」开关：镶元格子显示开关（复刻参考软件），默认开；尺寸与同行「1:1」一致（外框 20）。
    gridToggle_ = new QPushButton(MosaicPage::tr("网格"));
    // 不再 flat：同上，边框 + 底色
    gridToggle_->setProperty("compact", true);
    gridToggle_->setProperty("toggle", true);
    gridToggle_->setCheckable(true);
    gridToggle_->setChecked(showGrid_);
    gridToggle_->setFixedWidth(44);
    gridToggle_->setFixedHeight(20);
    gridToggle_->setCursor(Qt::PointingHandCursor);
    gridToggle_->setToolTip(MosaicPage::tr("叠加镶元布局框架；格子太密时抽稀显示"));
    gridToggle_->setAccessibleName(MosaicPage::tr("网格"));
    pane->addHeadWidget(gridToggle_);

    workArea()->addWidget(makeSplitter({files_, center}, {0, 1}, {kFileColumnWidth, 910},
                                       QStringLiteral("workspace")), 1);
}

void MosaicPage::wireSignals()
{
    // 跑批时冻结：进度条宿主 + 单张动作（生成 / 保存 / 参数重置）+ 左侧照片列表
    // 进度不再走页头条（超分同款遮罩），这里只登记按钮与列表的批量冻结。
    setBatchTargets(nullptr, {runBtn_, saveBtn_, resetAction()}, files_);

    connect(files_, &ImageListPanel::imageChanged, this, &MosaicPage::onImageChanged);
    connect(files_, &ImageListPanel::imagesChanged, this, &MosaicPage::onImagesChanged);



    connect(gridToggle_, &QPushButton::toggled, this, [this](bool on) {
        showGrid_ = on;
        refreshOverlay();
        if (on && !canvas_->image().isNull() && canvas_->overlayLines().isEmpty()) {
            canvasBar_->setInfo(MosaicPage::tr("%1   ·   镶元排得太密，预览上分辨不出布局框架，"
                                               "未叠加网格（把「镶元尺寸」调大即可看到）")
                                    .arg(QFileInfo(curPath_).fileName()));
        }
        if (!binder_.isLoading())
            binder_.save();   // 顺手记住这个开关（loadSettings 期间不要回写）
    });

    const auto onChange = [this] { applyParamsFromUi(); };
    for (QWidget *w : binder_.boundWidgets()) {
        if (auto *c = qobject_cast<QComboBox *>(w))
            connect(c, &QComboBox::currentIndexChanged, this, onChange);
        else if (auto *s = qobject_cast<QSpinBox *>(w))
            connect(s, &QSpinBox::valueChanged, this, onChange);
        else if (auto *d = qobject_cast<QDoubleSpinBox *>(w))
            connect(d, &QDoubleSpinBox::valueChanged, this, onChange);
        else if (auto *k = qobject_cast<QCheckBox *>(w))
            connect(k, &QCheckBox::toggled, this, onChange);
    }

    connect(paper_, &QComboBox::currentIndexChanged, this, &MosaicPage::onPaperChanged);
    connect(sizeUnit_, &QComboBox::currentIndexChanged, this, &MosaicPage::onPaperChanged);
    connect(sizeUnit_, &QComboBox::currentIndexChanged, this, &MosaicPage::onSizeUnitChanged);
    connect(borderColor_, &QComboBox::currentIndexChanged, this, &MosaicPage::onBorderColorChanged);
    connect(borderSwatch_, &QPushButton::clicked, this, &MosaicPage::pickBorderColor);
    connect(infoUnit_, &QComboBox::currentIndexChanged, this, &MosaicPage::updateInfo);
    connect(maskBtn_, &QPushButton::clicked, this, &MosaicPage::pickMask);
    connect(tileUnit_, &QComboBox::currentIndexChanged, this, [this] {
        syncEnabledState();
    });
    const auto numChanged = [this] { applyParamsFromUi(); };
    const QList<QComboBox *> numCombos{halfTile_, quarterTile_, dupLimit_,
                                       dupSpacing_, colorChange_};
    for (QComboBox *c : numCombos) {
        connect(c, &QComboBox::currentIndexChanged, this, numChanged);
        connect(c, &QComboBox::currentTextChanged, this, numChanged);
    }
    connect(dupLimit_, &QComboBox::currentIndexChanged, this, &MosaicPage::syncEnabledState);
    connect(borderColor_, &QComboBox::currentIndexChanged, this, &MosaicPage::syncEnabledState);
    connect(splitMosaic_, &QCheckBox::toggled, this, &MosaicPage::syncEnabledState);

    // 素材目录口径变了 → 强制重载素材库（扫描范围变了）。
    // ⚠️ 启动时 loadSettings→apply 会写 tileDirMode_，不判 isLoading 的话非默认档位会让页面一构造就扫盘。
    connect(tileDirMode_, &QComboBox::currentIndexChanged, this, [this] {
        if (binder_.isLoading())
            return;
        syncEnabledState();
        saveSettings();
        lib_.clear();
        libTileSize_ = QSize();
        startLibraryLoad();
    });
    connect(excludeDirBtn_, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(
            this, MosaicPage::tr("选择要排除的子目录（再次点击同一目录即取消排除）"),
            tileDir_.isEmpty() ? QDir::homePath() : tileDir_);
        if (d.isEmpty())
            return;
        const QString norm = QDir::fromNativeSeparators(QDir(d).absolutePath());
        QStringList cur;
        for (const QString &e : excludeDirs_)
            cur << QDir::fromNativeSeparators(QDir(e).absolutePath());
        const int at = cur.indexOf(norm, 0, Qt::CaseInsensitive);
        if (at >= 0)
            excludeDirs_.removeAt(at);
        else
            excludeDirs_ << norm;
        syncExcludeDirsButton();
        saveSettings();
        lib_.clear();
        libTileSize_ = QSize();
        startLibraryLoad();
    });

    connect(presetSaveBtn_, &QPushButton::clicked, this, &MosaicPage::savePreset);
    connect(presetDelBtn_, &QPushButton::clicked, this, &MosaicPage::deletePreset);
    // 「选中即生效」（「载入」按钮已取消）。
    // ⚠️ refreshPresets() 填充下拉时用 QSignalBlocker 挡着；选中占位项时 loadPreset() 静默返回。
    connect(preset_, &QComboBox::currentIndexChanged, this, &MosaicPage::loadPreset);
    connect(priority_, &QComboBox::currentIndexChanged, this, [this] {
        applyProcessPriority(algo::ProcPriority(priority_->currentData().toInt()));
    });
    connect(tileListLoad_, &QCheckBox::toggled, this, [this] {
        if (binder_.isLoading())
            return;
        saveSettings();
        lib_.clear();
        libTileSize_ = QSize();
        startLibraryLoad();
    });

    // 后缀 / 附加开关只影响保存不参与生成（「后缀」的 connect 收在 ui::OutputCard 里）。

    connect(tileDirBtn_, &QPushButton::clicked, this, &MosaicPage::pickTileFolder);
    connect(outCard_->dirButton(), &QPushButton::clicked, this, [this] {
        const QString dir = ui::pickDirectory(this, MosaicPage::tr("选择输出目录"), outputDir());
        if (!dir.isEmpty())
            setOutDir(dir);
    });

    connect(runBtn_, &QPushButton::clicked, this, &MosaicPage::onRun);
    connect(saveBtn_, &QPushButton::clicked, this, &MosaicPage::onSaveResult);

    libJob_.setOnFinished([this] { onLibraryLoaded(); });
    buildJob_.setOnFinished([this] { onBuildFinished(); });

    // 关着时 applyParamsFromUi / schedulePreview 照旧跑，只是防抖到期后不再 startBuild。
    connect(liveToggle_, &QCheckBox::toggled, this, [this](bool on) {
        livePreview_ = on;
        saveSettings();
        // 没有源图时勾上不触发：素材库扫描与预览都等选了图（onImageChanged 收尾）再起。
        if (on && !srcImage_.isNull()) {
            // 开「实时预览」= 明确要自动出图，素材库这时必须就位
            wakeLibrary();
            schedulePreview();
        }
    });

    setupParamDebounce(kPreviewDebounceMs);
    setupParamSaving();   // 落盘：统一 300ms 防抖 + 退出兜底（预览仍按 kPreviewDebounceMs 排队）
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        if (livePreview_)
            startBuild(/*full=*/false);
    });

    // 后台线程只能写原子量，进度靠这个定时器读回界面
    progressVal_ = QSharedPointer<std::atomic_int>::create(0);
    pollTimer_ = new QTimer(this);
    pollTimer_->setInterval(200);
    connect(pollTimer_, &QTimer::timeout, this, [this] {
        if (progressVal_)
            runOverlay_->setText(MosaicPage::tr("%1%").arg(progressVal_->load()));
    });
}



void MosaicPage::onImageChanged(const QString &path)
{
    curPath_ = path;
    srcImage_ = QImage();
    result_ = QImage();
    resultIsFull_ = false;
    syncEnabledState();

    if (path.isEmpty()) {
        canvas_->setImage({});
        canvas_->clearOverlayLines();
        canvasBar_->setInfo(QString());
        updateInfo();
        return;
    }

    canvas_->setImage({});
    canvas_->clearOverlayLines();
    canvasBar_->setInfo(MosaicPage::tr("正在读取 %1 …").arg(QFileInfo(path).fileName()));
    const QPointer<MosaicPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QImage img = algo::loadImageScaled(path, QSize(2400, 2400));
        // 投递给 qApp 而不是 self.data()：QPointer 判空之后对象仍可能刚好析构（R07 同类）
        QMetaObject::invokeMethod(qApp, [self, path, img] {
            if (!self || self->curPath_ != path)
                return;   // 期间用户已经点了别的图
            if (img.isNull()) {
                self->params_.sourceAspect = 0.0;
                self->canvasBar_->setInfo(MosaicPage::tr("无法读取该图片"));
                self->updateInfo();
                return;
            }
            self->srcImage_ = img;
            self->params_.sourceAspect = double(img.width()) / double(img.height());
            self->updateSourceView();
            self->updateInfo();
            self->wakeLibrary();
            self->schedulePreview();
        }, Qt::QueuedConnection);
    });
}

void MosaicPage::onImagesChanged()
{
    if (curPath_.isEmpty()) {
        const int count = files_->currentImages().size();
        canvasBar_->setInfo(count > 0
                                ? MosaicPage::tr("列表内 %1 张图片，点一张作为源图").arg(count)
                                : MosaicPage::tr("列表里还没有图片"));
    }
}

void MosaicPage::updateSourceView()
{
    if (!result_.isNull() || srcImage_.isNull())
        return;
    canvas_->setImage(srcImage_);
    refreshOverlay();
    canvasBar_->setInfo(MosaicPage::tr("%1   ·   源图 %2 × %3 px   ·   尚未生成")
                            .arg(QFileInfo(curPath_).fileName())
                            .arg(srcImage_.width())
                            .arg(srcImage_.height()));
}

void MosaicPage::refreshOverlay()
{
    const QImage shown = canvas_->image();
    if (shown.isNull() || srcImage_.isNull() || !showGrid_) {
        canvas_->clearOverlayLines();
        return;
    }

    const algo::MosaicParams &p = result_.isNull() ? params_ : builtParams_;
    const QSize out = p.outputSize();
    if (out.isEmpty()) {
        canvas_->clearOverlayLines();
        return;
    }

    const QImage mask = (p.sizeUnit == algo::LenUnit::MaskFile) ? maskImage_ : QImage();
    const QVector<QLineF> grid = algo::planGridLines(p, out, mask);
    if (grid.isEmpty()) {
        canvas_->clearOverlayLines();
        return;
    }

    const double sx = double(shown.width()) / out.width();
    const double sy = double(shown.height()) / out.height();
    QVector<QLineF> scaled;
    scaled.reserve(grid.size());
    for (const QLineF &l : grid)
        scaled << QLineF(l.x1() * sx, l.y1() * sy, l.x2() * sx, l.y2() * sy);
    canvas_->setOverlayLines(scaled, Theme::kMosaicGrid);
}


void MosaicPage::applyParamsFromUi()
{
    params_.paper = algo::MosaicPaper(paper_->currentData().toInt());
    params_.sizeUnit = algo::LenUnit(sizeUnit_->currentData().toInt());
    params_.sizeWidth = sizeW_->value();
    params_.sizeHeight = sizeH_->value();
    params_.resUnit = resolutionUnit();
    params_.resolution = resolutionValue();

    params_.tileUnit = algo::TileUnit(tileUnit_->currentData().toInt());
    params_.tileSize = tileSize_->value();
    params_.pattern = algo::patternAt(pattern_->currentData().toInt());
    params_.tileAspect = algo::TileAspect(tileAspect_->currentData().toInt());

    const auto numOr = [](int v, int fallback) { return v >= 0 ? v : fallback; };
    params_.halfTilePercent = numOr(numComboValue(halfTile_), params_.halfTilePercent);
    params_.quarterTilePercent = numOr(numComboValue(quarterTile_), params_.quarterTilePercent);
    params_.duplicateLimit = numOr(numComboValue(dupLimit_), params_.duplicateLimit);
    params_.duplicateSpacing = numOr(numComboValue(dupSpacing_), params_.duplicateSpacing);
    params_.colorChange = numOr(numComboValue(colorChange_), params_.colorChange);
    params_.colorPriority = algo::ColorChangePriority(colorPriority_->currentData().toInt());

    params_.vOriginal = vOriginal_->isChecked();
    params_.vMirror = vMirror_->isChecked();
    params_.vFlipVertically = vFlipV_->isChecked();
    params_.vRotate90 = vRot90_->isChecked();
    params_.vRotate180 = vRot180_->isChecked();
    params_.vRotate270 = vRot270_->isChecked();
    params_.integralTiles = vIntegral_->isChecked();

    params_.imageCompare = algo::ImageCompare(imageCompare_->currentData().toInt());
    params_.imageDetail = algo::ImageDetail(imageDetail_->currentData().toInt());
    params_.processing = algo::MosaicProcessing(processing_->currentData().toInt());
    params_.useAllImages = useAllImages_->isChecked();
    params_.tileOrder = algo::TileOrder(tileOrder_->currentData().toInt());
    params_.tileArea = algo::TilePriorityArea(tileArea_->currentData().toInt());
    params_.weightRed = wRed_->value();
    params_.weightGreen = wGreen_->value();
    params_.weightBlue = wBlue_->value();
    params_.mediumDetail = mediumDetail_->value();

    params_.borderColor = algo::BorderColor(borderColor_->currentData().toInt());
    params_.borderCustom = borderCustom_;
    params_.borderUnit = algo::LenUnit(borderUnit_->currentData().toInt());
    params_.borderSize = borderSize_->value();

    params_.fileFormat = algo::OutFileFormat(fileFormat_->currentData().toInt());
    params_.individualTiles = individualTiles_->isChecked();
    params_.splitMosaic = splitMosaic_->isChecked();
    params_.splitUnit = algo::SplitUnit(splitUnit_->currentData().toInt());
    params_.splitWidth = splitW_->value();
    params_.splitHeight = splitH_->value();
    params_.createMaskFile = createMaskFile_->isChecked();

    params_.tileDirMode = algo::TileDirMode(tileDirMode_->currentData().toInt());
    params_.excludeDirs = excludeDirs_;

    params_.threadCount = threadCount_->value();
    params_.memoryMaxMB = memoryMax_->value();
    params_.priority = algo::ProcPriority(priority_->currentData().toInt());
    params_.tileListLoad = tileListLoad_->isChecked();
    params_.tileListSave = tileListSave_->isChecked();

    params_.sourceAspect = srcImage_.isNull()
        ? 0.0
        : double(srcImage_.width()) / double(srcImage_.height());

    if (params_.sizeUnit == algo::LenUnit::MaskFile
        && algo::mosaicMaskNeedsAnalyze(maskAnalyzedFor_, params_.outputSize()))
        analyzeMaskStats();

    resultIsFull_ = false;
    // 没开实时预览时，画布上还是按旧参数生成的那一张 —— 说清楚，别让人以为「改了没反应」。
    if (!livePreview_ && !result_.isNull()) {
        canvasBar_->setInfo(MosaicPage::tr("%1   ·   参数已修改，画面上还是上一次的结果"
                                           "，点「生成马赛克」更新")
                                .arg(QFileInfo(curPath_).fileName()));
    }
    updateInfo();
    ensureLibrary();         // 只有镶元像素尺寸真的变了才会重新载库
    schedulePreview();
    syncEnabledState();

    if (result_.isNull())
        refreshOverlay();
}

// 行为门禁缝（tools/paramgate.cpp）：applyParamsFromUi 是马赛克页「控件→引擎参数」的真实
// 收集路径（预览/生成都走它）；探针页面一次性，ensureLibrary 在 !libWake_ 时早退，不会起异步载库。
algo::MosaicParams MosaicPage::collectParams()
{
    applyParamsFromUi();
    return params_;
}

void MosaicPage::syncEnabledState()
{
    // 蒙板模式（原版 Mosaic Size = Maskfile）：尺寸/分辨率/镶元尺寸/样式全被忽略（原版手册同此）。
    const bool maskMode =
        algo::LenUnit(sizeUnit_->currentData().toInt()) == algo::LenUnit::MaskFile;

    const auto paper = algo::MosaicPaper(paper_->currentData().toInt());
    const bool custom = paper == algo::MosaicPaper::Custom;

    // ⚠️「规格」与「单位」都**不能**禁用 —— 它们是切回非蒙板模式的两条出路（曾把「规格」写成
    paper_->setEnabled(true);
    sizeUnit_->setEnabled(true);
    sizeW_->setEnabled(!maskMode && custom);
    sizeH_->setEnabled(!maskMode && custom);
    resolution_->setEnabled(!maskMode);
    maskBtn_->setEnabled(maskMode);
    // 蒙板模式下「宽高 × 分辨率」公式不成立 —— 提示换口径，免得用户照无效公式调置灰的框。
    if (canvasHint_)
        canvasHint_->setText(maskMode
                                 ? MosaicPage::tr("成品尺寸 = 蒙板图尺寸（按源图比例裁剪）")
                                 : MosaicPage::tr("输出像素 = 宽高 × 分辨率"));
    tileUnit_->setEnabled(!maskMode);
    tileSize_->setEnabled(!maskMode);
    pattern_->setEnabled(!maskMode);
    tileAspect_->setEnabled(!maskMode);
    halfTile_->setEnabled(!maskMode);
    quarterTile_->setEnabled(!maskMode);

    const bool canReuse = numComboValue(dupLimit_) != 1;
    dupSpacing_->setEnabled(canReuse);
    dupSpacing_->setToolTip(canReuse ? dupSpacingTip() : dupSpacingDisabledTip());

    // 边框：原版没有「无边框」项，「尺寸 = 0」就是无边框；三项保持可用，否则先选色再给尺寸会卡住。

    const bool megaPixel =
        algo::LenUnit(sizeUnit_->currentData().toInt()) == algo::LenUnit::MegaPixel;
    const bool customPaper = (paper == algo::MosaicPaper::Custom);
    if (!maskMode) {
        sizeW_->setEnabled(megaPixel || customPaper);
        sizeH_->setEnabled(!megaPixel && customPaper);
    }

    // 分割马赛克的宽高只在勾了「分割马赛克图」时可填
    const bool split = splitMosaic_->isChecked();
    splitUnit_->setEnabled(split);
    splitW_->setEnabled(split);
    splitH_->setEnabled(split);

    // 排除目录只在「素材目录模式 = 排除指定」时有用
    const bool excl = algo::TileDirMode(tileDirMode_->currentData().toInt())
                      == algo::TileDirMode::Exclude;
    excludeDirBtn_->setEnabled(excl);

    if (!building_ && !libLoading_)
        saveBtn_->setEnabled(!result_.isNull() && !srcImage_.isNull());
}

void MosaicPage::onSizeUnitChanged()
{
    syncEnabledState();
    // 读设置期间会被逐个控件赋值触发，这时绝不能弹模态框（启动就卡住）
    if (binder_.isLoading())
        return;
    if (algo::LenUnit(sizeUnit_->currentData().toInt()) == algo::LenUnit::MaskFile
        && params_.maskPath.isEmpty())
        pickMask();
}

void MosaicPage::pickMask()
{
    const QString start = params_.maskPath.isEmpty() ? outCard_->pickedDir() : params_.maskPath;
    const QString f = QFileDialog::getOpenFileName(this, MosaicPage::tr("选择蒙板图"), start,
                                                   MosaicPage::tr("图片 (*.jpg *.jpeg *.png *.bmp)"));
    if (f.isEmpty())
        return;
    params_.maskPath = f;
    loadMask();
    applyParamsFromUi();
}

// 读蒙板图并算出：原始尺寸 / 色块数 / 最大色块 —— 三者都要在生成前就交给参数
void MosaicPage::loadMask()
{
    params_.maskSize = QSize();
    params_.maskRegions = 0;
    params_.maskMaxRegion = QSize();
    maskAnalyzedFor_ = QSize();

    if (params_.maskPath.isEmpty()) {
        maskImage_ = QImage();
        maskLoaded_.clear();
        syncMaskButton();
        return;
    }
    if (algo::mosaicMaskNeedsReload(maskLoaded_, params_.maskPath)) {
        maskImage_ = algo::loadImage(params_.maskPath);
        maskLoaded_ = params_.maskPath;
    }
    if (maskImage_.isNull()) {
        syncMaskButton();   // 读不出来也别停在旧文件名上
        return;
    }

    params_.maskSize = maskImage_.size();
    analyzeMaskStats();
    syncMaskButton();
}

// 蒙板按钮的文案与提示：没选（或读不出来）时是提示语，选上了就显示文件名 + 尺寸/色块数。
// 组装收在 algo::mosaicMaskButtonView（纯函数，门禁 mosaicmaskgate），提示语由 maskButtonTip() 注入。
void MosaicPage::syncMaskButton()
{
    if (!maskBtn_)
        return;
    const algo::MosaicMaskButtonView v = algo::mosaicMaskButtonView(
        params_.maskPath, !maskImage_.isNull(), params_.maskSize, params_.maskRegions,
        maskButtonTip());
    maskBtn_->setText(v.text);
    maskBtn_->setToolTip(v.tooltip);
}

// 蒙板分割只跟「画布尺寸」有关（画布尺寸又取决于源图宽高比，换了源图就得重跑），且是
// O(画布像素) 的，不能挂在每次参数改动上 —— 用 maskAnalyzedFor_ 记住口径，变了才重算。
void MosaicPage::analyzeMaskStats()
{
    params_.maskRegions = 0;
    params_.maskMaxRegion = QSize();
    maskAnalyzedFor_ = QSize();
    if (maskImage_.isNull() || params_.sizeUnit != algo::LenUnit::MaskFile)
        return;
    const QSize out = params_.outputSize();
    if (out.isEmpty())
        return;

    const algo::MosaicMaskStats stats = algo::mosaicMaskStats(maskImage_, out);
    params_.maskRegions = stats.regions;
    params_.maskMaxRegion = stats.maxRegion;
    maskAnalyzedFor_ = out;
}

void MosaicPage::onBorderColorChanged()
{
    syncBorderSwatch();

    if (algo::BorderColor(borderColor_->currentData().toInt()) != algo::BorderColor::Custom)
        return;
    // 读设置 / 载预设时被逐个控件赋值触发：绝不能弹模态框；自定义色已从 ini 恢复，直接用。
    if (binder_.isLoading())
        return;
    const QColor c = ColorPickerDialog::getColor(borderCustom_, this, MosaicPage::tr("选择边框颜色"));
    if (c.isValid()) {
        borderCustom_ = c;
    } else {
        // 取消：退回「黑色」，避免停在一个没有实际颜色的项上
        const int idx = borderColor_->findData(int(algo::BorderColor::Black));
        if (idx >= 0) {
            QSignalBlocker b(borderColor_);
            borderColor_->setCurrentIndex(idx);
        }
    }
    syncBorderSwatch();
    applyParamsFromUi();
    updateInfo();
    schedulePreview();
}

// 当前界面上「实际会画出来」的边框色：预设色取枚举自带的，自定义取取色器选的那个。⚠️ 不能直接
QColor MosaicPage::borderColorFromUi() const
{
    if (!borderColor_)
        return borderCustom_;
    const auto kind = algo::BorderColor(borderColor_->currentData().toInt());
    return kind == algo::BorderColor::Custom ? borderCustom_ : algo::borderColorValue(kind);
}

// 「边框颜色」右边的实时色块：14×14 图标 + 淡描边（做法照抄 HwSimPage::syncInkSwatch）。
// 纯图标按钮，**绝不能 setText**：setFixedSize(24,24) 会把文字裁成一条缝。
void MosaicPage::syncBorderSwatch()
{
    if (!borderSwatch_)
        return;
    const QColor c = borderColorFromUi();

    // 带 devicePixelRatio 出图：否则 1.5× 屏上 14×14 被拉成 21×21，描边糊成两条灰线。
    constexpr int kSide = 14;
    const qreal dpr = borderSwatch_->devicePixelRatioF();
    QPixmap pm(qRound(kSide * dpr), qRound(kSide * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(c);
    QPainter p(&pm);
    p.setPen(QColor(0, 0, 0, 70));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(0.5, 0.5, kSide - 1.0, kSide - 1.0));
    p.end();

    borderSwatch_->setIcon(QIcon(pm));
    borderSwatch_->setIconSize(QSize(kSide, kSide));
    borderSwatch_->setToolTip(MosaicPage::tr("当前边框颜色 %1；点击打开取色器")
                                  .arg(c.name().toUpper()));
}

void MosaicPage::pickBorderColor()
{
    const QColor c = ColorPickerDialog::getColor(borderColorFromUi(), this, MosaicPage::tr("选择边框颜色"));
    if (!c.isValid())
        return;
    borderCustom_ = c;
    // 切到「自定义」——色块显示的和下拉说的是同一件事。
    // ⚠️ 必须屏蔽信号：currentIndexChanged 会走 onBorderColorChanged()，那里会**再弹一次**取色器。
    const int idx = borderColor_->findData(int(algo::BorderColor::Custom));
    if (idx >= 0) {
        QSignalBlocker b(borderColor_);
        borderColor_->setCurrentIndex(idx);
    }
    syncBorderSwatch();
    applyParamsFromUi();
    updateInfo();
    schedulePreview();
}

void MosaicPage::onPaperChanged()
{
    const auto paper = algo::MosaicPaper(paper_->currentData().toInt());
    const algo::PaperPreset pre = algo::paperPreset(paper);
    if (pre.keepUser) {   // 自定义：单位与宽高都交给用户
        syncEnabledState();
        return;
    }
    QSignalBlocker b0(sizeUnit_);
    QSignalBlocker b1(sizeW_);
    QSignalBlocker b2(sizeH_);
    // 预设自带单位 —— 选一项就同时把「尺寸单位」也定下来（原版就是这么存的）
    const int unitIdx = sizeUnit_->findData(int(pre.unit));
    if (unitIdx >= 0)
        sizeUnit_->setCurrentIndex(unitIdx);

    const auto u = pre.unit;
    const bool pixelLike = (u == algo::LenUnit::Pixel || u == algo::LenUnit::Tiles);
    sizeW_->setDecimals(pixelLike ? 0 : (u == algo::LenUnit::MegaPixel ? 1 : 2));
    sizeH_->setDecimals(sizeW_->decimals());
    sizeW_->setValue(pre.width);
    sizeH_->setValue(pre.height);
    syncEnabledState();
    applyParamsFromUi();
}

algo::MosaicParams MosaicPage::previewParams() const
{
    algo::MosaicParams p = params_;
    const QSize out = p.outputSize();
    const int edge = qMax(out.width(), out.height());
    if (edge > kPreviewMaxEdge) {
        const double k = double(kPreviewMaxEdge) / double(edge);
        if (p.sizeUnit == algo::LenUnit::MegaPixel) {
            p.sizeWidth = qMax(0.01, p.sizeWidth * k * k);
            p.sizeHeight = qMax(0.01, p.sizeHeight * k * k);
        } else {
            p.sizeWidth = qMax(0.01, p.sizeWidth * k);
            p.sizeHeight = qMax(0.01, p.sizeHeight * k);
        }
        // 蒙板模式的画布尺寸来自蒙板本身，得把蒙板尺寸一起缩 —— 否则预览还是全尺寸
        if (p.sizeUnit == algo::LenUnit::MaskFile && !p.maskSize.isEmpty()) {
            p.maskSize.setWidth(qMax(16, int(std::lround(p.maskSize.width() * k))));
            p.maskSize.setHeight(qMax(16, int(std::lround(p.maskSize.height() * k))));
        }
    }
    return p;
}

void MosaicPage::schedulePreview()
{
    if (binder_.isLoading())
        return;   // 读设置期间不要触发计算（控件还在逐个赋值）
    touchParams();
}

// 「分辨率」档位下拉可自定义输入：停在占位/空输入时回退 params_ 上次生效值；上限 4800 按旧量程夹住。
int MosaicPage::resolutionValue() const
{
    const int v = numComboValue(resolution_);
    return v >= 0 ? qBound(36, v, 4800) : params_.resolution;
}

// 单位由「档位属于哪一组」决定。⚠️ 档位文字里没有单位（只有数字）→ 不能靠扫文本，
// 一律看档位自带的单位（Qt::UserRole + 1）；停在占位/手输时沿用 resUnitSel_（最后选中的组）。
algo::ResUnit MosaicPage::resolutionUnit() const
{
    if (!resolution_)
        return resUnitSel_;
    const int i = resolution_->currentIndex();
    if (i >= 0) {
        const QVariant u = resolution_->itemData(i, Qt::UserRole + 1);
        if (u.isValid())
            return algo::ResUnit(u.toInt());
    }
    return resUnitSel_;
}

void MosaicPage::refreshResUnit()
{
    ui::setUnitSuffix(resUnitLabel_, algo::resUnitName(resolutionUnit()));
}

// 信息面板显示单位（像素/英寸/厘米/块镶元）的控件取值收在这里；格式化在 algo::mosaicFmtLen（门禁 mosaicinfogate）。
algo::LenUnit MosaicPage::infoUnitValue() const
{
    return infoUnit_ ? algo::LenUnit(infoUnit_->currentData().toInt())
                     : algo::LenUnit::Pixel;
}

QString MosaicPage::fmtLen(int px) const
{
    return algo::mosaicFmtLen(px, infoUnitValue(), resolutionValue(),
                              params_.tilePixelSize().width());
}

void MosaicPage::updateInfo()
{
    const algo::MosaicInfo info = algo::mosaicInfo(params_, lib_ ? lib_->count() : 0);

    // 页面侧状态收成一个纯值结构，格式化全在 algo::mosaicInfoHtml（纯函数，门禁 mosaicinfogate）。
    algo::MosaicInfoView view;
    view.srcImageSize = srcImage_.size();
    view.infoUnit = infoUnitValue();
    view.dpi = resolutionValue();
    view.tilePixelWidth = params_.tilePixelSize().width();
    view.hasLibrary = lib_ && lib_->count() > 0;
    view.skippedCount = lib_ ? lib_->skipped().size() : 0;
    view.warnColorHex = QString::fromLatin1(Theme::kWarning);
    if (lib_)
        algo::mosaicOrientationCounts(lib_->tiles(), &view.landCount, &view.portCount);

    infoLabel_->setText(algo::mosaicInfoHtml(info, params_, view));
}


void MosaicPage::pickTileFolder()
{
    const QString start = tileDir_.isEmpty() ? QDir::homePath() : tileDir_;
    const QString dir = QFileDialog::getExistingDirectory(
        this, MosaicPage::tr("选择素材照片目录"), start);
    if (!dir.isEmpty())
        setTileFolder(dir);
}

void MosaicPage::setTileFolder(const QString &dir)
{
    tileDir_ = dir;
    ui::syncDirButton(tileDirBtn_, dir, MosaicPage::tr("镶元图片文件夹"),
                      MosaicPage::tr("选择镶元图片文件夹"));
    saveSettings();

    lib_.clear();
    libTileSize_ = QSize();
    updateInfo();
    libWake_ = true;
    startLibraryLoad();
}

void MosaicPage::ensureLibrary()
{
    if (tileDir_.isEmpty())
        return;
    if (!libWake_)
        return;
    const QSize need = params_.tilePixelSizeLimit();
    if (lib_ && lib_->count() > 0 && libTileSize_ == need
        && lib_->folder() == QDir(tileDir_).absolutePath())
        return;
    startLibraryLoad();
}

void MosaicPage::wakeLibrary()
{
    libWake_ = true;
    ensureLibrary();
}

void MosaicPage::startLibraryLoad()
{
    if (tileDir_.isEmpty())
        return;
    // 同一时刻只跑一个载库任务，后来的请求排队（见头文件里 libLoading_ 的说明）
    if (libLoading_) {
        libReloadPending_ = true;
        return;
    }
    libLoading_ = true;

    // 「进程数」= 原版的并行执行设置：0 表示按核心数跑。
    //    改它的 maxThreadCount 等于永久改写别处的并发度。池的生命周期由 lambda 捕获的
    const int threads = params_.threadCount;
    auto decodePool = QSharedPointer<QThreadPool>::create();
    decodePool->setMaxThreadCount(threads > 0 ? qMax(1, threads) : QThread::idealThreadCount());

    const QString dir = tileDir_;
    const QSize need = params_.tilePixelSizeLimit();
    const algo::TileDirMode mode = params_.tileDirMode;
    const QStringList excl = params_.excludeDirs;

    // 「载入镶元列表」：只保留列表里记录过的素材。清单在 UI 线程读好再带进后台任务。
    // ⚠️ 文件名与 writeTileList() 的**写**端必须同源（都走 algo::mosaicTileListName）。
    QStringList keep;
    if (params_.tileListLoad) {
        QFile f(dir + QLatin1Char('/') + algo::mosaicTileListName());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream ts(&f);
            ts.setEncoding(QStringConverter::Utf8);
            while (!ts.atEnd()) {
                const QString line = ts.readLine().trimmed();
                if (!line.isEmpty() && !line.startsWith(QLatin1Char('#')))
                    keep << line;
            }
        }
    }

    setBusy(true);
    // 载库进度是**可知**的：loadFromFolder 每 100ms 回报一次「已解码 / 总数」，pollTimer 读回遮罩百分比。
    const auto pv = progressVal_;
    pv->store(0);
    canvasBar_->setInfo(MosaicPage::tr("正在载入素材库「%1」…")
                            .arg(QFileInfo(tileDir_).fileName()));

    const int tileLimit = libraryTileLimit(need);
    using CancelFlag = ui::BackgroundJob<QSharedPointer<algo::MosaicLibrary>>::CancelFlag;
    libJob_.startCancellable([dir, need, keep, mode, excl, tileLimit, pv, decodePool](const CancelFlag &flag) {
        try {
            auto lib = QSharedPointer<algo::MosaicLibrary>::create();
            lib->loadFromFolder(dir, need, tileLimit,
                                [pv](int done, int total) {
                                    pv->store(total > 0 ? done * 100 / total : 0);
                                    return true;
                                },
                                [flag] { return flag->load(); }, mode, excl, decodePool.data());
            if (!keep.isEmpty())
                lib->filterByPaths(keep);
            return lib;
        } catch (...) {
            return QSharedPointer<algo::MosaicLibrary>();
        }
    });
}

void MosaicPage::onLibraryLoaded()
{
    libLoading_ = false;
    const QSharedPointer<algo::MosaicLibrary> lib =
        libJob_.resultCount() > 0 ? libJob_.result() : QSharedPointer<algo::MosaicLibrary>();
    const bool cancelled = libJob_.cancelled();

    if (!cancelled) {
        if (lib && lib->count() > 0) {
            lib_ = lib;
            libTileSize_ = params_.tilePixelSizeLimit();
        } else {
            lib_.clear();
            libTileSize_ = QSize();
            QMessageBox::warning(this, MosaicPage::tr("素材库"),
                                 MosaicPage::tr("「%1」里没有找到可用的图片。")
                                     .arg(QFileInfo(tileDir_).fileName()));
            tileDir_.clear();
            ui::syncDirButton(tileDirBtn_, QString(), MosaicPage::tr("镶元图片文件夹"),
                              MosaicPage::tr("选择镶元图片文件夹"));
            saveSettings();
        }
    }

    setBusy(false);
    updateInfo();

    if (libReloadPending_) {
        libReloadPending_ = false;
        startLibraryLoad();
        return;
    }
    // 载库是被「点生成」催起来的 → 库一好就把那一次补跑掉，不用用户再点一遍
    if (buildAfterLib_) {
        buildAfterLib_ = false;
        if (!cancelled && lib_ && lib_->count() > 0) {
            startBuild(/*full=*/true);
            return;
        }
        saveAfterBuild_ = false;
    }
    if (!cancelled && lib_ && lib_->count() > 0) {
        // 载库期间「正在载入素材库…」那句话不能留在信息行上（用户会以为还在跑）
        if (srcImage_.isNull()) {
            canvasBar_->setInfo(MosaicPage::tr("素材库已载入（%1 张）· 在左侧选一张源图")
                                    .arg(lib_->count()));
        } else if (result_.isNull()) {
            canvasBar_->setInfo(MosaicPage::tr("%1   ·   源图 %2 × %3 px   ·   尚未生成")
                                    .arg(QFileInfo(curPath_).fileName())
                                    .arg(srcImage_.width())
                                    .arg(srcImage_.height()));
        }
        schedulePreview();
    }
}


void MosaicPage::startBuild(bool full)
{
    if (srcImage_.isNull() || !lib_ || lib_->count() == 0) {
        updateInfo();
        return;
    }
    // 全尺寸任务在跑时不再打断它；预览任务可以让位给新的预览
    if (building_) {
        if (fullBuild_ || !full)
            return;
        buildJob_.requestCancel();
    }

    // 全尺寸生成前先按「内存上限」拦一道（原版同名参数就是干这个的）
    if (full) {
        const QSize out = params_.outputSize();
        const double needMB = double(out.width()) * out.height() * 4.0 / (1024.0 * 1024.0);
        if (needMB > params_.memoryMaxMB) {
            QMessageBox::warning(this, MosaicPage::tr("生成马赛克"),
                                 MosaicPage::tr("成品位图约需 %1 MB，超过「性能与高级」里的"
                                                "内存上限 %2 MB。\n"
                                                "请降低分辨率或画布尺寸，或调高内存上限。")
                                     .arg(needMB, 0, 'f', 0)
                                     .arg(params_.memoryMaxMB));
            return;
        }
    }

    // 排不下时（只有 1 行或 1 列）成品与源图几乎一模一样 —— 先问一句。典型成因：镶元尺寸
    if (full) {
        const algo::MosaicInfo info = algo::mosaicInfo(params_, lib_->count());
        if (info.cols <= 1 || info.rows <= 1) {
            // ⚠️ fmtLen() 自带单位（像素/英寸/厘米/块）—— 后面不要再补「像素」，否则会重复。
            const QString tile = QStringLiteral("%1 × %2").arg(fmtLen(info.tileSize.width()),
                                                               fmtLen(info.tileSize.height()));
            const QString canvas = QStringLiteral("%1 × %2").arg(fmtLen(info.outputSize.width()),
                                                                 fmtLen(info.outputSize.height()));
            QString why;
            if (info.cols <= 1 && info.rows <= 1) {
                why = MosaicPage::tr("单块镶元 %1 已经不小于整张画布 %2 —— 「镶元尺寸」比画布还大。")
                          .arg(tile, canvas);
            } else {
                why = MosaicPage::tr("单块镶元 %1，画布 %2 —— 只排得下 %3 列 × %4 行。")
                          .arg(tile, canvas)
                          .arg(info.cols)
                          .arg(info.rows);
            }
            const auto answer = QMessageBox::question(
                this, MosaicPage::tr("生成马赛克"),
                MosaicPage::tr("当前参数只会排出 %1 × %2 = %3 块镶元，成品和源图几乎一模一样"
                               "（看起来像「没生成」）。\n\n%4\n\n"
                               "建议：把「画布与镶元 → 镶元尺寸」的单位改成「块镶元 x 行」，"
                               "或把数值调小。\n\n仍要生成吗？")
                    .arg(info.cols)
                    .arg(info.rows)
                    .arg(info.totalCells)
                    .arg(why),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes) {
                saveAfterBuild_ = false;
                updateInfo();
                return;
            }
        }
    }

    const auto pv = progressVal_;
    pv->store(0);

    const QImage src = srcImage_;
    const algo::MosaicParams p = full ? params_ : previewParams();
    buildParams_ = p;   // 跑完（成功）后提交给 builtParams_，供「布局框架」换算
    const QSharedPointer<algo::MosaicLibrary> lib = lib_;
    // 蒙板模式：把蒙板图一起带进后台线程（QImage 隐式共享，只读无竞争）
    const QImage maskImg = (p.sizeUnit == algo::LenUnit::MaskFile) ? maskImage_ : QImage();

    building_ = true;
    fullBuild_ = full;
    timer_.start();
    setBusy(true);

    // 后台线程只写原子进度，界面靠 pollTimer_ 读回来
    using CancelFlag = ui::BackgroundJob<algo::MosaicResult>::CancelFlag;
    buildJob_.startCancellable([src, p, lib, pv, maskImg](const CancelFlag &flag) {
        auto onProgress = [pv](int done, int total) {
            pv->store(total > 0 ? done * 100 / total : 0);
            return true;
        };
        try {
            return algo::buildMosaic(src, *lib, p, onProgress, [flag] { return flag->load(); },
                                     maskImg);
        } catch (const std::exception &e) {
            algo::MosaicResult r;
            r.error = QString::fromUtf8(e.what());
            return r;
        } catch (...) {
            algo::MosaicResult r;
            r.error = MosaicPage::tr("生成过程发生异常");
            return r;
        }
    });
}

void MosaicPage::onBuildFinished()
{
    const bool wasFull = fullBuild_;
    building_ = false;
    fullBuild_ = false;

    // QtConcurrent::run 的 future 不可取消，正常都会带一个结果回来；
    // 只有线程池已在关闭（退出程序时）才可能一个结果都没有。
    algo::MosaicResult res;
    if (buildJob_.resultCount() > 0)
        res = buildJob_.result();
    const qint64 ms = timer_.elapsed();
    const bool cancelled = buildJob_.cancelled();

    if (cancelled) {
        canvasBar_->setInfo(MosaicPage::tr("已停止生成"));
    } else if (!res.image.isNull()) {
        result_ = res.image;
        resultIsFull_ = wasFull;
        builtParams_ = buildParams_;
        placements_ = res.placements;
        canvas_->setImage(result_);
        refreshOverlay();
        const int used = res.usedTiles;
        const int total = lib_ ? lib_->count() : 0;
        canvasBar_->setInfo(MosaicPage::tr("%1   ·   %2 %3 × %4 px   ·   %5 块   ·   "
                                           "用到素材 %6 / %7 张   ·   %8 ms")
                                .arg(QFileInfo(curPath_).fileName())
                                .arg(wasFull ? MosaicPage::tr("马赛克") : MosaicPage::tr("预览"))
                                .arg(result_.width())
                                .arg(result_.height())
                                .arg(res.cells)
                                .arg(used)
                                .arg(total)
                                .arg(ms));
    } else if (!res.error.isEmpty()) {
        canvasBar_->setInfo(MosaicPage::tr("生成失败：%1").arg(res.error));
    }

    setBusy(false);
    updateInfo();

    if (saveAfterBuild_ && !cancelled && !res.image.isNull()) {
        saveAfterBuild_ = false;
        onSaveResult();
        return;
    }
    saveAfterBuild_ = false;
}

bool MosaicPage::buildAfterLibraryLoad(bool thenSave)
{
    if (tileDir_.isEmpty())
        return false;
    buildAfterLib_ = true;
    saveAfterBuild_ = thenSave;
    wakeLibrary();
    return true;
}

void MosaicPage::onRun()
{
    if (srcImage_.isNull()) {
        QMessageBox::information(this, MosaicPage::tr("生成马赛克"),
                                 MosaicPage::tr("请先在左侧照片列表里选一张源图。"));
        return;
    }
    if (!lib_ || lib_->count() == 0) {
        if (buildAfterLibraryLoad(/*thenSave=*/false)) {
            canvasBar_->setInfo(MosaicPage::tr("正在载入素材库，完成后自动开始生成…"));
            return;
        }
        QMessageBox::information(this, MosaicPage::tr("生成马赛克"),
                                 MosaicPage::tr("请先在「画布与镶元」里选择素材照片目录。"));
        return;
    }
    if (building_ && fullBuild_)
        return;
    saveAfterBuild_ = false;
    startBuild(/*full=*/true);
}


void MosaicPage::onSaveResult()
{
    if (srcImage_.isNull())
        return;
    if (!resultIsFull_ || result_.isNull()) {
        if (building_ && fullBuild_) {
            saveAfterBuild_ = true;   // 全尺寸正在跑，跑完接着存，别再起一个
            return;
        }
        if (srcImage_.isNull()) {
            QMessageBox::information(this, MosaicPage::tr("保存结果"),
                                     MosaicPage::tr("请先选好源图。"));
            return;
        }
        if (!lib_ || lib_->count() == 0) {
            if (buildAfterLibraryLoad(/*thenSave=*/true)) {
                canvasBar_->setInfo(MosaicPage::tr("正在载入素材库，完成后自动全尺寸生成并保存…"));
                return;
            }
            QMessageBox::information(this, MosaicPage::tr("保存结果"),
                                     MosaicPage::tr("请先选好源图与素材目录。"));
            return;
        }
        saveAfterBuild_ = true;
        startBuild(/*full=*/true);
        return;
    }
    doSave();
}

void MosaicPage::setBusy(bool busy)
{
    setBatchRunning(busy);
    if (busy) {
        runOverlay_->begin();   // 百分比由 pollTimer_ 从 progressVal_ 读回后喂给遮罩
        pollTimer_->start();
    } else {
        runOverlay_->end();
        pollTimer_->stop();
    }
    saveBtn_->setEnabled(!busy && !result_.isNull() && !srcImage_.isNull());
}


int MosaicPage::outMode() const
{
    return outCard_ ? outCard_->modeIndex() : 0;
}

// 目录按钮的可用性/文字、卡片底部示例行，统一由 ui::OutputCard::refresh() 管；这里只喂目录基准：
// 非「指定路径」档取源图所在目录，没有源图就用列表当前目录 —— 口径同批量压缩页。
QString MosaicPage::outputDir() const
{
    const QString base = curPath_.isEmpty() ? files_->currentFolder() : curPath_;
    return outCard_->outputDir(base);
}

QString MosaicPage::outputPath() const
{
    const QString stem = curPath_.isEmpty()
        ? QStringLiteral("mosaic")
        : QFileInfo(curPath_).completeBaseName();
    const QString rawSuffix = outCard_->suffixEdit()->text();
    const QString suf = rawSuffix.isEmpty() ? MosaicPage::tr("_马赛克") : rawSuffix;
    const auto fmt = algo::OutFileFormat(fileFormat_->currentData().toInt());
    // 命名与「同名不覆盖」策略收在 algo::mosaicOutputPath（纯函数，门禁 mosaicnamegate）。
    return algo::mosaicOutputPath(outputDir(), stem, suf, algo::outFormatSuffix(fmt),
                                params_.fileNameMode == algo::FileNameMode::New,
                                [](const QString &p) { return QFileInfo::exists(p); });
}

void MosaicPage::syncExcludeDirsButton()
{
    if (!excludeDirBtn_)
        return;
    excludeDirBtn_->setText(excludeDirs_.isEmpty()
                                ? MosaicPage::tr("排除目录…")
                                : MosaicPage::tr("排除目录（%1）").arg(excludeDirs_.size()));
    excludeDirBtn_->setToolTip(excludeDirs_.isEmpty()
                                   ? MosaicPage::tr("要跳过的子目录；仅「排除指定」模式生效")
                                   : excludeDirs_.join(QLatin1Char('\n')));
}

void MosaicPage::setOutDir(const QString &dir)
{
    outCard_->setPickedDir(dir);
    saveSettings();
}

bool MosaicPage::doSave()
{
    const auto fmt = algo::OutFileFormat(fileFormat_->currentData().toInt());
    if (!algo::canSaveSuffix(algo::outFormatSuffix(fmt))) {
        QMessageBox::warning(this, MosaicPage::tr("保存失败"),
                             MosaicPage::tr("本机没有能写出 %1 的图像插件。\n"
                                            "请把「文件格式」改成 JPEG / PNG / BMP。")
                                 .arg(algo::outFormatName(fmt)));
        return false;
    }

    const QString path = outputPath();
    const QString dir = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(dir)) {
        QMessageBox::warning(this, MosaicPage::tr("保存失败"),
                             MosaicPage::tr("无法创建输出目录：%1").arg(dir));
        return false;
    }
    if (!algo::saveImage(result_, path, algo::outFormatQuality(fmt))) {
        QMessageBox::warning(this, MosaicPage::tr("保存失败"),
                             MosaicPage::tr("无法写入：%1").arg(path));
        return false;
    }
    lastSavedPath_ = path;

    QStringList extras;
    if (params_.individualTiles) {
        const QString s = saveIndividualTiles(dir);
        if (!s.isEmpty())
            extras << s;
    }
    if (params_.splitMosaic) {
        const QString s = saveSplitPieces(dir);
        if (!s.isEmpty())
            extras << s;
    }
    if (params_.createMaskFile) {
        const QString s = saveMaskFile(dir);
        if (!s.isEmpty())
            extras << s;
    }
    if (params_.tileListSave)
        writeTileList();

    files_->setStatusColor(curPath_, QColor(Theme::kSuccess));
    QString info = MosaicPage::tr("已保存 %1（%2 × %3 px，%4）")
                       .arg(QFileInfo(path).fileName())
                       .arg(result_.width())
                       .arg(result_.height())
                       .arg(util::humanSize(QFileInfo(path).size()));
    if (!extras.isEmpty())
        info += MosaicPage::tr("   ·   另加 ") + extras.join(MosaicPage::tr("、"));
    canvasBar_->setInfo(info);

    // 结束动作（原版 Advanced.Options.FinalAction）
    if (params_.finalAction != algo::FinalAction::Nothing) {
        bool open = params_.finalAction == algo::FinalAction::OpenFolder;
        if (params_.finalAction == algo::FinalAction::Ask) {
            open = QMessageBox::question(this, MosaicPage::tr("马赛克完成"),
                                         MosaicPage::tr("完成！要打开目标文件夹吗？"))
                   == QMessageBox::Yes;
        }
        if (open)
            QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    }
    return true;
}

// 把成品按行列切成多张小图（原版 Split Mosaic：保存前询问分割参数）
QString MosaicPage::saveSplitPieces(const QString &dir)
{
    // 行列推导收在 algo::mosaicSplitGrid（门禁 mosaicnamegate）：像素/镶元数/行列数三口径 + 钳位 [1,200]。
    int n = 0;
    int m = 0;
    if (!algo::mosaicSplitGrid(result_.size(), algo::SplitUnit(splitUnit_->currentData().toInt()),
                             splitW_->value(), splitH_->value(), params_.tilePixelSize(),
                             &n, &m)) {
        bool ok = true;
        n = QInputDialog::getInt(this, MosaicPage::tr("分割马赛克图"),
                                 MosaicPage::tr("切成几列？"), 2, 1, 40, 1, &ok);
        if (!ok)
            return QString();
        m = QInputDialog::getInt(this, MosaicPage::tr("分割马赛克图"),
                                 MosaicPage::tr("切成几行？"), 2, 1, 40, 1, &ok);
        if (!ok)
            return QString();
        n = qBound(1, n, 200);
        m = qBound(1, m, 200);
    }

    const auto fmt = algo::OutFileFormat(fileFormat_->currentData().toInt());
    const QString sfx = algo::outFormatSuffix(fmt);
    const int quality = algo::outFormatQuality(fmt);
    const QString base = QFileInfo(lastSavedPath_).completeBaseName();
    for (int r = 0; r < m; ++r) {
        const int y0 = r * result_.height() / m;
        const int y1 = (r + 1) * result_.height() / m;
        for (int c = 0; c < n; ++c) {
            const int x0 = c * result_.width() / n;
            const int x1 = (c + 1) * result_.width() / n;
            const QRect part(x0, y0, qMax(1, x1 - x0), qMax(1, y1 - y0));
            const QString p = algo::mosaicSplitPieceName(dir, base, r + 1, c + 1, sfx);
            algo::saveImage(result_.copy(part), p, quality);
        }
    }
    return MosaicPage::tr("分割 %1×%2").arg(n).arg(m);
}

QString MosaicPage::saveIndividualTiles(const QString &dir)
{
    if (!lib_ || placements_.isEmpty())
        return QString();
    const QString sub = dir + QLatin1Char('/') + algo::mosaicTilesSubdirName();
    if (!QDir().mkpath(sub))
        return QString();
    QSet<int> used;
    for (const algo::MosaicPlacement &pl : placements_)
        if (pl.tile >= 0)
            used.insert(pl.tile);
    int n = 0;
    for (int t : used) {
        const QString src = lib_->tiles()[t].path;
        if (QFile::copy(src, sub + QLatin1Char('/') + QFileInfo(src).fileName()))
            ++n;
    }
    return MosaicPage::tr("独立镶元 %1 张").arg(n);
}

QString MosaicPage::saveMaskFile(const QString &dir)
{
    const QImage mask = algo::buildMaskImage(algo::MosaicResult{result_, placements_, 0, 0, {}},
                                             params_);
    if (mask.isNull())
        return QString();
    const QString base = QFileInfo(lastSavedPath_).completeBaseName();
    const QString p = algo::mosaicMaskFileName(dir, base);
    return algo::saveImage(mask, p, -1) ? MosaicPage::tr("蒙板") : QString();
}

void MosaicPage::writeTileList()
{
    if (tileDir_.isEmpty() || !lib_)
        return;
    QFile f(tileDir_ + QLatin1Char('/') + algo::mosaicTileListName());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return;
    QTextStream ts(&f);
    ts.setEncoding(QStringConverter::Utf8);
    ts << MosaicPage::tr("# 镶元列表 —— 每行一张素材的完整路径\n");
    QSet<int> used;
    for (const algo::MosaicPlacement &pl : placements_)
        if (pl.tile >= 0)
            used.insert(pl.tile);
    for (int t : used)
        ts << lib_->tiles()[t].path << QLatin1Char('\n');
}


void MosaicPage::applyState(const QHash<QString, QVariant> &state)
{
    binder_.apply(state);

    onPaperChanged();
    syncEnabledState();

    syncGridToggle();
    syncLiveToggle();
    refreshOverlay();
}

void MosaicPage::syncGridToggle()
{
    if (!gridToggle_ || gridToggle_->isChecked() == showGrid_)
        return;
    const QSignalBlocker block(gridToggle_);   // 别再触发一轮 refreshOverlay + save
    gridToggle_->setChecked(showGrid_);
}

void MosaicPage::syncLiveToggle()
{
    if (!liveToggle_ || liveToggle_->isChecked() == livePreview_)
        return;
    const QSignalBlocker block(liveToggle_);   // 别让回填状态顺手补起一轮预览
    liveToggle_->setChecked(livePreview_);
}


void MosaicPage::loadSettings()
{
    // 先读 ini（缺键回退到出厂默认值），顺带刷新 ParamBinder 内部的路径表
    QHash<QString, QVariant> state = binder_.load();

    params_.maskPath = binder_.path("maskPath");

    // 「记住上次设置」关掉时，除了这个开关本身，其余一律用出厂默认值
    if (!state.value(QStringLiteral("autoSave"), true).toBool()) {
        state = binder_.defaults();
        state.insert(QStringLiteral("autoSave"), false);
    }
    applyState(state);

    outCard_->migrateLegacyOutMode(binder_.module());
    // 目录按钮文字 + 示例行（口径同批量压缩页）
    outCard_->refresh();
    // 素材目录只回填文字不载入 —— 交给构造末尾 applyParamsFromUi → ensureLibrary，那时控件已就位。
    ui::syncDirButton(tileDirBtn_, tileDir_, MosaicPage::tr("镶元图片文件夹"),
                      MosaicPage::tr("选择镶元图片文件夹"));
    if (!params_.maskPath.isEmpty())
        loadMask();

    refreshPresets();
}

void MosaicPage::saveSettings()
{
    // 路径不进 defaults_，「参数重置」不动它们；tileDir_ / pickedDir() 绑成员（save() 现读）。
    binder_.setPath("maskPath", params_.maskPath);
    binder_.save();
}

// 参数重置：确认后把参数恢复为出厂默认值。
// 素材目录 / 输出目录 / 蒙板图路径是「用户选的路径」而不是参数 → 保留。
void MosaicPage::onResetParams()
{
    if (!binder_.reset(this, MosaicPage::tr("马赛克拼图"),
                       MosaicPage::tr("尺寸 / 镶元 / 变形 / 匹配 / 颜色 / 输出 / 性能等"),
                       MosaicPage::tr("素材目录、输出目录与蒙板图路径")))
        return;

    syncGridToggle();
    syncLiveToggle();
    applyParamsFromUi();
    params()->selectFirst();
}

// 预设 = 整套参数快照（[preset] 组 + 同一套键名）：出厂（只读，presets/system，复刻原版 6 项）+ 用户（presets/user）。
// 下拉 userData 存绝对路径、「上次用哪个」按名字记 ini；原版「(上一张马赛克图)/(自动保存)」是动作，由「记住上次设置」承担。

QString MosaicPage::presetDir()
{
    const QString dir = AppConfig::moduleDataDir(QStringLiteral("mosaic"))
                        + QLatin1Char('/') + algo::mosaicPresetSubdir(false);
    QDir().mkpath(dir);
    return dir;
}

QString MosaicPage::factoryPresetDir()
{
    return AppConfig::moduleDataDir(QStringLiteral("mosaic"))
           + QLatin1Char('/') + algo::mosaicPresetSubdir(true);
}

// 下拉项 userData 存的是路径，按名字找行得过 QFileInfo —— refreshPresets / savePreset 共用。
static int findPresetRowByName(const QComboBox *combo, const QString &name)
{
    for (int k = 0; k < combo->count(); ++k) {
        if (QFileInfo(combo->itemData(k).toString()).completeBaseName() == name)
            return k;
    }
    return -1;
}

QString MosaicPage::presetFile(const QString &name)
{
    return presetDir() + QLatin1Char('/') + algo::mosaicPresetFileName(name);
}

void MosaicPage::refreshPresets()
{
    if (!preset_)
        return;
    QString wantName = QFileInfo(preset_->currentData().toString()).completeBaseName();
    if (wantName.isEmpty()) {
        // 没选过就沿用上次用过的那个（原版的行为：上次的设置下次启动还在）
        QSettings s = AppConfig::settings(QStringLiteral("mosaic"));
        wantName = s.value(QStringLiteral("mosaic/lastPreset")).toString();
    }
    QSignalBlocker b(preset_);
    preset_->clear();
    preset_->addItem(MosaicPage::tr("（选择预设）"), QString());
    // 列出顺序收在 algo::mosaicPresetEntries（纯函数，门禁 mosaicpresetgate）。
    const QDir userDir(presetDir());
    const QDir factoryDir(factoryPresetDir());
    const auto entries = algo::mosaicPresetEntries(
        userDir.absolutePath(),
        userDir.entryList({QStringLiteral("*.ini")}, QDir::Files, QDir::Name),
        factoryDir.absolutePath(),
        factoryDir.entryList({QStringLiteral("*.ini")}, QDir::Files, QDir::Name));
    for (const algo::MosaicPresetEntry &e : entries)
        preset_->addItem(e.name, e.path);
    const int i = wantName.isEmpty() ? -1 : findPresetRowByName(preset_, wantName);
    preset_->setCurrentIndex(i >= 0 ? i : 0);
}

void MosaicPage::savePreset()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, MosaicPage::tr("保存参数预设"),
                                               MosaicPage::tr("预设名称"),
                                               QLineEdit::Normal,
                                               QFileInfo(preset_->currentData().toString())
                                                   .completeBaseName(),
                                               &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;
    const QString safe = util::sanitizeFileName(name);
    if (safe.isEmpty()) {
        QMessageBox::warning(this, MosaicPage::tr("保存参数预设"),
                             MosaicPage::tr("预设名称不能只由非法字符组成。"));
        return;
    }

    // 落盘收在 algo::mosaicPresetWrite（纯 I/O，门禁 mosaicpresetgate）。
    algo::MosaicPresetData data;
    data.values = binder_.current();
    data.tileDir = tileDir_;
    data.maskPath = params_.maskPath;
    algo::mosaicPresetWrite(presetFile(safe), data);

    {
        QSettings ls = AppConfig::settings(QStringLiteral("mosaic"));
        ls.setValue(QStringLiteral("mosaic/lastPreset"), safe);
    }
    refreshPresets();
    const int i = findPresetRowByName(preset_, safe);
    if (i >= 0)
        preset_->setCurrentIndex(i);
}

void MosaicPage::loadPreset()
{
    const QString file = preset_->currentData().toString();
    const QString name = QFileInfo(file).completeBaseName();
    if (file.isEmpty()) {
        return;
    }
    if (!QFileInfo::exists(file)) {
        QMessageBox::warning(this, MosaicPage::tr("载入参数预设"),
                             MosaicPage::tr("预设「%1」已不存在。").arg(name));
        refreshPresets();
        return;
    }

    // 读盘 + 「预设里没写的项回退到出厂默认值」的合并规则都收在 algo::mosaicPreset*
    algo::MosaicPresetData data;
    if (!algo::mosaicPresetRead(file, &data))
        return;
    QHash<QString, QVariant> loaded = algo::mosaicPresetMerge(binder_.defaults(), data.values);
    const QString tdir = data.tileDir;
    const QString mpath = data.maskPath;

    // 「记住上次设置」不属于预设语义，保留当前值（放进 loaded 会跟着 defaults_ 被写成 true）。
    loaded.insert(QStringLiteral("autoSave"), autoSave_->isChecked());

    applyState(loaded);

    if (!tdir.isEmpty() && QFileInfo(tdir).isDir())
        setTileFolder(tdir);
    params_.maskPath = mpath;
    loadMask();
    {
        QSettings ls = AppConfig::settings(QStringLiteral("mosaic"));
        ls.setValue(QStringLiteral("mosaic/lastPreset"), name);
    }
    applyParamsFromUi();
    saveSettings();
}

void MosaicPage::deletePreset()
{
    const QString file = preset_->currentData().toString();
    const QString name = QFileInfo(file).completeBaseName();
    if (file.isEmpty()) {
        QMessageBox::information(this, MosaicPage::tr("删除参数预设"),
                                 MosaicPage::tr("请先在下拉框里选一个预设。"));
        return;
    }
    if (algo::mosaicPresetIsFactory(file, factoryPresetDir())) {
        QMessageBox::information(this, MosaicPage::tr("删除参数预设"),
                                 MosaicPage::tr("「%1」是复刻参考软件的出厂预设，不能删除。\n"
                                                "可以用「另存为…」把它存成自己的副本再改。")
                                     .arg(name));
        return;
    }
    if (QMessageBox::question(this, MosaicPage::tr("删除参数预设"),
                              MosaicPage::tr("确定删除预设「%1」？").arg(name))
        != QMessageBox::Yes)
        return;
    QFile::remove(file);
    QSettings ls = AppConfig::settings(QStringLiteral("mosaic"));
    if (ls.value(QStringLiteral("mosaic/lastPreset")).toString() == name)
        ls.remove(QStringLiteral("mosaic/lastPreset"));
    refreshPresets();
}
