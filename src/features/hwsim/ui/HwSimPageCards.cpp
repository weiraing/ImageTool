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

// 手写模拟页卡片/骨架装配（buildParamPages / buildActions / buildWorkArea）：
// 自 HwSimPage.cpp 分片拆出（MosaicPageCards / SealPageCards 同款范式）。
// 主干（接线/渲染调度/导出/预设/持久化）仍在 HwSimPage.cpp —— 分片只搬装配代码，成员与接线契约不变。
#include "features/hwsim/ui/HwSimPageKit.h"

using namespace hwsimui;

void HwSimPage::buildParamPages()
{
    addControlTab(HwSimPage::tr("字体与排版"));
    {
        auto *card = addCard(HwSimPage::tr("字体与墨色"));

        fontCombo_ = new QComboBox;
        fontCombo_->setAccessibleName(HwSimPage::tr("内置字体"));
        ui::hugCombo(fontCombo_, 60);
        card->addRow(HwSimPage::tr("选择字体"), fontCombo_);

        fontSize_ = makePxSpin(1, 2000, kDefFontSize,
                       HwSimPage::tr("行距 = 字间距 + 本值"));
        fontSizeSigma_ = makePxSpin(0, 200, 0,
                            HwSimPage::tr("0 = 大小一致"));
        card->addPairRow(HwSimPage::tr("字体大小"), fontSize_,
                         HwSimPage::tr("字体波动"), fontSizeSigma_, kPairGap);

        // 色块不绑定：真参数是 red/green/blue 三键，取值/回填走 paramsFromUi()/syncInkSwatches()。
        auto *inkRow = card->addRowLayout(6);
        inkRow->addWidget(new QLabel(HwSimPage::tr("墨色")));
        for (int i = 0; i <= kInkPresetCount; ++i) {
            auto *sw = new QPushButton;
            sw->setFixedSize(cardSwatchSize());
            sw->setCheckable(true);
            sw->setFocusPolicy(Qt::NoFocus);
            sw->setCursor(Qt::PointingHandCursor);
            if (i < kInkPresetCount) {
                const InkPreset &preset = kInkPresets[i];
                const QColor c(preset.r, preset.g, preset.b);
                sw->setStyleSheet(cardSwatchStyle(c.rgba(), true, false));
                sw->setToolTip(HwSimPage::tr("墨色：%1（%2）").arg(
                                   HwSimPage::tr(preset.name), c.name().toUpper()));
                sw->setAccessibleName(HwSimPage::tr("字体颜色 %1").arg(HwSimPage::tr(preset.name)));
            } else {
                sw->setStyleSheet(cardSwatchStyle(0, false, false));
                sw->setToolTip(HwSimPage::tr("自定义颜色…"));
                sw->setAccessibleName(HwSimPage::tr("字体颜色 自定义"));
            }
            connect(sw, &QPushButton::clicked, this, [this, i] { onInkSwatchClicked(i); });
            inkRow->addWidget(sw);
            inkSwatches_.append(sw);
        }
        inkRow->addStretch(1);
    }
    {
        auto *card = addCard(HwSimPage::tr("纸张与页边距"));

        bgCombo_ = new QComboBox;
        // ⚠️ 无障碍名保持「内置底图」不变 —— 自动化脚本的定位契约（标签可缩，契约名不动）。
        bgCombo_->setAccessibleName(HwSimPage::tr("内置底图"));
        ui::hugCombo(bgCombo_, 60);
        card->addRow(HwSimPage::tr("纸张"), bgCombo_);

        // 「纸张方向」：竖版（默认）/ 横版（底图顺时针转 90°，见 paperImage()）。本项目扩展参数，不进 18 行预设只落 ini。
        // ⚠️ 可见文字与「字距与排版」卡的横/竖单选同文 —— 无障碍名加「纸张」前缀防 UIA 撞名（项目约定：标签可缩，契约名唯一）。
        paperPortrait_ = new QRadioButton(HwSimPage::tr("竖版"));
        paperPortrait_->setChecked(true);
        paperPortrait_->setAccessibleName(HwSimPage::tr("纸张竖版"));
        paperLandscape_ = new QRadioButton(HwSimPage::tr("横版"));
        paperLandscape_->setAccessibleName(HwSimPage::tr("纸张横版"));
        paperLandscape_->setToolTip(HwSimPage::tr("底图转 90°"));
        paperGroup_ = new QButtonGroup(this);
        paperGroup_->addButton(paperPortrait_, 0);
        paperGroup_->addButton(paperLandscape_, 1);
        card->addInlineRow({new QLabel(HwSimPage::tr("纸张方向")), paperPortrait_, paperLandscape_});

        // 边距四框 UI 单位毫米（两位小数 —— 0.01 mm = 0.2 px，像素值来回换算不丢精度）。
        // 裸值不带 mm 后缀：行内并排放不下单位（会与数字交叠），毫米说明在各框 tooltip 里。
        const auto makeMarginSpin = [](int defPx, const QString &tip) {
            auto *spin = new QDoubleSpinBox;
            spin->setRange(-250.0, 1000.0);   // = 旧像素范围 -5000..20000 ÷ 20
            spin->setDecimals(2);
            spin->setValue(defPx / kPxPerMm);
            spin->setToolTip(tip);
            ParamCard::hugSpinBare(spin);
            return spin;
        };
        marginUp_ = makeMarginSpin(kDefMarginUp,
                        HwSimPage::tr("毫米，可为负"));
        marginDown_ = makeMarginSpin(kDefMarginDown,
                          HwSimPage::tr("毫米，可为负"));
        marginLeft_ = makeMarginSpin(kDefMarginLeft,
                          HwSimPage::tr("毫米，可为负"));
        marginRight_ = makeMarginSpin(kDefMarginRight,
                           HwSimPage::tr("每行右侧留白（毫米），可为负；"
                                          "实际右边距还要减去 2 倍字水平间距（与参考软件一致）"));

        // 边距行中缝的「联动」开关：勾选后两边保持相等（点开先把 下=上 / 右=左 对齐，之后改任一边另一边跟着走，
        // 见 wireSignals）；miniTool 属性给勾选态 accent 边框（同「移动」开关的选中观感）。
        const auto makeLink = [](const QString &accName, const QString &tip) {
            auto *btn = theme::iconButton(QStringLiteral("link"), tip, 22, 14);
            btn->setProperty("miniTool", true);
            btn->setCheckable(true);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setAccessibleName(accName);
            return btn;
        };
        linkUpDown_ = makeLink(HwSimPage::tr("上下边距联动"),
                               HwSimPage::tr("下 = 上，再点解除"));
        linkLeftRight_ = makeLink(HwSimPage::tr("左右边距联动"),
                                  HwSimPage::tr("右 = 左，再点解除"));

        // 每行：组 A 贴卡片左缘、组 B 贴卡片右缘，中缝放联动开关。行距 2 + 开关两侧钉 4px：
        // 大字体（125% 缩放）下行内容 222px 逼近卡内容区 248，等宽 stretch 会塌缩成贴身，
        // 钉死的对称间距保证开关恒居中且与两侧参数留出呼吸距（marginwidthgate F 段冻结）。
        const auto marginRow = [card](const QString &a, QDoubleSpinBox *sa, QPushButton *link,
                                      const QString &b, QDoubleSpinBox *sb) {
            auto *row = card->addRowLayout(2);
            row->addWidget(new QLabel(a));
            row->addWidget(sa);
            row->addStretch(1);
            row->addSpacing(4);
            row->addWidget(link);
            row->addSpacing(4);
            row->addStretch(1);
            row->addWidget(new QLabel(b));
            row->addWidget(sb);
        };
        marginRow(HwSimPage::tr("上边距"), marginUp_, linkUpDown_,
                  HwSimPage::tr("下边距"), marginDown_);
        marginRow(HwSimPage::tr("左边距"), marginLeft_, linkLeftRight_,
                  HwSimPage::tr("右边距"), marginRight_);
    }
    {
        // 「字距与行距」+「排版」合并为一张卡：数值区（字距/行距）、分组线、排版区（排版/方向/格子/缩进）。
        auto *card = addCard(HwSimPage::tr("字距与排版"));

        wordSpacing_ = makePxSpin(-500, 2000, kDefWordSpacing,
                          HwSimPage::tr("额外空隙（像素）"));
        wordSpacingSigma_ = makePxSpin(0, 200, 0,
                               HwSimPage::tr("0 = 字距一致"));
        card->addPairRow(HwSimPage::tr("字距"), wordSpacing_,
                         HwSimPage::tr("字距波动"), wordSpacingSigma_, kPairGap);

        lineGap_ = makePxSpin(0, 2000, kDefLineGap,
                      HwSimPage::tr("行距 = 本值 + 字号"));
        lineGapSigma_ = makePxSpin(0, 200, 0,
                           HwSimPage::tr("0 = 行绝对水平"));
        card->addPairRow(HwSimPage::tr("行距"), lineGap_,
                         HwSimPage::tr("行距波动"), lineGapSigma_, kPairGap);

        card->addSeparator();

        gridLayout_ = new QCheckBox(HwSimPage::tr("按格子排版"));
        gridLayout_->setToolTip(HwSimPage::tr("每字一格"));
        gridLayout_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);

        layoutGroup_ = new QButtonGroup(this);
        layoutHorizontal_ = new QRadioButton(HwSimPage::tr("横版"));
        layoutVertical_ = new QRadioButton(HwSimPage::tr("竖版"));
        layoutHorizontal_->setChecked(true);
        layoutGroup_->addButton(layoutHorizontal_, int(hwsim::TextLayout::Horizontal));
        layoutGroup_->addButton(layoutVertical_, int(hwsim::TextLayout::VerticalRight));

        // 「方向」只在竖版下有意义 —— 横版时禁用（横/竖单选是模式切换出口，不禁用）；具体含义放进 tooltip。
        directionLabel_ = new QLabel(HwSimPage::tr("方向"));
        directionLabel_->setMinimumWidth(kShortLabelWidth);
        directionLeft_ = new QRadioButton(HwSimPage::tr("左侧"));
        directionRight_ = new QRadioButton(HwSimPage::tr("右侧"));
        directionRight_->setChecked(true);
        directionLeft_->setToolTip(HwSimPage::tr("列从左往右"));
        directionRight_->setToolTip(HwSimPage::tr("列从右往左"));
        directionGroup_ = new QButtonGroup(this);
        directionGroup_->addButton(directionLeft_, int(hwsim::TextLayout::VerticalLeft));
        directionGroup_->addButton(directionRight_, int(hwsim::TextLayout::VerticalRight));

        // 标签用全名「段落缩进」，无障碍名同为「段落缩进」（契约名不变）。
        paragraphIndent_ = makePxSpin(0, 5000, kDefParagraphIndent,
            HwSimPage::tr("每段第一行向右缩进的像素（0 = 不缩进）；竖版时是每段首列向下缩进。\n"
                          "中文习惯缩进 2 个字 ≈ 2 × 字号。"));

        // 排版/方向各占一行（与本卡「纸张方向」行同款）；格子排版与段落缩进并成一行（成对行口径）。
        card->addInlineRow({new QLabel(HwSimPage::tr("排版")), layoutHorizontal_,
                            layoutVertical_}, 8);
        card->addInlineRow({directionLabel_, directionLeft_, directionRight_}, 8);

        card->addPairRow(QString(), gridLayout_,
                         HwSimPage::tr("段落缩进"), paragraphIndent_, kPairGap);
        refreshDirectionEnabled();
    }

    addControlTab(HwSimPage::tr("笔迹与预设"));
    {
        // 「笔画抖动」+「墨迹随机」合并为一张卡：位移 / 旋转 / 种子各一行、分组线、深浅滑杆；行式与「字距与排版」卡同口径。
        // 卡名「笔迹随机」不与行标签同文（行：左右位移/上下位移/笔迹旋转/种子/笔迹深浅）。
        auto *card = addCard(HwSimPage::tr("笔迹随机"));

        perturbX_ = makePxSpin(0, 200, kDefPerturbX,
                       HwSimPage::tr("0 = 不偏移"));
        perturbY_ = makePxSpin(0, 200, kDefPerturbY,
                       HwSimPage::tr("0 = 不偏移"));
        card->addPairRow(HwSimPage::tr("左右位移"), perturbX_,
                         HwSimPage::tr("上下位移"), perturbY_, kPairGap);

        perturbTheta_ = new QDoubleSpinBox;
        // 界面单位度；上限 45°（= 0.79 rad 口径不动：旋转幅度的合理极值，字不成形）。⚠️ 存储侧
        // （引擎/预设/ini）仍是弧度，换算只在界面两端（见 paramsFromUi / 预设 view / binder）。
        // 旧用户预设/ini 里 >45° 的弧度值载入时会被夹到 45°。
        perturbTheta_->setRange(0.0, 45.0);
        perturbTheta_->setSingleStep(0.1);
        perturbTheta_->setDecimals(2);
        perturbTheta_->setValue(kDefPerturbThetaDeg);
        perturbTheta_->setToolTip(HwSimPage::tr("旋转幅度（°）"));
        ParamCard::hugSpinBare(perturbTheta_);
        stretchBare(perturbTheta_);

        // 种子（0～2000000000）：裸值撑满半栏；⚠️ 上下箭头去掉（种子填一次就不再动）。
        // ⚠️ 最小宽只能到 64：等分半栏 110 −「种子」列 31 只剩 79，10 位全宽 ~86 会顶破卡片。
        seed_ = new QSpinBox;
        seed_->setRange(0, 2000000000);
        seed_->setValue(0);
        seed_->setToolTip(HwSimPage::tr("0=每次随机"));
        seed_->setButtonSymbols(QAbstractSpinBox::NoButtons);
        ParamCard::hugSpin(seed_);
        seed_->setMinimumWidth(64);
        stretchBare(seed_);

        card->addPairRow(HwSimPage::tr("笔迹旋转"), perturbTheta_,
                         HwSimPage::tr("种子"), seed_, kPairGap);

        card->addSeparator();

        const auto jitter = card->addSlider(
            HwSimPage::tr("笔迹深浅"), 0, 100, kDefInkJitter, [this](int v) {
                if (inkJitterValue_)
                    inkJitterValue_->setText(QString::number(v) + QStringLiteral("%"));
            });
        inkJitter_ = jitter.slider;
        inkJitterValue_ = jitter.valueLabel;
        inkJitter_->setAccessibleName(HwSimPage::tr("笔迹深浅随机变化"));
        inkJitterValue_->setAccessibleName(HwSimPage::tr("笔迹深浅数值"));
        inkJitter_->setToolTip(HwSimPage::tr("墨色深浅随机幅度"));
        inkJitterValue_->setFixedWidth(
            QFontMetrics(inkJitterValue_->font()).horizontalAdvance(QStringLiteral("100%")) + 2);
        inkJitterValue_->setText(QString::number(kDefInkJitter) + QStringLiteral("%"));
    }
    {
        auto *card = addCard(HwSimPage::tr("预设与输出"));

        preset_ = new QComboBox;
        // ⚠️ 不能叫「参数预设」——那是 Tab 的标题，UIA 会先命中 Tab
        preset_->setAccessibleName(HwSimPage::tr("预设列表"));
        // 预设名很长，窄卡里必须允许压缩，否则 minimumSizeHint 撑破卡片（弹层仍按最长条目定宽，展开不裁字）。
        preset_->setMinimumWidth(60);
        card->addRow(HwSimPage::tr("选择预设"), preset_);

        // 输出格式：userData 存 png/jpg/pdf —— ParamBinder 对有 userData 的下拉按 data 存取，
        // ini 里记的是格式键，不随条目顺序漂移；默认 JPG（第 1 项，captureDefaults 抓的就是它）。
        formatCombo_ = new QComboBox;
        formatCombo_->setAccessibleName(HwSimPage::tr("输出格式"));
        formatCombo_->addItem(HwSimPage::tr("PNG 图片"), QStringLiteral("png"));
        formatCombo_->addItem(HwSimPage::tr("JPG 图片"), QStringLiteral("jpg"));
        formatCombo_->addItem(HwSimPage::tr("PDF 文档"), QStringLiteral("pdf"));
        formatCombo_->setCurrentIndex(1);
        // 窄卡必须允许压缩，否则 minimumSizeHint 撑破卡片（同 preset_ 口径：弹层按最长条目定宽，展开不裁字）
        formatCombo_->setMinimumWidth(60);
        card->addRow(HwSimPage::tr("输出格式"), formatCombo_);

        // 导出清晰度：userData 存 150/300/600（ParamBinder 口径同 formatCombo_）。「保存结果」按所选 DPI
        // 把底图与像素参数整体缩放后重渲染（笔画按目标密度重新落墨，纸张物理尺寸不变）；
        // 基准口径 kBaseDpi ≈ 508（kPxPerMm*25.4），A4 底图三档分别出 A4@150/300/600 的标准像素。
        dpiCombo_ = new QComboBox;
        dpiCombo_->setAccessibleName(HwSimPage::tr("导出清晰度"));
        dpiCombo_->setToolTip(HwSimPage::tr("越高越清晰"));
        dpiCombo_->addItem(HwSimPage::tr("150 DPI·普通"), 150);
        dpiCombo_->addItem(HwSimPage::tr("300 DPI·高清"), 300);
        dpiCombo_->addItem(HwSimPage::tr("600 DPI·印刷级"), 600);
        dpiCombo_->setCurrentIndex(1);
        // 窄卡必须允许压缩（同 formatCombo_ 口径）
        dpiCombo_->setMinimumWidth(60);
        card->addRow(HwSimPage::tr("导出清晰度"), dpiCombo_);

        auto *saveBtn = theme::glyphButton(QStringLiteral("save"), HwSimPage::tr("保存预设"));
        saveBtn->setAccessibleName(HwSimPage::tr("保存预设"));

        auto *delBtn = theme::glyphButton(QStringLiteral("remove"), HwSimPage::tr("删除预设"));
        delBtn->setAccessibleName(HwSimPage::tr("删除预设"));

        card->addEvenRow({saveBtn, delBtn}, 5);

        connect(saveBtn, &QPushButton::clicked, this, &HwSimPage::onPresetSave);
        connect(delBtn, &QPushButton::clicked, this, &HwSimPage::onPresetDelete);
    }
    binder_.bindValue("red",
                      [this] { return inkColor_.red(); },
                      [this](const QVariant &v) {
                          setInkColor(QColor(qBound(0, v.toInt(), 255), inkColor_.green(),
                                             inkColor_.blue()));
                      });
    binder_.bindValue("green",
                      [this] { return inkColor_.green(); },
                      [this](const QVariant &v) {
                          setInkColor(QColor(inkColor_.red(), qBound(0, v.toInt(), 255),
                                             inkColor_.blue()));
                      });
    binder_.bindValue("blue",
                      [this] { return inkColor_.blue(); },
                      [this](const QVariant &v) {
                          setInkColor(QColor(inkColor_.red(), inkColor_.green(),
                                             qBound(0, v.toInt(), 255)));
                      });
    binder_.bind("fontSize", fontSize_);
    binder_.bind("fontSizeSigma", fontSizeSigma_);
    binder_.bind("lineGap", lineGap_);
    binder_.bind("lineGapSigma", lineGapSigma_);
    binder_.bind("wordSpacing", wordSpacing_);
    binder_.bind("wordSpacingSigma", wordSpacingSigma_);
    // 边距四键：ini/预设存像素（18 行契约 + 老配置），界面显示毫米 —— 换算在 getter/setter 两端。
    binder_.bindValue("marginUp",
                      [this] { return qRound(marginUp_->value() * kPxPerMm); },
                      [this](const QVariant &v) { marginUp_->setValue(v.toDouble() / kPxPerMm); });
    binder_.bindValue("marginDown",
                      [this] { return qRound(marginDown_->value() * kPxPerMm); },
                      [this](const QVariant &v) { marginDown_->setValue(v.toDouble() / kPxPerMm); });
    binder_.bindValue("marginLeft",
                      [this] { return qRound(marginLeft_->value() * kPxPerMm); },
                      [this](const QVariant &v) { marginLeft_->setValue(v.toDouble() / kPxPerMm); });
    binder_.bindValue("marginRight",
                      [this] { return qRound(marginRight_->value() * kPxPerMm); },
                      [this](const QVariant &v) { marginRight_->setValue(v.toDouble() / kPxPerMm); });
    binder_.bind("paragraphIndent", paragraphIndent_);
    binder_.bind("perturbX", perturbX_);
    binder_.bind("perturbY", perturbY_);
    // ini 存弧度（老配置不动），界面显度 —— 换算在界面两端
    binder_.bindValue("perturbTheta",
                      [this] { return qDegreesToRadians(perturbTheta_->value()); },
                      [this](const QVariant &v) {
                          perturbTheta_->setValue(qRadiansToDegrees(v.toDouble()));
                      });
    binder_.bind("inkJitter", inkJitter_);
    binder_.bind("gridLayout", gridLayout_);
    // 排版方向存成 int（hwsim::TextLayout）：0 横版 / 1 竖版右起 / 2 竖版左起；⚠️ 不进 18 行预设（参考软件格式，加了就对不上）
    // 只落 ini，读预设用当前值补齐（同 gridLayout/seed/outDir）。
    binder_.bindValue("layout",
                      [this] { return int(layoutMode()); },
                      [this](const QVariant &v) { setLayoutMode(hwsim::TextLayout(v.toInt())); });
    // 纸张方向存成 int：0 竖版 / 1 横版。⚠️ 不进 18 行预设（同上：参考软件格式，加了就对不上）只落 ini，
    // 读预设时用当前值补齐（同 layout/gridLayout，见 loadPresetFile）。
    binder_.bindValue("paperOrientation",
                      [this] { return paperLandscape() ? 1 : 0; },
                      [this](const QVariant &v) { setPaperLandscape(v.toInt() != 0); });
    binder_.bind("seed", seed_);
    // 输出格式：进 defaults_，「参数重置」会回到默认 JPG；只落 ini，不进 18 行预设
    binder_.bind("outputFormat", formatCombo_);
    // 导出清晰度：进 defaults_，「参数重置」回到默认 300；只落 ini，不进 18 行预设
    binder_.bind("exportDpi", dpiCombo_);

    // 路径类：不进 defaults_，「参数重置」不动它们；出厂默认指向内置素材（用户没选过文件时用）。
    binder_.bindPath("fontPath", hwsim::hwsimAssetPath(assetRoot(), hwsim::kFontsSub, QString::fromUtf8(kDefFontFile)));
    binder_.bindPath("bgPath", hwsim::hwsimAssetPath(assetRoot(), hwsim::kBackgroundsSub, QString::fromUtf8(kDefBgFile)));
    binder_.bindPath("outDir");
}

void HwSimPage::buildActions()
{
    runBtn_ = addAction(HwSimPage::tr("生成预览"), QStringLiteral("run"),
                        HwSimPage::tr("每次结果都不一样"));

    // 「保存结果」：整行单钮，弹目录选择框，把预览结果（可能多页）按序号命名落盘，见 onSaveResults。
    saveResultBtn_ = addAction(HwSimPage::tr("保存结果"), QStringLiteral("save"),
                               HwSimPage::tr("PNG/JPG 按页出多张；PDF 合成一个文件"));

    addResetAction(HwSimPage::tr("把本模块的全部参数恢复为软件初始值。\n"
                                 "字体、纸张底图与输出目录会保留。"));

    paramTabs()->setCurrentIndex(0);   // 建页过程中当前页会跟到最后一次 addTab，必须复位到第一个分区
}

void HwSimPage::buildWorkArea()
{
    // 纵向滑动多页预览（参考 ommcmm 手写文字生成器）：所有页上下堆叠，滚轮/滚动条滑过全部页，页序号由 PageStackView 在每页上方小字画出。
    pageView_ = new PageStackView;
    auto *pane = makeCanvasPane(HwSimPage::tr("预览"), pageView_);
    pane->setZoomControlsVisible(false);
    // 与右栏操作带、底部文字区标题行统一成 40 高标题带。
    pane->setHeadHeight(theme::kTallPaneHead);
    pane->setHeadSpacing(0);
    pane->setHeadVShift(1);
    pane->setHeadPadding(12);

    hintLabel_ = new QLabel;
    hintLabel_->setObjectName(QStringLiteral("Hint"));
    hintLabel_->setTextFormat(Qt::RichText);
    hintLabel_->setWordWrap(true);
    // 与左边留出距离（对齐窗格标题行 12px 内边距口径），别贴着页面左缘
    hintLabel_->setContentsMargins(12, 0, 0, 0);
    hintLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto *left = new QWidget;
    auto *leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 0, 0);
    leftBox->setSpacing(6);
    leftBox->addWidget(pane, 1);
    leftBox->addWidget(hintLabel_);

    // 标题与左栏「预览」表头同一套样式（#PanelTitle），保证两栏标题深浅/字重一致。
    auto *title = new QLabel(HwSimPage::tr("文字内容"));
    title->setObjectName(QStringLiteral("PanelTitle"));
    // 行高钉到 40（kTallPaneHead = 底部列表 kCompactHeadHeight 同一口径），与上方预览窗格
    // 标题带齐平；行内 24 高按键自动垂直居中。
    title->setFixedHeight(theme::kTallPaneHead);

    countLabel_ = new QLabel;
    countLabel_->setObjectName(QStringLiteral("Hint"));

    auto *headRow = new QHBoxLayout;
    // 左右各留 12px：与图像超分「图片列表」标题行同口径（标题/计数/按键不贴边）
    headRow->setContentsMargins(12, 0, 12, 0);
    headRow->addWidget(title);
    headRow->addStretch(1);

    // 标题行右端三个按键（2026-11-29 风格与超分/文档漂白标题行统一：ViewModeBtn 平底
    // 图标钮 30×30、20px 图标、悬停 accentSoft——原 glyphButton 文字胶囊样式撤掉）。
    // 图标：editFill（实心笔）/ docFill（实心文件文本，新登记）/ clear（扫帚原字形）。
    // accessibleName 保持动作名（UIA/脚本按它定位）；图标钮必配 tooltip。
    const auto headBtn = [](const QString &glyph, const QString &acc, const QString &tip) {
        auto *btn = new QToolButton;
        btn->setObjectName(QStringLiteral("ViewModeBtn"));
        btn->setIcon(theme::iconDual(glyph, 20, QColor(theme::kText), QColor(theme::kTextMuted)));
        btn->setIconSize(QSize(20, 20));
        btn->setFixedSize(30, 30);
        btn->setToolTip(tip);
        btn->setAccessibleName(acc);
        btn->setCursor(Qt::PointingHandCursor);
        return btn;
    };
    sampleBtn_ = headBtn(QStringLiteral("sampleFill"), HwSimPage::tr("填入示例"),
                         HwSimPage::tr("填入示例文稿，点「生成预览」出图"));
    importBtn_ = headBtn(QStringLiteral("docFill"), HwSimPage::tr("导入 TXT / DOCX"),
                         HwSimPage::tr("导入 TXT / DOCX 文件内容"));
    clearBtn_ = headBtn(QStringLiteral("clear"), HwSimPage::tr("清空"),
                        HwSimPage::tr("清空文字内容"));
    headRow->setSpacing(4);
    headRow->addWidget(sampleBtn_, 0, Qt::AlignVCenter);
    headRow->addWidget(importBtn_, 0, Qt::AlignVCenter);
    headRow->addWidget(clearBtn_, 0, Qt::AlignVCenter);

    text_ = new QPlainTextEdit;
    // ⚠️ 右侧标题标签的文字也叫「文字内容」，若这里同名，UIA 会先命中那个不可聚焦的标签
    text_->setAccessibleName(HwSimPage::tr("文字输入框"));
    text_->setPlaceholderText(HwSimPage::tr("在这里输入或粘贴要手写的内容……\n\n"
                                             "换行 = 换一行；点右侧「生成预览」出图，每次笔迹都不同。"));
    text_->setLineWrapMode(QPlainTextEdit::WidgetWidth);

    // 字数统计挂在本区**底部**（右对齐）；右边距与标题行同口径
    auto *countRow = new QHBoxLayout;
    countRow->setContentsMargins(0, 0, 12, 0);
    countRow->addStretch(1);
    countRow->addWidget(countLabel_);

    auto *right = new QWidget;
    auto *rightBox = new QVBoxLayout(right);
    rightBox->setContentsMargins(0, 0, 0, 0);
    // 与画布窗格共用同一个间距（theme::kPaneSpacing，见 Theme.h）：表头 → 内容 的间距
    rightBox->setSpacing(theme::kPaneSpacing);
    rightBox->addLayout(headRow);
    rightBox->addWidget(text_, 1);
    rightBox->addLayout(countRow);

    // 左列竖向分栏（上预览 / 下文字）+ 右参数区，版式细节见 SidebarPage。
    buildSidebarWorkArea(left, right, QStringLiteral("workspaceV"), 280);
}
