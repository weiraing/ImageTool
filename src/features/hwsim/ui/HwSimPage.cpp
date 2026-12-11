#include "features/hwsim/ui/HwSimPage.h"

#include "features/hwsim/HwSimControls.h"
#include "features/hwsim/HwSimHints.h"
#include "features/hwsim/HwSimPaths.h"
#include "features/hwsim/HwSimPreset.h"
#include "features/hwsim/HwSimTextImport.h"

#include "core/util/Format.h"

#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"              // ui::pickDirectory（保存结果的目录选择框）
#include "ui/widgets/PageStackView.h"
#include "ui/widgets/CanvasPane.h"   // ⚠️ 不是死 include：makeCanvasPane() 返回 CanvasPane*（前向声明成员的完整类型）
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ColorPickerDialog.h"
#include "ui/SwatchStyle.h"   // 色块尺寸/样式与证件照「背景」卡同源
// ⚠️ `<QTimer>` 不是死 include：前向声明成员的完整类型在这里用到，只是类型名不出现在正文（M5 教训：grep 判死 include 必错，只有编译是判据）。

#include <QAbstractSpinBox>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QtMath>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPdfWriter>
#include <QPainter>
#include <QPageSize>
#include <QPageLayout>
#include <QPushButton>
// ⚠️ 不是死 include：paramTabs() 返回 QTabWidget*，setCurrentIndex 要完整类型
#include <QTabWidget>
#include <QToolButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSizePolicy>
#include <QTimer>
#include <QSpinBox>
#include <QShowEvent>
#include <QTransform>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <cmath>

#include "features/hwsim/ui/HwSimPageKit.h"

using namespace hwsimui;


HwSimPage::HwSimPage(QWidget *parent)
    : SidebarPage(HwSimPage::tr("手写模拟"), parent)
{
    setShellModule(binder_.module());

    buildParamPages();
    buildActions();
    buildWorkArea();
    wireSignals();

    renderJob_.setOnFinished([this] { onRenderFinished(); });
    exportJob_.setOnFinished([this] { onExportRendered(); });

    binder_.captureDefaults();
    loadSettings();

    refreshAssetCombos();
    refreshPresets();

    // 字体注册 / 底图解码 / 纸张预览 / 派生提示全部推迟到首次显示（见 deferredVisualInit）：
    // 本页构造完只是躺在栈里，用户切到它之前不需要占用这些内存。
}

HwSimPage::~HwSimPage()
{
    // 先摘掉完成回调（别让后台任务收尾时打到正在析构的界面），再等后台任务结束。
    renderJob_.setOnFinished(nullptr);
    renderJob_.waitForFinished();
    exportJob_.setOnFinished(nullptr);
    exportJob_.waitForFinished();
}

void HwSimPage::showEvent(QShowEvent *event)
{
    WorkbenchPage::showEvent(event);
    if (!visualInitDone_) {
        visualInitDone_ = true;
        deferredVisualInit();
    }
}

// 构造期推迟过来的四步（原构造末尾顺序原样搬来）：注册字体、解底图、纸张预览、派生提示。
// loadInitialFiles / 下拉换选等用户路径仍会各自调用这几步，互不依赖此标记。
void HwSimPage::deferredVisualInit()
{
    refreshFontFromPath();
    refreshBackgroundFromPath();
    syncBackgroundPreview();
    updateDerivedHints();
}

void HwSimPage::wireSignals()
{
    // 渲染期间冻结三个动作；本模块没有进度条，也没有左侧照片列表
    setBatchTargets({runBtn_, saveResultBtn_, resetAction()});

    connect(runBtn_, &QPushButton::clicked, this, &HwSimPage::onRender);
    connect(saveResultBtn_, &QPushButton::clicked, this, &HwSimPage::onSaveResults);
    // 文字标题行：填示例 / 导入 / 清空。文字只改输入框，不自动重排（交给「生成预览」，见 textChanged 注）
    connect(sampleBtn_, &QAbstractButton::clicked, this,
            [this] { text_->setPlainText(kSampleText); });
    connect(importBtn_, &QAbstractButton::clicked, this, &HwSimPage::onImportText);
    connect(clearBtn_, &QAbstractButton::clicked, this, [this] { text_->clear(); });
    connect(fontCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::onFontComboChanged);
    connect(bgCombo_, &QComboBox::currentIndexChanged, this, &HwSimPage::onBgComboChanged);
    connect(preset_, &QComboBox::currentIndexChanged, this, &HwSimPage::onPresetChanged);
    // 拖到画布空态 / 页面任意处 → 第一张当纸张底图：filesDropped → loadInitialFiles 接线在基类（WorkbenchPage 构造函数）里，覆盖虚函数即自动走自己的语义。

    // 防抖自动预览：参数改动后重画（只在已经出过图之后，避免一进页面就狂算）
    setupParamDebounce(kAutoPreviewMs);
    setupParamSaving();   // 落盘：统一 300ms 防抖 + 退出兜底（不再每个控件立刻写 ini）
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        if (!hasRendered_ || text_->toPlainText().trimmed().isEmpty())
            return;
        onRender();
    });

    const auto schedule = [this] {
        if (binder_.isLoading())
            return;
        updateDerivedHints();
        touchParams();
    };

    for (QSpinBox *s : {fontSize_, fontSizeSigma_, lineGap_, lineGapSigma_, wordSpacing_,
                        wordSpacingSigma_, paragraphIndent_, perturbX_, perturbY_, seed_})
        connect(s, &QSpinBox::valueChanged, this, [schedule](int) { schedule(); });
    // 边距四框与「旋转」都是小数框（边距 UI 单位毫米），同一循环接线
    for (QDoubleSpinBox *s : {marginUp_, marginDown_, marginLeft_, marginRight_, perturbTheta_})
        connect(s, &QDoubleSpinBox::valueChanged, this, [schedule](double) { schedule(); });
    connect(inkJitter_, &QSlider::valueChanged, this, [schedule](int) { schedule(); });
    connect(gridLayout_, &QCheckBox::toggled, this, [schedule](bool) { schedule(); });

    // 「排版」卡：横/竖切换要顺带刷新「方向」那一行的可用性，方向本身只改参数；⚠️ 一组单选里「取消选中」和「选中」都会发 toggled，只认 checked == true 的那次。
    connect(layoutGroup_, &QButtonGroup::buttonToggled, this,
            [this, schedule](QAbstractButton *, bool checked) {
                if (!checked)
                    return;
                refreshDirectionEnabled();
                schedule();
            });
    connect(directionGroup_, &QButtonGroup::buttonToggled, this,
            [schedule](QAbstractButton *, bool checked) {
                if (checked)
                    schedule();
            });

    // 边距「联动」开关：点开先把 下=上 / 右=左 对齐（值相同不发 valueChanged），之后双向同步；⚠️ 加载期（读 ini/重置/套预设）不动作 —— 预设与出厂默认里两边允许不相等，要逐键落位。
    connect(linkUpDown_, &QPushButton::toggled, this, [this](bool on) {
        if (on && !binder_.isLoading())
            marginDown_->setValue(marginUp_->value());
    });
    connect(linkLeftRight_, &QPushButton::toggled, this, [this](bool on) {
        if (on && !binder_.isLoading())
            marginRight_->setValue(marginLeft_->value());
    });
    // 双向同步：setValue 用 QSignalBlocker 防回环；被同步的那边 valueChanged 不发，防抖/提示由「用户正在改的那边」的 schedule 统一做，这里不重复。
    connect(marginUp_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!binder_.isLoading() && linkUpDown_->isChecked()) {
            QSignalBlocker b(marginDown_);
            marginDown_->setValue(v);
        }
    });
    connect(marginDown_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!binder_.isLoading() && linkUpDown_->isChecked()) {
            QSignalBlocker b(marginUp_);
            marginUp_->setValue(v);
        }
    });
    connect(marginLeft_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!binder_.isLoading() && linkLeftRight_->isChecked()) {
            QSignalBlocker b(marginRight_);
            marginRight_->setValue(v);
        }
    });
    connect(marginRight_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!binder_.isLoading() && linkLeftRight_->isChecked()) {
            QSignalBlocker b(marginLeft_);
            marginLeft_->setValue(v);
        }
    });

    // 纸张方向：换向 = 换纸 —— 画布立刻换成转好的底图（内部代次 +1、清旧预览），提示与防抖走统一 schedule。
    connect(paperGroup_, &QButtonGroup::buttonToggled, this,
            [this, schedule](QAbstractButton *, bool checked) {
                if (!checked)
                    return;
                if (!binder_.isLoading())
                    syncBackgroundPreview();
                schedule();
            });

    // 文字只更新字数与状态，不自动重排（整页重排代价不小，交给「生成预览」）
    requireReadyFor(runBtn_, [this] { return !text_->toPlainText().trimmed().isEmpty(); });
    requireReadyFor(saveResultBtn_, [this] { return !pages_.isEmpty() && !exportRunning_; });
    connect(text_, &QPlainTextEdit::textChanged, this, [this] {
        const QString t = text_->toPlainText();
        int lines = 1;
        for (const QChar &c : t)
            if (c == QLatin1Char('\n'))
                ++lines;
        countLabel_->setText(HwSimPage::tr("%1 字 · %2 行").arg(t.size()).arg(lines));
        refreshActionState();
    });
}

hwsim::Params HwSimPage::paramsFromUi() const
{
    hwsim::Params p;
    p.fontSize = fontSize_->value();
    p.lineGap = lineGap_->value();
    p.wordSpacing = wordSpacing_->value();
    p.marginUp = qRound(marginUp_->value() * kPxPerMm);
    p.marginDown = qRound(marginDown_->value() * kPxPerMm);
    p.marginLeft = qRound(marginLeft_->value() * kPxPerMm);
    p.marginRight = qRound(marginRight_->value() * kPxPerMm);
    p.paragraphIndent = paragraphIndent_->value();
    p.fontSizeSigma = fontSizeSigma_->value();
    p.lineGapSigma = lineGapSigma_->value();
    p.wordSpacingSigma = wordSpacingSigma_->value();
    p.perturbXSigma = perturbX_->value();
    p.perturbYSigma = perturbY_->value();
    p.perturbThetaSigma = qDegreesToRadians(perturbTheta_->value());
    p.inkJitter = inkJitter_->value();
    p.ink = inkColor_;
    p.gridLayout = gridLayout_->isChecked();
    p.layout = layoutMode();
    p.seed = quint64(seed_->value());
    return p;
}

void HwSimPage::setInkColor(const QColor &c)
{
    if (!c.isValid())
        return;
    inkColor_ = c;
    syncInkSwatches();
}

// 未命中预设 ⇒ 选中末位「自定义」；样式随选中态一起刷新，与证件照「背景」卡同一函数。
void HwSimPage::syncInkSwatches()
{
    if (inkSwatches_.isEmpty())
        return;
    QVector<QColor> choices;
    for (const InkPreset &ip : kInkPresets)
        choices.append(QColor(ip.r, ip.g, ip.b));
    const int hit = hwsim::hwsimInkIndexFor(inkColor_, choices);
    const int checkedIdx = qMin(hit, kInkPresetCount);
    for (int i = 0; i < inkSwatches_.size(); ++i) {
        QPushButton *sw = inkSwatches_.at(i);
        const bool on = i == checkedIdx;
        sw->setChecked(on);
        if (i < kInkPresetCount) {
            const InkPreset &ip = kInkPresets[i];
            sw->setStyleSheet(cardSwatchStyle(QColor(ip.r, ip.g, ip.b).rgba(), true, on));
        } else {
            sw->setStyleSheet(cardSwatchStyle(0, false, on));
        }
    }
}

// 由两个单选组读出当前排版方向。⚠️ 只有「竖版」选中时「方向」才有意义，横版一律 Horizontal
hwsim::TextLayout HwSimPage::layoutMode() const
{
    return hwsim::hwsimLayoutMode(layoutVertical_ && layoutVertical_->isChecked(),
                                  directionLeft_ && directionLeft_->isChecked());
}

// 反填两个单选组（读 ini / 读预设都走它）。目标态规则见 hwsim::hwsimLayoutActionFor（有门禁）。
// ⚠️ 必须 QSignalBlocker：setChecked 发 toggled，而接线 lambda 会 saveSettings() —— 读设置期间回写会冲掉未加载完的值。
void HwSimPage::setLayoutMode(hwsim::TextLayout m)
{
    if (!layoutHorizontal_ || !layoutVertical_)
        return;
    const hwsim::HwSimLayoutAction want = hwsim::hwsimLayoutActionFor(
        m, directionLeft_ && directionLeft_->isChecked(), directionRight_ && directionRight_->isChecked());
    {
        QSignalBlocker b1(layoutHorizontal_);
        QSignalBlocker b2(layoutVertical_);
        QSignalBlocker b3(directionLeft_);
        QSignalBlocker b4(directionRight_);
        layoutVertical_->setChecked(want.verticalChecked);
        layoutHorizontal_->setChecked(want.horizontalChecked);
        if (want.setLeft)
            directionLeft_->setChecked(want.leftChecked);
        if (want.setRight)
            directionRight_->setChecked(want.rightChecked);
    }
    refreshDirectionEnabled();
}

// 横版时「方向」那一行整体禁用 —— 横版没有「第一列从哪一侧起」这回事；⚠️ 禁用的只是方向行，横/竖两个单选永远可点（模式切换出口不能禁用）。
void HwSimPage::refreshDirectionEnabled()
{
    if (!directionLabel_)
        return;
    const bool vertical = layoutVertical_ && layoutVertical_->isChecked();
    directionLabel_->setEnabled(vertical);
    directionLeft_->setEnabled(vertical);
    directionRight_->setEnabled(vertical);
}

bool HwSimPage::paperLandscape() const
{
    return paperLandscape_ && paperLandscape_->isChecked();
}

// 反填纸张方向（读 ini / 重置 / 套预设都走它）。⚠️ 必须 QSignalBlocker：setChecked 发 toggled，
// 而接线 lambda 会 syncBackgroundPreview + 落盘 —— 加载期间回写会冲掉还没读完的值（同 setLayoutMode）。
void HwSimPage::setPaperLandscape(bool landscape)
{
    if (!paperPortrait_ || !paperLandscape_)
        return;
    QSignalBlocker b1(paperPortrait_);
    QSignalBlocker b2(paperLandscape_);
    paperLandscape_->setChecked(landscape);
    paperPortrait_->setChecked(!landscape);
}

// 纸张方向应用后的纸：横版 = 底图顺时针转 90°（纸横过来），渲染管线不动；预览画布、提示行、渲染与校验统一取这版，
// 保证「看到的纸 = 出图的纸」（syncBackgroundPreview / updateDerivedHints / onRender）；边距仍是文字块到转后纸边的留白。
QImage HwSimPage::paperImage() const
{
    if (background_.isNull() || !paperLandscape())
        return background_;
    return background_.transformed(QTransform().rotate(90));
}

void HwSimPage::refreshAssetCombos()
{
    const auto pickCurrent = [](QComboBox *combo, const QString &path) {
        if (!combo)
            return;
        QSignalBlocker block(combo);
        int idx = -1;
        for (int i = 0; i < combo->count(); ++i) {
            if (combo->itemData(i, Qt::UserRole + 1).toBool())
                continue;
            if (QDir::cleanPath(combo->itemData(i).toString()) == QDir::cleanPath(path)) {
                idx = i;
                break;
            }
        }
        combo->setCurrentIndex(idx < 0 ? 0 : idx);
    };

    if (fontCombo_) {
        QSignalBlocker block(fontCombo_);
        fontCombo_->clear();
        QDir dir(hwsim::hwsimAssetPath(assetRoot(), hwsim::kFontsSub));
        const QStringList files = dir.entryList({QStringLiteral("*.ttf"), QStringLiteral("*.otf"),
                                                 QStringLiteral("*.ttc")},
                                                QDir::Files, QDir::Name);
        bool bundled = false;
        for (const QString &f : files)
            if (QDir::cleanPath(dir.absoluteFilePath(f)) == QDir::cleanPath(fontPath_))
                bundled = true;
        if (!fontPath_.isEmpty() && !bundled)
            fontCombo_->addItem(HwSimPage::tr("（自选）%1").arg(QFileInfo(fontPath_).fileName()),
                                fontPath_);
        for (const QString &f : files)
            fontCombo_->addItem(QFileInfo(f).completeBaseName(), dir.absoluteFilePath(f));
        // 末尾追加动作项「选择字体…」（UserRole + 1 标记）：onFontComboChanged 见标记就弹文件对话框。
        // ⚠️ 必须排在 pickCurrent() 之前（否则选中项会被这一项覆盖）。
        fontCombo_->addItem(HwSimPage::tr("选择字体…"), QVariant());
        fontCombo_->setItemData(fontCombo_->count() - 1, true, Qt::UserRole + 1);
        pickCurrent(fontCombo_, fontPath_);
    }

    if (bgCombo_) {
        QSignalBlocker block(bgCombo_);
        bgCombo_->clear();
        const QDir root(hwsim::hwsimAssetPath(assetRoot(), hwsim::kBackgroundsSub));
        const QStringList filters{QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"),
                                  QStringLiteral("*.png"), QStringLiteral("*.bmp"),
                                  QStringLiteral("*.webp")};
        QStringList items;
        for (const QString &f : root.entryList(filters, QDir::Files, QDir::Name))
            items << QFileInfo(f).completeBaseName() + QLatin1Char('\t') + root.absoluteFilePath(f);
        for (const QString &sub : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QDir d(root.absoluteFilePath(sub));
            for (const QString &f : d.entryList(filters, QDir::Files, QDir::Name))
                items << sub + QLatin1Char('/') + QFileInfo(f).completeBaseName()
                             + QLatin1Char('\t') + d.absoluteFilePath(f);
        }
        bool bundled = false;
        for (const QString &it : items)
            if (QDir::cleanPath(it.section(QLatin1Char('\t'), 1)) == QDir::cleanPath(bgPath_))
                bundled = true;
        if (!bgPath_.isEmpty() && !bundled)
            bgCombo_->addItem(HwSimPage::tr("（自选）%1").arg(QFileInfo(bgPath_).fileName()),
                              bgPath_);
        for (const QString &it : items)
            bgCombo_->addItem(it.section(QLatin1Char('\t'), 0, 0),
                              it.section(QLatin1Char('\t'), 1));
        // 末尾追加动作项「选择底图…」（UserRole + 1 标记，与「选择字体…」同一套做法）：
        // onBgComboChanged 见标记就弹文件对话框。⚠️ 必须排在 pickCurrent() 之前（否则选中项会被覆盖）。
        bgCombo_->addItem(HwSimPage::tr("选择底图…"), QVariant());
        bgCombo_->setItemData(bgCombo_->count() - 1, true, Qt::UserRole + 1);
        pickCurrent(bgCombo_, bgPath_);
    }

    syncAssetComboTips();
}

// 卡片窄（一页 4 张时只有 ~176px）时下拉框放不下长名字会显示省略号，故用 tooltip 补全名。
void HwSimPage::syncAssetComboTips()
{
    if (fontCombo_)
        fontCombo_->setToolTip(hwsim::hwsimFontComboTip(fontCombo_->currentText()));
    if (bgCombo_)
        bgCombo_->setToolTip(hwsim::hwsimBgComboTip(bgCombo_->currentText()));
}

bool HwSimPage::refreshFontFromPath()
{
    if (fontPath_.isEmpty() || !QFileInfo::exists(fontPath_)) {
        renderFont_ = QFont();
        return false;
    }
    const int id = QFontDatabase::addApplicationFont(fontPath_);
    if (id < 0)
        return false;
    const QStringList families = QFontDatabase::applicationFontFamilies(id);
    if (families.isEmpty())
        return false;
    QFont f(families.first());
    f.setPixelSize(fontSize_->value());
    renderFont_ = f;
    return true;
}

bool HwSimPage::refreshBackgroundFromPath()
{
    if (bgPath_.isEmpty() || !QFileInfo::exists(bgPath_)) {
        background_ = QImage();
        return false;
    }
    QImage img(bgPath_);
    if (img.isNull()) {
        background_ = QImage();
        return false;
    }
    background_ = img;
    return true;
}

// 把当前纸张底图铺到预览上。用户选底图（下拉/拖入/载入预设）后必须立刻看见这张纸长什么样
void HwSimPage::syncBackgroundPreview()
{
    if (!pageView_)
        return;

    ++bgGeneration_;

    if (background_.isNull()) {
        pageView_->setImages({});
        pageView_->setInfoTip(QString());
        return;
    }

    pages_.clear();
    refreshActionState();

    // 纸张单页也走滑动栈（与渲染结果同一根滚动轴，生成时不会跳视图）
    pageView_->setImages({paperImage()});
    pageView_->setInfoTip(HwSimPage::tr("点「生成预览」看手写效果"));
}

void HwSimPage::updateDerivedHints()
{
    if (!hintLabel_)
        return;
    hintLabel_->setText(hwsim::hwsimDerivedHint(paperImage(), renderFont_, paramsFromUi()));
}

QString HwSimPage::presetDir() const
{
    return hwsim::hwsimAssetPath(assetRoot(), hwsim::kUserPresetSub);
}

void HwSimPage::refreshPresets()
{
    if (!preset_)
        return;
    QSignalBlocker block(preset_);
    preset_->clear();
    preset_->addItem(HwSimPage::tr("（未选择）"), QString());

    const QDir userDir(presetDir());
    const QVector<hwsim::HwSimPresetEntry> entries = hwsim::hwsimPresetEntries(
        userDir.absolutePath(),
        userDir.entryList({QStringLiteral("*.txt")}, QDir::Files, QDir::Name));
    for (const hwsim::HwSimPresetEntry &e : entries)
        preset_->addItem(e.name, e.path);

    const QString last = appconfig::settings(QString::fromLatin1(kModule))
                             .value(QStringLiteral("hwsim/lastPreset"))
                             .toString();
    if (!last.isEmpty()) {
        const int i = preset_->findText(last, Qt::MatchFixedString);
        if (i > 0)
            preset_->setCurrentIndex(i);
    }
}

bool HwSimPage::loadPresetFile(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QString all = QString::fromUtf8(f.readAll());
    f.close();

    // 解析段（18 行格式）已搬到 hwsim::hwsimParsePresetText（HwSimPreset.cpp，有门禁）
    QHash<QString, QVariant> state;
    if (!hwsim::hwsimParsePresetText(all, assetRoot(), &state))
        return false;

    state.insert(QStringLiteral("gridLayout"), gridLayout_->isChecked());
    state.insert(QStringLiteral("layout"), int(layoutMode()));
    state.insert(QStringLiteral("paperOrientation"), paperLandscape() ? 1 : 0);
    state.insert(QStringLiteral("paragraphIndent"), paragraphIndent_->value());
    state.insert(QStringLiteral("inkJitter"), inkJitter_->value());
    state.insert(QStringLiteral("seed"), seed_->value());
    state.insert(QStringLiteral("outDir"), outDir_);
    // 输出格式与渲染无关，套预设别把它打回默认 JPG（同 outDir/seed 口径）
    state.insert(QStringLiteral("outputFormat"), formatCombo_->currentData());
    // 导出清晰度同口径：不随预设打回默认 300
    state.insert(QStringLiteral("exportDpi"), dpiCombo_->currentData());

    applyState(state);

    refreshAssetCombos();
    if (!refreshFontFromPath())
        QMessageBox::warning(this, HwSimPage::tr("字体加载失败"),
                             HwSimPage::tr("预设里的字体文件打不开：\n%1").arg(fontPath_));
    if (!refreshBackgroundFromPath())
        QMessageBox::warning(this, HwSimPage::tr("底图读取失败"),
                             HwSimPage::tr("预设里的底图打不开：\n%1").arg(bgPath_));
    syncBackgroundPreview();
    updateDerivedHints();
    saveSettings();
    return true;
}

bool HwSimPage::savePresetFile(const QString &file) const
{
    // 序列化段已搬到 hwsim::hwsimSerializePreset（HwSimPreset.cpp，有门禁）
    hwsim::HwSimPresetView view;
    view.fontPath = fontPath_;
    view.bgPath = bgPath_;
    view.ink = inkColor_;
    view.perturbTheta = qDegreesToRadians(perturbTheta_->value());
    view.wordSpacing = wordSpacing_->value();
    view.wordSpacingSigma = wordSpacingSigma_->value();
    view.lineGap = lineGap_->value();
    view.lineGapSigma = lineGapSigma_->value();
    view.fontSize = fontSize_->value();
    view.fontSizeSigma = fontSizeSigma_->value();
    view.perturbX = perturbX_->value();
    view.perturbY = perturbY_->value();
    view.marginUp = marginUp_->value();
    view.marginLeft = marginLeft_->value();
    view.marginRight = marginRight_->value();
    view.marginDown = marginDown_->value();
    const QStringList out = hwsim::hwsimSerializePreset(assetRoot(), view);

    QFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write((out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
    return true;
}

void HwSimPage::applyState(const QHash<QString, QVariant> &state)
{
    // ⚠️ 路径必须先落地：紧接着 binder_.apply() 会改 SpinBox 触发 valueChanged → schedule() → saveSettings()。
    applyPaths(state);
    // 参数交给 ParamBinder：内部有 LoadingGuard，期间的一切 save() 都会被跳过
    binder_.apply(state);
    syncInkSwatches();
}

void HwSimPage::applyPaths(const QHash<QString, QVariant> &state)
{
    // state 里没带的键（loadSettings 只带参数）回退到 binder_ 的路径表；空串一律自愈为出厂素材。
    const auto pick = [&state, this](const char *key) {
        const QString k = QString::fromLatin1(key);
        const QString v = state.contains(k) ? state.value(k).toString() : binder_.path(key);
        return v.isEmpty() ? binder_.path(key) : v;
    };

    fontPath_ = hwsim::hwsimResolveAssetPath(assetRoot(), pick("fontPath"));
    bgPath_ = hwsim::hwsimResolveAssetPath(assetRoot(), pick("bgPath"));
    outDir_ = pick("outDir");
    if (outDir_.isEmpty())
        outDir_ = appconfig::rootDir() + QStringLiteral("/output");
}

void HwSimPage::loadSettings()
{
    // 参数来自 ini（缺键由 ParamBinder 回退到出厂默认）；三个路径由 applyPaths 取。
    applyState(binder_.load());
}

void HwSimPage::saveSettings()
{
    // 路径不进 defaults_，所以「参数重置」不会动它们
    binder_.setPath("fontPath", fontPath_);
    binder_.setPath("bgPath", bgPath_);
    binder_.setPath("outDir", outDir_);
    binder_.save();
}

// 素材下拉（字体 / 底图）改选的共用骨架：动作项分支、同路径短路、落盘时机完全一样，故收敛到此。
void HwSimPage::onAssetComboChanged(int index, const AssetSlot &slot)
{
    syncAssetComboTips();
    if (index < 0)
        return;

    // 列表最后一项是动作项「选择字体… / 选择底图…」（UserRole + 1 标记），不是素材 —— 弹文件对话框；
    // ⚠️ 选没选中都要 refreshAssetCombos() 把下拉挪回真实素材（取消时 currentIndex 会停在动作项上）。
    if (slot.combo->itemData(index, Qt::UserRole + 1).toBool()) {
        slot.pick();
        refreshAssetCombos();
        return;
    }

    const QString path = slot.combo->itemData(index).toString();
    if (path.isEmpty() || QDir::cleanPath(path) == QDir::cleanPath(*slot.path))
        return;
    *slot.path = path;
    if (!slot.reload())
        QMessageBox::warning(this, slot.failTitle, slot.failText.arg(path));
    if (slot.afterReload)
        slot.afterReload();
    updateDerivedHints();
    saveSettings();
}

void HwSimPage::onFontComboChanged(int index)
{
    onAssetComboChanged(index, {fontCombo_, &fontPath_,
                                [this] { onPickFont(); },
                                [this] { return refreshFontFromPath(); },
                                HwSimPage::tr("字体加载失败"),
                                HwSimPage::tr("打不开字体文件：\n%1"),
                                nullptr});
}

void HwSimPage::onBgComboChanged(int index)
{
    onAssetComboChanged(index, {bgCombo_, &bgPath_,
                                [this] { onPickBackground(); },
                                [this] { return refreshBackgroundFromPath(); },
                                HwSimPage::tr("底图读取失败"),
                                HwSimPage::tr("打不开图片：\n%1"),
                                [this] { syncBackgroundPreview(); }});
}

void HwSimPage::onPickFont()
{
    const QString path = QFileDialog::getOpenFileName(
        this, HwSimPage::tr("选择手写字体"), QFileInfo(fontPath_).absolutePath(),
        HwSimPage::tr("字体文件 (*.ttf *.otf *.ttc);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    fontPath_ = path;
    if (!refreshFontFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("字体加载失败"),
                             HwSimPage::tr("这个字体文件无法加载：\n%1").arg(path));
        return;
    }
    // 列表重建交给调用方（onFontComboChanged）统一做 —— 那里还要覆盖「用户取消对话框」的分支。
    updateDerivedHints();
    saveSettings();
}

void HwSimPage::onPickBackground()
{
    const QString path = QFileDialog::getOpenFileName(
        this, HwSimPage::tr("选择纸张底图"), QFileInfo(bgPath_).absolutePath(),
        HwSimPage::tr("图片 (*.jpg *.jpeg *.png *.bmp *.webp);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    bgPath_ = path;
    if (!refreshBackgroundFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("底图读取失败"),
                             HwSimPage::tr("这个图片无法读取：\n%1").arg(path));
        return;
    }
    refreshAssetCombos();
    syncBackgroundPreview();
    updateDerivedHints();
    saveSettings();
}

void HwSimPage::onPickInkColor()
{
    const QColor c = ColorPickerDialog::getColor(inkColor_, this, HwSimPage::tr("选择字体颜色"));
    if (!c.isValid())
        return;
    setInkColor(c);
    saveSettings();
    updateDerivedHints();
    touchParams();
}

// 「墨色」色块被点击。⚠️ 色块接线走 clicked()：程序 setChecked 不发 clicked，所以 syncInkSwatches 不会回环。
void HwSimPage::onInkSwatchClicked(int index)
{
    if (index < 0 || index > kInkPresetCount)
        return;
    if (index == kInkPresetCount) {
        // 末位「自定义」：开取色器；用户取消的话没有 setInkColor，手动恢复高亮到真实墨色。
        onPickInkColor();
        syncInkSwatches();
        return;
    }
    const InkPreset &ip = kInkPresets[index];
    setInkColor(QColor(ip.r, ip.g, ip.b));
    saveSettings();
    updateDerivedHints();
    touchParams();
}

void HwSimPage::onPresetChanged(int index)
{
    const QString file = preset_->itemData(index).toString();
    if (file.isEmpty())
        return;
    if (!loadPresetFile(file)) {
        QMessageBox::warning(this, HwSimPage::tr("预设读取失败"),
                             HwSimPage::tr("这个预设文件读不了或格式不对：\n%1").arg(file));
        return;
    }
    appconfig::settings(QString::fromLatin1(kModule))
        .setValue(QStringLiteral("hwsim/lastPreset"), preset_->itemText(index));
}

void HwSimPage::onPresetSave()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, HwSimPage::tr("保存预设"),
                                               HwSimPage::tr("预设名称："),
                                               QLineEdit::Normal, QString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;
    const QString safe = util::sanitizeFileName(name);
    if (safe.isEmpty())
        return;

    QDir().mkpath(presetDir());
    const QString file = presetDir() + QLatin1Char('/') + safe + QStringLiteral(".txt");
    if (QFileInfo::exists(file)
        && QMessageBox::question(this, HwSimPage::tr("覆盖预设"),
                                 HwSimPage::tr("预设「%1」已存在，覆盖它吗？").arg(safe))
               != QMessageBox::Yes)
        return;
    if (!savePresetFile(file)) {
        QMessageBox::warning(this, HwSimPage::tr("保存失败"),
                             HwSimPage::tr("写不进这个文件：\n%1").arg(file));
        return;
    }
    refreshPresets();
    const int i = preset_->findText(safe, Qt::MatchFixedString);
    if (i > 0) {
        QSignalBlocker block(preset_);
        preset_->setCurrentIndex(i);
    }
    appconfig::settings(QString::fromLatin1(kModule))
        .setValue(QStringLiteral("hwsim/lastPreset"), safe);
}

void HwSimPage::onPresetDelete()
{
    const int index = preset_->currentIndex();
    const QString file = preset_->itemData(index).toString();
    if (file.isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("删除预设"),
                                 HwSimPage::tr("先在下拉里选中一个预设。"));
        return;
    }
    const QString name = preset_->itemText(index);
    if (QMessageBox::question(this, HwSimPage::tr("删除预设"),
                              HwSimPage::tr("确定删除预设「%1」？").arg(name))
        != QMessageBox::Yes)
        return;
    QFile::remove(file);
    if (appconfig::settings(QString::fromLatin1(kModule))
            .value(QStringLiteral("hwsim/lastPreset"))
            .toString()
        == name)
        appconfig::settings(QString::fromLatin1(kModule))
            .remove(QStringLiteral("hwsim/lastPreset"));
    refreshPresets();
}

void HwSimPage::onResetParams()
{
    const bool wasLandscape = paperLandscape();
    if (!binder_.reset(this, HwSimPage::tr("手写模拟")))
        return;
    updateDerivedHints();
    // 方向被重置回竖版时要补换纸 —— binder 加载期信号被挡（见 setPaperLandscape 的 QSignalBlocker），
    // paperGroup_ 的 toggled 接线不会走，画布会留在横版朝向上。
    if (paperLandscape() != wasLandscape)
        syncBackgroundPreview();
    paramTabs()->setCurrentIndex(0);
}

void HwSimPage::onRender()
{
    if (renderRunning_) {
        renderPending_ = true;
        return;
    }
    const QString raw = text_->toPlainText();
    if (raw.trimmed().isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("没有文字"),
                                 HwSimPage::tr("先在右侧输入要手写的内容。"));
        return;
    }
    if (!refreshFontFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("字体不可用"),
                             HwSimPage::tr("当前字体加载失败，请重新选一个字体文件。"));
        return;
    }
    if (!refreshBackgroundFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("底图不可用"),
                             HwSimPage::tr("当前纸张底图读取失败，请重新选一张。"));
        return;
    }

    hwsim::Params p = paramsFromUi();
    QFont f = renderFont_;
    f.setPixelSize(qMax(1, p.fontSize));

    const QImage paper = paperImage();   // 纸张方向应用后的纸：校验与渲染都用它（与预览同一版）
    const QString problem = hwsim::validate(paper, f, p);
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, HwSimPage::tr("参数不合适"), problem);
        return;
    }

    renderGeneration_ = bgGeneration_;
    renderRunning_ = true;
    renderPending_ = false;
    setBusy(true);

    const QString text = raw;
    const QImage bg = paper;
    const QFont font = f;
    // ⚠️ 本任务很短（一页几百毫秒），不提供停止按钮，只保证同一时刻只有一个在跑
    renderJob_.start([text, bg, font, p] { return hwsim::render(text, bg, font, p); });
}

void HwSimPage::onRenderFinished()
{
    // 「迟到的 finished」守卫已由 BackgroundJob 负责（旧任务的 finished 不会走到这里）；零结果按失败走，交给下面的 error 分支收尾。
    hwsim::Result r;
    if (renderJob_.resultCount() > 0)
        r = renderJob_.result();
    else
        r.error = HwSimPage::tr("渲染过程发生异常");
    renderRunning_ = false;

    if (renderGeneration_ != bgGeneration_) {
        setBusy(false);
        if (renderPending_)
            onRender();
        return;
    }

    if (!r.error.isEmpty()) {
        setBusy(false);
        QMessageBox::warning(this, HwSimPage::tr("生成失败"), r.error);
        if (renderPending_)
            onRender();
        return;
    }

    pages_ = r.pages;
    if (!pages_.isEmpty()) {
        hasRendered_ = true;
        pageView_->setImages(pages_);
        pageView_->setInfoTip(pages_.size() > 1
                                  ? HwSimPage::tr("共 %1 页，导出写出全部")
                                        .arg(pages_.size())
                                  : QString());
    }

    setBusy(false);   // ⚠️ 必须在 pages_ 赋值之后：导出按钮的可用性取决于它

    if (renderPending_)
        onRender();
}

// 「导入 TXT / DOCX」：选文件 → hwsim::hwsimLoadTextFromFile（编码/docx 解析见 HwSimTextImport）→ 整体替换输入框内容；不自动重排，交给「生成预览」。
void HwSimPage::onImportText()
{
    const QString path = QFileDialog::getOpenFileName(
        this, HwSimPage::tr("导入文字"), QString(),
        HwSimPage::tr("文字文件 (*.txt *.docx);;纯文本 (*.txt);;Word 文档 (*.docx)"));
    if (path.isEmpty())
        return;

    QString error;
    const QString content = hwsim::hwsimLoadTextFromFile(path, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, HwSimPage::tr("导入失败"), error);
        return;
    }
    if (content.trimmed().isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("文件是空的"),
                                 HwSimPage::tr("该文件里没有可导入的文字。"));
        return;
    }
    text_->setPlainText(content);
}

// 「保存结果」的 PDF 分支：全部页合成一个多页文件。纸张物理尺寸按页像素折算（口径 = 导出清晰度：
// 页像素 = 物理尺寸 × 所选 DPI，毫米 = 像素 × 25.4 / dpi，A4 底图恒出 210×297mm）；横版底图自动出横页。
bool HwSimPage::writePdfResults(const QVector<QImage> &pages, const QString &file, int dpi)
{
    QPdfWriter pdf(file);
    pdf.setResolution(dpi);
    pdf.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
    // 同一套底图渲染出来的页尺寸一致：版面只在首帧钉死，翻页不换版
    const QImage &first = pages.first();
    pdf.setPageSize(QPageSize(QSizeF(first.width() * 25.4 / dpi,
                                     first.height() * 25.4 / dpi),
                              QPageSize::Millimeter));
    QPainter painter(&pdf);
    if (!painter.isActive())   // 文件打不开（占用/无权限）时 painter 起不来
        return false;
    for (int i = 0; i < pages.size(); ++i) {
        if (i > 0)
            pdf.newPage();
        painter.drawImage(QRect(0, 0, pdf.width(), pdf.height()), pages.at(i));
    }
    painter.end();
    return true;
}

// 「保存结果」的落盘段（预览页 / 导出重渲染页共用）：PNG/JPG 多页按序号命名逐张写出，
// PDF 把全部页合写进一个多页文件。序号 3 位补零（001/002/…）——文件管理器按名排序才不会
// 1、10、100 乱序；同号文件覆盖。dpi 同时写进位图元数据（PNG pHYs / JPG JFIF）。
namespace {
// 导出落盘的**纯编码段**（无 GUI，放线程池跑）：多页 JPG/PNG 编码或整份 PDF 写出可达数秒。
// 返回成功落盘的文件数。
int writeExportPagesPure(const QVector<QImage> &pages, const QString &fmt,
                         const QString &dir, int dpi)
{
    int saved = 0;
    if (fmt == QLatin1String("pdf")) {
        saved = HwSimPage::writePdfResults(pages, dir + QStringLiteral("/手写稿.pdf"), dpi) ? 1 : 0;
        return saved;
    }
    const bool jpg = fmt == QLatin1String("jpg");
    // 物理密度写进像素元数据：Word/WPS 按物理尺寸插入、打印时用得上（米/像素 = DPI/0.0254，同电子印章口径）
    const int dpm = qRound(dpi / 0.0254);
    for (int i = 0; i < pages.size(); ++i) {
        const QString file = dir + QStringLiteral("/手写稿_%1.%2")
                                                    .arg(i + 1, 3, 10, QLatin1Char('0'))
                                                    .arg(fmt);
        // JPG 无透明通道：带 alpha 的页先垫白底再落盘，否则透明区域会发黑
        QImage img = pages.at(i);
        if (jpg && img.hasAlphaChannel()) {
            QImage flat(img.size(), QImage::Format_RGB32);
            flat.fill(0xffffffff);
            QPainter p(&flat);
            p.drawImage(0, 0, img);
            p.end();
            img = flat;
        }
        img.setDotsPerMeterX(dpm);
        img.setDotsPerMeterY(dpm);
        if (img.save(file, jpg ? "JPG" : "PNG"))
            ++saved;
    }
    return saved;
}
} // namespace

// 「保存结果」：选一个目录落盘，格式由「输出格式」下拉决定。「导出清晰度」按所选 DPI 把底图与
// 全部像素量纲参数整体缩放后重渲染（笔画按目标密度重新落墨，纸张物理尺寸不变），后台跑完走
// onExportRendered 落盘；重渲染期间按住「保存结果」。outDir_ 记住本次选择（ini 持久化）。
void HwSimPage::onSaveResults()
{
    if (exportRunning_)
        return;   // 高清重渲染进行中：忽略连点（完成后按钮恢复）
    if (pages_.isEmpty()) {
        QMessageBox::information(this, HwSimPage::tr("还没有结果"),
                                 HwSimPage::tr("先点「生成预览」，再保存。"));
        return;
    }
    const QString fmt = formatCombo_->currentData().toString();
    const QString dir = ui::pickDirectory(this, HwSimPage::tr("选择保存位置"), outDir_);
    if (dir.isEmpty())
        return;
    outDir_ = dir;
    saveSettings();
    QDir().mkpath(outDir_);

    const int dpi = dpiCombo_->currentData().toInt();
    // 相对基准密度（kPxPerMm ≈ 508dpi）的缩放系数：三档都 ≠ 1，统一走重渲染
    const double s = dpi / kBaseDpi;
    if (!refreshFontFromPath() || !refreshBackgroundFromPath()) {
        QMessageBox::warning(this, HwSimPage::tr("导出失败"),
                             HwSimPage::tr("当前字体或纸张底图读取失败，请重新选好素材后再保存。"));
        return;
    }
    const hwsim::Params base = paramsFromUi();
    const hwsim::Params p = scaledExportParams(base, s);
    QFont f = renderFont_;
    f.setPixelSize(qMax(1, qRound(base.fontSize * s)));
    const QImage paper = paperImage();
    const QImage bg = paper.scaled(qRound(paper.width() * s), qRound(paper.height() * s),
                                   Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const QString text = text_->toPlainText();

    exportFmt_ = fmt;
    exportDir_ = outDir_;
    exportGeneration_ = bgGeneration_;
    exportRunning_ = true;
    refreshActionState();   // 按住「保存结果」，直到落盘收尾
    // ⚠️ 渲染任务很短（一页几百毫秒×密度比），不提供停止按钮
    exportJob_.start([text, bg, f, p] { return hwsim::render(text, bg, f, p); });
}

// 导出重渲染完成：期间没换纸就按「输出格式」落盘；换了纸（代次变了）结果作废，提示重来。
void HwSimPage::onExportRendered()
{
    hwsim::Result r;
    if (exportJob_.resultCount() > 0)
        r = exportJob_.result();
    else
        r.error = HwSimPage::tr("渲染过程发生异常");
    if (r.error.isEmpty() && r.pages.isEmpty())
        r.error = HwSimPage::tr("渲染过程发生异常");
    const QString fmt = exportFmt_;
    const QString dir = exportDir_;
    const int dpi = dpiCombo_->currentData().toInt();
    exportFmt_.clear();
    exportDir_.clear();
    exportRunning_ = false;
    refreshActionState();

    if (r.error.isEmpty() && exportGeneration_ != bgGeneration_)
        r.error = HwSimPage::tr("导出期间纸张或底图变了，请重新保存。");
    if (!r.error.isEmpty()) {
        QMessageBox::warning(this, HwSimPage::tr("导出失败"), r.error);
        return;
    }
    // 写盘编码（多页大图可达数秒）挪出主线程；期间「保存结果」保持按住防重复导出，
    // 写完回主线程弹结果。落盘失败/完成的对话框只允许在 GUI 线程。
    exportRunning_ = true;
    refreshActionState();
    const QPointer<HwSimPage> self(this);
    const QVector<QImage> pages = r.pages;
    QThreadPool::globalInstance()->start([self, pages, fmt, dir, dpi] {
        const int saved = writeExportPagesPure(pages, fmt, dir, dpi);
        QMetaObject::invokeMethod(qApp, [self, saved, fmt, dir, pages] {
            if (!self)
                return;
            self->exportFmt_.clear();
            self->exportDir_.clear();
            self->exportRunning_ = false;
            self->refreshActionState();
            if (saved == 0) {
                QMessageBox::warning(self, HwSimPage::tr("保存失败"),
                                     HwSimPage::tr("写不进所选目录：\n%1").arg(dir));
                return;
            }
            const QString done = fmt == QLatin1String("pdf")
                ? HwSimPage::tr("已保存 1 个 PDF（共 %1 页）到：\n%2\n\n要打开这个目录吗？")
                      .arg(pages.size()).arg(dir)
                : HwSimPage::tr("已保存 %1 张到：\n%2\n\n要打开这个目录吗？").arg(saved).arg(dir);
            if (QMessageBox::question(self, HwSimPage::tr("保存完成"), done) == QMessageBox::Yes)
                QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
        }, Qt::QueuedConnection);
    });
}

void HwSimPage::setBusy(bool busy)
{
    // 保存结果的「得先有图」判据走 requireReadyFor，别在这里补 setEnabled
    setBatchRunning(busy);
    runBtn_->setText(busy ? HwSimPage::tr("生成中…") : HwSimPage::tr("生成预览"));
}

void HwSimPage::loadInitialFiles(const QStringList &paths)
{
    for (const QString &p : paths) {
        const QImage probe(p);
        if (probe.isNull())
            continue;
        bgPath_ = p;
        if (refreshBackgroundFromPath()) {
            syncBackgroundPreview();
            updateDerivedHints();
            saveSettings();
        }
        break;
    }
}
