// 形状拼图页的主干：参数 ↔ 界面、生成流程、持久化；参数表单（9 张卡片）在 ShapePageCards.cpp。
// ⚠️ 参数区间与出厂默认**逐项对齐参考软件 Shape Collage Pro 4.1**（取证手法见 ShapeCollage.h 的 namespace limits 注释）。

#include "features/shape/ShapeAuto.h"
#include "features/shape/ui/ShapePage.h"

#include "core/config/AppConfig.h"
#include "core/image/Resample.h"
#include "core/io/ImageIO.h"
#include "features/shape/ui/BgPhotoDropZone.h"
#include "features/shape/ui/ColorSwatchButton.h"
#include "features/shape/ui/ShapeEditorDialog.h"
#include "features/shape/ui/ShapePreviewPainter.h"
#include "features/shape/ui/ShapeSilhouette.h"
#include "features/shape/ui/TextShapeDialog.h"
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"
#include "ui/widgets/ColorPickerDialog.h"
#include "ui/widgets/RunOverlay.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

#include <cmath>

using shapecollage::AutoParam;
using shapecollage::BgKind;
using shapecollage::ShapeKind;
using shapecollage::Unit;

namespace limits = shapecollage::limits;

namespace {


constexpr int kPreviewPhotoMax = 512;


void syncAutoButton(QPushButton *btn, bool automatic)
{
    if (!btn)
        return;
    const QSignalBlocker block(btn);
    btn->setChecked(automatic);
    btn->setText(automatic ? ShapePage::tr("自动") : ShapePage::tr("手动"));
}

// 「更多」旁方框里那张图算不算画过：暗 = 形状内部，一个暗像素都没有 ⇒ 没画过（判据与 paintCustomMask 的 lum<128 同源）。
// ⚠️⚠️ 必须判**内容**不能只判「文件在 / 能加载」：一笔不画存下的是纯白 PNG，方框被填成空白像控件坏了。
bool hasShapeContent(const QImage &img)
{
    if (img.isNull())
        return false;
    const QImage gray = img.convertToFormat(QImage::Format_Grayscale8);
    for (int y = 0; y < gray.height(); ++y) {
        const uchar *line = gray.constScanLine(y);
        for (int x = 0; x < gray.width(); ++x) {
            if (line[x] < 128)
                return true;
        }
    }
    return false;
}

// 把当前颜色喂给「颜色：」右边的色块（色块自己负责画，这里只给颜色 + tooltip）。
// ⚠️ 别改回「给按钮塞一个 14×14 图标」—— 原版是一整块色板；现对齐 #EditColorSwatch 口径（28×24）。
void paintSwatch(ColorSwatchButton *btn, const QColor &c, const QString &tip)
{
    if (!btn)
        return;
    btn->setColor(c);
    btn->setToolTip(tip);
}

} // namespace


ShapePage::ShapePage(QWidget *parent)
    : WorkbenchPage(ShapePage::tr("形状拼图"), parent)
{
    setShellModule(binder_.module());

    wireAssetHooks();

    buildParamPages();
    buildActions();
    buildWorkArea();
    wireSignals();

    binder_.captureDefaults();
    loadSettings();

    syncShapeState();
    syncAutoStates();
    refreshAutoValues();
    syncColorSwatches();
    refreshPreviewPhoto();   // 必须在 refreshPreviewCard() 之前：先把照片准备好，再画小样
    refreshPreviewCard();
    updateDerivedHint();
}

ShapePage::~ShapePage()
{
    // ⚠️ 先停回放定时器：它挂在子 QObject 里、canvas_ 在下面几层布局，Qt 销毁次序不保证 —— 野指针风险。
    if (anim_)
        anim_->haltTimer();
    buildJob_.setOnFinished(nullptr);
    buildJob_.requestCancel();
    buildJob_.waitForFinished();
}


void ShapePage::buildParamPages()
{
    // ⚠️ 每个 Tab **3 张卡**，不要加到 4 张：4 张时每张 ~224 逻辑像素，会顶破卡片右边框（数字框箭头被裁，Qt 不报错）。
    //    三个 Tab 都按 3 列算宽（setPageCardSlots(3)），卡片**逐像素等宽**，切 Tab 不跳宽。
    addParamPage(ShapePage::tr("形状和尺寸"));
    params()->setPageCardSlots(3);
    buildShapeCard();
    // 「尺寸」与「排布」两卡已合并为「尺寸与排布」（2026-11-07）；
    // 空出的第 3 槽由原「外观」页的「背景和边框」卡补上，「外观」页随之撤销。
    buildSizeArrangeCard();
    buildBackgroundCard();

    addParamPage(ShapePage::tr("高级"));
    params()->setPageCardSlots(3);
    buildRotationCard();
    buildShadowCard();
    buildOptionCard();

    params()->selectFirst();

    binder_.bindValue("shape",
                      [this] { return shapeGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          const int id = v.toInt();
                          if (QAbstractButton *b = shapeGroup_->button(id))
                              b->setChecked(true);
                      });
    binder_.bind("shapeText", shapeTextEdit_);
    assets_.bindInto(binder_);

    binder_.bindValue("auto",
                      [this] { return int(autoParam_); },
                      [this](const QVariant &v) {
                          autoParam_ = AutoParam(qBound(0, v.toInt(), 3));
                      });
    binder_.bind("collageW", collageW_);
    binder_.bind("collageH", collageH_);
    binder_.bind("collageUnit", collageUnit_);
    binder_.bind("photoSize", photoSize_);
    binder_.bind("photoUnit", photoUnit_);
    // 「全部 / 手动」真源 = 下拉当前项（0=全部，1=手动）。真源不在成员里 ⇒ 手写 bindValue。
    binder_.bindValue("countAll", [this] { return countMode_->currentIndex() == 0; },
                      [this](const QVariant &v) {
                          countMode_->setCurrentIndex(v.toBool() ? 0 : 1);
                      });
    binder_.bind("count", countSpin_);
    binder_.bind("spacing", spacingSlider_);

    binder_.bindValue("bg",
                      [this] { return bgGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          const int id = v.toInt();
                          if (QAbstractButton *b = bgGroup_->button(id))
                              b->setChecked(true);
                      });
    binder_.bind("border", borderSlider_);

    binder_.bind("randomness", randomSlider_);
    binder_.bind("avgAngle", avgAngleSlider_);
    binder_.bind("maxAngle", maxAngleSlider_);
    binder_.bind("shadowX", shadowXSlider_);
    binder_.bind("shadowY", shadowYSlider_);
    binder_.bind("noShadow", noShadowCheck_);
    binder_.bind("jagged", jaggedCheck_);
    binder_.bind("sameSize", sameSizeCheck_);
    binder_.bind("animate", animateCheck_);
    binder_.bind("shapeSilhouette", silhouetteCheck_);
}

void ShapePage::buildActions()
{
    // 主操作用强调色，与其它模块的主操作保持同一层级
    runBtn_ = addAction(ShapePage::tr("创建拼贴"), QStringLiteral("run"),
                        ShapePage::tr("按当前参数把图片列表里的照片拼成形状"),
                        /*accent=*/true);
    saveBtn_ = addAction(ShapePage::tr("保存结果"), QStringLiteral("save"),
                         ShapePage::tr("把当前拼贴另存为 PNG / JPEG"));
    saveBtn_->setEnabled(false);

    addActionGap(10);
    addResetAction(ShapePage::tr("把全部参数恢复为软件初始值。\n"
                                 "订制形状 / 背景照片路径会保留。"));
    requireImagesFor({runBtn_});
}

void ShapePage::buildWorkArea()
{
    files_ = new ImageListPanel;
    setFilePanel(files_);
    // 拼贴用**整份列表**，没有「只处理当前这张」的语义 —— 摆一个按了没反应的控件比不摆更糟
    files_->setScopeSelectorVisible(false);

    auto *center = new QWidget;
    auto *box = new QVBoxLayout(center);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(8);

    canvas_ = new ImageCanvas;
    // ⚠️ 预览区**不要**中央那个「点击 / 拖入图片」空态：本页的输入是左侧照片列表，往预览拖图没有语义。
    canvas_->setDropZoneEnabled(false);
    auto *pane = makeCanvasPane(ShapePage::tr("预览"), canvas_);
    // 「编辑」开关（复刻原版 Edit）：勾上进逐子图编辑 —— 拖动移动、手柄旋转/等比缩放（见 ShapeTileEditor）。
    editBtn_ = new QPushButton(ShapePage::tr("编辑"));
    editBtn_->setCheckable(true);
    editBtn_->setProperty("toggle", true);
    editBtn_->setIcon(Theme::icon(QStringLiteral("edit"), 15));
    editBtn_->setIconSize(QSize(15, 15));
    editBtn_->setToolTip(ShapePage::tr("点选子图拖动移动，手柄旋转缩放"));
    editBtn_->setAccessibleName(ShapePage::tr("编辑子图"));
    editBtn_->setEnabled(false);
    pane->addHeadWidget(editBtn_);
    canvas_->installEventFilter(this);
    box->addWidget(pane, 1);
    // 处理进度不再摆页头进度条：盖超分页同款 RunOverlay（转圈 + 百分比 + 呼吸副标题）在预览上。
    // 遮罩里的「停止」复用主按钮的取消路径 —— 生成期间 onRun() 就是取消（见 onRun 的 building_ 分支）。
    runOverlay_ = new RunOverlay(canvas_);
    connect(runOverlay_, &RunOverlay::stopRequested, this, [this] {
        if (building_)
            onRun();
    });

    canvasBar_ = new CanvasInfoBar(ShapePage::tr("在左侧图片列表里添加照片，然后点「创建拼贴」"));
    box->addWidget(canvasBar_);

    auto *sp = makeSplitter({files_, center}, {0, 1},
                            {kFileColumnWidth, 910},
                            QStringLiteral("workspace"));
    workArea()->addWidget(sp, 1);
}

void ShapePage::wireSignals()
{
    connect(runBtn_, &QPushButton::clicked, this, &ShapePage::onRun);
    connect(saveBtn_, &QPushButton::clicked, this, &ShapePage::onSaveResult);
    // 「编辑」开关：图标随勾选态变色（勾上 = 强调底上的白图标，同 accentButton 的口径）
    connect(editBtn_, &QPushButton::toggled, this, &ShapePage::onEditToggled);

    const QList<QPair<QPushButton *, AutoParam>> autos{
        {autoCollageBtn_, AutoParam::CollageSize},
        {autoPhotoBtn_, AutoParam::PhotoSize},
        {autoCountBtn_, AutoParam::Count},
        {autoSpacingBtn_, AutoParam::Spacing},
    };
    for (const auto &pair : autos) {
        connect(pair.first, &QPushButton::clicked, this, [this, ap = pair.second] {
            autoParam_ = ap;
            syncAutoStates();
            refreshAutoValues();
            saveSettings();
        });
    }

    // ⚠️⚠️ 本页此前**没有任何「改动即存」的路径**：改间距/边框/随机性/角度/阴影/宽高再退出全部回旧值。
    //    现在走基类统一口径（300ms 防抖 + 退出兜底）：拖滑杆不会每格写一次 ini，停手即落盘，被强杀也不丢。
    setupParamSaving();
    const auto onParamEdit = [this] {
        if (binder_.isLoading())
            return;
        refreshAutoValues();
        touchParams();
    };

    const QVector<QWidget *> bound = binder_.boundWidgets();
    for (QWidget *w : bound) {
        if (auto *spin = qobject_cast<QSpinBox *>(w))
            connect(spin, &QSpinBox::valueChanged, this, onParamEdit);
        else if (auto *dspin = qobject_cast<QDoubleSpinBox *>(w))
            connect(dspin, &QDoubleSpinBox::valueChanged, this, onParamEdit);
        else if (auto *slider = qobject_cast<QSlider *>(w))
            connect(slider, &QSlider::valueChanged, this, onParamEdit);
        else if (auto *combo = qobject_cast<QComboBox *>(w))
            connect(combo, &QComboBox::currentIndexChanged, this, onParamEdit);
        else if (auto *check = qobject_cast<QCheckBox *>(w))
            connect(check, &QCheckBox::toggled, this, onParamEdit);
    }

    // 只读数值回显：滑块是唯一输入，数值标签只跟滑块走（原数值框的双向同步已删，
    // 同「边框尺寸」2026-11-07 的定稿口径）。小样刷新 / onParamEdit 由绑 Widgets 的
    // 通用连线与 refreshPreviewCard 的连线承担。
    connect(spacingSlider_, &QSlider::valueChanged, this, [this](int v) {
        spacingValueLabel_->setText(QStringLiteral("%1 %").arg(v));
    });
    connect(borderSlider_, &QSlider::valueChanged, this, [this](int v) {
        borderValueLabel_->setText(QStringLiteral("%1 %").arg(v));
    });
    connect(avgAngleSlider_, &QSlider::valueChanged, this, [this](int v) {
        avgAngleValueLabel_->setText(QStringLiteral("%1°").arg(v));
    });
    connect(maxAngleSlider_, &QSlider::valueChanged, this, [this](int v) {
        maxAngleValueLabel_->setText(ShapePage::tr("± %1°").arg(v));
    });
    connect(shadowXSlider_, &QSlider::valueChanged, this, [this](int v) {
        shadowXValueLabel_->setText(QStringLiteral("%1 %").arg(v / 10.0, 0, 'f', 1));
    });
    connect(shadowYSlider_, &QSlider::valueChanged, this, [this](int v) {
        shadowYValueLabel_->setText(QStringLiteral("%1 %").arg(v / 10.0, 0, 'f', 1));
    });

    connect(shapeGroup_, &QButtonGroup::idToggled, this, [this, onParamEdit](int, bool) {
        syncShapeState();
        onParamEdit();
    });
    connect(countMode_, &QComboBox::currentIndexChanged, this, [this, onParamEdit] {
        syncAutoStates();
        onParamEdit();
    });

    connect(bgGroup_, &QButtonGroup::idToggled, this, [this, onParamEdit](int, bool) {
        syncColorSwatches();
        refreshPreviewCard();
        onParamEdit();
    });
    connect(bgColorBtn_, &QPushButton::clicked, this, &ShapePage::pickBgColor);
    connect(borderColorBtn_, &QPushButton::clicked, this, &ShapePage::pickBorderColor);
    // 「照片」旁的小方框：点它选文件（继承来的 clicked），拖图片进来走 photoDropped。
    // 两条路最终都落到同一份状态（背景照片 + 「照片」单选选中 + 刷新色块/小样/落盘）。
    connect(bgPhotoDrop_, &BgPhotoDropZone::clicked, this, &ShapePage::pickBgPhoto);
    connect(bgPhotoDrop_, &BgPhotoDropZone::photoDropped, this, [this](const QString &path) {
        bgPhotoRadio_->setChecked(true);
        assets_.setBgPhoto(path);
    });
    // 「...」按钮 —— 打开「文字形的拼贴形状」对话框（字体 / 粗斜体 / 字间距 / 竖排 / 符号表）。
    // ⚠️ 必须先 shapeText_->setChecked(true) 再弹窗（原版先自动选「文字」），否则取到旧形状、卡上仍停「长方形」。
    connect(textDialogBtn_, &QPushButton::clicked, this, [this] {
        shapeText_->setChecked(true);
        openTextShapeDialog();
    });
    // 「形状文字」输入框：**必须自己接** —— 它只有 binder 绑定，没有任何 connect 指向它 ⇒
    //    直接敲字既不刷新也不落盘。⚠️ 敲字**不切换**形状单选（原版实测点输入框只给焦点）。
    connect(shapeTextEdit_, &QLineEdit::textChanged, this, [this, onParamEdit] {
        if (binder_.isLoading())
            return;
        refreshPreviewCard();
        onParamEdit();
    });
    // 「更多」旁的方框 —— 点一下直接打开「订制拼贴形状」。
    // ⚠️ 同样要先 shapeMore_->setChecked(true)（原版实测先自动选上「更多」再弹窗）。
    connect(customShapePreview_, &QPushButton::clicked, this, [this] {
        shapeMore_->setChecked(true);
        pickCustomShape();
    });
    connect(borderSlider_, &QSlider::valueChanged, this, [this] { refreshPreviewCard(); });
    connect(noShadowCheck_, &QCheckBox::toggled, this, [this] {
        const bool off = noShadowCheck_->isChecked();
        shadowXSlider_->setEnabled(!off);
        shadowYSlider_->setEnabled(!off);
        shadowXValueLabel_->setEnabled(!off);
        shadowYValueLabel_->setEnabled(!off);
        // 小样里画着投影 ⇒ 开关与两条偏移都要重画（原版的预览也是实时的）。
        refreshPreviewCard();
    });
    connect(shadowXSlider_, &QSlider::valueChanged, this, [this] { refreshPreviewCard(); });
    connect(shadowYSlider_, &QSlider::valueChanged, this, [this] { refreshPreviewCard(); });
    // 「形状剪影」：勾/不勾立刻在**当前**预览上生效（不用重新生成）。
    // 动画回放中不插手（那一轮的底由回放机件冻结，参数已冻结）。
    connect(silhouetteCheck_, &QCheckBox::toggled, this, [this] {
        if (hasResult_ && !result_.isNull() && !anim_->active())
            canvas_->setImage(withSilhouette(result_));
    });

    connect(files_, &ImageListPanel::imagesChanged, this, [this] {
        refreshAutoValues();
        updateDerivedHint();
        refreshPreviewPhoto();
        refreshPreviewCard();
    });

    buildJob_.setOnFinished([this] { onBuildFinished(); });

    anim_ = new shapeui::ShapeAnimPlayback(this);
    wireAnimHooks();

    // 进度不再走页头条（超分同款遮罩），这里只登记按钮与列表的批量冻结。
    setBatchTargets(nullptr, {runBtn_, saveBtn_}, files_);
}


shapecollage::Params ShapePage::paramsFromUi() const
{
    shapecollage::Params p;

    p.shape = ShapeKind(qBound(0, shapeGroup_->checkedId(), 5));
    p.shapeText = shapeTextEdit_->text();
    const shapeui::ShapeAssets::TextShape &ts = assets_.textShape();
    p.textFontFamily = ts.family;
    p.textBold = ts.bold;
    p.textItalic = ts.italic;
    p.textSpacing = ts.spacing;
    p.textVertical = ts.vertical;
    p.customShapePath = assets_.customShapePath();

    p.autoParam = autoParam_;
    p.collageW = collageW_->value();
    p.collageH = collageH_->value();
    p.collageUnit = Unit(qBound(0, collageUnit_->currentData().toInt(), 3));
    p.photoSize = photoSize_->value();
    p.photoUnit = Unit(qBound(0, photoUnit_->currentData().toInt(), 3));
    p.countAll = countMode_->currentIndex() == 0;
    p.count = countSpin_->value();
    p.spacingPct = double(spacingSlider_->value());

    p.bg = BgKind(qBound(0, bgGroup_->checkedId(), 2));
    p.bgColor = assets_.bgColor();
    p.bgPhotoPath = assets_.bgPhotoPath();
    p.borderColor = assets_.borderColor();
    p.borderPct = borderSlider_->value();

    p.randomness = randomSlider_->value();
    p.avgAngle = avgAngleSlider_->value();
    p.maxAngle = maxAngleSlider_->value();
    p.shadowX = shadowXSlider_->value() / 10.0;
    p.shadowY = shadowYSlider_->value() / 10.0;
    p.noShadow = noShadowCheck_->isChecked();
    p.jagged = jaggedCheck_->isChecked();
    p.sameSize = sameSizeCheck_->isChecked();
    p.animate = animateCheck_->isChecked();
    p.shapeSilhouette = silhouetteCheck_->isChecked();
    return p;
}

// 阴影偏移量程（对齐原版，活体实测）：常态 ±5%（滑块 ±50），更大时撑到刚好装下，**X/Y 共用同一个量程**；
// 会话内只增不减（11.5 拖回 10.5 后 End 仍回 11.5）—— 所以这里只负责「长大」。
void ShapePage::growShadowRange(double valuePct)
{
    const int need = qBound(limits::kShadowBaseX10,
                            qRound(qAbs(valuePct) * 10.0),
                            limits::kShadowMaxX10);
    if (need <= shadowXSlider_->maximum())
        return;
    const QSignalBlocker bx(shadowXSlider_);
    const QSignalBlocker by(shadowYSlider_);
    shadowXSlider_->setRange(-need, need);
    shadowYSlider_->setRange(-need, need);
}

void ShapePage::resetShadowRange()
{
    const QSignalBlocker bx(shadowXSlider_);
    const QSignalBlocker by(shadowYSlider_);
    shadowXSlider_->setRange(-limits::kShadowBaseX10, limits::kShadowBaseX10);
    shadowYSlider_->setRange(-limits::kShadowBaseX10, limits::kShadowBaseX10);
}

// 图片间距量程（对齐原版，活体实测）：**滑块**常态 25..200（%），超出时撑到刚好装下，硬限 0..500；
// 会话内只增不减；**数值框**保持硬量程 0..500 不动（原版常态量程下直接敲 300 能进去）。
void ShapePage::growSpacingRange(double valuePct)
{
    const int v = qRound(valuePct);
    const int needMin = qMax(limits::kSpacingMin, qMin(limits::kSpacingBaseMin, v));
    const int needMax = qMin(limits::kSpacingMax, qMax(limits::kSpacingBaseMax, v));
    const int lo = qMin(spacingSlider_->minimum(), needMin);
    const int hi = qMax(spacingSlider_->maximum(), needMax);
    if (lo == spacingSlider_->minimum() && hi == spacingSlider_->maximum())
        return;
    const QSignalBlocker bs(spacingSlider_);
    spacingSlider_->setRange(lo, hi);
}

void ShapePage::resetSpacingRange()
{
    const QSignalBlocker bs(spacingSlider_);
    spacingSlider_->setRange(limits::kSpacingBaseMin, limits::kSpacingBaseMax);
}

void ShapePage::syncShapeState()
{
    // ⚠️⚠️ 这里**故意什么都不禁用** —— 别「顺手」给 shapeTextEdit_ / textDialogBtn_ 加 setEnabled(选中「文字」)。
    //    原版实测两者**始终可用**、点输入框只拿焦点不切形状、「...」/「订制形状」先选上对应单选（曾灰掉被用户否了）。
    customShapePreview_->setEnabled(true);   // 「订制形状」方框始终可点（与原版一致）
}

void ShapePage::syncAutoStates()
{
    const bool collageAuto = autoParam_ == AutoParam::CollageSize;
    const bool photoAuto = autoParam_ == AutoParam::PhotoSize;
    const bool countAuto = autoParam_ == AutoParam::Count;
    const bool spacingAuto = autoParam_ == AutoParam::Spacing;

    syncAutoButton(autoCollageBtn_, collageAuto);
    syncAutoButton(autoPhotoBtn_, photoAuto);
    syncAutoButton(autoCountBtn_, countAuto);
    syncAutoButton(autoSpacingBtn_, spacingAuto);

    collageW_->setEnabled(!collageAuto);
    collageH_->setEnabled(!collageAuto);
    collageUnit_->setEnabled(!collageAuto);
    photoSize_->setEnabled(!photoAuto);
    photoUnit_->setEnabled(!photoAuto);
    countMode_->setEnabled(!countAuto);
    countSpin_->setEnabled(!countAuto && countMode_->currentIndex() == 1);
    spacingSlider_->setEnabled(!spacingAuto);
    spacingValueLabel_->setEnabled(!spacingAuto);

    const bool noShadow = noShadowCheck_->isChecked();
    shadowXSlider_->setEnabled(!noShadow);
    shadowYSlider_->setEnabled(!noShadow);
    shadowXValueLabel_->setEnabled(!noShadow);
    shadowYValueLabel_->setEnabled(!noShadow);
}

void ShapePage::refreshAutoValues()
{
    if (binder_.isLoading())
        return;

    shapecollage::Params p = paramsFromUi();
    const QStringList imgs = files_ ? files_->currentImages() : QStringList();
    // 代表长宽比 / 最大长边按列表内容缓存：这里被每个滑杆 / 数值框 tick 打到，
    if (imgs != autoPhotoKey_) {
        autoPhotoKey_ = imgs;
        autoPhotoAspect_ = shapecollage::representativePhotoAspect(imgs);
        autoPhotoLongEdge_ = shapecollage::representativePhotoLongEdge(imgs);
    }
    p = shapecollage::resolveAuto(p, imgs.size(), autoPhotoAspect_, autoPhotoLongEdge_);

    switch (autoParam_) {
    case AutoParam::CollageSize: {
        const QSignalBlocker b1(collageW_);
        const QSignalBlocker b2(collageH_);
        collageW_->setValue(p.collageW);
        collageH_->setValue(p.collageH);
        break;
    }
    case AutoParam::PhotoSize: {
        const QSignalBlocker b(photoSize_);
        photoSize_->setValue(p.photoSize);
        break;
    }
    case AutoParam::Count: {
        const QSignalBlocker b(countSpin_);
        countSpin_->setValue(p.count);
        break;
    }
    case AutoParam::Spacing: {
        const QSignalBlocker b1(spacingSlider_);
        spacingSlider_->setValue(qRound(p.spacingPct));
        spacingValueLabel_->setText(QStringLiteral("%1 %").arg(qRound(p.spacingPct)));
        break;
    }
    }
    updateDerivedHint();
}

void ShapePage::updateDerivedHint()
{
    if (!canvasBar_)
        return;
    if (hasResult_ && !result_.isNull()) {
        canvasBar_->setInfo(ShapePage::tr("%1 × %2 像素 ｜ 共 %3 张照片")
                                .arg(result_.width())
                                .arg(result_.height())
                                .arg(resultCount_));
        return;
    }
    const shapecollage::Params p = paramsFromUi();
    const int w = shapecollage::unitToPx(p.collageW, p.collageUnit);
    const int h = shapecollage::unitToPx(p.collageH, p.collageUnit);
    const int s = shapecollage::unitToPx(p.photoSize, p.photoUnit);
    const int n = files_ ? files_->currentImages().size() : 0;
    canvasBar_->setInfo(ShapePage::tr("拼贴 %1 × %2 像素 ｜ 照片 %3 像素 ｜ 间距 %4% ｜ 列表 %5 张")
                            .arg(w)
                            .arg(h)
                            .arg(s)
                            .arg(qRound(p.spacingPct))
                            .arg(n));
}


void ShapePage::openTextShapeDialog()
{
    // 「...」按钮 —— 打开**独立窗口**「文字形的拼贴形状」：文字输入框、白底黑字实时掩膜预览、
    // 字体下拉 + B/I + 字距滑块（0..300、出厂 100）+ 竖排 / 符号表。⚠️ 形状卡上只有这一颗按钮（原版就没有）。
    shapecollage::Params p = paramsFromUi();
    p.shape = ShapeKind::Text;
    p.shapeText = shapeTextEdit_->text();

    shapeui::TextShapeDialog dlg(p, this);
    if (dlg.exec() != QDialog::Accepted)
        return;

    shapeTextEdit_->setText(dlg.text());
    shapeui::ShapeAssets::TextShape ts;
    ts.family = dlg.fontFamily();
    ts.bold = dlg.bold();
    ts.italic = dlg.italic();
    ts.spacing = dlg.spacing();
    ts.vertical = dlg.vertical();
    assets_.setTextShape(ts);
}

void ShapePage::pickCustomShape()
{
    // 打开「订制拼贴形状」对话框（复刻参考软件的同名窗口）：
    QImage initial;
    if (!assets_.customShapePath().isEmpty())
        initial.load(assets_.customShapePath());

    shapeui::ShapeEditorDialog dlg(initial, this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const QImage shape = dlg.resultImage();
    if (shape.isNull())
        return;

    // ⚠️ 落到 data/shape/custom_shape.png —— 算法层按「黑白图当掩膜」读这个文件，
    const QString dir = AppConfig::moduleDataDir(QStringLiteral("shape"));
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/custom_shape.png");
    if (!shape.save(path, "PNG")) {
        QMessageBox::warning(this, ShapePage::tr("订制形状"),
                             ShapePage::tr("形状存不下来：%1").arg(path));
        return;
    }
    customShapePreview_->setToolTip(ShapePage::tr("当前形状：%1，再点可重画").arg(path));
    assets_.setCustomShape(path);
}

void ShapePage::refreshCustomPreview()
{
    if (!customShapePreview_)
        return;

    // 两级来源：① 用户定制路径 ② data/shape/custom_shape.png（上次会话存的）；读出来是**空形状** ⇒ 回到两行文字提示。
    // ⚠️ 别再兜底画心形缩略图 —— 原版没定制过时就是一块纯文字方框（判据见 hasShapeContent）。
    QImage img;
    const QString customPath = assets_.customShapePath();
    if (!customPath.isEmpty())
        img.load(customPath);
    if (img.isNull()) {
        const QString def = AppConfig::moduleDataDir(QStringLiteral("shape"))
                          + QStringLiteral("/custom_shape.png");
        img.load(def);
    }

    // 方框只有两种样子：**定制形状缩略图** 或 **两行文字提示**；判据 = 图里**真的有形状**（见 hasShapeContent）。
    // ⚠️ 与「哪个形状单选被选中」**无关**：只要画过就一直显示缩略图。
    if (!hasShapeContent(img)) {
        customShapePreview_->setIcon(QIcon());
        customShapePreview_->setText(ShapePage::tr("订制\n形状"));
        return;
    }

    customShapePreview_->setText(QString());
    customShapePreview_->setIcon(QPixmap::fromImage(img));
}

// 三条 picker 都只剩「问用户」这一半：拿到结果 → 落单选（刷色块时要读它）→ 交给机件。
// 「刷色块 + 重画小样 + 存盘」这一串**只有一份**，在 wireAssetHooks() 的 onAppearanceChanged 里。
void ShapePage::pickBgColor()
{
    const QColor c = ColorPickerDialog::getColor(assets_.bgColor(), this, ShapePage::tr("背景颜色"));
    if (!c.isValid())
        return;
    bgColorRadio_->setChecked(true);
    assets_.setBgColor(c);
}

void ShapePage::pickBorderColor()
{
    const QColor c = ColorPickerDialog::getColor(assets_.borderColor(), this, ShapePage::tr("边框颜色"));
    if (!c.isValid())
        return;
    assets_.setBorderColor(c);
}

void ShapePage::pickBgPhoto()
{
    const QString path = QFileDialog::getOpenFileName(
        this, ShapePage::tr("选择背景照片"), outDir_,
        ShapePage::tr("图片 (*.png *.jpg *.jpeg *.bmp *.webp)"));
    if (path.isEmpty())
        return;
    bgPhotoRadio_->setChecked(true);
    assets_.setBgPhoto(path);
}

void ShapePage::syncColorSwatches()
{
    const auto bg = BgKind(qBound(0, bgGroup_->checkedId(), 2));
    const QColor bgColor = assets_.bgColor();

    // 背景色块的三态取色在机件里（纯函数 `ShapeAssets::bgSwatchColor`，由 assetsgate 逐值门禁）；
    paintSwatch(bgColorBtn_, shapeui::ShapeAssets::bgSwatchColor(bg, bgColor),
                bg == BgKind::Color
                    ? ShapePage::tr("背景颜色 %1；点击打开取色器").arg(bgColor.name().toUpper())
                    : (bg == BgKind::Transparent ? ShapePage::tr("背景透明（不用颜色）")
                                                 : ShapePage::tr("背景使用照片")));

    const QColor borderColor = assets_.borderColor();
    paintSwatch(borderColorBtn_, borderColor,
                ShapePage::tr("照片边框颜色 %1；点击打开取色器").arg(borderColor.name().toUpper()));

    // 「照片」旁的方框：有照片就显示缩略图，没有就回到原版那几行灰字「把照片拉到这里」。
    const QString bgPhotoPath = assets_.bgPhotoPath();
    bgPhotoDrop_->setPhoto(bgPhotoPath);
    bgPhotoDrop_->setToolTip(bgPhotoPath.isEmpty()
                                 ? ShapePage::tr("点一下选一张照片当背景，或把图片直接拖进来")
                                 : bgPhotoPath);
}

// 预览小样里的照片 = **图片列表的第一张**（原版口径，见 refreshPreviewCard 的说明）。
// ⚠️ 按路径缓存：refreshPreviewCard() 被滑杆反复打到，绝不能读磁盘；只在第一张真换了时才重读。
void ShapePage::refreshPreviewPhoto()
{
    const QStringList images = files_ ? files_->currentImages() : QStringList();
    const QString first = images.isEmpty() ? QString() : images.first();
    if (first == previewPhotoPath_)
        return;
    previewPhotoPath_ = first;
    previewPhotoImage_ = first.isEmpty()
                             ? QImage()
                             : algo::loadThumbnail(first, QSize(kPreviewPhotoMax, kPreviewPhotoMax));
}

void ShapePage::refreshPreviewCard()
{
    if (!previewSwatch_)
        return;
    const QPixmap pm = previewPixmap(previewSwatch_->size(), previewSwatch_->devicePixelRatioF());
    if (!pm.isNull())
        previewSwatch_->setPixmap(pm);
}

// 「外观 · 预览」小样 —— 逐项对齐原版方框：列表第一张照片（空列表灰样例块）+ 边框 + 等宽留白
// 绘制本体在 shapeui::renderAppearancePreview（门禁缝 previewgate.cpp）；这里只读成 AppearancePreviewSpec。
QPixmap ShapePage::previewPixmap(const QSize &logicalSize, qreal dpr) const
{
    shapeui::AppearancePreviewSpec s;
    s.logicalSize = logicalSize;
    s.dpr = dpr;
    s.bg = BgKind(qBound(0, bgGroup_->checkedId(), 2));
    s.bgColor = assets_.bgColor();
    // ⚠️ 只在「背景 = 照片」时才读磁盘（滑杆拖动 / 换色不该触发解码），且解码按路径缓存 ——
    //    本函数被每条滑杆的 valueChanged 打到，每次 tick 整图解码会把「边界尺寸」拖卡。
    const QString bgPhotoPath = assets_.bgPhotoPath();
    if (s.bg == BgKind::Photo && !bgPhotoPath.isEmpty()) {
        if (bgPhotoPath != bgPhotoCachePath_) {
            bgPhotoCachePath_ = bgPhotoPath;
            bgPhotoCache_ = QImage(bgPhotoPath);
        }
        s.bgPhoto = bgPhotoCache_;
    }
    s.borderColor = assets_.borderColor();
    s.borderFrac = qMax(0.0, double(borderSlider_->value())) / 100.0;   // 边界尺寸%（整数滑块）
    s.noShadow = noShadowCheck_->isChecked();
    s.shadowXFrac = shadowXSlider_->value() / 1000.0;
    s.shadowYFrac = shadowYSlider_->value() / 1000.0;
    s.photo = previewPhotoImage_;
    return shapeui::renderAppearancePreview(s);
}


void ShapePage::onRun()
{
    // ⚠️ 生成期间再点这个按钮 = **取消**。原版动画期间主按钮就是从「创建」变「取消」，
    if (building_) {
        cancelRequested_ = true;
        if (anim_->workerDone()) {
            // 算法**已经算完**（边算边播的帧还在放）：取消 = 停回放、直接落成品。
            // ⚠️ 这条分支必须自己收尾 —— 走「置取消位」的话没人再调 onBuildFinished 失败分支，busy 永远放不掉。
            anim_->stop(true);
            return;
        }
        // 还在算：停下节拍，画面就停在当前这一帧。算法那边一收到取消位就收工，
        // busy 交给 onBuildFinished 的失败分支放掉（它认得 cancelRequested_）。
        anim_->abortStream();
        buildJob_.requestCancel();
        if (runBtn_)
            runBtn_->setText(ShapePage::tr("正在取消…"));
        return;
    }
    // 上一轮的动画可能还在放：先收掉（否则新结果出来时旧定时器还在往画布上画旧帧）
    anim_->stop(false);
    const QStringList paths = files_ ? files_->currentImages() : QStringList();
    if (paths.isEmpty()) {
        QMessageBox::information(this, ShapePage::tr("还没有照片"),
                                 ShapePage::tr("请先把照片拖进右侧的图片列表，再点「创建拼贴」。"));
        return;
    }

    const shapecollage::Params p = paramsFromUi();
    if (p.shape == ShapeKind::Text && p.shapeText.trimmed().isEmpty()) {
        QMessageBox::warning(this, ShapePage::tr("创建失败"),
                             ShapePage::tr("「文字」形状的内容不能为空。"));
        return;
    }
    if (p.shape == ShapeKind::Custom && p.customShapePath.isEmpty()) {
        QMessageBox::warning(this, ShapePage::tr("创建失败"),
                             ShapePage::tr("请先点「订制形状」画一个形状，或从预设里挑一个。"));
        return;
    }

    cancelRequested_ = false;
    setBusy(true);
    //      画面在解码/掩膜后立刻出现；帧尺寸按点击时参数解出（与 create 同一套 resolveAuto），对不上退回「算完再放」。
    if (canvas_ && anim_ && p.animate) {
        const shapecollage::Params rq = shapecollage::resolveAuto(
            p, paths.size(), shapecollage::representativePhotoAspect(paths),
            shapecollage::representativePhotoLongEdge(paths));
        const QSize collageSize(
            qBound(16, shapecollage::unitToPx(rq.collageW, rq.collageUnit), 20000),
            qBound(16, shapecollage::unitToPx(rq.collageH, rq.collageUnit), 20000));
        anim_->beginStream(paths, collageSize);
    }
    const bool streaming = anim_->streaming();
    using CancelFlag = ui::BackgroundJob<shapecollage::Result>::CancelFlag;
    buildJob_.startCancellable([this, paths, p, streaming](const CancelFlag &cancel) {
        shapecollage::FrameSink sink;
        // ⚠️ 回调在工作线程里 ⇒ 一律队列投递回 UI 线程再碰控件；页面先销毁时 Qt 会自动
        if (streaming) {
            sink = [this](const QVector<shapecollage::Placement> &fr, int pct) {
                QMetaObject::invokeMethod(this, [this, fr, pct] { anim_->pushFrame(fr, pct); },
                                          Qt::QueuedConnection);
            };
        }
        auto onProg = [this, streaming](int v) {
            if (!streaming)
                return;
            QMetaObject::invokeMethod(this, [this, v] { anim_->setLoadProgress(v); },
                                      Qt::QueuedConnection);
        };
        return shapecollage::create(paths, p, cancel.data(), onProg, sink);
    });
}

void ShapePage::onBuildFinished()
{
    // 「迟到的 finished」守卫已由 BackgroundJob 负责。但它兜不住后台异常：
    shapecollage::Result r;
    if (buildJob_.resultCount() > 0)
        r = buildJob_.result();

    if (r.image.isNull()) {
        anim_->stop(false);
        setBusy(false);
        // ⚠️ 用户自己点的「取消」不弹框 —— 他刚点的就是取消，再弹一个「创建失败」是打脸。
        if (!cancelRequested_)
            QMessageBox::warning(this, ShapePage::tr("创建失败"),
                                 r.error.isEmpty() ? ShapePage::tr("未知错误") : r.error);
        cancelRequested_ = false;
        return;
    }

    result_ = r.image;
    resultMask_ = r.mask;
    resultSize_ = r.image.size();
    resultCount_ = r.placements.size();
    hasResult_ = true;
    // 「编辑」机件换上新 collage：渲染口径三件套 + 小图随 Result 一起交出。编辑态按钮不弹起
    tileEditor_.setCollage(r.placements, r.thumbs, r.resolved, r.canvas, r.photoPx);
    if (editBtn_ && editBtn_->isChecked())
        tileEditor_.setEditMode(true);
    updateDerivedHint();
    if (!r.error.isEmpty())
        canvasBar_->setInfo(ShapePage::tr("%1 ｜ %2 × %3 像素")
                                .arg(r.error)
                                .arg(result_.width())
                                .arg(result_.height()));

    // 回放机件需要照片路径来备小图（与 onRun 同源：就是列表里当前那批照片）。
    const QStringList paths = files_ ? files_->currentImages() : QStringList();

    // ⚠️ 回放期间**保持 busy**：主按钮这时是「取消拼贴」，点它 = 中止、画面停在当前帧（见 onRun）。
    if (anim_->streaming()) {
        if (anim_->expectedSize() != result_.size()) {
            // 帧尺寸与成品对不上（点击后参数被改过等）：丢掉流式结果，按成品尺寸重放一遍，
            // 免得把比例不对的画面留在屏幕上。
            anim_->stop(false);
            if (r.frames.size() > 1 && !cancelRequested_) {
                // ⚠️ anim_->stop 刚把 busy 放掉了，这里必须重新占住 —— 回放期间主按钮
                //    就是「取消拼贴」（原版动画期间同理）；不占的话点它等于开新一轮。
                setBusy(true);
                anim_->playReplay(r.frames, r.framePct, paths, result_.size());
            } else {
                setBusy(false);
                canvas_->setImage(withSilhouette(result_));
            }
            return;
        }
        anim_->markWorkerDone();
        return;
    }
    if (r.frames.size() > 1 && !cancelRequested_)
        anim_->playReplay(r.frames, r.framePct, paths, result_.size());
    else {
        setBusy(false);
        canvas_->setImage(withSilhouette(result_));
    }
}


void ShapePage::wireAnimHooks()
{
    shapeui::ShapeAnimPlayback::Hooks h;
    h.params = [this] { return paramsFromUi(); };
    h.viewSize = [this] { return canvas_ ? canvas_->size() : QSize(); };
    h.finalImage = [this] { return withSilhouette(result_); };
    h.showImage = [this](const QImage &img) {
        if (canvas_)
            canvas_->setImage(img);
    };
    h.resetProgress = [this] {
        runOverlay_->begin();
        runOverlay_->setText(ShapePage::tr("0%"));
    };
    h.raiseProgress = [this](int v) {
        runOverlay_->setText(ShapePage::tr("%1%").arg(v));
    };
    h.setBusy = [this](bool b) { setBusy(b); };
    anim_->setHooks(h);
}

void ShapePage::wireAssetHooks()
{
    shapeui::ShapeAssets::Hooks h;
    // 两种颜色 / 背景照片：刷两颗色块与拖放框 → 重画外观小样 → 存盘。
    // ⚠️ 这一串只有这一份（从前在三个 picker 里各抄一遍，漏一句没有任何东西会响）。
    h.onAppearanceChanged = [this] {
        syncColorSwatches();
        refreshPreviewCard();
        saveSettings();
    };
    h.onCustomShapeChanged = [this] {
        saveSettings();
        refreshAutoValues();
        refreshCustomPreview();
    };
    h.onTextChanged = [this] {
        syncShapeState();
        refreshAutoValues();
        saveSettings();
    };
    assets_.setHooks(h);
}

// 「形状剪影」开关：把 8% 黑的形状轮廓**垫在照片底下**当底图；只有**背景像素**被压暗
// 绘制本体在 shapeui::applySilhouette；这里只把控件状态读成入参（掩膜注入 resultMask_，探针造不出来）。
QImage ShapePage::previewSilhouette(const QImage &base, const QImage &mask) const
{
    return shapeui::applySilhouette(base, mask, paramsFromUi(),
                                    silhouetteCheck_ && silhouetteCheck_->isChecked());
}

QImage ShapePage::withSilhouette(const QImage &base) const
{
    if (base.isNull() || resultMask_.isNull() || resultMask_.size() != base.size())
        return base;
    return previewSilhouette(base, resultMask_);
}

void ShapePage::onSaveResult()
{
    if (!hasResult_ || result_.isNull()) {
        QMessageBox::information(this, ShapePage::tr("还没有拼贴"),
                                 ShapePage::tr("请先点「创建拼贴」生成一张。"));
        return;
    }
    const QString suggested = outputDir() + QStringLiteral("/拼贴.png");
    const QString path = QFileDialog::getSaveFileName(
        this, ShapePage::tr("保存拼贴"), suggested,
        ShapePage::tr("PNG 图片 (*.png);;JPEG 图片 (*.jpg)"));
    if (path.isEmpty())
        return;
    if (doSave(path))
        canvasBar_->setInfo(ShapePage::tr("已保存：%1").arg(path));
}

bool ShapePage::doSave(const QString &path)
{
    QImage out = result_;
    const bool jpeg = path.endsWith(QLatin1String(".jpg"), Qt::CaseInsensitive)
                      || path.endsWith(QLatin1String(".jpeg"), Qt::CaseInsensitive);
    if (jpeg) {
        // JPEG 不支持透明：透明背景先压到白底上，否则存出来是黑块
        if (out.hasAlphaChannel()) {
            QImage flat(out.size(), QImage::Format_RGB32);
            flat.fill(Qt::white);
            QPainter p(&flat);
            p.drawImage(0, 0, out);
            p.end();
            out = flat;
        }
        if (!out.save(path, "JPEG", 92)) {
            QMessageBox::warning(this, ShapePage::tr("保存失败"),
                                 ShapePage::tr("无法写入 %1").arg(path));
            return false;
        }
    } else if (!out.save(path, "PNG")) {
        QMessageBox::warning(this, ShapePage::tr("保存失败"),
                             ShapePage::tr("无法写入 %1").arg(path));
        return false;
    }
    outDir_ = QFileInfo(path).absolutePath();
    saveSettings();
    return true;
}

QString ShapePage::outputDir() const
{
    if (!outDir_.isEmpty())
        return outDir_;
    return AppConfig::rootDir() + QStringLiteral("/output");
}

void ShapePage::setBusy(bool busy)
{
    building_ = busy;
    // ⚠️ setBatchRunning(true) 会把「单张动作」按钮一并禁掉（批量与单张互斥），但生成期间
    if (runBtn_) {
        runBtn_->setEnabled(true);
        runBtn_->setText(busy ? ShapePage::tr("取消拼贴") : ShapePage::tr("创建拼贴"));
    }
    saveBtn_->setEnabled(!busy && hasResult_);
    if (editBtn_)
        editBtn_->setEnabled(!busy && hasResult_);
    if (busy) {
        runOverlay_->begin();   // 百分比由回放 hooks 喂（resetProgress/raiseProgress）
    }
    // ⚠️ setBatchRunning 必须放**最后**：它收尾时会把进度条推到满格、停留一会儿再收起。
    setBatchRunning(busy);
    // ⚠️ setBatchRunning 会把批量目标（本按钮也在其中）一并禁用，而生成期间这个按钮就是**取消**
    if (runBtn_)
        runBtn_->setEnabled(true);
    if (!busy)
        runOverlay_->end();
}


void ShapePage::loadSettings()
{
    applyState(binder_.load());
}

void ShapePage::saveSettings()
{
    binder_.save();
}

void ShapePage::applyState(const QHash<QString, QVariant> &state)
{
    // 阴影量程必须**先**撑大：binder_.apply() 会把超量程的值夹掉，
    // 原版读到一个 11.5% 会照样显示 11.5（量程跟着涨），不能被夹成 5.0。
    const int sx = state.value(QStringLiteral("shadowX"), shadowXSlider_->value()).toInt();
    const int sy = state.value(QStringLiteral("shadowY"), shadowYSlider_->value()).toInt();
    growShadowRange(qMax(qAbs(sx), qAbs(sy)) / 10.0);
    // 图片间距同理：常态 25..200，读到 300 时量程要先涨到 25..300，否则被夹成 200
    growSpacingRange(state.value(QStringLiteral("spacing"), spacingSlider_->value()).toInt());

    binder_.apply(state);

    {
        // 数值框都换成只读标签了：直接按滑块当前值刷一遍（标签没有信号，不用 QSignalBlocker）。
        spacingValueLabel_->setText(QStringLiteral("%1 %").arg(spacingSlider_->value()));
        avgAngleValueLabel_->setText(QStringLiteral("%1°").arg(avgAngleSlider_->value()));
        maxAngleValueLabel_->setText(ShapePage::tr("± %1°").arg(maxAngleSlider_->value()));
        shadowXValueLabel_->setText(
            QStringLiteral("%1 %").arg(shadowXSlider_->value() / 10.0, 0, 'f', 1));
        shadowYValueLabel_->setText(
            QStringLiteral("%1 %").arg(shadowYSlider_->value() / 10.0, 0, 'f', 1));
        // 边框尺寸同理——标签跟随滑块的 valueChanged 自己会刷，这里不用管。
    }
    // ⚠️ 「随机性」那条滑块**没有数值框**（参考软件就是滑块两端标「无 / 随机」），
    syncShapeState();
    syncAutoStates();
    syncColorSwatches();
    refreshPreviewCard();
    refreshAutoValues();
    refreshCustomPreview();
}

void ShapePage::onResetParams()
{
    if (binder_.reset(this, ShapePage::tr("形状拼图"),
                      ShapePage::tr("形状 / 尺寸与排布 / 背景和边框 / 高级四组参数"),
                      ShapePage::tr("订制形状与背景照片路径"))) {
        anim_->stop(false);
        // 原版出厂字体就是 Arial 常规体。⚠️ 这一句与 binder_.reset() 里那次 apply(defaults_) 重复，
        // 保留是为了行为一字不改；**静默**写入（不喊 Hooks）—— 紧接着的 applyState() 自己会刷。
        assets_.resetTextShape();
        hasResult_ = false;
        result_ = QImage();
        resultMask_ = QImage();
        canvas_->setImage(QImage());
        tileEditor_.clear();
        if (editBtn_ && editBtn_->isChecked())
            editBtn_->setChecked(false);
        resetShadowRange();
        resetSpacingRange();
        applyState(binder_.current());
        updateDerivedHint();
    }
}


void ShapePage::onEditToggled(bool on)
{
    // 图标随勾选态变色：勾上时按钮是强调底，彩色图标会花 —— 换白（同 accentButton 口径）
    editBtn_->setIcon(Theme::icon(QStringLiteral("edit"), 15,
                                  on ? QColor(Qt::white) : QColor()));
    if (on && (tileEditor_.empty() || !hasResult_ || result_.isNull())) {
        editBtn_->setChecked(false);
        return;
    }
    tileEditor_.setEditMode(on);
    if (on) {
        canvasBar_->setInfo(ShapePage::tr("编辑：点选子图拖动移动；顶部手柄旋转、右下角手柄缩放；再点「编辑」退出"));
    } else {
        updateDerivedHint();
        // 回放期间画布归回放机件管，别抢（等它放完自己落到成品）
        if (!anim_->active())
            canvas_->setImage(withSilhouette(result_));
        canvas_->setCursor(Qt::ArrowCursor);
    }
}

// 把编辑器的当前画面贴回页面：placements 被改过 ⇒ result_ 换成干净成品（存盘自动带上
// 编辑），画布显示的是「成品 + 选中装饰」—— 装饰永远只画在显示图上，不进 result_。
void ShapePage::refreshEditedView()
{
    result_ = tileEditor_.cleanImage();
    resultSize_ = result_.size();
    canvas_->setImage(withSilhouette(tileEditor_.displayImage(editedViewScale())));
}

// 当前缩放系数（屏幕 px / 图像 px）：手柄与描边按它折算，任何缩放级别下交互目标同样大。
qreal ShapePage::editedViewScale() const
{
    if (!canvas_ || canvas_->image().isNull())
        return 1.0;
    const QPointF a = canvas_->imageToView(QPointF(0, 0));
    const QPointF b = canvas_->imageToView(QPointF(8, 0));
    const qreal s = (b.x() - a.x()) / 8.0;
    return s > 0.0001 ? s : 1.0;
}

void ShapePage::updateEditCursor(const QPointF &imgPos)
{
    shapeui::ShapeTileEditor::Handle h = shapeui::ShapeTileEditor::Handle::None;
    const int idx = tileEditor_.hitTest(imgPos, editedViewScale(), &h);
    Qt::CursorShape want = Qt::ArrowCursor;
    if (idx >= 0) {
        switch (h) {
        case shapeui::ShapeTileEditor::Handle::Rotate:
            want = Qt::OpenHandCursor;
            break;
        case shapeui::ShapeTileEditor::Handle::Resize:
            want = Qt::SizeBDiagCursor;
            break;
        default:
            want = Qt::PointingHandCursor;
            break;
        }
    }
    if (canvas_->cursor().shape() != want)
        canvas_->setCursor(want);
}

bool ShapePage::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == canvas_ && tileEditor_.editMode()) {
        switch (event->type()) {
        case QEvent::MouseButtonPress: {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() != Qt::LeftButton)
                break;
            const QPointF img = canvas_->viewToImage(me->position());
            shapeui::ShapeTileEditor::Handle h = shapeui::ShapeTileEditor::Handle::None;
            const int idx = tileEditor_.hitTest(img, editedViewScale(), &h);
            if (idx >= 0) {
                tileEditor_.select(idx);
                tileEditor_.beginDrag(img, h);
                refreshEditedView();
                return true;
            }
            if (tileEditor_.selected() >= 0) {
                tileEditor_.clearSelection();
                refreshEditedView();
            }
            break;
        }
        case QEvent::MouseMove: {
            auto *me = static_cast<QMouseEvent *>(event);
            const QPointF img = canvas_->viewToImage(me->position());
            if (tileEditor_.dragging()) {
                if (anim_->active()) {
                    tileEditor_.endDrag();
                    break;
                }
                tileEditor_.dragTo(img);
                refreshEditedView();
                return true;
            }
            if (me->buttons() == Qt::NoButton)
                updateEditCursor(img);
            break;
        }
        case QEvent::MouseButtonRelease: {
            if (tileEditor_.dragging()) {
                tileEditor_.endDrag();
                refreshEditedView();
                return true;
            }
            break;
        }
        default:
            break;
        }
    }
    return WorkbenchPage::eventFilter(watched, event);
}
