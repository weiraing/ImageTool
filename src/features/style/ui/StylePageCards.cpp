#include "features/style/ui/StylePage.h"

#include "app/ParamBinder.h"
#include "ui/Theme.h"
#include "ui/SwatchStyle.h"
#include "ui/UiUtils.h"
#include "ui/widgets/ParamCard.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <initializer_list>

namespace {

QWidget *makeComboRow(const QString &name, QComboBox *combo, const QStringList &items)
{
    combo->addItems(items);
    combo->setAccessibleName(name);
    ParamCard::hugContents(combo);
    auto *row = new QWidget;
    row->setObjectName(QStringLiteral("ActionRow"));
    auto *lay = new QHBoxLayout(row);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    auto *label = new QLabel(name);
    ParamCard::hugLabel(label);
    lay->addWidget(label);
    lay->addWidget(combo);
    lay->addStretch(1);
    return row;
}

// 两个参数真落进同一个 QHBoxLayout 行：两半走 ParamCard::addHalfRow（严格等分、无底色）。
void addRowPair(ParamCard *card, QWidget *a, QWidget *b)
{
    const auto halves = card->addHalfRow(16);
    halves.first->addWidget(a, 1);
    halves.second->addWidget(b, 1);
}

// 原站每个连续参数都是「数字框（全范围）+ 滑杆（常用范围）」两只控件，
// scale = 滑杆整数 → 数字框实值的倍率；数字框始终为准，滑杆越界时只贴边不改值。
struct NumberField {
    QWidget *row = nullptr;
    QLabel *label = nullptr;
    QDoubleSpinBox *spin = nullptr;
    QSlider *slider = nullptr;
    double scale = 1.0;
};

NumberField makeNumberField(const QString &name, double min, double max,
                            int decimals, double step, double value, int sliderMin, int sliderMax,
                            double scale, const QString &tip)
{
    NumberField out;
    out.scale = scale;
    out.row = new QWidget;
    out.row->setObjectName(QStringLiteral("ActionRow"));
    auto *lay = new QHBoxLayout(out.row);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);

    out.label = new QLabel(name);
    ParamCard::hugLabel(out.label);
    out.spin = new QDoubleSpinBox;
    out.spin->setDecimals(decimals);
    out.spin->setRange(min, max);
    out.spin->setSingleStep(step);
    out.spin->setValue(value);
    out.spin->setToolTip(tip);
    ParamCard::hugSpinBare(out.spin);
    out.slider = new QSlider(Qt::Horizontal);
    out.slider->setRange(sliderMin, sliderMax);
    out.slider->setMinimumWidth(24);
    out.slider->setAccessibleName(name);
    out.slider->setToolTip(tip);

    QObject::connect(out.spin, &QDoubleSpinBox::valueChanged, out.row,
                     [spin = out.spin, slider = out.slider, scale](double v) {
                         const int target = qBound(slider->minimum(), qRound(v * scale),
                                                   slider->maximum());
                         if (slider->value() != target) {
                             const QSignalBlocker block(slider);
                             slider->setValue(target);
                         }
                     });
    QObject::connect(out.slider, &QSlider::valueChanged, out.row,
                     [spin = out.spin, scale](int v) {
                         const double target = v / scale;
                         if (!qFuzzyCompare(spin->value(), target))
                             spin->setValue(target);
                     });
    {
        const QSignalBlocker block(out.slider);
        out.slider->setValue(qBound(out.slider->minimum(), qRound(value * scale),
                                    out.slider->maximum()));
    }

    lay->addWidget(out.label);
    lay->addWidget(out.slider, 1);
    lay->addWidget(out.spin);
    return out;
}

// 所有「滑杆 + 数字框」行的输入框统一成同一宽度：先按各自取值域 hug，再取最大值，
// 保证最长数字（如 10000 / 20.00）完整显示，同时整列右缘对齐。
void alignSpinWidths(std::initializer_list<QDoubleSpinBox *> spins)
{
    int width = 0;
    for (QDoubleSpinBox *spin : spins) {
        spin->ensurePolished();
        ParamCard::hugSpinBare(spin);
        width = qMax(width, spin->width());
    }
    for (QDoubleSpinBox *spin : spins)
        spin->setFixedWidth(width);
}

} // namespace

void StylePage::buildParamPages()
{
    addControlTab(tr("参数"));

    auto *typeCard = addCard(tr("风格化类型"));
    lineArtTypeBtn_ = new QToolButton;
    lineArtTypeBtn_->setObjectName(QStringLiteral("EditMethodBtn"));
    lineArtTypeBtn_->setText(tr("线稿图"));
    lineArtTypeBtn_->setIcon(theme::icon(QStringLiteral("lineArt"), 28, QColor(theme::kText)));
    lineArtTypeBtn_->setIconSize(QSize(28, 28));
    lineArtTypeBtn_->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    lineArtTypeBtn_->setCheckable(true);
    lineArtTypeBtn_->setAccessibleName(tr("线稿图"));
    lineArtTypeBtn_->setToolTip(tr("边缘检测线稿：Canny / 梯度幅值 / 拉普拉斯 / XDoG。"));
    lineArtTypeBtn_->setCursor(Qt::PointingHandCursor);
    triangleTypeBtn_ = new QToolButton;
    triangleTypeBtn_->setObjectName(QStringLiteral("EditMethodBtn"));
    triangleTypeBtn_->setText(tr("三角画"));
    triangleTypeBtn_->setIcon(theme::icon(QStringLiteral("triangleArt"), 28, QColor(theme::kText)));
    triangleTypeBtn_->setIconSize(QSize(28, 28));
    triangleTypeBtn_->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    triangleTypeBtn_->setCheckable(true);
    triangleTypeBtn_->setAccessibleName(tr("三角画"));
    triangleTypeBtn_->setToolTip(tr("Delaunay 三角剖分低多边形风格；参数复刻 esimov/triangle。"));
    triangleTypeBtn_->setCursor(Qt::PointingHandCursor);
    typeGroup_ = new QButtonGroup(this);
    typeGroup_->setExclusive(false);
    typeGroup_->addButton(lineArtTypeBtn_, int(StyleType::LineArt));
    typeGroup_->addButton(triangleTypeBtn_, int(StyleType::Triangle));
    connect(lineArtTypeBtn_, &QAbstractButton::toggled, this, [this](bool checked) {
        selectStyleType(checked ? int(StyleType::LineArt) : int(StyleType::None));
    });
    connect(triangleTypeBtn_, &QAbstractButton::toggled, this, [this](bool checked) {
        selectStyleType(checked ? int(StyleType::Triangle) : int(StyleType::None));
    });
    typeCard->addEvenRow({lineArtTypeBtn_, triangleTypeBtn_}, 12);
    typeHint_ = typeCard->addHint(tr("请先选择一种风格化类型，再调整对应参数。"));
    connect(typeGroup_, &QButtonGroup::idClicked, this, [this](int) {
        invalidatePreview();
        syncTypeVisibility();
        refreshActionState();
        if (!binder_.isLoading()) {
            saveSettings();
            if (styleTypeFromUi() != StyleType::None)
                schedulePreview();
        }
    });
    binder_.bindValue("styleType", [this] { return typeGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          bool ok = false;
                          const int id = v.toInt(&ok);
                          selectStyleType(ok ? id : int(StyleType::None));
                      });

    methodCard_ = addCard(tr("边缘检测方法"));
    thresholdCard_ = addCard(tr("阈值与线条"));
    styleCard_ = addCard(tr("描边样式"));
    triangleCard_ = addCard(tr("三角画参数"));
    auto *methodCard = methodCard_;
    auto *thresholdCard = thresholdCard_;
    auto *styleCard = styleCard_;

    // ── 边缘检测方法 ──────────────────────────────────────────────────────
    methodGroup_ = new QButtonGroup(methodCard);
    methodGroup_->setExclusive(true);
    auto *methodBox = new QWidget;
    methodBox->setObjectName(QStringLiteral("ActionRow"));
    auto *methodLay = new QVBoxLayout(methodBox);
    methodLay->setContentsMargins(0, 0, 0, 0);
    methodLay->setSpacing(6);
    struct MethodDef { const char *name; const char *tip; };
    const MethodDef defs[] = {
        {"Canny", "细而连续的经典轮廓，默认开启"},
        {"梯度幅值", "保留柔和、粗细变化的边缘"},
        {"拉普拉斯", "闭合轮廓，适合区域分割"},
        {"XDoG", "手绘线稿、漫画与镂空效果"},
    };
    for (int row = 0; row < 2; ++row) {
        auto *line = new QWidget;
        line->setObjectName(QStringLiteral("ActionRow"));
        auto *lineLay = new QHBoxLayout(line);
        lineLay->setContentsMargins(0, 0, 0, 0);
        lineLay->setSpacing(6);
        for (int col = 0; col < 2; ++col) {
            const int i = row * 2 + col;
            auto *b = new QPushButton(tr(defs[i].name));
            b->setProperty("toolPick", true);
            b->setCheckable(true);
            b->setChecked(i == int(stylize::Method::Canny));
            b->setAccessibleName(tr(defs[i].name));
            b->setToolTip(ui::tipNamed(tr(defs[i].name), tr(defs[i].tip)));
            b->setCursor(Qt::PointingHandCursor);
            methodGroup_->addButton(b, i);
            lineLay->addWidget(b);
        }
        methodLay->addWidget(line);
    }
    methodCard->addWidget(methodBox);
    binder_.bindValue("styleMethod", [this] { return methodGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          const int id = qBound(0, v.toInt(), 3);
                          if (auto *b = methodGroup_->button(id))
                              b->setChecked(true);
                      });

    operatorCombo_ = new QComboBox;
    operatorRow_ = makeComboRow(tr("算子"), operatorCombo_,
                                {tr("Sobel"), tr("Scharr"), tr("Prewitt"), tr("Roberts")});
    methodCard->addWidget(operatorRow_);
    operatorLabel_ = qobject_cast<QLabel *>(operatorRow_->layout()->itemAt(0)->widget());
    binder_.bind("styleOperator", operatorCombo_);

    const auto bindScaled = [this](const char *key, QDoubleSpinBox *spin, double scale) {
        binder_.bindValue(key, [spin, scale]() -> QVariant {
            return qRound(spin->value() * scale);
        }, [spin, scale](const QVariant &v) {
            spin->setValue(v.toDouble() / scale);
        });
    };
    operatorCombo_->setToolTip(
        tr("衡量像素亮度变化的小卷积核：Sobel 常用，Scharr 对角更准，Prewitt 各邻域等权，Roberts 更细也更噪。"));

    const NumberField blur = makeNumberField(
        tr("模糊 σ"), 0.0, 20.0, 2, 0.1, 1.4, 0, 60, 10.0,
        tr("检测前的高斯模糊半径：0 不模糊，值越大越只保留主体轮廓；XDoG 下表示线宽。"));
    methodCard->addWidget(blur.row);
    blur.row->setProperty("styleRow", QStringLiteral("StyleBlurRow"));
    blur.label->setObjectName(QStringLiteral("StyleBlurLabel"));
    blur.spin->setObjectName(QStringLiteral("StyleBlurSpin"));
    blur.slider->setObjectName(QStringLiteral("StyleBlurSlider"));
    blurSlider_ = blur.slider;
    blurSpin_ = blur.spin;
    blurLabel_ = blur.label;
    bindScaled("styleBlur", blurSpin_, 10.0);

    colorEdges_ = ParamCard::makeCheck(
        tr("检测颜色边缘"),
        tr("分别测红绿蓝三通道并取最强的一条，同亮度不同颜色之间也能找到轮廓。"));
    colorEdges_->setChecked(false);
    methodCard->addWidget(colorEdges_);
    binder_.bind("styleColorEdges", colorEdges_);

    methodCard->addHint(tr("高斯去噪后提取轮廓；XDoG 的 σ 即线宽。"));

    // ── 阈值与线条 ────────────────────────────────────────────────────────
    autoThresholds_ = ParamCard::makeCheck(
        tr("自动阈值"),
        tr("根据图中边缘强度自动选阈值，暗图、低对比度图与亮图都能得到可用结果；选中的值会填进阈值框。"));
    autoThresholds_->setChecked(true);
    thresholdCard->addWidget(autoThresholds_);
    binder_.bind("styleAutoThresholds", autoThresholds_);

    const NumberField low = makeNumberField(
        tr("低阈值"), 0.0, 100.0, 1, 0.5, 5.0, 0, 50, 10.0,
        tr("Canny：弱边仅在连到强边时保留。其他方法：弱于此变化处成为背景。"));
    low.row->setProperty("styleRow", QStringLiteral("StyleLowRow"));
    low.spin->setObjectName(QStringLiteral("StyleLowSpin"));
    low.slider->setObjectName(QStringLiteral("StyleLowSlider"));
    lowSlider_ = low.slider;
    lowSpin_ = low.spin;
    lowLabel_ = low.label;
    lowRow_ = low.row;
    bindScaled("styleLow", lowSpin_, 10.0);

    const NumberField high = makeNumberField(
        tr("高阈值"), 0.0, 100.0, 1, 0.5, 12.0, 0, 50, 10.0,
        tr("Canny：强于此的边缘恒保留。梯度幅值：强于此得到完整边缘色。其他方法：只保留强于此的边缘。"));
    high.row->setProperty("styleRow", QStringLiteral("StyleHighRow"));
    high.spin->setObjectName(QStringLiteral("StyleHighSpin"));
    high.slider->setObjectName(QStringLiteral("StyleHighSlider"));
    highSlider_ = high.slider;
    highSpin_ = high.spin;
    highLabel_ = high.label;
    highRow_ = high.row;
    bindScaled("styleHigh", highSpin_, 10.0);
    thresholdCard->addWidget(lowRow_);
    thresholdCard->addWidget(highRow_);

    const NumberField strength = makeNumberField(
        tr("线条强度"), 0.0, 200.0, 0, 1.0, 20.0, 0, 100, 1.0,
        tr("差值高斯两个尺度的比例：值越大，越弱的边缘也画出线。"));
    const NumberField shading = makeNumberField(
        tr("阴影填充"), 0.0, 100.0, 0, 1.0, 0.0, 0, 100, 1.0,
        tr("亮度低于该百分比的区域填成线条色；0 只画线，不填暗部。"));
    const NumberField sharpness = makeNumberField(
        tr("锐度"), 1.0, 1000.0, 0, 1.0, 50.0, 1, 200, 1.0,
        tr("线色过渡速度：小值为柔和铅笔灰线，大值为实黑墨线。"));
    strength.spin->setObjectName(QStringLiteral("StyleXdogStrengthSpin"));
    strength.slider->setObjectName(QStringLiteral("StyleXdogStrengthSlider"));
    shading.spin->setObjectName(QStringLiteral("StyleXdogShadingSpin"));
    shading.slider->setObjectName(QStringLiteral("StyleXdogShadingSlider"));
    sharpness.spin->setObjectName(QStringLiteral("StyleXdogSharpnessSpin"));
    sharpness.slider->setObjectName(QStringLiteral("StyleXdogSharpnessSlider"));
    xdogStrength_ = strength.slider;
    xdogStrengthSpin_ = strength.spin;
    xdogShading_ = shading.slider;
    xdogShadingSpin_ = shading.spin;
    xdogSharpness_ = sharpness.slider;
    xdogSharpnessSpin_ = sharpness.spin;
    xdogStrengthRow_ = strength.row;
    xdogStrengthRow_->setProperty("styleRow", QStringLiteral("StyleXdogStrengthRow"));
    xdogShadingRow_ = shading.row;
    xdogShadingRow_->setProperty("styleRow", QStringLiteral("StyleXdogShadingRow"));
    xdogSharpnessRow_ = sharpness.row;
    xdogSharpnessRow_->setProperty("styleRow", QStringLiteral("StyleXdogSharpnessRow"));
    thresholdCard->addWidget(xdogStrengthRow_);
    thresholdCard->addWidget(xdogShadingRow_);
    thresholdCard->addWidget(xdogSharpnessRow_);
    binder_.bind("styleXdogStrength", xdogStrengthSpin_);
    binder_.bind("styleXdogShading", xdogShadingSpin_);
    binder_.bind("styleXdogSharpness", xdogSharpnessSpin_);

    const NumberField minLen = makeNumberField(
        tr("去短边"), 0.0, 10000.0, 0, 1.0, 0.0, 0, 200, 1.0,
        tr("删除连通像素数少于该值的线段，清掉噪点与纹理；0 保留全部。"));
    minLen.spin->setObjectName(QStringLiteral("StyleMinLengthSpin"));
    minLen.slider->setObjectName(QStringLiteral("StyleMinLengthSlider"));
    shortSlider_ = minLen.slider;
    shortSpin_ = minLen.spin;
    shortRow_ = minLen.row;
    shortRow_->setProperty("styleRow", QStringLiteral("StyleMinLengthRow"));
    binder_.bind("styleMinLength", shortSpin_);

    const NumberField thickness = makeNumberField(
        tr("线条宽度"), 1.0, 50.0, 0, 1.0, 1.0, 1, 15, 1.0,
        tr("线条膨胀后的像素宽度；Canny 与拉普拉斯原为 1 像素，加宽便于打印、雕刻。"));
    thickness.row->setProperty("styleRow", QStringLiteral("StyleThicknessRow"));
    thickness.spin->setObjectName(QStringLiteral("StyleThicknessSpin"));
    thickness.slider->setObjectName(QStringLiteral("StyleThicknessSlider"));
    thicknessSlider_ = thickness.slider;
    thicknessSpin_ = thickness.spin;
    thresholdCard->addWidget(shortRow_);
    thresholdCard->addWidget(thickness.row);
    binder_.bind("styleThickness", thicknessSpin_);

    autoHint_ = thresholdCard->addHint(tr("自动阈值随图计算，关闭后可手动调。"));

    // ── 描边样式 ──────────────────────────────────────────────────────────
    edgeModeCombo_ = new QComboBox;
    edgeModeCombo_->addItem(tr("纯色"), int(stylize::EdgeColorMode::Color));
    edgeModeCombo_->addItem(tr("原图颜色"), int(stylize::EdgeColorMode::Image));
    edgeModeCombo_->addItem(tr("方向彩虹"), int(stylize::EdgeColorMode::Direction));
    QWidget *edgeModeRow = makeComboRow(tr("边缘色"), edgeModeCombo_, {});
    edgeModeRow->setProperty("styleRow", QStringLiteral("StyleEdgeModeRow"));
    binder_.bind("styleEdgeMode", edgeModeCombo_);

    auto *edgeRow = new QWidget;
    edgeRow->setObjectName(QStringLiteral("ActionRow"));
    auto *edgeLay = new QHBoxLayout(edgeRow);
    edgeLay->setContentsMargins(0, 0, 0, 0);
    edgeLay->setSpacing(4);
    auto *edgeLabel = new QLabel(tr("线条色"));
    ParamCard::hugLabel(edgeLabel);
    edgeLay->addWidget(edgeLabel);
    edgeSwatch_ = new QPushButton;
    edgeSwatch_->setObjectName(QStringLiteral("StyleEdgeSwatch"));
    edgeSwatch_->setAccessibleName(tr("线条颜色"));
    edgeSwatch_->setFixedSize(cardSwatchSize());
    edgeSwatch_->setCursor(Qt::PointingHandCursor);
    edgeLay->addWidget(edgeSwatch_);
    edgeLay->addStretch(1);
    edgeRow->setProperty("styleRow", QStringLiteral("StyleEdgeSwatchRow"));
    addRowPair(styleCard, edgeModeRow, edgeRow);
    binder_.bindValue("styleEdgeColor", &edgeColor_);

    bgModeCombo_ = new QComboBox;
    QWidget *bgModeRow = makeComboRow(tr("背景"), bgModeCombo_,
                                      {tr("纯色"), tr("透明"), tr("叠加原图")});
    bgModeRow->setProperty("styleRow", QStringLiteral("StyleBgModeRow"));
    binder_.bind("styleBgMode", bgModeCombo_);

    auto *bgRow = new QWidget;
    bgRow->setObjectName(QStringLiteral("ActionRow"));
    auto *bgLay = new QHBoxLayout(bgRow);
    bgLay->setContentsMargins(0, 0, 0, 0);
    bgLay->setSpacing(4);
    auto *bgLabel = new QLabel(tr("底色"));
    ParamCard::hugLabel(bgLabel);
    bgLay->addWidget(bgLabel);
    bgSwatch_ = new QPushButton;
    bgSwatch_->setObjectName(QStringLiteral("StyleBgSwatch"));
    bgSwatch_->setAccessibleName(tr("背景颜色"));
    bgSwatch_->setFixedSize(cardSwatchSize());
    bgSwatch_->setCursor(Qt::PointingHandCursor);
    bgLay->addWidget(bgSwatch_);
    bgLay->addStretch(1);
    bgRow->setProperty("styleRow", QStringLiteral("StyleBgSwatchRow"));
    addRowPair(styleCard, bgModeRow, bgRow);
    binder_.bindValue("styleBgColor", &bgColor_);

    styleCard->addSeparator();
    styleCard->addWidget(new QLabel(tr("一键配色")));
    struct PresetDef { const char *name; const char *tip; const char *edge; const char *bg; int em; int bm; };
    const PresetDef presets[] = {
        {"白线黑底", "默认高对比轮廓", "#ffffff", "#000000", 0, 0},
        {"黑线白底", "线稿、雕刻与填色页", "#000000", "#ffffff", 0, 0},
        {"透明线稿", "只有线条，背景透明", "#000000", "#000000", 0, 1},
    };
    QList<QWidget *> presetButtons;
    for (int i = 0; i < 3; ++i) {
        auto *b = new QPushButton(tr(presets[i].name));
        b->setProperty("toolPick", true);
        b->setAccessibleName(tr(presets[i].name));
        b->setToolTip(ui::tipNamed(tr(presets[i].name), tr(presets[i].tip)));
        b->setCursor(Qt::PointingHandCursor);
        b->setProperty("stylePreset", i);
        connect(b, &QPushButton::clicked, this, [this, presets, i] {
            applyPreset(QColor(QLatin1String(presets[i].edge)),
                        QColor(QLatin1String(presets[i].bg)),
                        presets[i].em, presets[i].bm);
        });
        presetButtons.append(b);
    }
    styleCard->addEvenRow(presetButtons, 8);
    styleCard->addHint(tr("线宽对 Canny / LoG 有用；色块可自定颜色。"));

    alignSpinWidths({blurSpin_, lowSpin_, highSpin_, xdogStrengthSpin_, xdogShadingSpin_,
                     xdogSharpnessSpin_, shortSpin_, thicknessSpin_});

    // ── 三角画（esimov/triangle 原生复刻） ────────────────────────────────
    const NumberField triBlur = makeNumberField(
        tr("模糊半径"), 0.0, 255.0, 0, 1.0, 2.0, 0, 20, 1.0,
        tr("StackBlur 半径：先抹平锯齿，三角面片会更大更柔。"));
    triBlur.spin->setObjectName(QStringLiteral("TriBlurSpin"));
    triBlur.slider->setObjectName(QStringLiteral("TriBlurSlider"));
    triBlur.row->setProperty("styleRow", QStringLiteral("TriBlurRow"));
    triBlurSpin_ = triBlur.spin;
    triBlurSlider_ = triBlur.slider;
    triangleCard_->addWidget(triBlur.row);
    binder_.bind("triBlurRadius", triBlurSpin_);

    const NumberField triSobel = makeNumberField(
        tr("Sobel 阈值"), 0.0, 255.0, 0, 1.0, 10.0, 0, 100, 1.0,
        tr("灰度 Sobel 幅值超过该值才参与采样；越大保留的轮廓越强。"));
    triSobel.spin->setObjectName(QStringLiteral("TriSobelSpin"));
    triSobel.slider->setObjectName(QStringLiteral("TriSobelSlider"));
    triSobel.row->setProperty("styleRow", QStringLiteral("TriSobelRow"));
    triSobelSpin_ = triSobel.spin;
    triSobelSlider_ = triSobel.slider;
    triangleCard_->addWidget(triSobel.row);
    binder_.bind("triSobelThreshold", triSobelSpin_);

    const NumberField triPoints = makeNumberField(
        tr("采样阈值"), 0.0, 255.0, 0, 1.0, 10.0, 0, 100, 1.0,
        tr("卷积结果超过该值的像素才能成为三角剖分顶点。"));
    triPoints.spin->setObjectName(QStringLiteral("TriPointsSpin"));
    triPoints.slider->setObjectName(QStringLiteral("TriPointsSlider"));
    triPoints.row->setProperty("styleRow", QStringLiteral("TriPointsRow"));
    triPointsSpin_ = triPoints.spin;
    triPointsSlider_ = triPoints.slider;
    triangleCard_->addWidget(triPoints.row);
    binder_.bind("triPointsThreshold", triPointsSpin_);

    const NumberField triRate = makeNumberField(
        tr("顶点比例"), 0.0, 1.0, 3, 0.005, 0.075, 0, 100, 100.0,
        tr("从候选点里随机保留的比例：越小三角面片越大。"));
    triRate.spin->setObjectName(QStringLiteral("TriRateSpin"));
    triRate.slider->setObjectName(QStringLiteral("TriRateSlider"));
    triRate.row->setProperty("styleRow", QStringLiteral("TriRateRow"));
    triRateSpin_ = triRate.spin;
    triRateSlider_ = triRate.slider;
    triangleCard_->addWidget(triRate.row);
    binder_.bind("triPointRate", triRateSpin_);

    const NumberField triBlurFactor = makeNumberField(
        tr("模糊系数"), 1.0, 20.0, 0, 1.0, 1.0, 1, 10, 1.0,
        tr("卷积模糊核半径；越大采样分布越平滑。"));
    triBlurFactor.spin->setObjectName(QStringLiteral("TriBlurFactorSpin"));
    triBlurFactor.slider->setObjectName(QStringLiteral("TriBlurFactorSlider"));
    triBlurFactor.row->setProperty("styleRow", QStringLiteral("TriBlurFactorRow"));
    triBlurFactorSpin_ = triBlurFactor.spin;
    triBlurFactorSlider_ = triBlurFactor.slider;
    triangleCard_->addWidget(triBlurFactor.row);
    binder_.bind("triBlurFactor", triBlurFactorSpin_);

    const NumberField triEdgeFactor = makeNumberField(
        tr("边缘系数"), 1.0, 20.0, 0, 1.0, 6.0, 1, 10, 1.0,
        tr("卷积锐化核半径；越大越接近方块状色块。"));
    triEdgeFactor.spin->setObjectName(QStringLiteral("TriEdgeFactorSpin"));
    triEdgeFactor.slider->setObjectName(QStringLiteral("TriEdgeFactorSlider"));
    triEdgeFactor.row->setProperty("styleRow", QStringLiteral("TriEdgeFactorRow"));
    triEdgeFactorSpin_ = triEdgeFactor.spin;
    triEdgeFactorSlider_ = triEdgeFactor.slider;
    triangleCard_->addWidget(triEdgeFactor.row);
    binder_.bind("triEdgeFactor", triEdgeFactorSpin_);

    const NumberField triMaxPoints = makeNumberField(
        tr("最多顶点"), 1.0, 20000.0, 0, 1.0, 2500.0, 1, 20000, 1.0,
        tr("三角剖分使用的顶点上限，限制大图的处理耗时。"));
    triMaxPoints.spin->setObjectName(QStringLiteral("TriMaxPointsSpin"));
    triMaxPoints.slider->setObjectName(QStringLiteral("TriMaxPointsSlider"));
    triMaxPoints.row->setProperty("styleRow", QStringLiteral("TriMaxPointsRow"));
    triMaxPointsSpin_ = triMaxPoints.spin;
    triMaxPointsSlider_ = triMaxPoints.slider;
    triangleCard_->addWidget(triMaxPoints.row);
    binder_.bind("triMaxPoints", triMaxPointsSpin_);

    const NumberField triNoise = makeNumberField(
        tr("噪点"), 0.0, 255.0, 0, 1.0, 0.0, 0, 100, 1.0,
        tr("给成品加颗粒感；0 不加噪点。"));
    triNoise.spin->setObjectName(QStringLiteral("TriNoiseSpin"));
    triNoise.slider->setObjectName(QStringLiteral("TriNoiseSlider"));
    triNoise.row->setProperty("styleRow", QStringLiteral("TriNoiseRow"));
    triNoiseSpin_ = triNoise.spin;
    triNoiseSlider_ = triNoise.slider;
    triangleCard_->addWidget(triNoise.row);
    binder_.bind("triNoise", triNoiseSpin_);

    const NumberField triStroke = makeNumberField(
        tr("描边宽度"), 0.0, 20.0, 1, 0.5, 1.0, 0, 20, 1.0,
        tr("描边模式下的线宽；0 为最细线。"));
    triStroke.spin->setObjectName(QStringLiteral("TriStrokeSpin"));
    triStroke.slider->setObjectName(QStringLiteral("TriStrokeSlider"));
    triStroke.row->setProperty("styleRow", QStringLiteral("TriStrokeRow"));
    triStrokeSpin_ = triStroke.spin;
    triStrokeSlider_ = triStroke.slider;
    triangleCard_->addWidget(triStroke.row);
    binder_.bind("triStrokeWidth", triStrokeSpin_);

    triWireframeCombo_ = new QComboBox;
    QWidget *wireRow = makeComboRow(tr("描边模式"), triWireframeCombo_,
                                    {tr("无描边"), tr("细描边"), tr("仅描边")});
    for (int i = 0; i < triWireframeCombo_->count(); ++i)
        triWireframeCombo_->setItemData(i, i);
    triWireframeCombo_->setAccessibleName(tr("描边模式"));
    triWireframeCombo_->setToolTip(tr("细描边用半透明黑边；仅描边只画三角边线。"));
    wireRow->setProperty("styleRow", QStringLiteral("TriWireframeRow"));
    triangleCard_->addWidget(wireRow);
    binder_.bind("triWireframe", triWireframeCombo_);

    triSolidStroke_ = ParamCard::makeCheck(
        tr("纯黑描边"), tr("「仅描边」时线条统一为黑色，而不是取三角重心颜色。"));
    triGrayscale_ = ParamCard::makeCheck(
        tr("灰度输出"), tr("三角面片取灰度图的颜色，生成单色低多边形。"));
    triangleCard_->addEvenRow({triSolidStroke_, triGrayscale_}, 8);
    binder_.bind("triSolidStroke", triSolidStroke_);
    binder_.bind("triGrayscale", triGrayscale_);
    triangleCard_->addHint(tr("复刻 esimov/triangle 的模糊、Sobel、卷积、Delaunay 与绘制流程。"));

    alignSpinWidths({triBlurSpin_, triSobelSpin_, triPointsSpin_, triRateSpin_,
                     triBlurFactorSpin_, triEdgeFactorSpin_, triMaxPointsSpin_,
                     triNoiseSpin_, triStrokeSpin_});
    syncTypeVisibility();
}
