#include "features/seal/ui/SealPage.h"

#include "core/config/AppConfig.h"
#include "ui/SwatchStyle.h"   // 色块尺寸/样式与手写「墨色」行/证件照「背景」卡同源
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QAbstractScrollArea>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "features/seal/ui/SealPageKit.h"

using namespace sealui;


SealPage::SealPage(QWidget *parent)
    : WorkbenchPage(SealPage::tr("电子印章制作"), parent)
{
    setShellModule(binder_.module());
    patternDir_ = appconfig::moduleDataDir(QStringLiteral("seal")) + QStringLiteral("/patterns");
    shapesDir_ = appconfig::moduleDataDir(QStringLiteral("seal")) + QStringLiteral("/shapes");
    loadBundledFonts();

    buildParamPages();
    buildWorkArea();
    theme::applyStrictComboWheelGuard(this);
    wireSignals();

    renderJob_.setOnFinished([this] { onRenderFinished(); });

    binder_.captureDefaults();
    loadSettings();

    syncSealSwatches();
    // loadSettings 回填的字体选择此刻才驻留（扫描期只留了家族名，见 loadBundledFonts）
    ensureSelectedBundledFonts();
    onRender();
}

SealPage::~SealPage()
{
    renderJob_.setOnFinished(nullptr);
    renderJob_.waitForFinished();
}

// ── 布局构建 ──────────────────────────────────────────────

void SealPage::buildParamPages()
{
    // 版式：顶部类型标签栏 + 左侧预览（buildWorkArea）+ 右侧固定宽参数区。
    // 根布局全宽出血（基类定死），标签栏插在根布局第 0 行；下方内容边距由 workArea 补回。
    buildControlArea();
    buildRoundCards();
    buildEllipseCards();    // ⚠️ 栈页添加顺序 = kTypeOrder 显示顺序（圆/椭/方/私），别按枚举序
    buildSquareCards();
    buildPersonalCards();
    buildTypeBar();
    buildAgingCards();      // 三印章各一套做旧卡（三个 box 已捕获）
}

// 站方篆隶书法字体（resources/seal/fonts → data/seal/fonts，POST_BUILD 同步）。
// ⚠️ 这里只**扫家族名**，不驻留字体：14 个字体 ~86MB，全部 addApplicationFont 会让
// Qt freetype 把数据整个读进内存（实测启动 +200MB 级私有内存）。注册挪到
// ensureSelectedBundledFonts —— 谁被选中（含渲染前兜底）才注册谁，家族名 → 文件路径
// 在扫描期记进 bundledFontPaths_，之后照常注册。
// ⚠️ 必须在 buildParamPages 之前调用 —— 字体下拉要按 personalFonts_ 的家族名枚举。
void SealPage::loadBundledFonts()
{
    personalFonts_.clear();
    bundledFontPaths_.clear();
    const QDir dir(appconfig::moduleDataDir(QStringLiteral("seal")) + QStringLiteral("/fonts"));
    for (const QFileInfo &fi : dir.entryInfoList({QStringLiteral("*.ttf"), QStringLiteral("*.otf")},
                                                 QDir::Files, QDir::Name)) {
        const int id = QFontDatabase::addApplicationFont(fi.absoluteFilePath());
        if (id < 0)
            continue;
        const QStringList families = QFontDatabase::applicationFontFamilies(id);
        // 家族名取到即刻注销：只留名字，不留字体数据（QFontDatabase 按 id 摘除）。
        QFontDatabase::removeApplicationFont(id);
        if (families.isEmpty())
            continue;
        personalFonts_.append({fi.completeBaseName(), families.first()});
        bundledFontPaths_.insert(families.first(), fi.absoluteFilePath());
    }
}

// 三个字体下拉（圆章 fontCombo_ / 方章 sqFontCombo_ / 私章 pFontCombo_）当前选中的
// 打包字体确保已注册；系统字体（宋体楷体黑体等）直接跳过。
void SealPage::ensureSelectedBundledFonts()
{
    for (const QComboBox *c : {fontCombo_, sqFontCombo_, pFontCombo_}) {
        if (c)
            ensureBundledFontLoaded(c->currentData().toString());
    }
}

void SealPage::ensureBundledFontLoaded(const QString &family)
{
    if (family.isEmpty() || bundledFontIds_.contains(family))
        return;
    const QString path = bundledFontPaths_.value(family);
    if (path.isEmpty())
        return;   // 系统字体或未打包的家族名，不是我们要管的事
    const int id = QFontDatabase::addApplicationFont(path);
    if (id >= 0)
        bundledFontIds_.insert(family, id);
}

void SealPage::buildControlArea()
{
    // 右侧参数区：标题 + 参数页栈（同 EditPage 控制区）。
    controlArea_ = new QWidget;
    controlArea_->setObjectName(QStringLiteral("SealControlArea"));
    controlArea_->setFixedWidth(kControlWidth);
    auto *controlBox = new QVBoxLayout(controlArea_);
    // ⚠️ 上边距 0：右栏标题行与左栏 CanvasPane 的标题行（PanelTitle，24px）从同一条顶线开始。
    controlBox->setContentsMargins(10, 0, 10, 8);
    controlBox->setSpacing(theme::kPaneSpacing);

    controlTitle_ = new QLabel(SealPage::tr("圆形章"));
    controlTitle_->setObjectName(QStringLiteral("PanelTitle"));
    controlTitle_->setFixedHeight(theme::kHeadButtonHeight);
    controlBox->addWidget(controlTitle_);

    typeStack_ = new QStackedWidget;
    controlBox->addWidget(typeStack_, 1);
}

void SealPage::applyTypeUi(seal::Shape shape)
{
    typeStack_->setCurrentIndex(stackIndexFor(shape));
    controlTitle_->setText(shapeTitle(shape));
}

void SealPage::buildTypeBar()
{
    // 顶部类型标签栏：QButtonGroup 互斥 tab（复用 EditPage 的 toolTab 样式）+ 右端保存。
    // ⚠️ 按钮 id = Shape 枚举值 = ini 的 shapePage；显示顺序走 kTypeOrder，栈页号 = 显示序。
    toolBar_ = new QWidget;
    toolBar_->setObjectName(QStringLiteral("SealToolBar"));
    auto *barRow = new QHBoxLayout(toolBar_);
    barRow->setContentsMargins(10, 8, 10, 8);   // 与 EditToolBar 逐项一致（含 QSS 的 toolTab 尺寸）
    barRow->setSpacing(6);

    struct TypeDef { seal::Shape shape; const char *glyph; };
    const TypeDef types[] = {
        {seal::Shape::Round, "stampRound"},
        {seal::Shape::Ellipse, "stampEllipse"},
        {seal::Shape::Square, "stampSquare"},
        {seal::Shape::Personal, "stampPersonal"},
    };
    typeGroup_ = new QButtonGroup(toolBar_);
    typeGroup_->setExclusive(true);
    for (const TypeDef &def : types) {
        auto *btn = new QPushButton(shapeTitle(def.shape));
        btn->setCheckable(true);
        btn->setChecked(def.shape == seal::Shape::Round);
        btn->setProperty("toolTab", true);
        btn->setIconSize(QSize(20, 20));
        // 彩色图标走语义色表；选中态不换色，toolTab 的勾选高亮足够表意（同 EditPage）
        btn->setIcon(theme::icon(QString::fromLatin1(def.glyph), 20));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QString());   // 外观交给 QSS（toolTab）
        btn->setAccessibleName(shapeTitle(def.shape));
        typeGroup_->addButton(btn, int(def.shape));
        barRow->addWidget(btn);
    }
    barRow->addStretch(1);

    saveBtn_ = theme::accentButton(QStringLiteral("save"), SealPage::tr("保存印章"),
                                   SealPage::tr("另存透明 PNG"));
    // ⚠️ barAction 必须赶在第一次 polish 之前（构造期）设好；barAction 底色透明，accentButton 的白图标看不见 ⇒ 换 iconDual（无效色 = 语义色表自动取强调蓝）。
    saveBtn_->setIcon(theme::iconDual(QStringLiteral("save"), 15, QColor(),
                                      QColor(theme::kTextMuted)));
    saveBtn_->setAccessibleName(SealPage::tr("保存印章"));
    saveBtn_->setProperty("barAction", true);
    connect(saveBtn_, &QPushButton::clicked, this, &SealPage::onSaveAs);
    barRow->addWidget(saveBtn_);

    // 全宽出血：插到基类根布局第 0 行（工作区在其下）
    if (auto *root = qobject_cast<QVBoxLayout *>(layout()))
        root->insertWidget(0, toolBar_);
}

void SealPage::buildWorkArea()
{
    canvas_ = new ImageCanvas;
    // 预览固定整章取景：滚轮缩放关掉（fitView 自动取景不受此开关限制），标题行的缩放按键（适应窗口/1:1）随 zoomControls 一并收掉。
    canvas_->setZoomEnabled(false);
    // 适应窗口时四周各留 32px 呼吸边（fitMargin 是总量 64）——用户反馈预览贴边太满
    canvas_->setFitMargin(64);
    auto *pane = makeCanvasPane(SealPage::tr("印章预览"), canvas_);
    pane->setZoomControlsVisible(false);   // 「适应窗口 / 1:1」两个缩放按键不要

    hintLabel_ = new QLabel(SealPage::tr("透明背景 PNG，可直接插入 Word / WPS；中心图案选「自定义图片」后可导入图。"));
    hintLabel_->setObjectName(QStringLiteral("Hint"));
    hintLabel_->setWordWrap(true);

    auto *left = new QWidget;
    auto *leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 0, 0);
    leftBox->setSpacing(6);
    leftBox->addWidget(pane, 1);
    leftBox->addWidget(hintLabel_);

    // 左预览右参数：固定宽控制区（不再可拖；EditPage 同款三区骨架）；标签栏占了根布局第 0 行且全宽出血，这里的边距补回页四周留白（原基类根边距）。
    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(10);
    body->addWidget(left, 1);
    body->addWidget(controlArea_);
    workArea()->setContentsMargins(10, 7, 10, 8);
    workArea()->addLayout(body, 1);
}

void SealPage::wireSignals()
{
    setBatchTargets({saveBtn_});

    connect(centerImgBtn_, &QPushButton::clicked, this, &SealPage::onPickCenterImage);
    connect(clearImgBtn_, &QPushButton::clicked, this, [this] {
        if (centerImagePath_.isEmpty())
            return;
        centerImagePath_.clear();
        refreshCenterImageEnabled();
        touchParams();
        saveSettings();
    });

    // 标签即形状开关：按钮 id = Shape 枚举值（持久化键 shapePage 存枚举序）；⚠️ idClicked 只在用户点击时发，恢复路径的 setChecked 不会走到这里。
    connect(typeGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        shape_ = seal::Shape(qBound(0, id, 3));
        applyTypeUi(shape_);
        if (binder_.isLoading())
            return;
        touchParams();
        saveSettings();
    });

    const auto schedule = [this] {
        if (binder_.isLoading())
            return;
        touchParams();
    };

    for (QSpinBox *s : {fontSize_, charSpacing_, arcAngle_, textMargin_,
                        bottomSize_, bottomSpacing_, bottomCharWidth_, bottomDist_,
                        rider1Size_, rider2Size_, rider3Size_,
                        rider1Spacing_, rider2Spacing_, rider3Spacing_,
                        rider1CharWidth_, rider2CharWidth_, rider3CharWidth_,
                        rider1Dist_, rider2Dist_, rider3Dist_, innerRingWidth_,
                        innerFontSize_, innerSpacing_, innerRadius_, innerDist_,
                        ringWidth_, roundW_, roundH_, rWidth_, rHeight_, rDpi_,
                        sqOuter_, sqInner_, sqGap_,
                        sqFontSize_,
                        sqWidth_, sqHeight_, sqDpi_, guideLineLength_, guideLineWidth_,
                        guideShift_,
                        eCompanySize_, eCompanySpacing_, eCompanyMargin_, eCenterSize_,
                        eCenterOffsetY_, eCenterOffsetX_, eStampNameSize_, eStampNameOffsetY_,
                        eStampNameOffsetX_, eSecuritySize_, eSecuritySpacing_, eSecurityMargin_,
                        eOuterBorder_, eInnerBorder_, eBorderGap_,
                        eWidth_, eHeight_, eDpi_,
                        pFontSize_, pSpacingX_, pSpacingY_, pWidth_, pHeight_, pDpi_})
        connect(s, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });

    for (QLineEdit *e : {mainText_, bottomText_, rider1_, rider2_, rider3_, innerText_, sqText_,
                         eCompany_, eCenterText_, eStampName_, eSecurity_, pText_})
        connect(e, &QLineEdit::textChanged, this, [schedule] { schedule(); });

    for (QComboBox *c : {fontCombo_, centerCombo_, sqFontCombo_, sqSize_,
                         eCenterType_, pFontCombo_})
        connect(c, &QComboBox::currentIndexChanged, this, [schedule](int) { schedule(); });

    // 百分比滑杆（字符宽/图案大小）：值标签由 appendSlider 自刷新，这里只挂重渲调度
    for (QSlider *sl : {charWidth_, centerSize_})
        connect(sl, &QSlider::valueChanged, this, [schedule](int) { schedule(); });

    const auto syncInnerEnabled = [this](bool on) {
        innerRingWidth_->setEnabled(on);
        innerRadius_->setEnabled(on);
        innerDist_->setEnabled(on);
        innerFontSize_->setEnabled(on);
        innerSpacing_->setEnabled(on);
        innerBold_->setEnabled(on);
        innerPosBox_->setEnabled(on);
        innerText_->setEnabled(on);
    };
    syncInnerEnabled(innerRing_->isChecked());
    connect(innerRing_, &QCheckBox::toggled, this,
            [this, schedule, syncInnerEnabled](bool on) {
                syncInnerEnabled(on);
                schedule();
            });
    connect(doubleRing_, &QCheckBox::toggled, this, [schedule](bool) { schedule(); });
    connect(innerBold_, &QCheckBox::toggled, this, [schedule](bool) { schedule(); });
    // 三个 spin 各自都要进重渲触发，漏一个就是「调了不生效」
    connect(guideLines_, &QCheckBox::toggled, this, [this, schedule](bool on) {
        guideLineLength_->setEnabled(on);
        guideLineWidth_->setEnabled(on);
        guideShift_->setEnabled(on);
        schedule();
    });
    connect(centerCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        refreshCenterImageEnabled();
    });

    // 椭圆章中心内容联动：自定义文字模式才启用文字框与偏移（站方口径：五角星定死中心）
    const auto syncEllipseCenterEnabled = [this](int index) {
        const bool textMode = index == int(seal::EllipseCenter::Text);
        eCenterText_->setEnabled(textMode);
        eCenterOffsetY_->setEnabled(textMode);
        eCenterOffsetX_->setEnabled(textMode);
    };
    syncEllipseCenterEnabled(eCenterType_->currentIndex());
    connect(eCenterType_, &QComboBox::currentIndexChanged, this, syncEllipseCenterEnabled);

    // 椭圆章内边线：未勾选置灰（同内环/对比线口径）
    const auto syncInnerLineEnabled = [this](bool on) {
        eInnerBorder_->setEnabled(on);
        eBorderGap_->setEnabled(on);
    };
    syncInnerLineEnabled(eShowInner_->isChecked());
    connect(eShowInner_, &QCheckBox::toggled, this, [this, schedule, syncInnerLineEnabled](bool on) {
        syncInnerLineEnabled(on);
        schedule();
    });

    // 附文启用开关：未勾 ⇒ 文字/字号/位移整块置灰且不渲染（渲染层按 riderNOn 门控）
    const auto syncRiderOn = [this](QCheckBox *on, std::initializer_list<QWidget *> block) {
        const bool enabled = on->isChecked();
        for (QWidget *w : block)
            w->setEnabled(enabled);
    };
    connect(rider1On_, &QCheckBox::toggled, this, [this, schedule, syncRiderOn](bool) {
        syncRiderOn(rider1On_, {rider1_, rider1Size_, rider1Spacing_, rider1CharWidth_,
                                rider1Arc_, rider1Parallel_, rider1Dist_});
        schedule();
    });
    connect(rider2On_, &QCheckBox::toggled, this, [this, schedule, syncRiderOn](bool) {
        syncRiderOn(rider2On_, {rider2_, rider2Size_, rider2Spacing_, rider2CharWidth_,
                                rider2Arc_, rider2Parallel_, rider2Dist_});
        schedule();
    });
    connect(rider3On_, &QCheckBox::toggled, this, [this, schedule, syncRiderOn](bool) {
        syncRiderOn(rider3On_, {rider3_, rider3Size_, rider3Spacing_, rider3CharWidth_,
                                rider3Arc_, rider3Parallel_, rider3Dist_});
        schedule();
    });
    // 下弧/内环「距心距离」量程 = 章半径（画布/印章厚度变化时重设，越界值由 spin 自动钳回）
    const auto updateRadialDistRanges = [this] {
        const qreal rad = qMin(rWidth_->value(), rHeight_->value()) / 2.0 * 0.86
                          - ringWidth_->value() / 2.0;
        const int maxR = qMax(1, qRound(rad));
        bottomDist_->setRange(0, maxR);
        innerDist_->setRange(0, maxR);
        innerRadius_->setRange(0, maxR);
    };
    for (QSpinBox *s2 : {rWidth_, rHeight_, ringWidth_})
        connect(s2, &QSpinBox::valueChanged, this, updateRadialDistRanges);
    updateRadialDistRanges();

    // 排列单选与中心位移影响渲染：用户点选时重渲（程序化 setChecked 不发 clicked，载入态安全）
    for (QRadioButton *r : {rider1Arc_, rider1Parallel_, rider2Arc_, rider2Parallel_,
                            rider3Arc_, rider3Parallel_, innerPosTop_, innerPosBottom_})
        connect(r, &QRadioButton::clicked, this, [schedule] { schedule(); });

    // 方形章双线边框：未勾选置灰内边线/双线间距（站方 updateInnerBorderState 同款）
    const auto syncSquareInnerEnabled = [this](bool on) {
        sqInner_->setEnabled(on);
        sqGap_->setEnabled(on);
    };
    // 三印章各一套做旧卡：开关置灰联动 + 参数重渲；四效果渲染层依次叠加，套与套互不干扰。
    for (const AgingWidgets &w : aging_) {
        connect(w.aging, &QCheckBox::toggled, this, [this, schedule, w](bool on) {
            w.level->setEnabled(on);
            schedule();
        });
        connect(w.level, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
        connect(w.spot, &QCheckBox::toggled, this, [this, schedule, w](bool on) {
            w.spotLevel->setEnabled(on);
            schedule();
        });
        connect(w.spotLevel, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
        w.level->setEnabled(w.aging->isChecked());
        w.spotLevel->setEnabled(w.spot->isChecked());
        connect(w.rough, &QCheckBox::toggled, this, [this, schedule, w](bool on) {
            w.roughWidth->setEnabled(on);
            w.roughHeight->setEnabled(on);
            w.roughProb->setEnabled(on);
            w.roughShift->setEnabled(on);
            w.roughPoints->setEnabled(on);
            schedule();
        });
        for (QDoubleSpinBox *d : {w.roughWidth, w.roughHeight, w.roughProb, w.roughShift,
                                  w.secLength, w.secWidth, w.secAngle})
            connect(d, &QDoubleSpinBox::valueChanged, this, [schedule](double) { schedule(); });
        for (QSpinBox *s2 : {w.roughPoints, w.secCount})
            connect(s2, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
        connect(w.sec, &QCheckBox::toggled, this, [this, schedule, w](bool on) {
            w.secCount->setEnabled(on);
            w.secLength->setEnabled(on);
            w.secWidth->setEnabled(on);
            w.secAngle->setEnabled(on);
            schedule();
        });
        w.roughWidth->setEnabled(w.rough->isChecked());
        w.roughHeight->setEnabled(w.rough->isChecked());
        w.roughProb->setEnabled(w.rough->isChecked());
        w.roughShift->setEnabled(w.rough->isChecked());
        w.roughPoints->setEnabled(w.rough->isChecked());
        w.secCount->setEnabled(w.sec->isChecked());
        w.secLength->setEnabled(w.sec->isChecked());
        w.secWidth->setEnabled(w.sec->isChecked());
        w.secAngle->setEnabled(w.sec->isChecked());
    }

    syncSquareInnerEnabled(sqDouble_->isChecked());
    connect(sqDouble_, &QCheckBox::toggled, this, [this, schedule, syncSquareInnerEnabled](bool on) {
        syncSquareInnerEnabled(on);
        schedule();
    });
    // 方形章尺寸档位：选档 → 宽高 = 尺寸+20（站方画布口径）；宽高 spin 已隐藏（仅 ini 加载可能改值），
    // 宽高不成对 / 对不上档位仍落「自定义」兜底（与私章同款，qMax 兜 findData 的 -1）
    connect(sqSize_, &QComboBox::currentIndexChanged, this, [this](int index) {
        const int size = sqSize_->itemData(index).toInt();
        if (size <= 0 || binder_.isLoading())
            return;
        sqWidth_->setValue(size + 20);
        sqHeight_->setValue(size + 20);
    });
    const auto syncSqSizeCombo = [this] {
        if (sqWidth_->value() != sqHeight_->value())
            sqSize_->setCurrentIndex(0);
        else
            sqSize_->setCurrentIndex(qMax(0, sqSize_->findData(sqWidth_->value() - 20)));
    };
    syncSqSizeCombo();
    connect(sqWidth_, &QSpinBox::valueChanged, sqSize_, [syncSqSizeCombo](int) { syncSqSizeCombo(); });
    connect(sqHeight_, &QSpinBox::valueChanged, sqSize_, [syncSqSizeCombo](int) { syncSqSizeCombo(); });

    // 私章印面模板：点缩略钮切模板（按钮 id 0..11 = 模板号-1，paramsFromUi 读 checkedId）
    connect(pTemplateGroup_, &QButtonGroup::idClicked, this, [this](int) {
        if (binder_.isLoading())
            return;
        touchParams();
        saveSettings();
    });

    // 私章尺寸档位：选档 → 宽高 = 尺寸+24（站方画布口径）；宽高 spin 已隐藏（仅 ini 加载可能改值），
    // 宽高不成对 / 对不上档位仍落「自定义」兜底。⚠️ 下标 0 = 自定义（data -1），选它不改动宽高
    connect(pSize_, &QComboBox::currentIndexChanged, this, [this](int index) {
        const int size = pSize_->itemData(index).toInt();
        if (size <= 0 || binder_.isLoading())
            return;
        pWidth_->setValue(size + 24);
        pHeight_->setValue(size + 24);
    });
    const auto syncPSizeCombo = [this] {
        // 宽高不成对 / 对不上任何档位都落「自定义」（qMax 兜住 findData 的 -1，否则 setCurrentIndex(-1) 会让下拉变成无选中态，下次 +1 还停在空档）
        if (pWidth_->value() != pHeight_->value())
            pSize_->setCurrentIndex(0);
        else
            pSize_->setCurrentIndex(qMax(0, pSize_->findData(pWidth_->value() - 24)));
    };
    syncPSizeCombo();
    connect(pWidth_, &QSpinBox::valueChanged, pSize_, [syncPSizeCombo](int) { syncPSizeCombo(); });
    connect(pHeight_, &QSpinBox::valueChanged, pSize_, [syncPSizeCombo](int) { syncPSizeCombo(); });

    setupParamDebounce(kAutoPreviewMs);
    setupParamSaving();
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        if (hasRendered_)
            onRender();
    });

    bindParams();
}

// binder 键表 = ini 契约（49 r* + 12 s* + 25 e* + 11 p* + 3×15 做旧独立 + shapePage + 2 path）；顺序无关，但必须在 loadSettings 之前建好；
// ⚠️ 只增不减——删键/改键要重冻 paramgate 基线。
void SealPage::bindParams()
{
    binder_.bind("rMainText", mainText_);
    binder_.bind("rBottomText", bottomText_);
    binder_.bind("rBottomSize", bottomSize_);
    binder_.bind("rBottomSpacing", bottomSpacing_);
    binder_.bind("rBottomCharWidth", bottomCharWidth_);
    binder_.bind("rBottomCenterDist", bottomDist_);   // 旧 rBottomDist 曾是环底偏移语义，改名弃旧值
    binder_.bind("rGuideLines", guideLines_);
    binder_.bind("rGuideLineLength", guideLineLength_);
    binder_.bind("rGuideLineWidth", guideLineWidth_);
    binder_.bind("rGuideShift", guideShift_);
    binder_.bind("rRider1", rider1_);
    binder_.bind("rRider2", rider2_);
    binder_.bind("rRider3", rider3_);
    binder_.bind("rRider1Size", rider1Size_);
    binder_.bind("rRider2Size", rider2Size_);
    binder_.bind("rRider3Size", rider3Size_);
    binder_.bind("rRider1Spacing", rider1Spacing_);
    binder_.bind("rRider2Spacing", rider2Spacing_);
    binder_.bind("rRider3Spacing", rider3Spacing_);
    binder_.bind("rRider1CharWidth", rider1CharWidth_);
    binder_.bind("rRider2CharWidth", rider2CharWidth_);
    binder_.bind("rRider3CharWidth", rider3CharWidth_);
    binder_.bind("rRider1Dist", rider1Dist_);
    binder_.bind("rRider2Dist", rider2Dist_);
    binder_.bind("rRider3Dist", rider3Dist_);
    binder_.bind("rRider1On", rider1On_);
    binder_.bind("rRider2On", rider2On_);
    binder_.bind("rRider3On", rider3On_);
    // 做旧按印章独立（圆 r* / 方 s* / 椭 e* 各一套 15 键；私章无做旧）
    const auto bindAging = [this](const char *p, const AgingWidgets &w) {
        const QByteArray pre(p);
        binder_.bind((pre + "Aging").constData(), w.aging);
        binder_.bind((pre + "AgingLevel").constData(), w.level);
        binder_.bind((pre + "Spot").constData(), w.spot);
        binder_.bind((pre + "SpotLevel").constData(), w.spotLevel);
        binder_.bind((pre + "RoughEdge").constData(), w.rough);
        binder_.bind((pre + "RoughEdgeWidth").constData(), w.roughWidth);
        binder_.bind((pre + "RoughEdgeHeight").constData(), w.roughHeight);
        binder_.bind((pre + "RoughEdgeProbability").constData(), w.roughProb);
        binder_.bind((pre + "RoughEdgeOffset").constData(), w.roughShift);
        binder_.bind((pre + "RoughEdgePoints").constData(), w.roughPoints);
        binder_.bind((pre + "SecurityPattern").constData(), w.sec);
        binder_.bind((pre + "SecurityPatternCount").constData(), w.secCount);
        binder_.bind((pre + "SecurityPatternLength").constData(), w.secLength);
        binder_.bind((pre + "SecurityPatternWidth").constData(), w.secWidth);
        binder_.bind((pre + "SecurityPatternAngleRange").constData(), w.secAngle);
    };
    bindAging("r", aging_[0]);
    bindAging("s", aging_[1]);
    bindAging("e", aging_[2]);
    binder_.bind("rInnerText", innerText_);
    binder_.bind("rFont", fontCombo_);
    binder_.bind("rFontSize", fontSize_);
    binder_.bind("rCharSpacing", charSpacing_);
    binder_.bind("rCharWidth", charWidth_);
    binder_.bind("rArcAngle", arcAngle_);
    binder_.bind("rTextMargin", textMargin_);

    // 附文排列改单选对（逐条独立）：bindValue 手写读写，写侧程序化 setChecked 不发 clicked
    const auto bindRiderLayout = [this](const char *key, QRadioButton *arc,
                                        QRadioButton *parallel) {
        binder_.bindValue(key,
                          [arc] {
                              return QVariant(arc->isChecked()
                                                  ? int(seal::RiderLayout::Arc)
                                                  : int(seal::RiderLayout::Parallel));
                          },
                          [arc, parallel](const QVariant &v) {
                              const bool isArc = v.toInt() == int(seal::RiderLayout::Arc);
                              arc->setChecked(isArc);
                              parallel->setChecked(!isArc);
                          });
    };
    bindRiderLayout("rRider1Layout", rider1Arc_, rider1Parallel_);
    bindRiderLayout("rRider2Layout", rider2Arc_, rider2Parallel_);
    bindRiderLayout("rRider3Layout", rider3Arc_, rider3Parallel_);
    binder_.bind("rInnerRing", innerRing_);
    binder_.bind("rInnerRingWidth", innerRingWidth_);
    binder_.bind("rInnerTextSize", innerFontSize_);
    binder_.bind("rInnerBold", innerBold_);
    binder_.bind("rInnerSpacing", innerSpacing_);
    binder_.bind("rInnerRadius", innerRadius_);
    binder_.bind("rInnerDist", innerDist_);
    binder_.bindValue("rInnerPos",
                      [this] {
                          return QVariant(innerPosBottom_->isChecked()
                                              ? int(seal::InnerPos::Bottom)
                                              : int(seal::InnerPos::Top));
                      },
                      [this](const QVariant &v) {
                          const bool top = v.toInt() == int(seal::InnerPos::Top);
                          innerPosTop_->setChecked(top);
                          innerPosBottom_->setChecked(!top);
                      });
    // 颜色键走 bindValue（成员 QColor ⇄ sealColorState 的串格式）：键名与取值格式与旧下拉时代一致，
    // ini 旧值无损加载，paramgate 基线字节不变；写回后色块行要回填选中态。
    binder_.bindValue("rColor",
                      [this] { return QVariant(sealColorState(color_)); },
                      [this](const QVariant &v) {
                          const QColor c(v.toString());
                          if (c.isValid()) {
                              color_ = c;
                              syncSealSwatches();
                          }
                      });
    binder_.bind("rCenter", centerCombo_);
    binder_.bind("rCenterSize", centerSize_);
    binder_.bind("rDoubleRing", doubleRing_);
    binder_.bind("rRingWidth", ringWidth_);
    binder_.bind("rRoundW", roundW_);
    binder_.bind("rRoundH", roundH_);
    binder_.bind("rWidth", rWidth_);
    binder_.bind("rHeight", rHeight_);
    binder_.bind("rDpi", rDpi_);

    binder_.bind("sText", sqText_);
    binder_.bind("sFontSize", sqFontSize_);
    binder_.bind("sFont", sqFontCombo_);
    binder_.bindValue("sColor",
                      [this] { return QVariant(sealColorState(sqColor_)); },
                      [this](const QVariant &v) {
                          const QColor c(v.toString());
                          if (c.isValid()) {
                              sqColor_ = c;
                              syncSealSwatches();
                          }
                      });
    binder_.bind("sDoubleBorder", sqDouble_);
    binder_.bind("sOuterBorder", sqOuter_);
    binder_.bind("sInnerBorder", sqInner_);
    binder_.bind("sBorderGap", sqGap_);
    binder_.bind("sSize", sqSize_);
    binder_.bind("sWidth", sqWidth_);
    binder_.bind("sHeight", sqHeight_);
    binder_.bind("sDpi", sqDpi_);

    // 椭圆章（e*，27 键）
    binder_.bind("eCompany", eCompany_);
    binder_.bind("eCompanySize", eCompanySize_);
    binder_.bind("eCompanySpacing", eCompanySpacing_);
    binder_.bind("eCompanyMargin", eCompanyMargin_);
    binder_.bind("eCenterType", eCenterType_);
    binder_.bind("eCenterText", eCenterText_);
    binder_.bind("eCenterSize", eCenterSize_);
    binder_.bind("eCenterOffsetY", eCenterOffsetY_);
    binder_.bind("eCenterOffsetX", eCenterOffsetX_);
    binder_.bind("eStampName", eStampName_);
    binder_.bind("eStampNameSize", eStampNameSize_);
    binder_.bind("eStampNameOffsetY", eStampNameOffsetY_);
    binder_.bind("eStampNameOffsetX", eStampNameOffsetX_);
    binder_.bind("eSecurity", eSecurity_);
    binder_.bind("eSecuritySize", eSecuritySize_);
    binder_.bind("eSecuritySpacing", eSecuritySpacing_);
    binder_.bind("eSecurityMargin", eSecurityMargin_);
    binder_.bind("eOuterBorder", eOuterBorder_);
    binder_.bind("eShowInner", eShowInner_);
    binder_.bind("eInnerBorder", eInnerBorder_);
    binder_.bind("eBorderGap", eBorderGap_);
    binder_.bindValue("eColor",
                      [this] { return QVariant(sealColorState(eColor_)); },
                      [this](const QVariant &v) {
                          const QColor c(v.toString());
                          if (c.isValid()) {
                              eColor_ = c;
                              syncSealSwatches();
                          }
                      });
    binder_.bind("eWidth", eWidth_);
    binder_.bind("eHeight", eHeight_);
    binder_.bind("eDpi", eDpi_);

    // 私章（p*，11 键；pTemplate 存按钮 id 0..11 = 模板号-1，paramsFromUi 里 +1）
    binder_.bindValue("pTemplate", [this] { return pTemplateGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          const int i = qBound(0, v.toInt(), 11);
                          QSignalBlocker block(pTemplateGroup_);
                          if (auto *btn = pTemplateGroup_->button(i))
                              btn->setChecked(true);
                      });
    binder_.bind("pText", pText_);
    binder_.bind("pFont", pFontCombo_);
    binder_.bind("pFontSize", pFontSize_);
    binder_.bind("pSpacingX", pSpacingX_);
    binder_.bind("pSpacingY", pSpacingY_);
    binder_.bindValue("pColor",
                      [this] { return QVariant(sealColorState(pColor_)); },
                      [this](const QVariant &v) {
                          const QColor c(v.toString());
                          if (c.isValid()) {
                              pColor_ = c;
                              syncSealSwatches();
                          }
                      });
    binder_.bind("pSize", pSize_);
    binder_.bind("pWidth", pWidth_);
    binder_.bind("pHeight", pHeight_);
    binder_.bind("pDpi", pDpi_);

    // shapePage 存 Shape 枚举序（旧 ini 0=圆/1=方语义不变；2=椭圆 3=私章 为新增值）
    binder_.bindValue("shapePage", [this] { return typeGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          const int s = qBound(0, v.toInt(), 3);
                          // 自己的 QButtonGroup 不挂在页签容器上，可以直接挡信号；
                          // idClicked 只发在用户点击上，setChecked 本身就不会触发切换槽。
                          QSignalBlocker block(typeGroup_);
                          if (auto *btn = typeGroup_->button(s))
                              btn->setChecked(true);
                          shape_ = seal::Shape(s);
                          applyTypeUi(shape_);
                      });

    binder_.bindPath("centerImagePath");
    binder_.bindPath("outDir");
}

// ── 参数读取（控件 → seal::Params）────────────────────────

seal::Params SealPage::paramsFromUi() const
{
    seal::Params p;
    p.shape = shape_;
    p.color = color_;
    p.fontFamily = fontCombo_ ? fontCombo_->currentData().toString() : QString();
    p.width = rWidth_->value();
    p.height = rHeight_->value();
    p.dpi = rDpi_->value();

    p.round.mainText = mainText_->text();
    p.round.arcAngle = arcAngle_->value();
    p.round.textMargin = textMargin_->value();
    p.round.fontSize = fontSize_->value();
    p.round.charSpacing = charSpacing_->value();
    p.round.charWidth = charWidth_->value();
    p.round.bottomText = bottomText_->text();
    p.round.bottomSize = bottomSize_->value();
    p.round.bottomSpacing = bottomSpacing_->value();
    p.round.bottomCharWidth = bottomCharWidth_->value();
    p.round.bottomDist = bottomDist_->value();
    p.round.guideLines = guideLines_->isChecked();
    p.round.guideLineLength = guideLineLength_->value();
    p.round.guideLineWidth = guideLineWidth_->value();
    p.round.guideShift = guideShift_->value();
    p.round.rider1 = rider1_->text();
    p.round.rider2 = rider2_->text();
    p.round.rider3 = rider3_->text();
    p.round.rider1Size = rider1Size_->value();
    p.round.rider2Size = rider2Size_->value();
    p.round.rider3Size = rider3Size_->value();
    p.round.rider1Spacing = rider1Spacing_->value();
    p.round.rider2Spacing = rider2Spacing_->value();
    p.round.rider3Spacing = rider3Spacing_->value();
    p.round.rider1CharWidth = rider1CharWidth_->value();
    p.round.rider2CharWidth = rider2CharWidth_->value();
    p.round.rider3CharWidth = rider3CharWidth_->value();
    p.round.rider1Layout = rider1Arc_->isChecked() ? seal::RiderLayout::Arc
                                                   : seal::RiderLayout::Parallel;
    p.round.rider2Layout = rider2Arc_->isChecked() ? seal::RiderLayout::Arc
                                                   : seal::RiderLayout::Parallel;
    p.round.rider3Layout = rider3Arc_->isChecked() ? seal::RiderLayout::Arc
                                                   : seal::RiderLayout::Parallel;
    p.round.rider1Dist = rider1Dist_->value();
    p.round.rider2Dist = rider2Dist_->value();
    p.round.rider3Dist = rider3Dist_->value();
    p.round.rider1On = rider1On_->isChecked();
    p.round.rider2On = rider2On_->isChecked();
    p.round.rider3On = rider3On_->isChecked();
    p.round.innerRing = innerRing_->isChecked();
    p.round.innerRingWidth = innerRingWidth_->value();
    p.round.innerText = innerText_->text();
    p.round.innerFontSize = innerFontSize_->value();
    p.round.innerBold = innerBold_->isChecked();
    p.round.innerSpacing = innerSpacing_->value();
    p.round.innerRadius = innerRadius_->value();
    p.round.innerDist = innerDist_->value();
    p.round.innerPos = innerPosBottom_->isChecked() ? seal::InnerPos::Bottom
                                                    : seal::InnerPos::Top;
    p.round.doubleRing = doubleRing_->isChecked();
    p.round.ringWidth = ringWidth_->value();
    p.round.roundW = roundW_->value();
    p.round.roundH = roundH_->value();
    const int rawCenter = centerCombo_->currentData().toInt();
    if (rawCenter == kPatternImageSentinel) {
        p.round.center = seal::CenterPattern::Image;
        p.round.imagePath = centerImagePath_;
    } else {
        p.round.center = seal::CenterPattern::Preset;
        p.round.centerPreset = qBound(0, rawCenter, kPatternCount - 1);
    }
    p.round.centerSize = centerSize_->value();
    p.patternDir = patternDir_;
    p.shapesDir = shapesDir_;

    // 方形章（站方口径：字号 0=自动、双线边框组、老化；颜色/字体/尺寸各管各的）
    p.square.text = sqText_->text();
    p.square.fontSize = sqFontSize_->value();
    p.square.doubleBorder = sqDouble_->isChecked();
    p.square.outerBorder = sqOuter_->value();
    p.square.innerBorder = sqInner_->value();
    p.square.borderGap = sqGap_->value();
    // 每枚印章的做旧参数各读各的一套控件，互不串扰。
    const auto fillAging = [](auto &dst, const AgingWidgets &w) {
        dst.edge.roughEdge = w.rough->isChecked();
        dst.edge.roughEdgeWidth = w.roughWidth->value();
        dst.edge.roughEdgeHeight = w.roughHeight->value();
        dst.edge.roughEdgeProbability = w.roughProb->value();
        dst.edge.roughEdgeShift = w.roughShift->value();
        dst.edge.roughEdgePoints = w.roughPoints->value();
        dst.edge.securityPattern = w.sec->isChecked();
        dst.edge.securityPatternCount = w.secCount->value();
        dst.edge.securityPatternLength = w.secLength->value();
        dst.edge.securityPatternWidth = w.secWidth->value();
        dst.edge.securityPatternAngleRange = w.secAngle->value();
        dst.aging = w.aging->isChecked();
        dst.agingLevel = w.level->value();
        dst.spotAging = w.spot->isChecked();
        dst.spotLevel = w.spotLevel->value();
    };
    fillAging(p.round, aging_[0]);
    fillAging(p.square, aging_[1]);
    fillAging(p.ellipse, aging_[2]);

    // 椭圆章（复刻 raybyte 椭圆章：本体 = 输出尺寸 - 20 padding，几何在算法层）
    p.ellipse.company = eCompany_->text();
    p.ellipse.companySize = eCompanySize_->value();
    p.ellipse.companySpacing = eCompanySpacing_->value();
    p.ellipse.companyMargin = eCompanyMargin_->value();
    p.ellipse.centerType = seal::EllipseCenter(eCenterType_->currentData().toInt());
    p.ellipse.centerText = eCenterText_->text();
    p.ellipse.centerSize = eCenterSize_->value();
    p.ellipse.centerOffsetY = eCenterOffsetY_->value();
    p.ellipse.centerOffsetX = eCenterOffsetX_->value();
    p.ellipse.stampName = eStampName_->text();
    p.ellipse.stampNameSize = eStampNameSize_->value();
    p.ellipse.stampNameOffsetY = eStampNameOffsetY_->value();
    p.ellipse.stampNameOffsetX = eStampNameOffsetX_->value();
    p.ellipse.security = eSecurity_->text();
    p.ellipse.securitySize = eSecuritySize_->value();
    p.ellipse.securitySpacing = eSecuritySpacing_->value();
    p.ellipse.securityMargin = eSecurityMargin_->value();
    p.ellipse.outerBorder = eOuterBorder_->value();
    p.ellipse.showInner = eShowInner_->isChecked();
    p.ellipse.innerBorder = eInnerBorder_->value();
    p.ellipse.borderGap = eBorderGap_->value();

    // 私章篆刻（模板按钮 id +1 = 模板号；字体沿用系统字体下拉口径）
    p.personal.templateId = pTemplateGroup_->checkedId() + 1;
    p.personal.text = pText_->text();
    p.personal.fontSize = pFontSize_->value();
    p.personal.spacingX = pSpacingX_->value();
    p.personal.spacingY = pSpacingY_->value();

    // 各类型页各管各的颜色/尺寸（椭圆章字体沿用「字体与排版」卡的印章字体）
    switch (shape_) {
    case seal::Shape::Round:
        break;
    case seal::Shape::Square:
        p.color = sqColor_;
        p.fontFamily = sqFontCombo_->currentData().toString();
        p.width = sqWidth_->value();
        p.height = sqHeight_->value();
        p.dpi = sqDpi_->value();
        break;
    case seal::Shape::Ellipse:
        p.color = eColor_;
        p.width = eWidth_->value();
        p.height = eHeight_->value();
        p.dpi = eDpi_->value();
        break;
    case seal::Shape::Personal:
        p.color = pColor_;
        p.fontFamily = pFontCombo_->currentData().toString();
        p.width = pWidth_->value();
        p.height = pHeight_->value();
        p.dpi = pDpi_->value();
        break;
    }
    return p;
}

// ── 颜色与中心图案 ────────────────────────────────────────

// 四个 tab 的颜色平铺色块按成员色回填选中态：命中预设高亮该块，未命中高亮末位「自定义」。
void SealPage::syncSealSwatches()
{
    struct Row {
        const QVector<QPushButton *> *swatches;
        const QColor *color;
    };
    const Row rows[] = {{&rColorSwatches_, &color_}, {&sqColorSwatches_, &sqColor_},
                        {&eColorSwatches_, &eColor_}, {&pColorSwatches_, &pColor_}};
    for (const Row &r : rows) {
        int hit = kColorPresetCount;
        for (int i = 0; i < kColorPresetCount; ++i) {
            if (QColor(QLatin1String(kColorPresets[i].hex)) == *r.color) {
                hit = i;
                break;
            }
        }
        for (int i = 0; i <= kColorPresetCount; ++i) {
            QPushButton *sw = r.swatches->at(i);
            const bool on = i == hit;
            const bool preset = i < kColorPresetCount;
            sw->setChecked(on);
            sw->setStyleSheet(cardSwatchStyle(preset ? QColor(QLatin1String(kColorPresets[i].hex)).rgba()
                                                     : QRgb(0),
                                             preset, on));
        }
    }
}

// 颜色色块点击（shapeIdx = Shape 序，index = 色块位；末位 = 自定义开取色器）。
void SealPage::onSealColorClicked(int shapeIdx, int index)
{
    QColor &target = shapeIdx == int(seal::Shape::Square) ? sqColor_
        : shapeIdx == int(seal::Shape::Ellipse) ? eColor_
        : shapeIdx == int(seal::Shape::Personal) ? pColor_
        : color_;
    if (index == kColorPresetCount) {
        // 末位「自定义」：开取色器；用户取消的话没有赋值，回填选中态恢复高亮
        const QColor c = ColorPickerDialog::getColor(target, this, SealPage::tr("选择印章颜色"));
        if (c.isValid()) {
            target = c;
            touchParams();
            saveSettings();
        }
        syncSealSwatches();
        return;
    }
    target = QColor(QLatin1String(kColorPresets[index].hex));
    syncSealSwatches();
    touchParams();
    saveSettings();
}

void SealPage::refreshCenterImageEnabled()
{
    if (!centerCombo_ || !centerImgBtn_)
        return;
    const bool imageMode = centerCombo_->currentData().toInt() == kPatternImageSentinel;
    centerImgBtn_->setEnabled(imageMode);
    if (clearImgBtn_)
        clearImgBtn_->setEnabled(imageMode && !centerImagePath_.isEmpty());
}

void SealPage::onPickCenterImage()
{
    const QString path = QFileDialog::getOpenFileName(
        this, SealPage::tr("选择中心图片"), QFileInfo(centerImagePath_).absolutePath(),
        SealPage::tr("图片 (*.jpg *.jpeg *.png *.bmp *.webp);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    centerImagePath_ = path;
    touchParams();
    saveSettings();
}

// ── 渲染与保存 ────────────────────────────────────────────

void SealPage::onRender()
{
    // 渲染前兜底：预设回填/程序改选字体可能被 QSignalBlocker 挡掉换选钩子，这里补注册
    ensureSelectedBundledFonts();
    if (renderRunning_) {
        renderPending_ = true;
        return;
    }

    const seal::Params p = paramsFromUi();
    const QString problem = seal::validate(p);
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, SealPage::tr("参数不合适"), problem);
        return;
    }

    renderRunning_ = true;
    renderPending_ = false;
    setBusy(true);

    // ⚠️ 本任务很短（一次几百毫秒），不提供停止按钮，只保证同一时刻只有一个在跑
    renderJob_.start([p] { return seal::render(p); });
}

void SealPage::onRenderFinished()
{
    seal::Result r;
    if (renderJob_.resultCount() > 0)
        r = renderJob_.result();
    else
        r.error = SealPage::tr("渲染过程发生异常");
    renderRunning_ = false;

    if (!r.error.isEmpty()) {
        setBusy(false);
        QMessageBox::warning(this, SealPage::tr("生成失败"), r.error);
        if (renderPending_)
            onRender();
        return;
    }

    preview_ = r.image;
    hasRendered_ = true;
    canvas_->setImage(preview_);
    setBusy(false);

    if (renderPending_)
        onRender();
}

void SealPage::onSaveAs()
{
    // 预览尚未生成时（极端情况：进页即点保存）当场同步渲一次——单章渲染几百毫秒内，可接受
    if (preview_.isNull()) {
        const seal::Result r = seal::render(paramsFromUi());
        if (!r.error.isEmpty()) {
            QMessageBox::warning(this, SealPage::tr("生成失败"), r.error);
            return;
        }
        preview_ = r.image;
    }
    const QString base = QStringLiteral("印章-%1").arg(shapeShortName(shape_));
    const QString def = outDir_ + QLatin1Char('/') + base + QStringLiteral(".png");
    const QString file = QFileDialog::getSaveFileName(this, SealPage::tr("保存印章"), def,
                                                      SealPage::tr("PNG 图片 (*.png)"));
    if (file.isEmpty())
        return;
    if (!preview_.save(file, "PNG")) {
        QMessageBox::warning(this, SealPage::tr("保存失败"),
                             SealPage::tr("写不进这个文件：\n%1").arg(file));
        return;
    }
    // 记住这次存的目录，下次另存为默认落在这
    outDir_ = QFileInfo(file).absolutePath();
    saveSettings();
}

void SealPage::setBusy(bool busy)
{
    setBatchRunning(busy);
}

// ── 状态持久化 ────────────────────────────────────────────

void SealPage::applyState(const QHash<QString, QVariant> &state)
{
    binder_.apply(state);
    shape_ = seal::Shape(qBound(0, typeGroup_->checkedId(), 3));
}

void SealPage::loadSettings()
{
    applyState(binder_.load());

    centerImagePath_ = binder_.path("centerImagePath");
    outDir_ = binder_.path("outDir");
    if (outDir_.isEmpty())
        outDir_ = appconfig::rootDir() + QStringLiteral("/output");

    refreshCenterImageEnabled();
}

void SealPage::saveSettings()
{
    binder_.setPath("centerImagePath", centerImagePath_);
    binder_.setPath("outDir", outDir_);
    binder_.save();
}
