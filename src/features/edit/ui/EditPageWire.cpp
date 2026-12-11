// EditPage 的实现分片 ③ —— 信号连线（全页唯一一处 connect，集中在 wireSignals）。
// ⚠️ 连线时必须补推一次初值，否则控件停在出厂值而画布用的是自己的默认值（载入后还会再推）。

#include "features/edit/ui/EditPageInternal.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QSignalBlocker>


using namespace editpage;


void EditPage::wireSignals()
{
    connect(canvas_, &EditCanvas::maskChanged, this, &EditPage::onMaskChanged);
    connect(canvas_, &EditCanvas::maskCommitted, this, &EditPage::onMaskCommitted);
    connect(canvas_, &EditCanvas::smartPromptChanged, this, &EditPage::onSmartPromptChanged);
    connect(canvas_, &EditCanvas::cropRectChanged, this, &EditPage::onCropRectChanged);
    connect(canvas_, &EditCanvas::cropNewDrawFinished, this, &EditPage::onCropNewDrawFinished);
    connect(canvas_, &EditCanvas::shapeFinished, this, &EditPage::onShapeFinished);
    connect(canvas_, &EditCanvas::textBoxChanged, this, &EditPage::onTextBoxChanged);
    connect(canvas_, &EditCanvas::zoomChanged, this, &EditPage::onZoomChanged);
    connect(canvas_, &EditCanvas::openRequested, this, &EditPage::onOpenClicked);
    connect(canvas_, &EditCanvas::filesDropped, this, [this](const QStringList &paths) {
        if (!paths.isEmpty())
            openImage(paths.first());
    });

    connect(miniUndo_, &QPushButton::clicked, this, &EditPage::onUndo);
    connect(miniRedo_, &QPushButton::clicked, this, &EditPage::onRedo);
    connect(miniRotL_, &QPushButton::clicked, this, [this] { onRotate(-1); });
    connect(miniRotR_, &QPushButton::clicked, this, [this] { onRotate(+1); });
    connect(miniFlipH_, &QPushButton::clicked, this, [this] { onFlip(true); });
    connect(miniFlipV_, &QPushButton::clicked, this, [this] { onFlip(false); });
    connect(miniFit_, &QPushButton::clicked, canvas_, &EditCanvas::fitView);
    connect(miniOneToOne_, &QPushButton::clicked, canvas_, &EditCanvas::actualSize);

    // 「移动」是个开关：勾上 → 画布切平移 + 顶部标签栏与右侧控制区**整片禁用**（避免
    miniMove_->setCheckable(true);
    connect(miniMove_, &QPushButton::toggled, this, [this](bool on) {
        canvas_->setNavTool(on ? EditCanvas::NavTool::Pan : EditCanvas::NavTool::None);
        if (toolBar_)
            toolBar_->setEnabled(!on);
        if (controlArea_)
            controlArea_->setEnabled(!on);
        if (on) {
            canvas_->setCursor(Qt::OpenHandCursor);
            // 信息条上写一句，免得用户以为界面坏了
            canvasBar_->setInfo(tr("移动视图：按住拖动画布平移，再点一次「移动」回到编辑"));
        } else {
            applyToolToCanvas();
            refreshCanvas();
        }
        refreshHistoryState();
    });

    connect(zoomSlider_, &QSlider::valueChanged, this, [this](int v) {
        if (loading_)
            return;
        const double lo = std::log(EditCanvas::kMinZoom);
        const double hi = std::log(EditCanvas::kMaxZoom);
        canvas_->setZoom(std::exp(lo + (hi - lo) * (v / 1000.0)));
    });

    connect(cropRatio_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (loading_ || ignoreCropRatioApply_)
            return;
        const double r = cropRatioValue(idx);
        const QImage &img = session_.image();
        if (img.isNull())
            return;
        QRectF cur = canvas_->cropRect();
        if (cur.isNull() || cur.width() < 1 || cur.height() < 1)
            cur = QRectF(0, 0, img.width(), img.height());
        if (r > 0) {
            double w = img.width(), h = w / r;
            if (h > img.height()) { h = img.height(); w = h * r; }
            QRectF next(0, 0, w, h);
            next.moveCenter(cur.center());
            next = next.intersected(QRectF(0, 0, img.width(), img.height()));
            canvas_->setCropRect(next);
        } else if (qFuzzyCompare(r, 0.0)) {
            double w = img.width(), h = img.height();
            const double ir = double(img.width()) / double(img.height());
            if (cur.width() / qMax(1.0, cur.height()) > ir) { w = cur.height() * ir; h = cur.height(); }
            else { h = cur.width() / ir; w = cur.width(); }
            QRectF next(0, 0, w, h);
            next.moveCenter(cur.center());
            next = next.intersected(QRectF(0, 0, img.width(), img.height()));
            canvas_->setCropRect(next);
        }
        refreshCropFields();
    });

    connect(cropW_, &QSpinBox::valueChanged, this, [this](int w) {
        if (ignoreCropFields_ || loading_)
            return;
        QRectF r = canvas_->cropRect();
        if (r.isNull())
            return;
        const double ratio = r.height() > 0 ? r.width() / r.height() : 1.0;
        QRectF next = r;
        next.setWidth(w);
        next.setHeight(qMax(1.0, w / qMax(0.0001, ratio)));
        canvas_->setCropRect(next);
        ignoreCropFields_ = true;
        cropRatio_->setCurrentIndex(0);
        ignoreCropFields_ = false;
        refreshCropFields();
    });
    connect(cropH_, &QSpinBox::valueChanged, this, [this](int h) {
        if (ignoreCropFields_ || loading_)
            return;
        QRectF r = canvas_->cropRect();
        if (r.isNull())
            return;
        const double ratio = r.height() > 0 ? r.width() / r.height() : 1.0;
        QRectF next = r;
        next.setHeight(h);
        next.setWidth(qMax(1.0, h * ratio));
        canvas_->setCropRect(next);
        ignoreCropFields_ = true;
        cropRatio_->setCurrentIndex(0);
        ignoreCropFields_ = false;
        refreshCropFields();
    });

    connect(selectGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        canvas_->setSelectTool(EditCanvas::SelectTool(id));
        canvas_->setMaskVisible(true);
        refreshBrushSizeRow();   // 「画笔大小」只在「画笔」下露脸（见该方法）
        refreshRemoveEnabled();
    });
    connect(brushSize_, &QSlider::valueChanged, this, [this](int v) {
        canvas_->setBrushRadius(qMax(1, v / 2));
    });
    // 出厂值也要推给画布一次：上面那个 connect 只在**变化**时触发，而滑杆的初始值
    canvas_->setBrushRadius(qMax(1, brushSize_->value() / 2));
    connect(maskClear_, &QPushButton::clicked, this, [this] {
        canvas_->clearMask();
        pushSelectionStep();
        refreshRemoveEnabled();
    });

    connect(drawGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        canvas_->setDrawTool(EditCanvas::DrawTool(id + 1));
    });
    connect(drawColor_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx < 0 || binder_.isLoading())
            return;   // 载入设置时由 syncDrawColorUi 直接摆位，别在这里再弹一次选色框
        if (idx < kPresetColorCount) {
            drawColorValue_ = QColor(QString::fromLatin1(kPresetColors[idx].hex));
        } else {
            const QColor c = ColorPickerDialog::getColor(drawColorValue_, this, tr("选择线条颜色"));
            if (c.isValid()) {
                drawColorValue_ = c;
            } else {
                // 取消：下拉回到「与当前颜色对应的那一项」，别停在「自定义…」上骗人。
                // ⚠️ 必须挡住信号，否则 setCurrentIndex 又会回到本槽 → 再弹一次框。
                const int back = presetColorIndex(drawColorValue_);
                const QSignalBlocker block(drawColor_);
                drawColor_->setCurrentIndex(back >= 0 ? back : 0);
            }
        }
        syncDrawColorUi(false);
        saveSettings();
    });
    connect(drawColorSwatch_, &QPushButton::clicked, this, [this] {
        const QColor c = ColorPickerDialog::getColor(drawColorValue_, this, tr("选择线条颜色"));
        if (!c.isValid())
            return;
        drawColorValue_ = c;
        syncDrawColorUi(true);
        saveSettings();
    });
    connect(drawWidth_, &QSpinBox::valueChanged, this, [this](int v) {
        canvas_->setDrawWidth(v);
    });

    // 滤镜预览统一 150ms 防抖：全图逐像素链拖滑杆逐 tick 重算会冻住界面；数值文案即时更新不防抖。
    // onFilterPreview 本体走线程池（EditPageActions），这里只管把连发改成一次触发。
    filterPreviewTimer_ = new QTimer(this);
    filterPreviewTimer_->setSingleShot(true);
    filterPreviewTimer_->setInterval(150);
    connect(filterPreviewTimer_, &QTimer::timeout, this, &EditPage::onFilterPreview);
    connect(filterCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (!ignoreFilterCombo_)
            filterPreviewTimer_->start();
    });
    connect(autoEnhance_, &QCheckBox::toggled, this,
            [this](bool) { filterPreviewTimer_->start(); });
    connect(filterIntensity_, &QSlider::valueChanged, this, [this](int) {
        filterIntensityLabel_->setText(QStringLiteral("%1%").arg(filterIntensity_->value()));
        filterPreviewTimer_->start();
    });

    connect(textColor_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx < 0 || binder_.isLoading())
            return;   // 载入设置时由 syncTextColorUi 直接摆位，别在这里再弹一次选色框
        if (idx < kPresetColorCount) {
            textColorValue_ = QColor(QString::fromLatin1(kPresetColors[idx].hex));
        } else {
            const QColor c = ColorPickerDialog::getColor(textColorValue_, this, tr("选择文字颜色"));
            if (c.isValid()) {
                textColorValue_ = c;
            } else {
                // 取消：回到「与当前颜色对应的那一项」（同 drawColor_ 的处理，必须挡信号）
                const int back = presetColorIndex(textColorValue_);
                const QSignalBlocker block(textColor_);
                textColor_->setCurrentIndex(back >= 0 ? back : kPresetColorCount - 2);
            }
        }
        syncTextColorUi(false);
        textApply_->setEnabled(!textInput_->text().trimmed().isEmpty());
        saveSettings();
    });
    connect(textColorSwatch_, &QPushButton::clicked, this, [this] {
        const QColor c = ColorPickerDialog::getColor(textColorValue_, this, tr("选择文字颜色"));
        if (!c.isValid())
            return;
        textColorValue_ = c;
        syncTextColorUi(true);
        saveSettings();
    });
    connect(textInput_, &QLineEdit::textChanged, this, [this] {
        textApply_->setEnabled(canvas_->hasImage() && !textInput_->text().trimmed().isEmpty());
    });
    connect(textApply_, &QPushButton::clicked, this, &EditPage::onTextApply);

    // ⚠️⚠️ binder 只登记「键 ↔ 控件」不会自己存盘 —— 少了这一段参数改完等于没改。
    // 口径：连续型走 300ms 防抖；离散型立即写。bindValue 项不是控件，在自己的槽里直接存。
    const QVector<QWidget *> bound = binder_.boundWidgets();
    for (QWidget *w : bound) {
        if (auto *slider = qobject_cast<QSlider *>(w)) {
            connect(slider, &QSlider::valueChanged, this, [this](int) { touchParams(); });
        } else if (auto *spin = qobject_cast<QSpinBox *>(w)) {
            connect(spin, &QSpinBox::valueChanged, this, [this](int) { touchParams(); });
        } else if (auto *check = qobject_cast<QCheckBox *>(w)) {
            connect(check, &QCheckBox::toggled, this, [this](bool) { saveSettings(); });
        } else if (auto *combo = qobject_cast<QComboBox *>(w)) {
            connect(combo, &QComboBox::currentIndexChanged, this, [this](int) { saveSettings(); });
        }
    }

    // 三个单选组（bindValue 型）：用 idClicked 而不是 idToggled —— 只有用户点的才算改动，
    // 载入设置时 setChecked 不该触发落盘。
    const auto onGroupPick = [this](int) { saveSettings(); };
    connect(removeGroup_, &QButtonGroup::idClicked, this, onGroupPick);
    connect(selectGroup_, &QButtonGroup::idClicked, this, onGroupPick);
    connect(drawGroup_, &QButtonGroup::idClicked, this, onGroupPick);
    // 去除模式切换要额外刷新「修补时添加辅助选区」的 AI/非 AI 可用态（载入时的 setChecked
    // 不发 idClicked，靠 setTool 里的 refreshRemoveEnabled 兜底）。
    connect(removeGroup_, &QButtonGroup::idClicked, this, [this](int) { refreshRemoveEnabled(); });
}
