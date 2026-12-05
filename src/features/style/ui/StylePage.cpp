#include "features/style/ui/StylePage.h"

#include "app/ParamBinder.h"
#include "core/config/AppConfig.h"
#include "core/io/ImageIO.h"
#include "ui/ImageCanvas.h"
#include "ui/SwatchStyle.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ColorPickerDialog.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QSpinBox>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace {

void clearStoredStyleType()
{
    // 风格化类型每次启动都必须从「未选」开始，不恢复上次选择。
    QSettings s = appconfig::settings(QStringLiteral("style"));
    s.beginGroup(QStringLiteral("style"));
    s.remove(QStringLiteral("styleType"));
    s.endGroup();
}

} // namespace

StylePage::StylePage(QWidget *parent)
    : SidebarPage(tr("图像风格化"), parent), binder_(QStringLiteral("style"))
{
    setShellModule(binder_.module());
    clearStoredStyleType();
    buildParamPages();
    buildActions();
    buildWorkArea();
    binder_.captureDefaults();
    previewTimer_ = new QTimer(this);
    previewTimer_->setSingleShot(true);
    previewTimer_->setInterval(220);
    wireSignals();
    binder_.apply(binder_.load());
    syncTypeVisibility();
    syncMethodRows();
    syncSwatches();
    refreshActionLabels();
}

stylize::Params StylePage::paramsFromUi() const
{
    stylize::Params p;
    p.method = static_cast<stylize::Method>(methodGroup_ ? methodGroup_->checkedId() : 0);
    p.op = static_cast<stylize::Operator>(operatorCombo_ ? operatorCombo_->currentIndex() : 0);
    p.blur = blurSpin_ ? blurSpin_->value() : 1.4;
    p.colorEdges = colorEdges_ && colorEdges_->isChecked();
    p.autoThresholds = autoThresholds_ && autoThresholds_->isChecked();
    p.low = lowSpin_ ? lowSpin_->value() : 5.0;
    p.high = highSpin_ ? highSpin_->value() : 12.0;
    p.xdogStrength = xdogStrengthSpin_ ? xdogStrengthSpin_->value() : 20.0;
    p.xdogShading = xdogShadingSpin_ ? xdogShadingSpin_->value() : 0.0;
    p.xdogSharpness = xdogSharpnessSpin_ ? xdogSharpnessSpin_->value() : 50.0;
    p.minLength = shortSpin_ ? shortSpin_->value() : 0;
    p.thickness = thicknessSpin_ ? thicknessSpin_->value() : 1;
    p.edgeMode = edgeModeCombo_ && edgeModeCombo_->currentData().isValid()
                     ? static_cast<stylize::EdgeColorMode>(edgeModeCombo_->currentData().toInt())
                     : stylize::EdgeColorMode::Color;
    p.edgeColor = edgeColor_;
    p.bgMode = static_cast<stylize::BackgroundMode>(bgModeCombo_ ? bgModeCombo_->currentIndex() : 0);
    p.bgColor = bgColor_;
    return p;
}

triangleart::Params StylePage::triangleParamsFromUi() const
{
    triangleart::Params p;
    p.blurRadius = triBlurSpin_ ? int(triBlurSpin_->value()) : 2;
    p.sobelThreshold = triSobelSpin_ ? int(triSobelSpin_->value()) : 10;
    p.blurFactor = triBlurFactorSpin_ ? int(triBlurFactorSpin_->value()) : 1;
    p.edgeFactor = triEdgeFactorSpin_ ? int(triEdgeFactorSpin_->value()) : 6;
    p.pointsThreshold = triPointsSpin_ ? int(triPointsSpin_->value()) : 10;
    p.pointRate = triRateSpin_ ? triRateSpin_->value() : 0.075;
    p.maxPoints = triMaxPointsSpin_ ? int(triMaxPointsSpin_->value()) : 2500;
    p.noise = triNoiseSpin_ ? int(triNoiseSpin_->value()) : 0;
    p.wireframe = static_cast<triangleart::Wireframe>(
        triWireframeCombo_ && triWireframeCombo_->currentData().isValid()
            ? triWireframeCombo_->currentData().toInt() : 0);
    p.strokeWidth = triStrokeSpin_ ? triStrokeSpin_->value() : 1.0;
    p.solidStroke = triSolidStroke_ && triSolidStroke_->isChecked();
    p.grayscale = triGrayscale_ && triGrayscale_->isChecked();
    return p;
}

StylePage::StyleType StylePage::styleTypeFromUi() const
{
    if (!typeGroup_)
        return StyleType::None;
    const int id = typeGroup_->checkedId();
    if (id == int(StyleType::LineArt))
        return StyleType::LineArt;
    if (id == int(StyleType::Triangle))
        return StyleType::Triangle;
    return StyleType::None;
}

void StylePage::buildActions()
{
    runBtn_ = addAction(tr("开始处理"), QStringLiteral("run"),
                        tr("逐张生成当前风格的图片并预览；点「保存结果」才写盘"));
    saveBtn_ = addAction(tr("保存结果"), QStringLiteral("save"),
                         tr("把当前预览的结果另存为 PNG/JPG"));
    connect(runBtn_, &QPushButton::clicked, this, [this] {
        if (batchRunning()) {
            if (runCancel_)
                runCancel_->store(true);
            return;
        }
        onRun();
    });
    connect(saveBtn_, &QPushButton::clicked, this, &StylePage::onSaveResult);

    requireImagesFor({runBtn_});
    requireReadyFor(runBtn_, [this] {
        return hasImages() && styleTypeFromUi() != StyleType::None;
    });
    requireReadyFor(saveBtn_, [this] {
        return hasImages() && currentProcessed_ && styleTypeFromUi() != StyleType::None
               && !(sourceToggleBtn_ && sourceToggleBtn_->isChecked());
    });
    addResetAction(tr("把全部参数恢复为软件初始值。\n已生成的预览会按新参数重算。"));
}

void StylePage::buildWorkArea()
{
    files_ = new ImageListPanel;
    files_->setCompactToolbar(true);
    files_->setScopeSelectorVisible(false);

    auto *center = new QWidget;
    auto *box = new QVBoxLayout(center);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(8);

    canvas_ = new ImageCanvas;
    pane_ = makeCanvasPane(tr("预览"), canvas_);
    pane_->setHeadHeight(theme::kTallPaneHead);
    pane_->setHeadSpacing(0);
    pane_->setHeadVShift(1);
    pane_->setHeadPadding(12);
    box->addWidget(pane_, 1);

    sourceToggleBtn_ = new QToolButton;
    sourceToggleBtn_->setObjectName(QStringLiteral("ViewModeBtn"));
    sourceToggleBtn_->setIconSize(QSize(20, 20));
    sourceToggleBtn_->setIcon(theme::icon(QStringLiteral("imageSwap"), 20, QColor(theme::kText)));
    sourceToggleBtn_->setFixedSize(30, 30);
    sourceToggleBtn_->setAccessibleName(tr("查看原图"));
    sourceToggleBtn_->setToolTip(tr("点击切换原图 / 处理结果"));
    sourceToggleBtn_->setCheckable(true);
    sourceToggleBtn_->setCursor(Qt::PointingHandCursor);
    pane_->addHeadWidget(sourceToggleBtn_);

    canvasBar_ = new CanvasInfoBar(
        tr("添加图片 → 调整参数 → 点「开始处理」批量生成；改参数会自动预览当前图"), this);
    canvasBar_->hide();

    buildSidebarWorkArea(center, files_);
}

void StylePage::wireSignals()
{
    setBatchTargets({runBtn_, saveBtn_, resetAction()}, files_);

    connect(previewTimer_, &QTimer::timeout, this, &StylePage::runPreview);
    connect(files_, &ImageListPanel::imageChanged, this, &StylePage::syncPreview);
    connect(files_, &ImageListPanel::imagesChanged, this, [this](const QStringList &images) {
        const QSet<QString> alive(images.cbegin(), images.cend());
        for (auto it = results_.begin(); it != results_.end();) {
            if (!alive.contains(it.key()))
                it = results_.erase(it);
            else
                ++it;
        }
        if (!curPath_.isEmpty() && !alive.contains(curPath_)) {
            ++previewGeneration_;
            curPath_.clear();
            sourceOriginal_ = QImage();
            currentProcessed_ = false;
            results_.remove(curPath_);
            if (sourceToggleBtn_) {
                sourceToggleBtn_->blockSignals(true);
                sourceToggleBtn_->setChecked(false);
                sourceToggleBtn_->setEnabled(false);
                sourceToggleBtn_->blockSignals(false);
            }
            canvas_->setImage(QImage());
            refreshActionState();
        }
    });

    connect(methodGroup_, &QButtonGroup::idClicked, this, [this](int) {
        const stylize::Method m = static_cast<stylize::Method>(methodGroup_->checkedId());
        const bool plainColors = edgeModeCombo_ && bgModeCombo_
            && edgeModeCombo_->currentData().toInt() == int(stylize::EdgeColorMode::Color)
            && bgModeCombo_->currentIndex() == int(stylize::BackgroundMode::Color);
        if (plainColors && m == stylize::Method::XDog && edgeColor_ == QColor(Qt::white)
            && bgColor_ == QColor(Qt::black)) {
            edgeColor_ = QColor(Qt::black);
            bgColor_ = QColor(Qt::white);
        } else if (plainColors && m != stylize::Method::XDog && edgeColor_ == QColor(Qt::black)
                   && bgColor_ == QColor(Qt::white)) {
            edgeColor_ = QColor(Qt::white);
            bgColor_ = QColor(Qt::black);
        }
        syncMethodRows();
        syncSwatches();
        saveSettings();
        schedulePreview();
    });
    connect(autoThresholds_, &QCheckBox::toggled, this, [this](bool on) {
        for (QWidget *w : {static_cast<QWidget *>(lowSpin_), static_cast<QWidget *>(lowSlider_),
                           static_cast<QWidget *>(highSpin_), static_cast<QWidget *>(highSlider_)})
            if (w)
                w->setEnabled(!on);
        if (autoHint_) {
            const bool single = methodGroup_
                                && methodGroup_->checkedId() == int(stylize::Method::Log);
            autoHint_->setText(on ? tr("自动阈值：随图片计算，预览后显示实际取值。")
                                  : single ? tr("自动阈值已关闭：用一个阈值框微调。")
                                           : tr("自动阈值已关闭：用两条阈值框微调。"));
        }
    });
    connect(edgeModeCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        syncSwatches();
    });
    connect(bgModeCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        syncSwatches();
    });

    const auto pickColor = [this](QColor &target) {
        const QColor chosen = ColorPickerDialog::getColor(target, this, tr("选择颜色"));
        if (!chosen.isValid())
            return;
        target = chosen.toRgb();
        syncSwatches();
        saveSettings();
        schedulePreview();
    };
    connect(edgeSwatch_, &QPushButton::clicked, this, [this, pickColor] {
        pickColor(edgeColor_);
    });
    connect(bgSwatch_, &QPushButton::clicked, this, [this, pickColor] {
        pickColor(bgColor_);
    });

    connect(sourceToggleBtn_, &QToolButton::toggled, this, [this](bool on) {
        const bool usable = !sourceOriginal_.isNull() && currentProcessed_;
        if (on && !usable) {
            sourceToggleBtn_->blockSignals(true);
            sourceToggleBtn_->setChecked(false);
            sourceToggleBtn_->blockSignals(false);
            return;
        }
        if (usable) {
            canvas_->setImage(on ? sourceOriginal_ : results_.value(curPath_));
            canvas_->fitView();
        }
        canvasBar_->setInfo(on ? tr("当前显示原图；点击切回风格化结果")
                               : tr("当前显示风格化结果；点击查看原图"));
        refreshActionState();
    });

    setupParamSaving();
    const QVector<QWidget *> bound = binder_.boundWidgets();
    for (QWidget *w : bound) {
        if (auto *slider = qobject_cast<QSlider *>(w)) {
            connect(slider, &QSlider::valueChanged, this, [this](int) {
                if (binder_.isLoading())
                    return;
                touchParams();
                schedulePreview();
            });
        } else if (auto *spin = qobject_cast<QSpinBox *>(w)) {
            connect(spin, &QSpinBox::valueChanged, this, [this](int) {
                if (binder_.isLoading())
                    return;
                touchParams();
                schedulePreview();
            });
        } else if (auto *dspin = qobject_cast<QDoubleSpinBox *>(w)) {
            connect(dspin, &QDoubleSpinBox::valueChanged, this, [this](double) {
                if (binder_.isLoading())
                    return;
                touchParams();
                schedulePreview();
            });
        } else if (auto *check = qobject_cast<QCheckBox *>(w)) {
            connect(check, &QCheckBox::toggled, this, [this](bool) {
                if (binder_.isLoading())
                    return;
                saveSettings();
                schedulePreview();
            });
        } else if (auto *combo = qobject_cast<QComboBox *>(w)) {
            connect(combo, &QComboBox::currentIndexChanged, this, [this](int) {
                if (binder_.isLoading())
                    return;
                saveSettings();
                schedulePreview();
            });
        }
    }
}

void StylePage::saveSettings()
{
    binder_.save();
}

void StylePage::onResetParams()
{
    binder_.reset(this, tr("图像风格化"));
    syncTypeIcons();
    syncTypeVisibility();
    syncMethodRows();
    syncSwatches();
    refreshActionLabels();
    schedulePreview();
}

void StylePage::selectStyleType(int id)
{
    if (!typeGroup_)
        return;
    const StyleType before = styleTypeFromUi();
    const QSignalBlocker lineBlock(lineArtTypeBtn_);
    const QSignalBlocker triangleBlock(triangleTypeBtn_);
    if (lineArtTypeBtn_)
        lineArtTypeBtn_->setChecked(id == int(StyleType::LineArt));
    if (triangleTypeBtn_)
        triangleTypeBtn_->setChecked(id == int(StyleType::Triangle));
    syncTypeIcons();
    syncTypeVisibility();
    if (styleTypeFromUi() != before)
        invalidatePreview();
    refreshActionState();
}

void StylePage::invalidatePreview()
{
    ++previewGeneration_;
    previewTimer_->stop();
    currentProcessed_ = false;
    results_.clear();
    if (sourceToggleBtn_) {
        sourceToggleBtn_->blockSignals(true);
        sourceToggleBtn_->setChecked(false);
        sourceToggleBtn_->setEnabled(false);
        sourceToggleBtn_->blockSignals(false);
    }
    if (canvas_ && !sourceOriginal_.isNull()) {
        canvas_->setImage(sourceOriginal_);
        canvas_->fitView();
    }
}

void StylePage::syncTypeIcons()
{
    const auto sync = [](QToolButton *btn, const QString &key) {
        if (!btn)
            return;
        btn->setIcon(theme::icon(key, 28, btn->isChecked() ? QColor(Qt::white)
                                                            : QColor(theme::kText)));
    };
    sync(lineArtTypeBtn_, QStringLiteral("lineArt"));
    sync(triangleTypeBtn_, QStringLiteral("triangleArt"));
}

void StylePage::syncTypeVisibility()
{
    const StyleType type = styleTypeFromUi();
    const bool lineArt = type == StyleType::LineArt;
    const bool triangle = type == StyleType::Triangle;
    for (ParamCard *card : {methodCard_, thresholdCard_, styleCard_})
        if (card)
            card->setVisible(lineArt);
    if (triangleCard_)
        triangleCard_->setVisible(triangle);
    if (typeHint_)
        typeHint_->setVisible(type == StyleType::None);
}

QString StylePage::resultSuffix() const
{
    return styleTypeFromUi() == StyleType::Triangle ? tr("_三角画") : tr("_边缘");
}

void StylePage::syncMethodRows()
{
    if (!methodGroup_)
        return;
    const stylize::Method m = static_cast<stylize::Method>(methodGroup_->checkedId());
    const bool xdog = m == stylize::Method::XDog;
    const bool useOperator = m == stylize::Method::Canny || m == stylize::Method::Gradient;
    if (operatorRow_) {
        operatorRow_->setVisible(useOperator);
        if (operatorLabel_)
            operatorLabel_->setVisible(useOperator);
    }
    colorEdges_->setVisible(!xdog);
    autoThresholds_->setVisible(!xdog);
    if (autoHint_)
        autoHint_->setVisible(!xdog);
    lowRow_->setVisible(!xdog && m != stylize::Method::Log);
    highRow_->setVisible(!xdog);
    if (lowLabel_)
        lowLabel_->setText(m == stylize::Method::Canny ? tr("低阈值") : tr("黑点"));
    for (QWidget *row : {xdogStrengthRow_, xdogShadingRow_, xdogSharpnessRow_})
        if (row)
            row->setVisible(xdog);
    shortRow_->setVisible(m == stylize::Method::Canny || m == stylize::Method::Log);
    if (highLabel_) {
        highLabel_->setText(m == stylize::Method::Canny ? tr("高阈值")
                            : m == stylize::Method::Gradient ? tr("白点")
                                                             : tr("阈值"));
    }
    if (highSlider_) {
        highSlider_->setRange(0, m == stylize::Method::Gradient ? 1000 : 500);
        if (highSpin_) {
            const QSignalBlocker block(highSlider_);
            highSlider_->setValue(qBound(highSlider_->minimum(),
                                         qRound(highSpin_->value() * 10.0),
                                         highSlider_->maximum()));
        }
    }
    const QString blurTip = xdog
        ? tr("线的宽度：小值画细节，大值画粗线。")
        : tr("检测前的高斯模糊：大值忽略噪点与纹理，只留主体轮廓。");
    if (blurLabel_)
        blurLabel_->setText(xdog ? tr("线宽 σ") : tr("模糊 σ"));
    if (blurSpin_)
        blurSpin_->setToolTip(blurTip);
    if (blurSlider_)
        blurSlider_->setToolTip(blurTip);
    if (autoThresholds_) {
        const bool locked = autoThresholds_->isChecked();
        for (QWidget *w : {static_cast<QWidget *>(lowSpin_), static_cast<QWidget *>(lowSlider_),
                           static_cast<QWidget *>(highSpin_), static_cast<QWidget *>(highSlider_)})
            if (w)
                w->setEnabled(!locked);
        if (autoHint_ && locked)
            autoHint_->setText(tr("自动阈值：随图片计算，预览后显示实际取值。"));
    }
    syncSwatches();
}

void StylePage::syncSwatches()
{
    if (edgeSwatch_)
        edgeSwatch_->setStyleSheet(cardSwatchStyle(edgeColor_.rgb(), true, false));
    if (bgSwatch_)
        bgSwatch_->setStyleSheet(cardSwatchStyle(bgColor_.rgb(), true, false));
    if (edgeSwatch_)
        edgeSwatch_->setEnabled(edgeModeCombo_
                                && edgeModeCombo_->currentData().toInt() == int(stylize::EdgeColorMode::Color));
    if (bgSwatch_)
        bgSwatch_->setEnabled(bgModeCombo_ && bgModeCombo_->currentIndex() == 0);
}

void StylePage::applyPreset(const QColor &edge, const QColor &bg, int edgeMode, int bgMode)
{
    edgeColor_ = edge;
    bgColor_ = bg;
    if (edgeModeCombo_)
        edgeModeCombo_->setCurrentIndex(edgeMode);
    if (bgModeCombo_)
        bgModeCombo_->setCurrentIndex(bgMode);
    syncSwatches();
    saveSettings();
    schedulePreview();
}

void StylePage::schedulePreview()
{
    if (binder_.isLoading() || batchRunning() || curPath_.isEmpty()
        || styleTypeFromUi() == StyleType::None)
        return;
    previewTimer_->start();
}

void StylePage::runPreview()
{
    if (batchRunning() || curPath_.isEmpty() || styleTypeFromUi() == StyleType::None)
        return;
    const int generation = ++previewGeneration_;
    const QString path = curPath_;
    const StyleType type = styleTypeFromUi();
    const stylize::Params edgeParams = paramsFromUi();
    const triangleart::Params triParams = triangleParamsFromUi();
    const QPointer<StylePage> guard(this);
    (void)QtConcurrent::run([guard, path, generation, type, edgeParams, triParams] {
        const QImage src = algo::loadImage(path);
        if (src.isNull())
            return;
        QImage result;
        double autoLow = 0.0, autoHigh = 0.0;
        if (type == StyleType::Triangle) {
            result = triangleart::render(src, triParams).image;
        } else {
            const stylize::Result r = stylize::detect(src, edgeParams);
            result = r.image;
            autoLow = r.autoLow;
            autoHigh = r.autoHigh;
        }
        if (result.isNull())
            return;
        QMetaObject::invokeMethod(
            qApp,
            [guard, path, generation, type, edgeParams, src, result, autoLow, autoHigh] {
                if (!guard || guard->curPath_ != path || generation != guard->previewGeneration_)
                    return;
                guard->sourceOriginal_ = src;
                guard->results_[path] = result;
                guard->currentProcessed_ = true;
                if (!(guard->sourceToggleBtn_ && guard->sourceToggleBtn_->isChecked())) {
                    guard->canvas_->setImage(result);
                    guard->canvas_->fitView();
                }
                if (guard->sourceToggleBtn_)
                    guard->sourceToggleBtn_->setEnabled(true);
                if (type == StyleType::LineArt && edgeParams.autoThresholds
                    && edgeParams.method != stylize::Method::XDog) {
                    // 原站把自动算出的阈值写回禁用中的数字框：重置后显示的也是实际取值。
                    if (guard->lowSpin_ && edgeParams.method != stylize::Method::Log) {
                        const QSignalBlocker block(guard->lowSpin_);
                        guard->lowSpin_->setValue(autoLow);
                    }
                    if (guard->highSpin_) {
                        const QSignalBlocker block(guard->highSpin_);
                        guard->highSpin_->setValue(autoHigh);
                    }
                    if (guard->autoHint_) {
                        guard->autoHint_->setText(
                            edgeParams.method == stylize::Method::Log
                                ? tr("自动阈值：%1%").arg(autoHigh, 0, 'f', 1)
                                : tr("自动阈值：低 %1% · 高 %2%")
                                      .arg(autoLow, 0, 'f', 1)
                                      .arg(autoHigh, 0, 'f', 1));
                    }
                }
                const QString kind = type == StyleType::Triangle ? tr("三角画") : tr("边缘");
                guard->canvasBar_->setInfo(tr("%1  ·  %2预览 %3 × %4  ·  点「保存结果」落盘")
                                               .arg(QFileInfo(path).fileName(), kind)
                                               .arg(result.width()).arg(result.height()));
                guard->refreshActionState();
            }, Qt::QueuedConnection);
    });
}

void StylePage::syncPreview(const QString &path)
{
    if (curPath_ == path)
        return;
    ++previewGeneration_;
    curPath_ = path;
    currentProcessed_ = results_.contains(path) && !results_.value(path).isNull();
    sourceOriginal_ = QImage();
    if (sourceToggleBtn_) {
        sourceToggleBtn_->blockSignals(true);
        sourceToggleBtn_->setChecked(false);
        sourceToggleBtn_->setEnabled(false);
        sourceToggleBtn_->blockSignals(false);
    }
    refreshActionState();
    if (path.isEmpty()) {
        canvas_->setImage(QImage());
        canvasBar_->setInfo(tr("添加图片 → 调整参数 → 点「开始处理」批量生成"));
        return;
    }
    if (currentProcessed_) {
        canvas_->setImage(results_.value(path));
        canvas_->fitView();
        sourceToggleBtn_->setEnabled(true);
        canvasBar_->setInfo(tr("%1  ·  已有边缘结果  ·  点「保存结果」落盘")
                                .arg(QFileInfo(path).fileName()));
    }

    const QPointer<StylePage> guard(this);
    (void)QtConcurrent::run([guard, path] {
        const QImage img = algo::loadImage(path);
        QMetaObject::invokeMethod(qApp, [guard, path, img] {
            if (!guard || guard->curPath_ != path)
                return;
            guard->sourceOriginal_ = img;
            if (img.isNull()) {
                guard->canvasBar_->setInfo(tr("无法读取该图片"));
                return;
            }
            if (guard->currentProcessed_) {
                const bool showSource = guard->sourceToggleBtn_ && guard->sourceToggleBtn_->isChecked();
                guard->canvas_->setImage(showSource ? img : guard->results_.value(path));
                guard->sourceToggleBtn_->setEnabled(true);
                guard->canvasBar_->setInfo(tr("%1  ·  已有边缘结果  ·  点「保存结果」落盘")
                                               .arg(QFileInfo(path).fileName()));
            } else {
                guard->canvas_->setImage(img);
                guard->canvas_->fitView();
                guard->canvasBar_->setInfo(tr("%1  ·  原图 %2 × %3  ·  尚未风格化")
                                               .arg(QFileInfo(path).fileName())
                                               .arg(img.width()).arg(img.height()));
                guard->schedulePreview();
            }
        }, Qt::QueuedConnection);
    });
}

void StylePage::refreshActionLabels()
{
    if (!runBtn_)
        return;
    const bool running = batchRunning();
    runBtn_->setText(running ? tr("停止处理") : tr("开始处理"));
    runBtn_->setAccessibleName(running ? tr("停止处理") : tr("开始处理"));
    runBtn_->setToolTip(running ? tr("中止本轮风格化处理（已生成的预览保留）")
                                : tr("逐张生成当前风格的图片并预览；点「保存结果」才写盘"));
    runBtn_->setIcon(theme::icon(running ? QStringLiteral("pause") : QStringLiteral("run"), 24));
    if (running)
        runBtn_->setEnabled(true);
}

void StylePage::onRun()
{
    if (batchRunning() || styleTypeFromUi() == StyleType::None)
        return;
    const QStringList paths = files_->currentImages();
    if (paths.isEmpty())
        return;

    const StyleType type = styleTypeFromUi();
    const stylize::Params p = paramsFromUi();
    const triangleart::Params triParams = triangleParamsFromUi();
    runCancel_ = QSharedPointer<std::atomic_bool>::create(false);
    setBatchRunning(true);
    refreshActionLabels();
    ++previewGeneration_;
    const QPointer<StylePage> guard(this);
    const auto cancel = runCancel_;
    const qint64 t0 = QDateTime::currentMSecsSinceEpoch();

    struct Outcome { QString path; QString err; bool ok; QImage image; };
    (void)QtConcurrent::run([guard, paths, type, p, triParams, cancel, t0] {
        QVector<Outcome> outs;
        outs.reserve(paths.size());
        bool cancelled = false;
        for (const QString &path : paths) {
            if (cancel->load()) {
                cancelled = true;
                break;
            }
            QImage src = algo::loadImage(path);
            if (src.isNull()) {
                outs.append({path, tr("无法读取图片"), false, QImage()});
                continue;
            }
            const QImage result = type == StyleType::Triangle
                                      ? triangleart::render(src, triParams).image
                                      : stylize::detect(src, p).image;
            if (result.isNull()) {
                outs.append({path, tr("风格化处理失败"), false, QImage()});
                continue;
            }
            outs.append({path, QString(), true, result});
            QMetaObject::invokeMethod(qApp, [guard, path, img = result] {
                if (!guard || guard->curPath_ != path)
                    return;
                guard->results_[path] = img;
                guard->currentProcessed_ = true;
                if (!(guard->sourceToggleBtn_ && guard->sourceToggleBtn_->isChecked())) {
                    guard->canvas_->setImage(img);
                    guard->canvas_->fitView();
                }
                if (guard->sourceToggleBtn_)
                    guard->sourceToggleBtn_->setEnabled(true);
                guard->refreshActionState();
            }, Qt::QueuedConnection);
        }
        if (!guard)
            return;
        QMetaObject::invokeMethod(qApp, [guard, outs, t0, cancelled] {
            if (!guard)
                return;
            guard->setBatchRunning(false);
            guard->refreshActionLabels();
            int okCount = 0;
            QStringList failures;
            for (const Outcome &o : outs) {
                if (o.ok) {
                    ++okCount;
                    guard->files_->setStatusColor(o.path, QColor(theme::kSuccess));
                } else {
                    failures << o.path;
                    guard->files_->setStatusColor(o.path, QColor(theme::kDanger));
                }
            }
            const int seconds = qMax(0, int((QDateTime::currentMSecsSinceEpoch() - t0) / 1000));
            if (cancelled) {
                guard->canvasBar_->setInfo(tr("已停止：完成 %1 张，用时 %2 秒").arg(okCount).arg(seconds));
            } else if (failures.isEmpty()) {
                guard->canvasBar_->setInfo(tr("已生成 %1 张风格图，用时 %2 秒 · 点「保存结果」落盘")
                                               .arg(okCount).arg(seconds));
            } else {
                guard->canvasBar_->setInfo(tr("完成 %1 张，失败 %2 张 · 点「保存结果」落盘")
                                               .arg(okCount).arg(failures.size()));
            }
            guard->refreshActionState();
        }, Qt::QueuedConnection);
    });
}

QString StylePage::saveFilterString()
{
    return tr("PNG 图片 (*.png);;JPG 图片 (*.jpg *.jpeg)");
}

QString StylePage::saveFormatFor(const QString &path, const QString &selectedFilter)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg"))
        return QStringLiteral("JPG");
    if (suffix == QLatin1String("png"))
        return QStringLiteral("PNG");
    return selectedFilter.contains(QStringLiteral("*.jpg"), Qt::CaseInsensitive)
               ? QStringLiteral("JPG")
               : QStringLiteral("PNG");
}

QImage StylePage::imageForSave(const QImage &src, const QString &format)
{
    if (format != QLatin1String("JPG") || !src.hasAlphaChannel())
        return src;
    QImage out(src.size(), QImage::Format_RGB32);
    out.fill(QColor(Qt::white));
    QPainter painter(&out);
    painter.drawImage(0, 0, src);
    painter.end();
    return out;
}

void StylePage::onSaveResult()
{
    if (styleTypeFromUi() == StyleType::None || curPath_.isEmpty() || !currentProcessed_
        || (sourceToggleBtn_ && sourceToggleBtn_->isChecked()))
        return;
    QImage img = results_.value(curPath_);
    if (img.isNull())
        img = canvas_->image();
    if (img.isNull())
        return;

    const QString base = QFileInfo(curPath_).completeBaseName() + resultSuffix();
    const QString defaultPath = QDir(QFileInfo(curPath_).absolutePath())
                                    .filePath(base + QStringLiteral(".png"));
    QString selectedFilter;
    QString path = QFileDialog::getSaveFileName(this, tr("保存结果"), defaultPath,
                                                saveFilterString(), &selectedFilter);
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += selectedFilter.contains(QStringLiteral("*.jpg"), Qt::CaseInsensitive)
                    ? QStringLiteral(".jpg")
                    : QStringLiteral(".png");
    const QString format = saveFormatFor(path, selectedFilter);
    const QImage out = imageForSave(img, format);
    const QByteArray fmt = format.toLatin1();
    if (!out.save(path, fmt.constData())) {
        QMessageBox::warning(this, tr("保存失败"), tr("无法写入 %1").arg(path));
        return;
    }
    canvasBar_->setInfo(tr("已保存：%1").arg(QDir::toNativeSeparators(path)));
}
