#include "features/idphoto/ui/IdPhotoPage.h"

#include "core/config/AppConfig.h"
#include "core/image/Filters.h"
#include "core/io/ImageIO.h"
#include "features/idphoto/IdDetail.h"
#include "features/idphoto/IdCloth.h"
#include "features/idphoto/IdRotate.h"
#include "features/idphoto/ui/AdjustDialog.h"
#include "features/idphoto/ui/BackEditDialog.h"
#include "features/idphoto/ui/BackSetDialog.h"
#include "features/idphoto/ui/ClothDialog.h"
#include "features/idphoto/ui/FrameCutDialog.h"
#include "features/idphoto/ui/HighlightDialog.h"
#include "features/idphoto/ui/PrintSetupDialog.h"
#include "features/idphoto/ui/RubberDialog.h"
#include "features/idphoto/ui/SizeDialog.h"
#include "features/idphoto/ui/SkinDialog.h"
#include "features/idphoto/ui/ShoulderDialog.h"
#include "features/idphoto/ui/SkinRegionDialog.h"
#include "features/idphoto/ui/StainDialog.h"
#include "ui/SwatchStyle.h"
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDate>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <memory>

// 预览链路：参数/裁剪框变化 → onParamChanged()（防抖 240ms）→ schedulePreview() 后台跑 algo::runIdPipeline 落图。

#include "features/idphoto/ui/IdPhotoPageKit.h"

using namespace idphotoui;


IdPhotoPage::IdPhotoPage(QWidget *parent)
    : SidebarPage(IdPhotoPage::tr("证件照制作"), parent)
{
    setShellModule(binder_.module());

    specs_ = algo::specList(specsDir());

    files_ = new ImageListPanel;
    files_->setScopeSelectorVisible(false);
    // 底部横条口径（与超分/马赛克页一致）：工具条并入标题行，高度全部让给缩略图。
    files_->setCompactToolbar(true);

    srcCanvas_ = new ImageCanvas;
    srcCanvas_->setFitMargin(0.0);
    srcCanvas_->setFitToCoverZoomRange();
    srcPane_ = makeCanvasPane(IdPhotoPage::tr("预览 · 裁剪"), srcCanvas_);
    // 与右栏操作带、底部列表标题行统一成 40 高标题带。
    srcPane_->setHeadHeight(theme::kTallPaneHead);
    srcPane_->setHeadSpacing(0);
    srcPane_->setHeadVShift(1);
    srcPane_->setHeadPadding(12);

    buildParamPages();
    bindParams();

    connect(srcCanvas_, &ImageCanvas::rotateFinished, this, [this](double deg) {
        rotDegreeBtn_->setChecked(false);
        if (curPath_.isEmpty() || std::abs(deg) < 0.05)
            return;
        applyRotate(algo::rotateArbitrary(item(curPath_).base, deg));
        pushUndo(IdPhotoPage::tr("任意角度旋转"));
    });

    // 载荷 PreviewOut（类内定义）：预览图 + 抠图是否真的发生 + AI matte（开启 AI 且缓存未命中时后台推理产出，落地进缓存）
    connect(&previewWatcher_, &QFutureWatcher<PreviewOut>::finished, this, [this] {
        previewRunning_ = false;
        if (previewWatcher_.future().resultCount() > 0) {
            const PreviewOut out = previewWatcher_.result();
            // matte 落缓存：只在仍是发起时的那张照片时写（防抖期间换图，结果属于旧照片）
            if (!aiPreviewPath_.isEmpty() && aiPreviewPath_ == curPath_) {
                Item &it = item(curPath_);
                it.aiMatte = out.matte;
                it.aiMatteValid = !out.matte.isNull();
                it.aiMatteKey = it.crop;
            }
            // 清空列表后旧预览迟到也不许把画面贴回来
            if (!out.image.isNull() && !curPath_.isEmpty()) {
                srcCanvas_->setImage(out.image);
                // 首次落图 / 换图后「适应窗口」一次。延后一拍：初始布局可能还没稳定（分割条仍在分配宽度），立即 fit 拿旧尺寸算出错误的缩放
                if (srcNeedsFit_) {
                    srcNeedsFit_ = false;
                    QTimer::singleShot(120, this, [this] { srcCanvas_->fitView(); });
                }
                QString title = srcTitleBase_;
                if (!curPath_.isEmpty() && item(curPath_).matting && !out.applied)
                    title += IdPhotoPage::tr(" · 背景未抠净（调大容差或换纯色原图）");
                if (!out.aiError.isEmpty())
                    title += IdPhotoPage::tr(" · AI抠图失败");
                srcPane_->setTitle(title);
            }
        }
        if (previewPending_) {
            previewPending_ = false;
            schedulePreview();
        }
    });
    setupParamDebounce(240);
    setupParamSaving();   // 落盘：统一 300ms 防抖 + 退出兜底（对话框点确定仍走立即落盘）
    connect(this, &WorkbenchPage::paramSettled, this, [this] { schedulePreview(); });

    connect(files_, &ImageListPanel::imageChanged, this, &IdPhotoPage::onImageChanged);
    connect(files_, &ImageListPanel::imagesChanged, this, &IdPhotoPage::onImagesChanged);

    // 左列竖向分栏（上预览 / 下图片列表）+ 右参数区，版式细节见 SidebarPage。
    buildSidebarWorkArea(srcPane_, files_);

    binder_.captureDefaults();
    loadSettings();

    syncUiEnabled();
}


void IdPhotoPage::bindParams()
{
    binder_.bindValue("bgKind", &bgKind_);
    binder_.bindValue("bgHorizontal", &bgHorizontal_);
    binder_.bind("autoWb", autoWb_);
    binder_.bindValue("brightness", &brightness_);
    binder_.bindValue("contrast", &contrast_);
    binder_.bindValue("saturation", &saturation_);
    binder_.bindValue("temperature", &temperature_);
    binder_.bindValue("smooth", &smooth_);
    binder_.bindValue("sharpen", &sharpen_);
    binder_.bindValue("adjustMidtone", &adjustMidtone_);
    binder_.bindValue("adjustDark", &adjustDark_);
    binder_.bindValue("adjustLight", &adjustLight_);
    binder_.bindValue("adjustBalR", &adjustBalR_);
    binder_.bindValue("adjustBalG", &adjustBalG_);
    binder_.bindValue("adjustBalB", &adjustBalB_);
    binder_.bindValue("skinR", &skinR_);
    binder_.bindValue("skinG", &skinG_);
    binder_.bindValue("skinB", &skinB_);
    // 纸张值口径与旧下拉 data 一致：内置 = int 枚举，自建 = "custom:<名>"（ini 两种类型都能读）。
    binder_.bindValue("paper", [this] { return paperValue(); },
                      [this](const QVariant &v) { setPaperValue(v); });
    binder_.bindValue("landscape", &landscape_);
    binder_.bindValue("autoFill", &autoFill_);
    binder_.bindValue("cols", &cols_);
    binder_.bindValue("rows", &rows_);
    binder_.bindValue("gapX", &gapX_);
    binder_.bindValue("gapY", &gapY_);
    binder_.bindValue("cutLines", &cutLines_);
    // 对话框 GB_Code 的「证件号码」框（键名与出厂默认都不变 ⇒ paramgate 基线不动）
    binder_.bindValue("caption", &caption_);
    binder_.bindValue("centered", &centered_);
    binder_.bindValue("originX", &originXMm_);
    binder_.bindValue("originY", &originYMm_);
    binder_.bindValue("codeOn", &codeOn_);
    binder_.bindValue("codeStyle", &codeStyle_);
    binder_.bindValue("codePos", &codePos_);
    binder_.bindValue("codeHeightMm", &codeHeightMm_);
    binder_.bindValue("codeFont", &codeFont_);
    binder_.bindValue("printerName", &printerName_);
    // 底版属于「用户选的路径」→ 重置时保留（口径同 bgImage）
    binder_.bindPath("backPlate", &backPlatePath_);
    // 保存目录同理：上次保存到哪，下次保存窗口还开在哪
    binder_.bindPath("saveDir", &saveDir_);
    binder_.bindValue("spec", [this] { return specId_; },
                      [this](const QVariant &v) {
                          const QString id = v.toString();
                          const int idx = spec_->findData(id);
                          if (idx >= 0)
                              spec_->setCurrentIndex(idx);
                          else
                              specId_ = id;
                      });
    binder_.bindValue("bgColor", &bgColor_);
    binder_.bindValue("bgColor2", &bgColor2_);
    binder_.bindPath("bgImage", &bgImagePath_);
}


void IdPhotoPage::loadSettings()
{
    refreshCustomPapers();
    const QHash<QString, QVariant> state = binder_.load();
    binder_.apply(state);
    reloadBackPlate();

    // QHash 无序，「规格」恢复不保证与其他参数同批落好 → apply 之后显式重放一遍。
    refillSpecCombo();
    const QString spec = state.value(QStringLiteral("spec")).toString();
    if (!spec.isEmpty() && spec_->findData(spec) >= 0)
        spec_->setCurrentIndex(spec_->findData(spec));
    // 一致性兜底：恢复值解析不了（旧版本 ini / 乱码 key）时，以下拉当前项为准。
    const QString shown = spec_->currentData().toString();
    if (!shown.isEmpty() && spec_->findData(specId_) < 0)
        specId_ = shown;
    updateSpecUi();

    syncBgButtons();
}

void IdPhotoPage::saveSettings()
{
    binder_.save();
}

void IdPhotoPage::onResetParams()
{
    if (!binder_.reset(this, IdPhotoPage::tr("证件照制作")))
        return;
    refillSpecCombo();
    updateSpecUi();
    onParamChanged();
    pushUndo(IdPhotoPage::tr("参数重置"));
}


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

// 输出基准目录：当前图所在目录（没图时用列表当前目录）。保存窗口的初始目录与「送印」子目录都按它。
QString IdPhotoPage::outputDir() const
{
    if (!curPath_.isEmpty())
        return QFileInfo(curPath_).absolutePath();
    return files_->currentFolder();
}

// 默认文件名主干（不含扩展名）：源文件名 + "_" + 规格名 + "_" + 宽x高 —— 规格与它的像素尺寸都在名字里，一眼看出是哪张。
QString IdPhotoPage::defaultSaveStem() const
{
    return saveStemFor(curPath_, currentSpec());
}

QString IdPhotoPage::saveStemFor(const QString &sourcePath, const algo::IdSpec &spec)
{
    const QSize px = algo::specPixelSize(spec);
    return QStringLiteral("%1_%2_%3x%4")
        .arg(QFileInfo(sourcePath).completeBaseName(), spec.name)
        .arg(px.width())
        .arg(px.height());
}

// 用户在文件名框里自己写了 jpg/png 就照写；没写或写了别的（bmp…）按当前筛选器补/换，避免落出个没有扩展名的文件。
QString IdPhotoPage::ensureImageExt(const QString &path, const QString &ext)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")
        || suffix == QLatin1String("png"))
        return path;
    if (suffix.isEmpty())
        return path + QLatin1Char('.') + ext;
    return path.left(path.size() - suffix.size()) + ext;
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
    const algo::IdSpec &spec = currentSpec();
    algo::IdPhotoParams p;
    p.outPx = algo::specPixelSize(spec);
    // 换底状态在 Item::matting（原版无常驻抠图开关）；抠图参数固定出厂值（见 kMatting* 常量）；AI 抠图（aiMatte）由调用方供给：预览在池线程异步推理，保存/排版走 ensureAiMatte。
    p.aiMatting = !curPath_.isEmpty() && item(curPath_).aiMatting;
    p.mattingOn = !curPath_.isEmpty() && item(curPath_).matting;
    p.matting = algo::MattingParams{kMattingTolerance, kMattingFeather, kMattingShift};
    switch (bgKind_) {
    case int(algo::IdBgKind::Gradient): p.bg.kind = algo::IdBgKind::Gradient; break;
    case int(algo::IdBgKind::Image):    p.bg.kind = algo::IdBgKind::Image; break;
    default:                            p.bg.kind = algo::IdBgKind::Color; break;
    }
    p.bg.color = bgColor_;
    p.bg.color2 = bgColor2_;
    p.bg.horizontal = bgHorizontal_;
    p.bg.imagePath = p.bg.kind == algo::IdBgKind::Image ? bgImagePath_ : QString();
    p.adjust.autoWb = autoWb_->isChecked();
    // 这些值由「图像增强」对话框编辑；brightness / temperature 原版无对应项，恒为出厂 0。
    p.adjust.brightness = brightness_;
    p.adjust.contrast = contrast_;
    p.adjust.saturation = saturation_;
    p.adjust.temperature = temperature_;
    p.adjust.smooth = smooth_;
    p.adjust.sharpen = sharpen_;
    p.adjust.midtone = adjustMidtone_;
    p.adjust.darkAdjust = adjustDark_;
    p.adjust.lightAdjust = adjustLight_;
    p.adjust.balanceR = adjustBalR_;
    p.adjust.balanceG = adjustBalG_;
    p.adjust.balanceB = adjustBalB_;
    p.skinTarget = skinTarget();
    if (!curPath_.isEmpty()) {
        const Item &it = item(curPath_);
        if (!it.skinRegion.isEmpty() && it.skinRegion.size() >= 3) {
            QPolygonF reg = it.skinRegion;
            if (!it.crop.isEmpty()) {
                const QRect cr = pixelRect(it.crop);
                reg.translate(-cr.x(), -cr.y());
            }
            p.skinRegions << reg;
        }
    }
    return p;
}

algo::SheetParams IdPhotoPage::sheetParams() const
{
    algo::SheetParams s;
    if (paperKind_ == int(algo::SheetPaper::Custom)) {
        for (const algo::CustomPaper &p : customPapers_) {
            if (p.name == customPaperName_) {
                s.paper = algo::SheetPaper::Custom;
                s.customMM = QSizeF(p.wmm, p.hmm);
                break;
            }
        }
    } else {
        switch (paperKind_) {
        case int(algo::SheetPaper::A4): s.paper = algo::SheetPaper::A4; break;
        case int(algo::SheetPaper::A5): s.paper = algo::SheetPaper::A5; break;
        default: s.paper = algo::SheetPaper::Photo6in; break;
        }
    }
    s.landscape = landscape_;
    s.cols = cols_;
    s.rows = rows_;
    s.gapXMm = gapX_;
    s.gapYMm = gapY_;
    s.autoFill = autoFill_;
    s.cutLines = cutLines_;
    s.caption = caption_.trimmed();
    s.centered = centered_;
    s.originXMm = originXMm_;
    s.originYMm = originYMm_;
    s.codeOn = codeOn_;
    s.codeStyle = algo::CodeStyle(codeStyle_);
    s.codePos = algo::CodePos(codePos_);
    s.codeHeightMm = codeHeightMm_;
    s.codeFont = codeFont_;
    s.backPlate = backPlate_;
    s.backPlatePath = backPlatePath_;
    return s;
}

void IdPhotoPage::applySheetParams(const algo::SheetParams &p)
{
    if (p.paper == algo::SheetPaper::Custom) {
        paperKind_ = int(algo::SheetPaper::Custom);
        customPaperName_.clear();
        for (const algo::CustomPaper &cp : customPapers_) {
            if (qFuzzyCompare(cp.wmm + 1.0, p.customMM.width() + 1.0)
                && qFuzzyCompare(cp.hmm + 1.0, p.customMM.height() + 1.0)) {
                customPaperName_ = cp.name;
                break;
            }
        }
    } else {
        paperKind_ = int(p.paper);
        customPaperName_.clear();
    }
    landscape_ = p.landscape;
    cols_ = p.cols;
    rows_ = p.rows;
    autoFill_ = p.autoFill;
    cutLines_ = p.cutLines;
    gapX_ = p.gapXMm;
    gapY_ = p.gapYMm;
    if (caption_ != p.caption)
        caption_ = p.caption;
    centered_ = p.centered;
    originXMm_ = p.originXMm;
    originYMm_ = p.originYMm;
    codeOn_ = p.codeOn;
    codeStyle_ = int(p.codeStyle);
    codePos_ = int(p.codePos);
    codeHeightMm_ = p.codeHeightMm;
    codeFont_ = p.codeFont;
    backPlatePath_ = p.backPlatePath;
    backPlate_ = p.backPlate;
    if (backPlate_.isNull() && !backPlatePath_.isEmpty())
        reloadBackPlate();
    syncRowColLimits();
    onParamChanged();
}

void IdPhotoPage::refreshCustomPapers()
{
    customPapers_ = algo::customPapers(specsDir());
}

// 自建纸在快照里找不到时回落出厂默认六寸 —— 与旧下拉 findData 落空的兜底同一结果。
QVariant IdPhotoPage::paperValue() const
{
    if (paperKind_ == int(algo::SheetPaper::Custom) && !customPaperName_.isEmpty())
        return QVariant(QStringLiteral("custom:") + customPaperName_);
    return QVariant(paperKind_);
}

void IdPhotoPage::setPaperValue(const QVariant &v)
{
    if (v.typeId() == QMetaType::QString) {
        const QString name = v.toString().mid(QStringLiteral("custom:").size());
        for (const algo::CustomPaper &p : customPapers_) {
            if (p.name == name) {
                paperKind_ = int(algo::SheetPaper::Custom);
                customPaperName_ = p.name;
                return;
            }
        }
        paperKind_ = int(algo::SheetPaper::Photo6in);
        customPaperName_.clear();
        return;
    }
    switch (v.toInt()) {
    case int(algo::SheetPaper::A4):
    case int(algo::SheetPaper::A5):
        paperKind_ = v.toInt();
        break;
    default:
        paperKind_ = int(algo::SheetPaper::Photo6in);
        break;
    }
    customPaperName_.clear();
}

void IdPhotoPage::reloadBackPlate()
{
    backPlate_ = backPlatePath_.isEmpty() ? QImage() : QImage(backPlatePath_);
}


void IdPhotoPage::applyCurrentToCanvas()
{
    if (curPath_.isEmpty()) {
        srcCanvas_->setImage({});
        return;
    }
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;
    updateSpecUi();
    // 单画布：先摆**原图**（打开即有反馈），防抖 240ms 后 schedulePreview 的管线
    srcCanvas_->setImage(it.base);
    aiBackBtn_->setChecked(it.aiMatting);
    srcNeedsFit_ = true;
    schedulePreview();
}


ui::PageSnapshot IdPhotoPage::captureSnapshot() const
{
    ui::PageSnapshot s;
    if (curPath_.isEmpty())
        return s;
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return s;
    s.image = it.base;
    s.crop = it.crop;
    s.matting = it.matting;
    s.aiMatting = it.aiMatting;
    s.region = it.skinRegion;
    s.params = binder_.current();
    return s;
}

void IdPhotoPage::restoreSnapshot(const ui::PageSnapshot &s)
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    it.base = s.image;
    it.skinRegion = s.region;
    // 参数先回写：binder_.apply 里 spec 一变就走 onSpecChanged（清空裁剪框）⇒ 裁剪框必须在它之后再钉一次；期间 undoRestoring_ 为真
    // ⇒ 回写链路触发的 pushUndo 全落空（否则「上一步」自己记一步，截掉 redo 尾巴）。
    binder_.apply(s.params);
    it.crop = s.crop;
    it.matting = s.matting;
    it.aiMatting = s.aiMatting;   // binder 回写途中 bg 控件信号会经 onBgChanged 误开抠图 ⇒ 快照值必须在其后钉回
    applyCurrentToCanvas();
    syncBgButtons();
}

void IdPhotoPage::resetUndoBase()
{
    clearUndo();
    pushUndo(IdPhotoPage::tr("打开图片"));
}

void IdPhotoPage::onImageChanged(const QString &path)
{
    // 释放上一张的原图缓存（大图省内存）；它已被移出列表就连整项一起丢。
    if (!curPath_.isEmpty() && curPath_ != path) {
        auto it = items_.find(curPath_);
        if (it != items_.end()) {
            if (!files_->currentImages().contains(curPath_))
                items_.erase(it);
            else
                it.value().base = {};
        }
    }
    curPath_ = path;
    baseLoading_.clear();
    // 未缓存的图要等后台解码完才有 base。解码窗口内界面保持上一张的原态（画布本来就要等解码完才换图）：
    // 处理类入口由 syncUiEnabled 按 baseLoading_ 保持，落地或失败时再落定 —— 否则每次换图右栏都会先整片
    // 置灰再恢复（旧图的原图缓存刚被释放，每次换图都得重新解码）。撤销栈照常立刻清空。
    clearUndo();
    if (path.isEmpty()) {
        aiPreviewPath_.clear();
        applyCurrentToCanvas();
        syncUiEnabled();
        return;
    }
    if (!item(path).base.isNull()) {
        applyCurrentToCanvas();
        resetUndoBase();
        syncUiEnabled();
        return;
    }
    baseLoading_ = path;
    const QPointer<IdPhotoPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QImage img = algo::loadImage(path);
        // 投递给 qApp 而不是 self.data()：QPointer 判空之后对象仍可能刚好析构（R07 同类）
        QMetaObject::invokeMethod(qApp, [self, path, img] {
            if (!self)
                return;
            if (self->baseLoading_ == path)
                self->baseLoading_.clear();
            if (self->curPath_ != path)
                return;   // 期间用户已经点了别的图
            if (!img.isNull()) {
                self->item(path).base = img;
                self->applyCurrentToCanvas();
                self->resetUndoBase();
            }
            // 解码失败：画布保持空态，入口回落禁用；规格与裁剪逻辑对空图一律早退
            self->syncUiEnabled();
        }, Qt::QueuedConnection);
    });
}

void IdPhotoPage::onImagesChanged(const QStringList &images)
{
    const QSet<QString> alive(images.cbegin(), images.cend());
    for (auto it = items_.begin(); it != items_.end();) {
        if (!alive.contains(it.key()) && it.key() != curPath_)
            it = items_.erase(it);
        else
            ++it;
    }
}

void IdPhotoPage::onPageDeactivated()
{
    // 当前图留着即时回来能看；其余图的原图与 AI matte 都是可再生的重缓存。
    for (auto it = items_.begin(); it != items_.end(); ++it) {
        if (it.key() == curPath_)
            continue;
        it.value().base = QImage();
        it.value().aiMatte = QImage();
        it.value().aiMatteValid = false;
    }
}

QString IdPhotoPage::specsDir() const
{
    return appconfig::moduleDataDir(QStringLiteral("idphoto"));
}

const algo::IdSpec &IdPhotoPage::currentSpec() const
{
    // 兜底用出厂表第一条：specs_ 理论上不会是空的（specList 解不出条目就回出厂表）。
    static const algo::IdSpec kFallback = algo::allSpecs().first();
    const algo::IdSpec *s = algo::specByIdIn(specs_, specId_);
    return s ? *s : kFallback;
}

void IdPhotoPage::applySpecsForGate(const QVector<algo::IdSpec> &specs, const QString &selectId)
{
    specs_ = specs;
    refillSpecCombo();
    const int idx = spec_->findData(selectId);
    if (idx >= 0) {
        specId_ = selectId;
        spec_->setCurrentIndex(idx);
    }
}

void IdPhotoPage::reloadSpecs()
{
    specs_ = algo::specList(specsDir());
    const QString saved = specId_;
    refillSpecCombo();
    // 当前规格被删了（或重命名换了 id）→ 落到下拉当前项，避免「下拉显示 A、实际按 B 出图」
    if (spec_->findData(saved) < 0 && spec_->count() > 0)
        specId_ = spec_->currentData().toString();
    else
        specId_ = saved;
    updateSpecUi();
    onParamChanged();
}

void IdPhotoPage::onSizeDialog()
{
    idui::SizeDialog dlg(specsDir(), this);
    dlg.setCurrentSpecId(specId_);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const QString picked = dlg.selectedSpecId();
    reloadSpecs();
    // 用户选的规格必须在（刚保存过，正常都在）；不在就保持下拉当前项
    if (!picked.isEmpty() && spec_->findData(picked) >= 0) {
        specId_ = picked;
        spec_->setCurrentIndex(spec_->findData(picked));
    }
}

// 「图像增强」（复刻 TFRM_ADJUST）：对话框是同一份 AdjustParams 的超集编辑器 —— 进来喂全套参数，确定后整份写回。
void IdPhotoPage::onAdjustDialog()
{
    if (basePending())
        return;   // 解码窗口内入口保持可点，等同禁用
    const algo::AdjustParams before = pipelineParams().adjust;
    idui::AdjustDialog dlg(before, this);
    connect(&dlg, &idui::AdjustDialog::paramsChanged, this, &IdPhotoPage::applyAdjustParams);
    const int rc = dlg.exec();
    applyAdjustParams(rc == QDialog::Accepted ? dlg.params() : before);
    saveSettings();
    // 取消时参数已还原 ⇒ 与当前步相同，push 自动跳过（口径同 onSkinColorDialog）
    pushUndo(IdPhotoPage::tr("图像增强"));
}

void IdPhotoPage::applyAdjustParams(const algo::AdjustParams &p)
{
    contrast_ = std::clamp(p.contrast, -kToneRange, kToneRange);
    saturation_ = std::clamp(p.saturation, -kToneRange, kToneRange);
    sharpen_ = std::clamp(p.sharpen, 0, 200);
    adjustMidtone_ = std::clamp(p.midtone, -64, 64);
    adjustDark_ = p.darkAdjust;
    adjustLight_ = p.lightAdjust;
    adjustBalR_ = std::clamp(p.balanceR, -50, 50);
    adjustBalG_ = std::clamp(p.balanceG, -50, 50);
    adjustBalB_ = std::clamp(p.balanceB, -50, 50);
    onParamChanged();
}


algo::SkinParams IdPhotoPage::skinTarget() const
{
    algo::SkinParams p;
    p.r = std::clamp(skinR_, 0, 255);
    p.g = std::clamp(skinG_, 0, 255);
    p.b = std::clamp(skinB_, 0, 255);
    // Lab 恒由 RGB 派生（applySkinCorrect 内部只用 target.r/g/b，Lab 是显示副本）
    const algo::SkinLab lab = algo::rgbToLab(p.r, p.g, p.b);
    p.l = int(lab.l < 0 ? 0 : (lab.l > 100 ? 100 : lab.l + 0.5));
    p.a = int(lab.a < 0 ? lab.a - 0.5 : lab.a + 0.5);
    p.bb = int(lab.b < 0 ? lab.b - 0.5 : lab.b + 0.5);
    return p;
}

void IdPhotoPage::applySkinTarget(const algo::SkinParams &p)
{
    skinR_ = std::clamp(p.r, 0, 255);
    skinG_ = std::clamp(p.g, 0, 255);
    skinB_ = std::clamp(p.b, 0, 255);
    onParamChanged();
}

void IdPhotoPage::applySkinRegion(const QPolygonF &r)
{
    if (curPath_.isEmpty())
        return;
    item(curPath_).skinRegion = r.size() >= 3 ? r : QPolygonF();
    onParamChanged();
}

// 「基于肤色修正」（复刻 TFRM_SKINREGION）：套索圈测量区 → 存原图坐标。
void IdPhotoPage::onSkinRegionDialog()
{
    const QImage src = croppedSource();
    if (src.isNull())
        return;
    idui::SkinRegionDialog dlg(src, skinTarget(), this);
    const Item &it = item(curPath_);
    if (it.skinRegion.size() >= 3 && !it.crop.isEmpty()) {
        QPolygonF pre = it.skinRegion;
        const QRect cr = pixelRect(it.crop);
        pre.translate(-cr.x(), -cr.y());
        dlg.setRegion(pre);
    }
    connect(&dlg, &idui::SkinRegionDialog::regionCleared, this, [this] {
        applySkinRegion({});
        pushUndo(IdPhotoPage::tr("基于肤色修正"));
    });
    if (dlg.exec() != QDialog::Accepted)
        return;
    applySkinRegionFromDialog(dlg.region());
    pushUndo(IdPhotoPage::tr("基于肤色修正"));
}

// 对话框吃的是**裁剪图**，区域是裁剪坐标 ⇒ 换算回原图坐标再存（Item::skinRegion 契约是原图坐标，pipelineParams 按裁剪偏移平移；
// 少这步换算，有裁剪框时圈脸测成别处，肤色修正全错）。tools/skingate.cpp 驱动口。
void IdPhotoPage::applySkinRegionFromDialog(const QPolygonF &croppedRegion)
{
    if (curPath_.isEmpty())
        return;
    QPolygonF reg = croppedRegion;
    if (reg.size() >= 3) {
        const Item &it = item(curPath_);
        if (!it.crop.isEmpty()) {
            const QRect cr = pixelRect(it.crop);
            reg.translate(cr.x(), cr.y());
        }
    }
    applySkinRegion(reg);
}

// 「肤色参数设置」（复刻 TFRM_COLOR）：编辑目标肤色。实时预览口径同「图像增强」。
void IdPhotoPage::onSkinColorDialog()
{
    const algo::SkinParams before = skinTarget();
    idui::SkinDialog dlg(before, this);
    connect(&dlg, &idui::SkinDialog::paramsChanged, this, &IdPhotoPage::applySkinTarget);
    const int rc = dlg.exec();
    applySkinTarget(rc == QDialog::Accepted ? dlg.params() : before);
    saveSettings();
    pushUndo(IdPhotoPage::tr("肤色参数设置"));
}


bool IdPhotoPage::applyDetailEdit(const QImage &editedCropped)
{
    if (curPath_.isEmpty())
        return false;
    Item &it = item(curPath_);
    if (it.base.isNull() || editedCropped.isNull())
        return false;
    if (it.crop.isEmpty()) {
        it.base = editedCropped;
    } else {
        const QRect cr = pixelRect(it.crop).intersected(it.base.rect());
        if (cr.isEmpty())
            return false;
        QImage base = it.base;
        {
            QPainter p(&base);
            p.setClipRect(cr);
            p.drawImage(cr.topLeft(), editedCropped);
        }
        it.base = base;
    }
    applyCurrentToCanvas();
        it.aiMatteValid = false;   // base 被改动 ⇒ AI matte 缓存失效
    return true;
}

// 对话框空图兜底（口径同 onSkinRegionDialog），细节调整与旋转共用：无图时入口本就禁用，能走到这里的只剩
// 后台解码未落地的空窗（窗口内入口保持可点，见 syncUiEnabled），静默忽略即可。
bool IdPhotoPage::editEntryGuard()
{
    return !croppedSource().isNull();
}

bool IdPhotoPage::basePending() const
{
    return !curPath_.isEmpty() && item(curPath_).base.isNull();
}

// 「去除皮肤高光…」（复刻 TFRM_HIGHLIGHT）：滑杆调幅度实时预览，确定后烘进裁剪区。
void IdPhotoPage::onHighlightDialog()
{
    if (!editEntryGuard())
        return;
    const QImage src = croppedSource();
    idui::HighlightDialog dlg(src, 0, this);
    if (dlg.exec() != QDialog::Accepted || !dlg.dirty())
        return;
    applyDetailEdit(algo::removeHighlight(src, dlg.strength()));
    pushUndo(IdPhotoPage::tr("去除皮肤高光"));
}

// 「去除皮肤斑点…」（复刻 TFRM_STAIN）：点斑点 → 撤销/恢复/重载，确定后重放烘进裁剪区。
void IdPhotoPage::onStainDialog()
{
    if (!editEntryGuard())
        return;
    const QImage src = croppedSource();
    idui::StainDialog dlg(src, this);
    if (dlg.exec() != QDialog::Accepted || !dlg.dirty())
        return;
    applyDetailEdit(algo::removeStain(src, dlg.spots()));
    pushUndo(IdPhotoPage::tr("去除皮肤斑点"));
}

// 「精细橡皮擦…」（复刻 TFRM_RUBBER）：擦除/取色两模式，确定后重放笔画烘进裁剪区。
void IdPhotoPage::onRubberDialog()
{
    if (!editEntryGuard())
        return;
    const QImage src = croppedSource();
    idui::RubberDialog dlg(src, this);
    if (dlg.exec() != QDialog::Accepted || !dlg.dirty())
        return;
    applyDetailEdit(algo::eraserPaint(src, dlg.strokes()));
    pushUndo(IdPhotoPage::tr("精细橡皮擦"));
}

// 「证照服装替换…」（复刻 TFRM_CLOTH / 主菜单 Item_ClothClick）：画颈线 → 选服装 → 微调，确定后把合成结果烘进裁剪区（与上面四项同语义：破坏性、流水线不动）。
void IdPhotoPage::onClothDialog()
{
    if (!editEntryGuard())
        return;
    const QImage src = croppedSource();
    idui::ClothDialog dlg(src, specsDir(), this);
    if (dlg.exec() != QDialog::Accepted || !dlg.dirty())
        return;
    applyDetailEdit(dlg.result());
    pushUndo(IdPhotoPage::tr("服装替换"));
}

// 「一键磨皮」（原 PM_Other 菜单动作，无对话框）：磨皮滑杆给中档值 50（自定：原动作的强度无逆向产物，detailgate 冻结此值），valueChanged 已连 onParamChanged。
void IdPhotoPage::onOneClickSmooth()
{
    if (basePending())
        return;   // 解码窗口内入口保持可点，等同禁用：否则参数改了却记不了撤销步
    smooth_ = 50;   // CUT6：原动作强度无逆向产物 ⇒ 自定中档 50
    onParamChanged();
    pushUndo(IdPhotoPage::tr("一键磨皮"));
}

// 「转黑白照片」（原 Item_RemoveColor，无对话框）：整张工作图去色；尺寸不变 ⇒ 裁剪框与肤色测量区保留。恒等守卫：图已全灰度 ⇒ 不动图、不记步，连点两次第二次是纯 no-op（同 rotategate 的 0° 恒等思路）。
void IdPhotoPage::onBlackWhite()
{
    if (!editEntryGuard())
        return;
    Item &it = item(curPath_);
    if (it.base.isNull() || it.base.allGray())
        return;
    it.base = algo::toGrayscale(it.base);
    applyCurrentToCanvas();
    pushUndo(IdPhotoPage::tr("转黑白照片"));
}


// 破坏性回写：整图替换 + 裁剪框与肤色测量区失效重锚（rotategate 驱动口）；旋转改变像素坐标系，旧 crop/skinRegion 无意义 ⇒ 一律清空（不自动重摆）。
bool IdPhotoPage::applyRotate(const QImage &rotatedBase)
{
    if (curPath_.isEmpty())
        return false;
    Item &it = item(curPath_);
    if (it.base.isNull() || rotatedBase.isNull())
        return false;
    it.base = rotatedBase;
    it.crop = {};
    it.skinRegion = {};
    it.aiMatteValid = false;   // base 被改动 ⇒ AI matte 缓存失效
    applyCurrentToCanvas();
    return true;
}

// 没检到脸 → 「错误信息/自动倾斜矫正失败，请进行手动旋转！」（原版同文案）；|deg| < 0.5° → 「当前人像端正，无需矫正！」（阈值原版值取不到证，0.5° 自定）。顺时针旋转 90 度等同款 pushUndo。
void IdPhotoPage::onRotateAuto()
{
    if (!editEntryGuard())
        return;
    const QImage base = item(curPath_).base;
    const algo::DeskewResult r = algo::autoDeskewFace(base);
    if (!r.ok) {
        QMessageBox::information(this, IdPhotoPage::tr("错误信息"),
                                 IdPhotoPage::tr("自动倾斜矫正失败，请进行手动旋转！"));
        return;
    }
    const double deg = std::clamp(r.deg, -45.0, 45.0);
    if (std::abs(deg) < 0.5) {
        QMessageBox::information(this, IdPhotoPage::tr("错误信息"),
                                 IdPhotoPage::tr("当前人像端正，无需矫正！"));
        return;
    }
    applyRotate(algo::rotateArbitrary(base, deg, qRgb(255, 255, 255)));
    pushUndo(IdPhotoPage::tr("自动倾斜矫正"));
}

void IdPhotoPage::onRotateCW90()
{
    if (!editEntryGuard())
        return;
    applyRotate(algo::rotateRight(item(curPath_).base));
    pushUndo(IdPhotoPage::tr("顺时针旋转 90 度"));
}

void IdPhotoPage::onRotateCCW90()
{
    if (!editEntryGuard())
        return;
    applyRotate(algo::rotateLeft(item(curPath_).base));
    pushUndo(IdPhotoPage::tr("逆时针旋转 90 度"));
}

// 「任意角度…」（复刻 TFRM_ROTATEDEGREE）：模态 + 对话框内预览，确定后烘一次。
void IdPhotoPage::onRotateDegree()
{
    if (!editEntryGuard())
        return;
    if (srcCanvas_->inRotateMode()) {
        srcCanvas_->exitRotateMode(true);
        return;
    }
    srcCanvas_->enterRotateMode(45);
    rotDegreeBtn_->setChecked(srcCanvas_->inRotateMode());
}


// 「默认背景设置…」（复刻 TFRM_BACKSET）：确定后落到本页背景状态（与底色色板同一条链路）；打开时按当前背景反推初始选中：能对上色板就高亮那一格，否则当自定值（无高亮）。
void IdPhotoPage::onBackSetDialog()
{
    idui::BackSetDialog dlg(specsDir(), algo::IdBgKind(bgKind_), bgColor_, bgImagePath_, this);
    dlg.setGradient(bgColor2_, bgHorizontal_, bgKind_ == int(algo::IdBgKind::Gradient));
    if (dlg.exec() != QDialog::Accepted)
        return;
    if (dlg.gradientChosen()) {
        bgKind_ = int(algo::IdBgKind::Gradient);
        bgColor_ = dlg.gradientFrom();
        bgColor2_ = dlg.gradientTo();
        bgHorizontal_ = dlg.gradientHorizontal();
        if (!curPath_.isEmpty())
            item(curPath_).matting = true;
        syncBgButtons();
        onParamChanged();
        pushUndo(IdPhotoPage::tr("默认背景"));
        return;
    }
    if (applyBackSetResult(dlg.selected()))
        pushUndo(IdPhotoPage::tr("默认背景"));
}

// 门禁缝（tools/backsetgate.cpp 的驱动口）：预设 → 页面背景状态。
bool IdPhotoPage::applyBackSetResult(const algo::BackgroundPreset &p)
{
    const algo::BackSetResult r = algo::presetToResult(p, specsDir());
    if (r.kind == algo::IdBgKind::Image) {
        if (r.imagePath.isEmpty())
            return false;
        bgImagePath_ = r.imagePath;
    } else {
        bgColor_ = r.color;
    }
    bgKind_ = int(r.kind);
    if (!curPath_.isEmpty())
        item(curPath_).matting = true;
    syncBgButtons();
    onParamChanged();
    return true;
}


// 「调整肩膀高低…」（复刻 TFRM_SHOULDER）：拿裁剪后的工作图（与细节四项同口径），确定后把矫正结果烘回裁剪区（破坏性）；打开时按 FormShow 公式摆好四块标识牌（估肩行失败则回退 3/4 高）。
void IdPhotoPage::onShoulderDialog()
{
    if (!editEntryGuard())
        return;
    const QImage src = croppedSource();
    idui::ShoulderDialog dlg(src, this);
    if (dlg.exec() != QDialog::Accepted || !dlg.dirty())
        return;
    if (applyShoulderCorrect(dlg.result()))
        pushUndo(IdPhotoPage::tr("调整肩膀高低"));
}

// 门禁缝（tools/shouldergate.cpp 的驱动口）：把矫正结果烘回裁剪区；尺寸与当前裁剪区不一致 ⇒ 调用方出错，拒绝且不动任何状态。
bool IdPhotoPage::applyShoulderCorrect(const QImage &corrected)
{
    if (corrected.isNull() || curPath_.isEmpty())
        return false;
    const QImage src = croppedSource();
    if (src.isNull() || src.size() != corrected.size())
        return false;
    return applyDetailEdit(corrected);
}


// 「智能背景替换…」（复刻 TFRM_BACK）：对话框自己抠图（魔术擦 → 处理 → 挑背景），拿**裁剪后的工作图**（与细节四项/肩膀矫正同口径）；确定后把合成图烘回裁剪区。
void IdPhotoPage::onBackEditDialog()
{
    if (!editEntryGuard())
        return;
    const QImage src = croppedSource();
    idui::BackEditDialog dlg(src, specsDir(), this);
    dlg.setInitialBackground(algo::IdBgKind(bgKind_), bgColor_, bgImagePath_);
    // 复刻原版：背景在进对话框前已抠好 —— 取当前抠图 matte（无效则现场跑 AI 抠图）；
    // 对话框以它为底，涂抹/清除只修边（补抠不完全/恢复抠多了），其边缘同时生成预置绿圈。
    if (!curPath_.isEmpty()) {
        const QImage matte = ensureAiMatte(src);
        if (!matte.isNull() && matte.size() == src.size())
            dlg.setBaseMatte(matte);
    }
    if (dlg.exec() != QDialog::Accepted || !dlg.resultReady())
        return;
    const algo::BackgroundPreset chosen = dlg.selected();
    if (applyBackEditResult(dlg.result())) {
        applyBackSetResult(chosen);
        pushUndo(IdPhotoPage::tr("智能背景替换"));
    }
}

// 门禁缝（tools/backeditgate.cpp 的驱动口）：把「抠图 + 新背景」的合成图烘回裁剪区；尺寸与当前裁剪区不一致 ⇒ 调用方出错，拒绝且不动任何状态。
bool IdPhotoPage::applyBackEditResult(const QImage &composed)
{
    if (composed.isNull() || curPath_.isEmpty())
        return false;
    const QImage src = croppedSource();
    if (src.isNull() || src.size() != composed.size())
        return false;
    return applyDetailEdit(composed);
}

void IdPhotoPage::updateSpecUi()
{
    const algo::IdSpec &spec = currentSpec();
    const QSize px = algo::specPixelSize(spec);
    specInfo_->setText(IdPhotoPage::tr("%1 × %2 mm · %3 × %4 px @%5dpi<br>"
                                       "脸颊宽度 %6 mm · 头顶距离 %7 mm<br>常用底色：%8")
                           .arg(spec.mmW)
                           .arg(spec.mmH)
                           .arg(px.width())
                           .arg(px.height())
                           .arg(spec.dpi)
                           .arg(spec.faceMm)
                           .arg(spec.headMm)
                           .arg(bgHintChips(spec.bgColors)));
    srcTitleBase_ = IdPhotoPage::tr("预览 · %1  %2 × %3 px")
                       .arg(algo::specDisplayName(spec))
                       .arg(px.width())
                       .arg(px.height());
    srcPane_->setTitle(srcTitleBase_);
    // 裁剪比例锁定：换规格立刻生效（单画布无毫米标尺，规格 dpi 只进成品文件元数据）
    if (px.height() > 0)
        srcCanvas_->setCropAspect(double(px.width()) / px.height());
    syncRowColLimits();
}

// 信号由调用方决定是否阻断 —— reloadSpecs / onResetParams 里的重建不该触发 onSpecChanged 的换规格副作用。
void IdPhotoPage::refillSpecCombo()
{
    if (!spec_)
        return;
    const QString saved = specId_;
    const QSignalBlocker block(spec_);
    spec_->clear();
    for (const algo::IdSpec &s : specs_)
        spec_->addItem(algo::specDisplayName(s), s.id);
    const int idx = spec_->findData(saved);
    spec_->setCurrentIndex(idx >= 0 ? idx : (spec_->count() > 0 ? 0 : -1));
}

void IdPhotoPage::onSpecChanged()
{
    const QString id = spec_->currentData().toString();
    if (id.isEmpty() || id == specId_)
        return;
    specId_ = id;
    updateSpecUi();
    if (curPath_ != QString()) {
        item(curPath_).crop = {};
    }
    onParamChanged();
    pushUndo(IdPhotoPage::tr("切换规格"));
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
    double h = img.height() * 0.96;
    double w = h * aspect;
    if (w > img.width() * 0.96) {
        w = img.width() * 0.96;
        h = w / aspect;
    }
    const double left = (img.width() - w) / 2.0;
    const double top = (img.height() - h) * 0.42;
    it.crop = QRectF(left, top, w, h);
}

// 门禁驱动口（见头文件）：钉一个已知裁剪框，**不记撤销步**（探针要的是状态，不是「用户动作」）；只要求已选中图片（base 可为空 —— skingate 用假路径验区域平移这类纯状态断言）。
void IdPhotoPage::setCropRectForGate(const QRectF &rect)
{
    if (curPath_.isEmpty())
        return;
    item(curPath_).crop = rect;
    onParamChanged();
}

void IdPhotoPage::onAutoCrop()
{
    if (!applyAutoCrop())
        return;
    pushUndo(IdPhotoPage::tr("自动裁切"));
}

bool IdPhotoPage::applyAutoCrop()
{
    if (curPath_.isEmpty() || item(curPath_).base.isNull())
        return false;
    Item &it = item(curPath_);
    const algo::IdSpec &spec = currentSpec();
    // 摆框不看当前画布比例 —— 裁剪框比例由规格像素决定，两者本就一致（updateSpecUi 已锁 aspect）。
    const QRectF est = algo::estimateHeadCrop(it.base, algo::specPixelSize(spec),
                                              algo::specFacePx(spec), algo::specHeadPx(spec));
    it.crop = est.isEmpty() ? it.crop : est;
    if (it.crop.isEmpty())
        ensureDefaultCrop();
    onParamChanged();
    return true;
}

// 「手动裁切」——原版 PM_PhotoCut → Item_Manual → TFRM_FRAMECUT（套框裁切工具）。
void IdPhotoPage::onManualCut()
{
    if (!editEntryGuard())
        return;
    Item &it = item(curPath_);
    const algo::IdSpec &spec = currentSpec();
    const QSize px = algo::specPixelSize(spec);
    const double aspect = (px.height() > 0) ? double(px.width()) / double(px.height()) : 1.0;
    // 已有裁剪框时预置进对话框（= 在当前框基础上微调）；原版是破坏性裁剪，重开工具时框自然落在已裁的图上 —— 预置当前框等效复刻这一体验。
    idui::FrameCutDialog dlg(it.base, aspect, it.crop, this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    applyManualCrop(dlg.cropRect());
}

// 门禁驱动口（tools/framecutgate.cpp）：把「套框裁切工具」的结果落到裁剪框；与对话框的确定按钮走同一条路径（对话框只算矩形，落地全在这里）。
void IdPhotoPage::applyManualCrop(const QRect &rect)
{
    if (rect.isEmpty() || curPath_.isEmpty() || item(curPath_).base.isNull())
        return;
    Item &it = item(curPath_);
    const QRect img(0, 0, it.base.width(), it.base.height());
    const QRect r = rect.intersected(img);
    if (r.isEmpty())
        return;
    it.crop = QRectF(r);
    onParamChanged();
    // 每次落地记一步（重复落同一框会被 push 的 sameAs 判据跳过）
    pushUndo(IdPhotoPage::tr("手动裁切"));
}

void IdPhotoPage::onOneClick()
{
    if (curPath_.isEmpty()) {
        QMessageBox::information(this, IdPhotoPage::tr("一键完成"),
                                 IdPhotoPage::tr("请先在左侧选择人像照片"));
        return;
    }
    if (basePending())
        return;   // 解码窗口内入口保持可点，等同禁用：原图没落地就做不了自动裁切、也记不了撤销步
    autoWb_->setChecked(true);
    if (!curPath_.isEmpty())
        item(curPath_).matting = true;   // 原版一键完成含自动抠图；无独立开关
    bgKind_ = int(algo::IdBgKind::Color);
    const QRgb defBg = algo::specDefaultBg(currentSpec());
    bgColor_ = defBg != 0 ? defBg : qRgb(255, 255, 255);
    syncBgButtons();
    applyAutoCrop();
    onParamChanged();
    pushUndo(IdPhotoPage::tr("一键完成"));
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
    // 单飞：上一条全管线还在池里跑时不再叠加任务（落地后按 pending 补跑最新的）。
    if (previewRunning_) {
        previewPending_ = true;
        return;
    }
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;
    // 有裁剪框 ⇒ 预览 = 保存同一管线（裁剪源 + 规格像素出图），所见即所得 —— 手动/自动裁切确定后画布直接呈现裁剪后的成品（原版裁剪是破坏性的，裁完预览就是裁后图）。
    const QImage base = it.crop.isEmpty() ? it.base : croppedSource();
    if (base.isNull())
        return;
    algo::IdPhotoParams p = pipelineParams();
    if (it.crop.isEmpty())
        p.outPx = base.size();
    // AI matte 供给：缓存命中（键 = 当前裁剪框）直接带上；未命中由池线程推理，产出经 watcher 落缓存。
    QImage matte;
    if (p.aiMatting && it.aiMatteValid && it.aiMatteKey == it.crop)
        matte = it.aiMatte;
    aiPreviewPath_ = curPath_;   // 防抖期间换图 ⇒ 落地结果不属于当前照片，不写缓存
    previewRunning_ = true;
    previewWatcher_.setFuture(QtConcurrent::run([base, p, matte]() mutable {
        PreviewOut out;
        algo::IdPhotoParams pp = p;
        if (pp.aiMatting && matte.isNull()) {
            QString err;
            out.matte = algo::aiMatteFor(base, &err);
            out.aiError = err;
            pp.aiMatte = out.matte;
        } else {
            pp.aiMatte = matte;
        }
        out.image = algo::runIdPipeline(base, pp, &out.applied);
        return out;
    }));
}

void IdPhotoPage::syncRowColLimits()
{
    const algo::IdSpec &spec = currentSpec();
    const QSize cell = algo::specPixelSize(spec);
    const algo::SheetParams sp = sheetParams();
    const QSize paper = algo::paperSizePx(sp, spec.dpi);
    const QSize grid = algo::maxGrid(
        paper, cell,
        qMax(0, qRound(sp.gapXMm * spec.dpi / 25.4)),
        qMax(0, qRound(sp.gapYMm * spec.dpi / 25.4)));
    cols_ = qMin(cols_, qMin(20, grid.width()));
    rows_ = qMin(rows_, qMin(20, grid.height()));
}

void IdPhotoPage::syncBgButtons()
{
    for (const auto &sw : bgSwatches_)
        sw.second->setStyleSheet(cardSwatchStyle(sw.first, true, sw.first == bgColor_));
}


// 换底动作（色板 / 类型 / 渐变色 / 方向）的公共入口：等价原版「纯色背景替换」里的选色 —— 本图抠图随即开启（原版没有常驻抠图开关，抠图只随换底动作与一键完成发生）。
void IdPhotoPage::onBgChanged()
{
    if (!curPath_.isEmpty() && !item(curPath_).aiMatting)
        item(curPath_).matting = true;
    onParamChanged();
}

// 「AI复杂背景」（复刻原版 PM_Back → Item_ComBack 点击即处理）：checkable 切换本图 AI 抠图；运行时/模型缺失时提示并拒绝开启（原版 ComBack.exe 不在场同样无事发生）。
void IdPhotoPage::onAiBack()
{
    if (!editEntryGuard())
        return;
    Item &it = item(curPath_);
    if (it.aiMatting) {
        it.aiMatting = false;
        it.matting = it.aiPrevMatting;
    } else {
        const QStringList missing = algo::aiMatteMissing();
        if (!missing.isEmpty()) {
            aiBackBtn_->setChecked(false);
            QMessageBox::warning(this, IdPhotoPage::tr("AI复杂背景"), missing.join(QLatin1Char('\n')));
            return;
        }
        it.aiPrevMatting = it.matting;
        it.aiMatting = true;
        it.matting = true;
    }
    onParamChanged();
    // 开与关都记一步（重复切到同一状态会被 push 的 sameAs 判据跳过）
    pushUndo(IdPhotoPage::tr("AI复杂背景"));
}

// AI matte 供给（保存/排版路径）：命中缓存直接用；未命中同步推理一次（预览路径在池线程异步供给）；失败返回空图 ⇒ 管线回退泛洪，并把原因弹给用户（保存路径不该无声降级）。
QImage IdPhotoPage::ensureAiMatte(const QImage &cropped)
{
    Item &it = item(curPath_);
    if (it.aiMatteValid && it.aiMatteKey == it.crop)
        return it.aiMatte;
    QString err;
    const QImage m = algo::aiMatteFor(cropped, &err);
    it.aiMatte = m;
    it.aiMatteValid = !m.isNull();
    it.aiMatteKey = it.crop;
    if (m.isNull() && !err.isEmpty())
        QMessageBox::warning(this, IdPhotoPage::tr("AI复杂背景"), err);
    return m;
}

// 产品管线参数（保存/排版）：预览同款参数 + AI matte 供给（预览在池线程异步推理，这里同步）。
algo::IdPhotoParams IdPhotoPage::productParams(const QImage &cropped)
{
    algo::IdPhotoParams p = pipelineParams();
    if (p.aiMatting)
        p.aiMatte = ensureAiMatte(cropped);
    return p;
}

// 「保存」：弹系统保存窗口（jpg/png），默认名 = 源文件名_规格名_宽x高；同名覆盖由系统窗口自己确认。
void IdPhotoPage::onSave()
{
    if (curPath_.isEmpty()) {
        QMessageBox::information(this, IdPhotoPage::tr("保存成品"),
                                 IdPhotoPage::tr("请先在左侧选择人像照片"));
        return;
    }
    if (croppedSource().isNull())
        return;
    const QString dir = saveDir_.isEmpty() ? outputDir() : saveDir_;
    const QString start = dir + QLatin1Char('/') + defaultSaveStem() + QStringLiteral(".jpg");
    QString chosenFilter;
    const QString path = QFileDialog::getSaveFileName(
        this, IdPhotoPage::tr("保存成品"), QDir::toNativeSeparators(start),
        IdPhotoPage::tr("JPG 图片 (*.jpg);;PNG 图片 (*.png)"), &chosenFilter);
    if (path.isEmpty())
        return;
    const QString ext = chosenFilter.contains(QStringLiteral("*.png"))
                            ? QStringLiteral("png")
                            : QStringLiteral("jpg");
    const QString target = ensureImageExt(path, ext);
    if (!savePhotoAs(target))
        return;
    saveDir_ = QFileInfo(target).absolutePath();
    saveSettings();
}

// 落盘（onSave 与门禁共用）：jpg 按规格自带大小上限二分出能塞进上限的最高质量（G5 口径），png 无损直写（上限对它没有意义）。
bool IdPhotoPage::savePhotoAs(const QString &path)
{
    const QImage cropped = croppedSource();
    if (cropped.isNull())
        return false;
    QImage photo = algo::runIdPipeline(cropped, productParams(cropped));
    if (photo.isNull()) {
        QMessageBox::warning(this, IdPhotoPage::tr("保存成品"), IdPhotoPage::tr("成品生成失败"));
        return false;
    }
    const algo::IdSpec &spec = currentSpec();
    const int dpm = qRound(spec.dpi / 0.0254);
    photo.setDotsPerMeterX(dpm);
    photo.setDotsPerMeterY(dpm);

    const QString suffix = QFileInfo(path).suffix().toLower();
    int quality = -1;   // 非 jpg 交给 Qt 默认（png 不看质量）
    if (suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")) {
        quality = 100;
        const int limitKb = algo::sizeLimitKb(spec.sizeLimit);
        if (limitKb > 0)
            quality = algo::encodeQualityForLimit(photo, limitKb);
    }
    // 只有真写成功了才把列表项标绿 —— 写失败（文件被占用 / 目录不可写）还亮绿灯，用户会误以为已保存。
    if (!algo::saveImage(photo, path, quality)) {
        QMessageBox::warning(this, IdPhotoPage::tr("保存失败"),
                             QDir::toNativeSeparators(path));
        files_->setStatusColor(curPath_, QColor(theme::kWarning));   // 主题只有成功/警告两档
        return false;
    }
    files_->setStatusColor(curPath_, QColor(theme::kSuccess));
    return true;
}

// 「打印排版设置…」（复刻 TFRM_PRINTSETUP）：纸张/间距/号码/底版/设置集；确定后整份 SheetParams 回写页面。
bool IdPhotoPage::openPrintSetupDialog()
{
    const algo::IdSpec &spec = currentSpec();
    QImage photo;
    if (QImage cropped = croppedSource(); !cropped.isNull())
        photo = algo::runIdPipeline(cropped, productParams(cropped));
    if (photo.isNull()) {
        const QSize px = algo::specPixelSize(spec);
        if (px.width() > 0 && px.height() > 0) {
            photo = QImage(px, QImage::Format_RGB32);
            photo.fill(Qt::white);
        }
    }
    const double wmm = spec.mmW > 0 ? spec.mmW
                       : (spec.pxW > 0 && spec.dpi > 0 ? spec.pxW * 25.4 / spec.dpi : 0.0);
    const double hmm = spec.mmH > 0 ? spec.mmH
                       : (spec.pxH > 0 && spec.dpi > 0 ? spec.pxH * 25.4 / spec.dpi : 0.0);
    idui::PrintSetupDialog dlg(specsDir(), spec.id, spec.name, wmm, hmm,
                               photo, spec.dpi, sheetParams(), printerName_, this);
    if (dlg.exec() != QDialog::Accepted)
        return false;
    applySheetParams(dlg.params());
    printerName_ = dlg.printerName();
    saveSettings();
    return true;
}

// 「打印」：直接进排版预览窗 —— 窗内可改排版设置（就地重排）、打印或保存整版图。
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
    const algo::IdSpec &spec = currentSpec();
    const QImage photo = algo::runIdPipeline(cropped, productParams(cropped));
    if (photo.isNull())
        return;

    // 纸面重排：排版设置一改就按最新参数重排。
    const auto renderSheet = [this, photo, spec]() -> QImage {
        return algo::layoutSheet(photo, sheetParams(), spec.dpi);
    };
    auto sheet = std::make_shared<QImage>(renderSheet());
    if (sheet->isNull())
        return;

    QDialog dialog(this);
    dialog.setWindowTitle(IdPhotoPage::tr("排版打印"));
    auto *lay = new QVBoxLayout(&dialog);
    auto *preview = new QLabel;
    preview->setAlignment(Qt::AlignCenter);
    const auto showSheet = [preview](const QImage &img) {
        preview->setPixmap(QPixmap::fromImage(img).scaledToWidth(
            std::min(760, QGuiApplication::primaryScreen()
                              ? int(QGuiApplication::primaryScreen()->availableGeometry().width() * 0.6)
                              : 760),
            Qt::SmoothTransformation));
    };
    showSheet(*sheet);
    lay->addWidget(preview);

    auto *btns = new QDialogButtonBox;
    // 排版设置入口（原先在参数区「输出」卡里）：纸张/间距/号码/底版都在这里改，改完预览就地重排。
    auto *setupBtn = btns->addButton(IdPhotoPage::tr("排版设置"), QDialogButtonBox::ActionRole);
    setupBtn->setObjectName(QStringLiteral("Btn_PrintSetup"));   // 门禁（sheetgate）按它定位
    setupBtn->setAccessibleName(IdPhotoPage::tr("打印排版设置"));
    auto *mainBtn = btns->addButton(IdPhotoPage::tr("打印"), QDialogButtonBox::AcceptRole);
    auto *saveSheetBtn = btns->addButton(IdPhotoPage::tr("保存排版图"),
                                         QDialogButtonBox::ActionRole);
    btns->addButton(IdPhotoPage::tr("关闭"), QDialogButtonBox::RejectRole);
    // 默认键 = 主动作（回车直接打印）；设置钮只做入口，别抢焦点
    setupBtn->setAutoDefault(false);
    saveSheetBtn->setAutoDefault(false);
    mainBtn->setDefault(true);
    connect(btns, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    lay->addWidget(btns);

    connect(setupBtn, &QPushButton::clicked, &dialog, [&] {
        if (!openPrintSetupDialog())
            return;
        *sheet = renderSheet();
        if (!sheet->isNull())
            showSheet(*sheet);
    });
    connect(mainBtn, &QPushButton::clicked, &dialog, [&] {
        ui::printImageCentered(&dialog, *sheet, IdPhotoPage::tr("打印排版"), printerName_);
    });
    connect(saveSheetBtn, &QPushButton::clicked, &dialog, [&] {
        const QString dir = saveDir_.isEmpty() ? outputDir() : saveDir_;
        const QString path = QFileDialog::getSaveFileName(
            &dialog, IdPhotoPage::tr("保存排版图"),
            QDir::toNativeSeparators(dir + QLatin1Char('/')
                                     + IdPhotoPage::tr("证件照排版_%1.png").arg(spec.name)),
            IdPhotoPage::tr("PNG 图片 (*.png);;JPG 图片 (*.jpg)"));
        if (path.isEmpty())
            return;
        if (!sheet->save(path))
            QMessageBox::warning(&dialog, IdPhotoPage::tr("保存失败"), path);
    });

    dialog.exec();
}
