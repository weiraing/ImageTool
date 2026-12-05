// SeamPage 的实现分片 ① —— 骨架装配 / 切图装载 / 涂刷状态 / 批量运行。
// ⚠️ 异步纪律（全库同一条）：工作线程只碰值拷贝，落地段 QPointer 判活 + 路径/代次比对。

#include "features/seam/ui/SeamPage.h"

#include "core/io/ImageIO.h"
#include "features/edit/Inpaint.h"
#include "features/edit/ui/EditCanvas.h"
#include "features/seam/SeamCarve.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ImageListPanel.h"

#include <QAbstractButton>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

using namespace seam;

namespace {

// 涂刷作用层序号与叠加色（与 SeamPageCards.cpp 的分片常量同值；各自匿名命名空间内定义）。
constexpr int kLayerProtect = 0, kLayerRemove = 1;
QColor layerTint(int id)
{
    if (id == kLayerRemove)
        return QColor(255, 60, 60);
    if (id == kLayerProtect)
        return QColor(0x2E, 0x9E, 0x5B);
    return QColor(0x9A, 0xA0, 0xA6);
}

QString outputDirFor(const QString &sourcePath)
{
    return sourcePath.isEmpty() ? QDir::currentPath() : QFileInfo(sourcePath).absolutePath();
}

void setSpinQuietly(QSpinBox *spin, int value)
{
    const QSignalBlocker guard(spin);
    spin->setValue(value);
}

void setPercentQuietly(QSlider *slider, QSpinBox *spin, int value)
{
    const QSignalBlocker guard(slider);
    slider->setValue(value);
    setSpinQuietly(spin, value);
}

} // namespace

SeamPage::SeamPage(QWidget *parent)
    : SidebarPage(tr("内容感知缩放"), parent)
{
    setShellModule(binder_.module());
    buildParamPages();
    buildActions();
    buildWorkArea();
    binder_.captureDefaults();
    wireSignals();
    binder_.apply(binder_.load());
    if (sequentialMode_)
        sequentialMode_->setEnabled(!(fastMode_ && fastMode_->isChecked()));

    syncBrushRadius();
    syncScaleRows();
    refreshAnnotActions();
}

void SeamPage::refreshAnnotActions()
{
    if (!clearAnnotBtn_)
        return;
    const MaskPair pair = masks_.value(curPath_);
    const bool painted = [&pair] {
        return (!pair.protect.isNull() && !algo::maskIsEmpty(pair.protect))
            || (!pair.remove.isNull() && !algo::maskIsEmpty(pair.remove));
    }();
    clearAnnotBtn_->setEnabled(!curPath_.isEmpty() && painted);

    const bool hasLayer = activeLayer_ >= 0;
    if (selectGroup_) {
        for (QAbstractButton *b : selectGroup_->buttons())
            b->setEnabled(hasLayer);
    }
    if (brushRow_)
        brushRow_->setEnabled(hasLayer);

    if (canvas_ && hasLayer != lastHasLayer_) {
        lastHasLayer_ = hasLayer;
        canvas_->setMaskEditing(hasLayer);
        const int sel = selectGroup_ ? selectGroup_->checkedId() : -1;
        if (hasLayer && sel >= 0)
            canvas_->setSelectTool(EditCanvas::SelectTool(sel));
        else
            canvas_->setIdleCursor(Qt::ArrowCursor);
    }
}

void SeamPage::buildParamPages()
{
    addControlTab(tr("参数"));
    buildScaleCard();
    buildAnnotateCard();
    buildOptionCard();
}

seam::Params SeamPage::paramsFromUi() const
{
    seam::Params p;
    p.mode = ScaleMode::Percent;
    p.percW = percW_->value();
    p.percH = percH_->value();
    p.pixW = 0;
    p.pixH = 0;
    p.faceProtect = faceProtect_->isChecked();
    p.textDetect = textDetect_ && textDetect_->isChecked();
    p.fastMode = fastMode_ && fastMode_->isChecked();
    p.sequential = sequentialMode_ && sequentialMode_->isChecked();
    return p;
}

void SeamPage::buildActions()
{
    runBtn_ = addAction(tr("开始处理"), QStringLiteral("run"),
                        tr("逐张处理并只在画布预览；点「保存结果」才写盘"));
    connect(runBtn_, &QPushButton::clicked, this, [this] {
        if (batchRunning()) {
            if (runCancel_)
                runCancel_->store(true);
            return;
        }
        onRun();
    });
    // 与形状拼图页同位置：主操作右侧是「保存结果」。
    saveBtn_ = addAction(tr("保存结果"), QStringLiteral("save"),
                         tr("把当前预览里的处理结果另存为 PNG/JPEG"));

    // runBtn_ 同时进图门控与就绪门控两条链 —— refreshActionState 的就绪段后跑、会覆盖前者的结果，
    // 所以就绪谓词里要含 hasImages()，否则空态下按钮会被它点亮（actiongate 的 empty/cleared 段当场红）。
    requireImagesFor({runBtn_});
    requireReadyFor(runBtn_, [this] { return hasImages(); });
    // 保存只在画布显示的是处理结果时可用（切图后画布回到原图，保存钮跟着灰掉）。
    requireReadyFor(saveBtn_, [this] {
        return hasImages() && currentProcessed_
               && !(sourceToggleBtn_ && sourceToggleBtn_->isChecked());
    });

    addResetAction(tr("把全部参数恢复为软件初始值。\n涂刷标注会保留。"));
}

void SeamPage::buildWorkArea()
{
    files_ = new ImageListPanel;
    // 底部横条口径（与超分/形状页一致）：工具条并入标题行，高度全部让给缩略图。
    files_->setCompactToolbar(true);
    // 本页整份列表批量处理，没有「只处理当前这张」的语义（同形状拼图页）。
    files_->setScopeSelectorVisible(false);

    auto *center = new QWidget;
    auto *box = new QVBoxLayout(center);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(8);

    // 涂刷画布 = EditCanvas（掩码涂刷/圆环光标/空态投放全套复用编辑页基础设施）。
    // ⚠️ 走 CanvasPane 的泛化 QWidget 重载：缩放钮不自动带，标题行自挂两颗（见下）。
    canvas_ = new EditCanvas;
    canvas_->setObjectName(QStringLiteral("SeamPreviewCanvas"));
    canvas_->setIdleCursor(Qt::CrossCursor);
    canvas_->setSelectTool(EditCanvas::SelectTool::Rect);
    pane_ = new CanvasPane(tr("预览"), canvas_);
    pane_->setHeadHeight(theme::kTallPaneHead);
    pane_->setHeadSpacing(0);
    pane_->setHeadVShift(1);
    pane_->setHeadPadding(12);
    box->addWidget(pane_, 1);

    // 适应窗口 / 1:1：泛化重载不带缩放联动，这里手动接 EditCanvas 的同族 API。
    // 口径同形状拼图页标题行：ViewModeBtn 平底 30×30、20px 字形、ActionRow 包裹；
    // 墨色显式取主文字色（不传色会落到 autoIconColor 的钢蓝，与形状页同排钮不一致）。
    const auto headButton = [&](QToolButton *btn, const QString &glyph,
                                const QString &acc, const QString &tip) {
        btn->setObjectName(QStringLiteral("ViewModeBtn"));
        btn->setIconSize(QSize(20, 20));
        btn->setIcon(theme::icon(glyph, 20, QColor(theme::kText)));
        btn->setFixedSize(30, 30);
        btn->setToolTip(tip);
        btn->setAccessibleName(acc);
        btn->setCursor(Qt::PointingHandCursor);
        return btn;
    };
    fitBtn_ = headButton(new QToolButton, QStringLiteral("fitFrame"),
                         tr("适应窗口"), tr("缩放到放进画布"));
    oneToOneBtn_ = headButton(new QToolButton, QStringLiteral("actualSize"),
                              QStringLiteral("1:1"), tr("按原始像素显示"));
    sourceToggleBtn_ = headButton(new QToolButton, QStringLiteral("imageSwap"),
                                  tr("查看原图"), tr("点击切换原图 / 处理结果"));
    sourceToggleBtn_->setCheckable(true);
    QIcon toggleIcon;
    toggleIcon.addPixmap(theme::icon(QStringLiteral("imageSwap"), 20,
                                     QColor(theme::kText)).pixmap(20, 20),
                         QIcon::Normal, QIcon::Off);
    toggleIcon.addPixmap(theme::icon(QStringLiteral("imageSwap"), 20,
                                     QColor(Qt::white)).pixmap(20, 20),
                         QIcon::Normal, QIcon::On);
    sourceToggleBtn_->setIcon(toggleIcon);
    sourceToggleBtn_->setEnabled(false);
    showSeamsBtn_ = headButton(new QToolButton, QStringLiteral("showSeams"),
                               tr("接缝高亮"),
                               tr("实时高亮接缝"));
    showSeamsBtn_->setCheckable(true);
    showSeamsBtn_->setChecked(true);
    QIcon seamIcon;
    seamIcon.addPixmap(theme::icon(QStringLiteral("showSeams"), 20,
                                   QColor(theme::kText)).pixmap(20, 20),
                       QIcon::Normal, QIcon::Off);
    seamIcon.addPixmap(theme::icon(QStringLiteral("showSeams"), 20,
                                   QColor(Qt::white)).pixmap(20, 20),
                       QIcon::Normal, QIcon::On);
    showSeamsBtn_->setIcon(seamIcon);
    // ⚠️ 包一层 ActionRow：行容器吃 addHeadWidget 的行高（40），钮自己保持 30 居中。
    auto *headRow = new QWidget;
    headRow->setObjectName(QStringLiteral("ActionRow"));
    auto *headLay = new QHBoxLayout(headRow);
    headLay->setContentsMargins(0, 0, 0, 0);
    headLay->setSpacing(4);
    // 缩放两钮永远占行尾；其余标题键排在左侧（同 CanvasPane 的 addHeadWidget 口径）。
    headLay->addWidget(sourceToggleBtn_, 0, Qt::AlignVCenter);
    headLay->addWidget(showSeamsBtn_, 0, Qt::AlignVCenter);
    headLay->addWidget(fitBtn_, 0, Qt::AlignVCenter);
    headLay->addWidget(oneToOneBtn_, 0, Qt::AlignVCenter);
    pane_->addHeadWidget(headRow);

    // 画布下方信息条（独立一行，不压在图上）：状态自动上浮主窗口标题。
    canvasBar_ = new CanvasInfoBar(tr("添加图片 → 调尺寸 → 开始处理"), this);
    canvasBar_->hide();

    // 缝裁中间帧直接换掉画布里的图（不叠预览窗、不摆进度件）；停止入口留在动作条。

    // 空态两种交互接到页面级信号（makeCanvasPane 对 ImageCanvas 做的事，这里手动接）。
    connect(canvas_, &EditCanvas::openRequested, this, &SeamPage::openImagesRequested);
    connect(canvas_, &EditCanvas::filesDropped, this, &SeamPage::filesDropped);

    buildSidebarWorkArea(center, files_);
}

void SeamPage::wireSignals()
{
    // 跑批冻结：单张动作 + 参数重置 + 左侧照片列表（口径同马赛克页，登记在 wireSignals
    // —— 此时 buildWorkArea 已把 files_ 建好）。
    setBatchTargets({runBtn_, saveBtn_, resetAction()}, files_);

    connect(files_, &ImageListPanel::imageChanged, this, &SeamPage::syncPreview);
    connect(files_, &ImageListPanel::imagesChanged, this, [this](const QStringList &images) {
        // 标注跟图走：列表里已不存在的路径直接丢（防止 QHash 无限增长）。
        QSet<QString> alive(images.cbegin(), images.cend());
        for (auto it = masks_.begin(); it != masks_.end();) {
            if (!alive.contains(it.key()))
                it = masks_.erase(it);
            else
                ++it;
        }
        for (auto it = results_.begin(); it != results_.end();) {
            if (!alive.contains(it.key()))
                it = results_.erase(it);
            else
                ++it;
        }
        if (!curPath_.isEmpty() && !alive.contains(curPath_)) {
            curPath_.clear();
            currentProcessed_ = false;
            sourceOriginal_ = QImage();
            resultImage_ = QImage();
            if (sourceToggleBtn_) {
                sourceToggleBtn_->blockSignals(true);
                sourceToggleBtn_->setChecked(false);
                sourceToggleBtn_->setEnabled(false);
                sourceToggleBtn_->blockSignals(false);
            }
            canvas_->setImage(QImage());
            canvas_->clearMask();
            refreshActionState();
            refreshAnnotActions();
        }
    });

    // 涂刷：掩码变了就回写当前层；maskCommitted 不进撤销（本页无撤销栈，标注是工作状态）。
    connect(canvas_, &EditCanvas::maskChanged, this, &SeamPage::storeMaskToLayer);

    connect(layerGroup_, &QButtonGroup::buttonClicked, this, [this](QAbstractButton *b) {
        const int id = layerGroup_->id(b);
        if (id == activeLayer_) {
            storeMaskToLayer();
            activeLayer_ = -1;
            // exclusive 组不允许点掉最后一个选中，临时关掉才能全取消。
            layerGroup_->setExclusive(false);
            b->setChecked(false);
            layerGroup_->setExclusive(true);
            syncMaskToCanvas();
            refreshAnnotActions();
        } else {
            setActiveLayer(id);
        }
    });
    connect(selectGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        canvas_->setSelectTool(EditCanvas::SelectTool(id));
        syncScaleRows();   // 画笔大小行随画笔显隐
    });
    connect(percW_, &QSlider::valueChanged, this, [this](int v) {
        if (percSpinW_)
            setSpinQuietly(percSpinW_, v);
        syncScaleRows();
    });
    connect(percH_, &QSlider::valueChanged, this, [this](int v) {
        if (percSpinH_)
            setSpinQuietly(percSpinH_, v);
        syncScaleRows();
    });
    connect(percSpinW_, &QSpinBox::valueChanged, this, [this](int v) {
        if (percW_)
            setPercentQuietly(percW_, percSpinW_, v);
        syncScaleRows();
        touchParams();
    });
    connect(percSpinH_, &QSpinBox::valueChanged, this, [this](int v) {
        if (percH_)
            setPercentQuietly(percH_, percSpinH_, v);
        syncScaleRows();
        touchParams();
    });
    connect(brushSize_, &QSlider::valueChanged, this, [this] { syncBrushRadius(); });
    connect(canvas_, &EditCanvas::zoomChanged, this, &SeamPage::syncBrushRadius);
    connect(clearAnnotBtn_, &QPushButton::clicked, this, [this] { clearCurrentMasks(); });
    connect(saveBtn_, &QPushButton::clicked, this, &SeamPage::onSaveResult);

    connect(fitBtn_, &QToolButton::clicked, canvas_, &EditCanvas::fitView);
    connect(oneToOneBtn_, &QToolButton::clicked, canvas_, &EditCanvas::actualSize);
    connect(sourceToggleBtn_, &QToolButton::toggled, this, [this](bool on) {
        const bool usable = !sourceOriginal_.isNull() && !resultImage_.isNull();
        if (on && !usable) {
            sourceToggleBtn_->blockSignals(true);
            sourceToggleBtn_->setChecked(false);
            sourceToggleBtn_->blockSignals(false);
            return;
        }
        if (usable) {
            canvas_->setImage(on ? sourceOriginal_ : resultImage_);
            canvas_->fitView();
        }
        canvasBar_->setInfo(on ? tr("当前显示原图；点击切回处理结果")
                               : tr("当前显示处理结果；点击查看原图"));
        refreshActionState();
    });

    if (fastMode_)
        connect(fastMode_, &QCheckBox::toggled, this, [this](bool on) {
            if (sequentialMode_)
                sequentialMode_->setEnabled(!on);
            refreshActionState();
        });

    // ⚠️⚠️ binder 只登记「键 ↔ 控件」不会自己存盘 —— 少了这段参数改完等于没改。
    // 口径：连续型走 300ms 防抖；离散型立即写（bindValue 型组在 idClicked 里写）。
    setupParamSaving();
    const QVector<QWidget *> bound = binder_.boundWidgets();
    for (QWidget *w : bound) {
        if (auto *slider = qobject_cast<QSlider *>(w)) {
            connect(slider, &QSlider::valueChanged, this, [this](int) { touchParams(); });
        } else if (auto *spin = qobject_cast<QSpinBox *>(w)) {
            connect(spin, &QSpinBox::valueChanged, this, [this](int) { touchParams(); });
        } else if (auto *check = qobject_cast<QCheckBox *>(w)) {
            connect(check, &QCheckBox::toggled, this, [this](bool) { saveSettings(); });
        } else if (auto *combo = qobject_cast<QComboBox *>(w)) {
            connect(combo, &QComboBox::currentIndexChanged, this,
                    [this](int) { saveSettings(); });
        } else if (auto *edit = qobject_cast<QLineEdit *>(w)) {
            connect(edit, &QLineEdit::textChanged, this, [this] { saveSettings(); });
        }
    }
}

void SeamPage::saveSettings()
{
    binder_.save();
}

void SeamPage::onResetParams()
{
    binder_.reset(this, tr("内容感知缩放"));
    syncScaleRows();
}

// ═══ 尺寸行 ═══

void SeamPage::syncBrushRadius()
{
    if (!canvas_ || !brushSize_)
        return;
    const double z = qMax(canvas_->zoom(), 1e-6);
    const int r = int(std::lround(brushSize_->value() / (2.0 * z)));
    canvas_->setBrushRadius(qMax(1, r));
}

void SeamPage::syncScaleRows()
{
    const int sel = selectGroup_ ? selectGroup_->checkedId() : -1;
    if (brushRow_)
        brushRow_->setVisible(sel == int(EditCanvas::SelectTool::Brush));

    const QImage img = canvas_->image();
    const bool hasImg = !img.isNull();

    // 目标尺寸提示：当前图 → 目标（目标 = 当前就提醒该调尺寸）。
    if (targetHint_) {
        if (!hasImg) {
            targetHint_->setText(tr("打开图片后显示目标尺寸。"));
        } else if (currentProcessed_) {
            targetHint_->setText(tr("处理结果 %1 × %2。")
                                     .arg(img.width()).arg(img.height()));
        } else {
            const QSize target = seam::targetSize(
                img.size(), ScaleMode::Percent,
                percW_->value(), percH_->value(), 0, 0);
            if (target == img.size())
                targetHint_->setText(tr("当前图目标尺寸 = 原尺寸；调完宽高再开始处理。"));
            else
                targetHint_->setText(tr("当前 %1 × %2 → 目标 %3 × %4。")
                                         .arg(img.width()).arg(img.height())
                                         .arg(target.width()).arg(target.height()));
        }
    }
}

// ═══ 画布装载（全分辨率；掩码必须与图同尺寸）═══

void SeamPage::syncPreview(const QString &path)
{
    if (curPath_ == path)
        return;
    curPath_ = path;
    currentProcessed_ = results_.contains(path) && !results_.value(path).isNull();
    sourceOriginal_ = QImage();
    resultImage_ = currentProcessed_ ? results_.value(path) : QImage();
    if (sourceToggleBtn_) {
        sourceToggleBtn_->blockSignals(true);
        sourceToggleBtn_->setChecked(false);
        sourceToggleBtn_->setEnabled(false);
        sourceToggleBtn_->blockSignals(false);
    }
    refreshActionState();
    refreshAnnotActions();
    if (path.isEmpty()) {
        canvas_->setImage(QImage());
        canvas_->clearMask();
        syncScaleRows();
        return;
    }
    if (currentProcessed_) {
        canvas_->setImage(resultImage_);
        canvas_->fitView();
        syncMaskToCanvas();
        syncScaleRows();
        canvasBar_->setInfo(tr("%1  ·  已处理 %2 × %3；点「保存结果」落盘")
                                .arg(QFileInfo(path).fileName())
                                .arg(resultImage_.width()).arg(resultImage_.height()));
    }

    const QPointer<SeamPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        QImage img = algo::loadImage(path);
        if (!img.isNull())
            img = img.convertToFormat(QImage::Format_ARGB32);
        // 投递给 qApp 而不是 self：QPointer 判空之后、传参之前仍可能刚好析构（全库口径）。
        QMetaObject::invokeMethod(qApp, [self, path, img] {
            if (!self || self->curPath_ != path)
                return;   // 迟到的解码：期间用户已切到别的图
            // 原图快照只在这里写：重跑时画布可能正显示上一次结果，不能拿它当原图。
            self->sourceOriginal_ = img;
            if (self->currentProcessed_) {
                const bool showSource = self->sourceToggleBtn_
                                        && self->sourceToggleBtn_->isChecked() && !img.isNull();
                self->canvas_->setImage(showSource ? img : self->resultImage_);
                if (self->sourceToggleBtn_ && !img.isNull())
                    self->sourceToggleBtn_->setEnabled(true);
            } else {
                self->canvas_->setImage(img);
            }
            self->canvas_->fitView();
            self->syncMaskToCanvas();
            self->syncScaleRows();
            if (!img.isNull()) {
                if (self->currentProcessed_)
                    self->canvasBar_->setInfo(tr("%1  ·  已处理 %2 × %3；点「保存结果」落盘")
                                                  .arg(QFileInfo(path).fileName())
                                                  .arg(self->resultImage_.width())
                                                  .arg(self->resultImage_.height()));
                else
                    self->canvasBar_->setInfo(tr("%1  ·  %2 × %3")
                                                  .arg(QFileInfo(path).fileName())
                                                  .arg(img.width()).arg(img.height()));
            }
        }, Qt::QueuedConnection);
    });
}

// ═══ 涂刷状态 ═══

void SeamPage::storeMaskToLayer()
{
    if (curPath_.isEmpty() || activeLayer_ < 0)
        return;
    const QImage m = canvas_->mask();
    if (m.isNull() || m.size() != canvas_->image().size())
        return;
    MaskPair &pair = masks_[curPath_];
    QImage &layer = activeLayer_ == kLayerRemove ? pair.remove : pair.protect;
    layer = algo::maskIsEmpty(m) ? QImage() : m;
    refreshAnnotActions();
}

void SeamPage::syncMaskToCanvas()
{
    const QImage img = canvas_->image();
    if (img.isNull())
        return;
    canvas_->setMaskTint(layerTint(activeLayer_));
    if (activeLayer_ < 0) {
        canvas_->setMask(algo::makeMask(img.size()));
        return;
    }
    const MaskPair &pair = masks_[curPath_];
    const QImage &layer = activeLayer_ == kLayerRemove ? pair.remove : pair.protect;
    if (layer.isNull() || layer.size() != img.size())
        canvas_->setMask(algo::makeMask(img.size()));
    else
        canvas_->setMask(layer);
}

void SeamPage::setActiveLayer(int id)
{
    if (id != kLayerProtect && id != kLayerRemove)
        return;
    // 切层：先把画布上的涂刷回写到旧层（activeLayer_ 还没动），再切记账、推新层。
    storeMaskToLayer();
    activeLayer_ = id;
    syncMaskToCanvas();
    refreshAnnotActions();
}

void SeamPage::clearCurrentMasks()
{
    if (curPath_.isEmpty())
        return;
    masks_.remove(curPath_);
    canvas_->clearMask();   // 会 emit maskChanged → storeMaskToLayer 写回空层，等价于已清
    syncMaskToCanvas();     // 着色与空白掩码立即归位
    refreshAnnotActions();
}

// ═══ 批量运行 ═══

void SeamPage::syncRunStopButton()
{
    if (!runBtn_)
        return;
    const bool running = batchRunning();
    runBtn_->setText(running ? tr("停止处理") : tr("开始处理"));
    runBtn_->setAccessibleName(running ? tr("停止处理") : tr("开始处理"));
    runBtn_->setToolTip(running ? tr("中止本轮缝裁（已完成的结果保留）")
                                : tr("逐张处理并只在画布预览；点「保存结果」才写盘"));
    runBtn_->setIcon(theme::icon(running ? QStringLiteral("pause") : QStringLiteral("run"), 24));
    if (running)
        runBtn_->setEnabled(true);
}

void SeamPage::showLiveFrame(const QImage &frame)
{
    if (!canvas_ || frame.isNull() || !batchRunning())
        return;
    canvas_->setImage(frame);
    canvas_->fitView();   // 每帧重新居中，看到的就是这张图被一条条缝裁掉
    liveFrameShown_ = true;
}

void SeamPage::onRun()
{
    if (batchRunning())
        return;
    const bool quick = fastMode_ && fastMode_->isChecked();
    const QStringList paths = files_->currentImages();
    if (paths.isEmpty())
        return;

    // 参数快照（主线程取好；工作线程只碰值拷贝 —— 全库异步纪律）。
    seam::Params params;
    params.mode = ScaleMode::Percent;
    params.percW = percW_->value();
    params.percH = percH_->value();
    params.pixW = 0;
    params.pixH = 0;
    params.faceProtect = faceProtect_->isChecked();
    params.textDetect = textDetect_ && textDetect_->isChecked();
    params.fastMode = quick;
    params.sequential = sequentialMode_ && sequentialMode_->isChecked();
    struct Job { QString src, dest; QImage protect, remove; };
    QVector<Job> jobs;
    const QString suffix = tr("_缩放");
    const QString ext = QStringLiteral("png");
    QSet<QString> reserved;
    for (const QString &p : paths) {
        const QString dir = outputDirFor(p);
        const MaskPair pair = masks_.value(p);
        const QString dest = seam::outputPathFor(p, dir, suffix, ext, reserved);
        reserved.insert(dest);
        jobs.append({p, dest, pair.protect, pair.remove});
    }

    // 大图预检：liblqr 每个会话算一次能量图、之后逐条缝增量更新，但 6000 万像素级
    // 仍要几十秒。先按实测模型估时，超过一分钟必须让用户知情再决定。
    if (!params.fastMode) {
        qint64 worstMs = 0;
        for (const Job &j : jobs) {
            const QSize curSize = algo::imageSize(j.src);
            if (!curSize.isValid())
                continue;
            const QSize want = seam::targetSize(curSize, params.mode, params.percW,
                                                params.percH, params.pixW, params.pixH);
            worstMs = qMax(worstMs, seam::estimateRuntimeMs(curSize, want));
        }
        if (worstMs >= 60000) {
            QMessageBox box(this);
            box.setIcon(QMessageBox::Warning);
            box.setWindowTitle(tr("内容感知缩放"));
            box.setText(tr("按当前图和目标尺寸估算，精确档约需 %1 分钟。")
                            .arg(int((worstMs + 30000) / 60000)));
            box.setInformativeText(tr("大图逐条缝求解较慢；期间这张图会被占用。"
                                      "可改用快速模式（秒级、近似效果），或取消后调小目标尺寸。"));
            box.addButton(tr("继续（精确）"), QMessageBox::AcceptRole);
            QAbstractButton *quickBtn = box.addButton(tr("改用快速模式"), QMessageBox::ActionRole);
            auto *abort = qobject_cast<QPushButton *>(
                box.addButton(tr("取消"), QMessageBox::RejectRole));
            box.setDefaultButton(abort);
            box.exec();
            if (box.clickedButton() == abort)
                return;
            if (box.clickedButton() == quickBtn) {
                params.fastMode = true;
                if (fastMode_) {
                    fastMode_->blockSignals(true);
                    fastMode_->setChecked(true);
                    fastMode_->blockSignals(false);
                }
            }
        }
    }

    runCancel_ = QSharedPointer<std::atomic_bool>::create(false);
    const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
    // 中间帧直接顶掉画布图：先记下起跑画面，取消/失败时原样还回去。
    runPath_ = curPath_;
    preRunImage_ = canvas_->image();
    preRunProcessed_ = currentProcessed_;
    preRunSourceChecked_ = sourceToggleBtn_ && sourceToggleBtn_->isChecked();
    liveFrameShown_ = false;
    currentProcessed_ = false;   // 中间帧不是成品，任何时点都不许被「保存结果」
    refreshActionState();
    if (sourceToggleBtn_) {
        sourceToggleBtn_->blockSignals(true);
        sourceToggleBtn_->setChecked(false);
        sourceToggleBtn_->setEnabled(false);
        sourceToggleBtn_->blockSignals(false);
    }
    setBatchRunning(true);
    // 同一颗动作钮原地变成停止钮：跑批互斥门控刚把它禁掉，这里单独放开。
    syncRunStopButton();
    const QPointer<SeamPage> guard(this);
    const auto cancelFlag = runCancel_;
    const bool preview = !qEnvironmentVariableIsSet("IMTOOL_NO_PREVIEW");
    const bool showSeams = !showSeamsBtn_ || showSeamsBtn_->isChecked();
    const double previewScale = canvas_ ? canvas_->zoom() : 0.0;
    (void)QtConcurrent::run([guard, jobs, params, cancelFlag, t0, preview, showSeams,
                             previewScale] {
        struct Outcome { QString src, dest, err; bool ok; QSize size; QImage result; };
        QVector<Outcome> outs;
        outs.reserve(jobs.size());
        bool cancelled = false;
        for (const Job &j : jobs) {
            if (cancelFlag->load()) {
                cancelled = true;
                break;
            }
            QString err;
            QSize sz;
            QImage result;
            seam::PreviewHooks hooks;
            hooks.showSeams = showSeams;
            hooks.previewScale = previewScale;
            if (preview) {
                hooks.frame = [guard, src = j.src](const QImage &frame) {
                    QMetaObject::invokeMethod(qApp, [guard, src, frame] {
                        if (guard && guard->curPath_ == src)
                            guard->showLiveFrame(frame);
                    });
                };
            }
            const bool ok = seam::resizeFile(j.src, j.dest, params,
                                             j.protect, j.remove, -1, &err,
                                             &sz, cancelFlag.data(), &hooks,
                                             false, &result);
            if (!ok && err == QLatin1String(seam::kCancelledMarker))
                cancelled = true;
            outs.append({j.src, j.dest, ok ? QString() : err, ok, sz, result});
            if (cancelled)
                break;
        }
        if (!guard)
            return;
        // 投递给 qApp 而不是 guard：QPointer 判空之后、传参之前仍可能刚好析构（全库口径）。
        QMetaObject::invokeMethod(qApp, [guard, outs, t0, cancelled] {
            if (!guard)
                return;
            guard->setBatchRunning(false);
            guard->syncRunStopButton();

            int okCnt = 0;
            QStringList fails;
            QImage curResult;   // 当前预览图的成品（有就回贴画布）
            for (const Outcome &o : outs) {
                const bool aborted = o.err == QLatin1String(seam::kCancelledMarker);
                guard->files_->setStatusColor(
                    o.src, o.ok ? QColor(0x2E, 0x9E, 0x5B)
                                : (aborted ? QColor() : QColor(0xD6, 0x45, 0x45)));
                if (o.ok) {
                    ++okCnt;
                    guard->results_.insert(o.src, o.result);
                    if (o.src == guard->curPath_)
                        curResult = o.result;
                } else if (o.err != QLatin1String(seam::kCancelledMarker)) {
                    fails << QStringLiteral("%1：%2").arg(QFileInfo(o.src).fileName(), o.err);
                }
            }
            guard->files_->refresh();   // 染色后统一刷一次（setStatusColor 逐项更新即时性不明）
            const QString summary = cancelled
                ? tr("已停止：完成 %1/%2 张 · 用时 %3 ms")
                : tr("已完成 %1/%2 张 · 用时 %3 ms");
            guard->canvasBar_->setInfo(summary.arg(okCnt).arg(outs.size())
                                           .arg(QDateTime::currentMSecsSinceEpoch() - t0)
                                       + tr("；结果仅预览，点「保存结果」落盘"));
            // 取消了 / 当前图没出成品：把被中间帧顶掉的画面还给起跑前的状态。
            if (guard->curPath_ == guard->runPath_ && guard->liveFrameShown_
                && curResult.isNull()) {
                guard->canvas_->setImage(guard->preRunImage_);
                guard->canvas_->fitView();
                guard->syncMaskToCanvas();
                guard->currentProcessed_ = guard->preRunProcessed_;
                if (guard->sourceToggleBtn_) {
                    guard->sourceToggleBtn_->blockSignals(true);
                    guard->sourceToggleBtn_->setChecked(guard->preRunSourceChecked_);
                    guard->sourceToggleBtn_->setEnabled(guard->preRunProcessed_);
                    guard->sourceToggleBtn_->blockSignals(false);
                }
                guard->refreshActionState();
            }
            guard->liveFrameShown_ = false;
            guard->runPath_.clear();
            if (!fails.isEmpty()) {
                QMessageBox::warning(guard, tr("内容感知缩放"),
                                     tr("有 %1 张失败：\n\n%2")
                                         .arg(fails.size()).arg(fails.join(QLatin1Char('\n'))));
            }
            // 当前图已产出 → 标注视为已消费（清层），成品只在画布预览、不落盘。
            if (!curResult.isNull()) {
                const QString src = guard->curPath_;
                guard->masks_.remove(src);
                guard->refreshAnnotActions();
                guard->canvas_->clearMask();
                guard->resultImage_ = curResult;
                guard->canvas_->setImage(curResult);
                guard->canvas_->fitView();
                guard->currentProcessed_ = true;
                guard->refreshActionState();
                guard->syncScaleRows();
                if (guard->sourceToggleBtn_) {
                    // 默认落在处理结果；勾选态才是原图。
                    guard->sourceToggleBtn_->blockSignals(true);
                    guard->sourceToggleBtn_->setChecked(false);
                    guard->sourceToggleBtn_->setEnabled(!guard->sourceOriginal_.isNull());
                    guard->sourceToggleBtn_->blockSignals(false);
                }
                guard->canvasBar_->setInfo(
                    tr("已处理 %1 × %2  ·  点「保存结果」落盘  ·  点击查看原图")
                        .arg(curResult.width()).arg(curResult.height()));
            }
        }, Qt::QueuedConnection);
    });
}

// 「保存结果」：把画布上当前显示的处理结果存到原图旁（默认 PNG，对话框可另选 JPG）。
void SeamPage::onSaveResult()
{
    const QImage img = canvas_->image();
    if (img.isNull() || !currentProcessed_
        || (sourceToggleBtn_ && sourceToggleBtn_->isChecked()))
        return;

    const QString dir = outputDirFor(curPath_);
    const QString base = curPath_.isEmpty()
                             ? tr("缩放结果")
                             : QFileInfo(curPath_).completeBaseName() + tr("_缩放");
    const QString ext = QStringLiteral("png");
    const QString filters = tr("PNG 图片 (*.png)")
                            + QStringLiteral(";;") + tr("JPG 图片 (*.jpg)");
    const QString path = QFileDialog::getSaveFileName(
        this, tr("保存结果"), QDir(dir).filePath(base + QLatin1Char('.') + ext), filters);
    if (path.isEmpty())
        return;

    QImage out = img;
    const bool jpeg = path.endsWith(QLatin1String(".jpg"), Qt::CaseInsensitive)
                      || path.endsWith(QLatin1String(".jpeg"), Qt::CaseInsensitive);
    // JPEG 不支持透明：透明背景先压到白底上（同形状拼图页保存口径）。
    if (jpeg && out.hasAlphaChannel()) {
        QImage flat(out.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter p(&flat);
        p.drawImage(0, 0, out);
        p.end();
        out = flat;
    }
    if (!out.save(path, jpeg ? "JPEG" : "PNG")) {
        QMessageBox::warning(this, tr("保存失败"), tr("无法写入 %1").arg(path));
        return;
    }
    canvasBar_->setInfo(tr("已保存：%1").arg(QDir::toNativeSeparators(path)));
}
