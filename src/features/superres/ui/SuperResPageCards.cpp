#include "features/superres/ui/SuperResPage.h"

#include "ui/widgets/CompareCanvas.h"
#include "ui/widgets/RunOverlay.h"

#include "core/io/ImageIO.h"
#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ParamCard.h"
#include "ui/ImageCanvas.h"
#include "ui/widgets/ColorPickerDialog.h"
#include "ui/SwatchStyle.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QComboBox>
#include <QCursor>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QSettings>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPainter>
#include <QPalette>
#include <QApplication>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QToolButton>
#include <QVBoxLayout>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

using namespace superres;

#include "features/superres/ui/SuperResPageKit.h"

// 超分页卡片/骨架装配（buildParamPages / buildActions / buildWorkArea）：自 SuperResPage.cpp
// 分片拆出（MosaicPageCards 同款范式）。行装配帮手 makeParamRow 只服务本片，随片入驻匿名 ns；
// 接线/模式切换/设备探测/运行主干仍在 SuperResPage.cpp / SuperResPageDevice.cpp。
namespace {


QWidget *makeParamRow(ParamCard *card, const QString &name, QWidget *widget)
{
    auto *holder = new QWidget;
    // ⚠️ 裸 QWidget 会命中全局 QWidget{background}，在白卡片上刷出灰横带；
    //    行容器一律标 ActionRow（样式表刷成透明底）。ParamCard::addRow() 无中间容器，没这问题。
    holder->setObjectName(QStringLiteral("ActionRow"));
    auto *row = new QHBoxLayout(holder);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    auto *label = new QLabel(name);
    row->addWidget(label);
    if (ParamCard::canGrowHorizontally(widget)) {
        row->addWidget(widget, 1);
    } else {
        row->addWidget(widget);
        row->addStretch(1);
    }
    card->addWidget(holder);
    return holder;
}

} // namespace

void SuperResPage::buildParamPages()
{
    // 右栏参数页签：「处理设置」是第一页，后续参数组继续 addControlTab 并列切换。
    QVBoxLayout *pageBox = addControlTab(SuperResPage::tr("处理设置"));

    {
        auto *card = addCard(SuperResPage::tr("模式与模型"));

        // 模式四枚大按钮沿用「编辑方法」口径：图标上文字下、勾选态强调色底。
        // 名称压到 2~4 字才装得进 300 参数区；原下拉全称保留在 tooltip。
        const auto makeModeBtn = [this](const QString &glyph, const QString &text,
                                        const QString &tip, const QString &key) {
            auto *b = new QToolButton;
            b->setObjectName(QStringLiteral("EditMethodBtn"));
            b->setText(text);
            b->setIcon(theme::icon(glyph, 28, QColor(theme::kText)));
            b->setIconSize(QSize(28, 28));
            b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            b->setCheckable(true);
            b->setToolTip(tip);
            b->setAccessibleName(text);
            b->setProperty("modeKey", key);
            return b;
        };
        auto *upscaleModeBtn = makeModeBtn(QStringLiteral("modeUpscale"),
                                           SuperResPage::tr("超分放大"),
                                           QString(),
                                           QStringLiteral("upscale"));
        auto *mattingModeBtn = makeModeBtn(QStringLiteral("modeMatting"),
                                           SuperResPage::tr("抠图"),
                                           QString(),
                                           QStringLiteral("matting"));
        auto *faceModeBtn = makeModeBtn(QStringLiteral("modeFace"),
                                        SuperResPage::tr("人像增强"),
                                        QString(),
                                        QStringLiteral("face"));
        auto *colorModeBtn = makeModeBtn(QStringLiteral("modeColorize"),
                                         SuperResPage::tr("上色"),
                                         QString(),
                                         QStringLiteral("color"));
        modeGroup_ = new QButtonGroup(this);
        modeGroup_->setExclusive(true);
        modeGroup_->addButton(upscaleModeBtn);
        modeGroup_->addButton(mattingModeBtn);
        modeGroup_->addButton(faceModeBtn);
        modeGroup_->addButton(colorModeBtn);
        upscaleModeBtn->setChecked(true);
        QList<QWidget *> modeButtons;
        modeButtons << upscaleModeBtn << mattingModeBtn << faceModeBtn << colorModeBtn;
        card->addEvenRow(modeButtons, 4);

        model_ = new QComboBox;
        const auto models = upscaleModels();
        for (const ModelSpec &m : models) {
            model_->addItem(modelLabel(QLatin1String(m.key)), QLatin1String(m.key));
            if (m.fixedInput > 0)
                model_->setItemData(model_->count() - 1,
                                    SuperResPage::tr("固定 %1² 输入、仅 fp32：切片/重叠对它无效，"
                                                     "速度比 Real-ESRGAN 慢，细节更强")
                                        .arg(m.fixedInput),
                                    Qt::ToolTipRole);
        }
        upscaleModelRow_ = makeParamRow(card, SuperResPage::tr("超分模型"), model_);

        x16_ = new QCheckBox(SuperResPage::tr("二次放大至 16x"));
        x16_->setToolTip(SuperResPage::tr("两次 4x，较慢"));
        x16Row_ = makeParamRow(card, QString(), x16_);

        bgUpscale_ = new QCheckBox(SuperResPage::tr("背景同步 2x 超分"));
        bgUpscaleRow_ = makeParamRow(card, QString(), bgUpscale_);

        mattingModel_ = new QComboBox;
        repopulateMattingCombo();   // 初次填充（此时 engineDir_ 未定位，只填静态常驻档）
        mattingModel_->installEventFilter(this);   // 每次弹出前重扫本地模型目录
        mattingModelRow_ = makeParamRow(card, SuperResPage::tr("抠图模型"), mattingModel_);

        // 边缘两档互斥单选：可见文字即完整名；软边缘的无障碍名带括注说明（自动化按它定位），tooltip 写各自口径。
        edgeBin_ = new QRadioButton(SuperResPage::tr("二值边缘"));
        edgeBin_->setAccessibleName(SuperResPage::tr("二值边缘"));
        edgeBin_->setToolTip(SuperResPage::tr("二值边缘：alpha 仅 0/255"));
        edgeSoft_ = new QRadioButton(SuperResPage::tr("软边缘"));
        edgeSoft_->setAccessibleName(SuperResPage::tr("软边缘（保留发丝）"));
        edgeSoft_->setToolTip(SuperResPage::tr("软边缘：保留半透明发丝"));
        edgeModeGroup_ = new QButtonGroup(this);
        edgeModeGroup_->setExclusive(true);
        edgeModeGroup_->addButton(edgeBin_, 0);
        edgeModeGroup_->addButton(edgeSoft_, 1);
        edgeBin_->setChecked(true);
        auto *edgeHolder = new QWidget;
        edgeHolder->setObjectName(QStringLiteral("ActionRow"));
        auto *edgeLayout = new QHBoxLayout(edgeHolder);
        edgeLayout->setContentsMargins(0, 0, 0, 0);
        edgeLayout->setSpacing(8);
        edgeLayout->addWidget(edgeBin_);
        edgeLayout->addWidget(edgeSoft_);
        edgeLayout->addStretch(1);
        edgeModeRow_ = makeParamRow(card, SuperResPage::tr("边缘"), edgeHolder);

        // 背景紧随边缘：浅/深棋盘格都是透明底，纯色预设垫 alpha 下并在保存时合成。
        // 对比态与编辑态共用同一份选择（不再只在进入编辑后才有意义）。
        {
            bgRow_ = new QWidget;
            bgRow_->setObjectName(QStringLiteral("ActionRow"));
            auto *bgBox = new QHBoxLayout(bgRow_);
            bgBox->setContentsMargins(0, 0, 0, 0);
            bgBox->setSpacing(6);
            const auto checkerIcon = [](bool dark) {
                QPixmap pm(20, 16);   // 选中态 2px 边框内只有 22×18，图标再大就盖住底边
                pm.fill(QColor(dark ? theme::kCheckerDeepLight : theme::kCheckerLight));
                QPainter t(&pm);
                t.fillRect(10, 0, 10, 8,
                           QColor(dark ? theme::kCheckerDeepDark : theme::kCheckerDark));
                t.fillRect(0, 8, 10, 8,
                           QColor(dark ? theme::kCheckerDeepDark : theme::kCheckerDark));
                t.end();
                return QIcon(pm);
            };
            const auto makeSwatch = [this, &bgBox, &checkerIcon](int idx) {
                auto *sw = new QPushButton;
                sw->setFixedSize(26, 24);   // 2px 选中描边在 22px 高时底边渲染缺失，留 2px 余量
                sw->setCheckable(true);
                sw->setFocusPolicy(Qt::NoFocus);
                sw->setCursor(Qt::PointingHandCursor);
                if (idx < superresBackdrop::kCheckerCount) {
                    const bool dark = idx == 1;
                    sw->setIcon(checkerIcon(dark));
                    sw->setIconSize(QSize(20, 16));
                    sw->setStyleSheet(
                        QStringLiteral("QPushButton{background:%1;border:1px solid %2;"
                                       "border-radius:4px;}")
                            .arg(QColor(dark ? theme::kCheckerDeepLight
                                             : theme::kCheckerLight).name(),
                                 QColor(theme::kBorderStrong).name()));
                    sw->setToolTip(dark ? SuperResPage::tr("深色透明棋盘格（无背景）")
                                        : SuperResPage::tr("浅色透明棋盘格（无背景）"));
                    sw->setAccessibleName(dark ? SuperResPage::tr("抠图背景 深色棋盘格")
                                               : SuperResPage::tr("抠图背景 浅色棋盘格"));
                } else if (idx == superresBackdrop::kCustomIndex) {
                    sw->setStyleSheet(cardSwatchStyle(QRgb(0), false, false));
                    sw->setToolTip(SuperResPage::tr("自定义背景色…"));
                    sw->setAccessibleName(SuperResPage::tr("抠图背景 自定义"));
                } else {
                    const auto &p = superresBackdrop::kPresets[idx - superresBackdrop::kCheckerCount];
                    sw->setStyleSheet(cardSwatchStyle(p.rgb, true, false));
                    sw->setToolTip(SuperResPage::tr("背景色：%1")
                                       .arg(QColor(p.rgb).name().toUpper()));
                    sw->setAccessibleName(SuperResPage::tr("抠图背景 %1")
                                              .arg(SuperResPage::tr(p.name)));
                }
                connect(sw, &QPushButton::clicked, this, [this, idx] { onBgClicked(idx); });
                bgBox->addWidget(sw);
                bgSwatches_.append(sw);
            };
            for (int i = 0; i < superresBackdrop::kSwatchCount; ++i)
                makeSwatch(i);
            bgBox->addStretch(1);
            bgLabel_ = new QLabel(SuperResPage::tr("背景"));
            ParamCard::hugLabel(bgLabel_);
            auto *bgLayout = card->addRowLayout(4);
            bgLayout->addWidget(bgLabel_);
            if (ParamCard::canGrowHorizontally(bgRow_)) {
                bgLayout->addWidget(bgRow_, 1);
            } else {
                bgLayout->addWidget(bgRow_);
                bgLayout->addStretch(1);
            }
            syncBgSwatches();
        }

        colorModel_ = new QComboBox;
        repopulateColorizeCombo();   // 初次填充（此时 engineDir_ 未定位，只填静态常驻档）
        colorModel_->installEventFilter(this);   // 每次弹出前重扫本地模型目录
        colorModelRow_ = makeParamRow(card, SuperResPage::tr("上色模型"), colorModel_);
    }

    {
        auto *card = addCard(SuperResPage::tr("引擎与性能"));

        // 「模型目录」= 一个全宽目录按钮（文字 = 目录名末段，tooltip = 完整路径），
        // 口径见 syncEngineButton()。
        engineDirBtn_ = theme::glyphButton(QStringLiteral("folder"),
                                        SuperResPage::tr("选择模型目录"));
        engineDirBtn_->setAccessibleName(SuperResPage::tr("模型目录"));
        card->addWidget(engineDirBtn_);

        envStatusLabel_ = new QLabel;
        envStatusLabel_->setObjectName(QStringLiteral("Hint"));
        envStatusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        card->addWidget(envStatusLabel_);

        device_ = new QComboBox;
        buildDeviceCombo();
        device_->setItemDelegate(new DeviceItemDelegate(device_));
        device_->setAccessibleName(SuperResPage::tr("推理设备"));
        card->addRow(SuperResPage::tr("推理设备"), device_);

        tile_ = new QSpinBox;
        tile_->setRange(64, 1024);
        tile_->setSingleStep(32);
        // 256 保持出厂默认：srtilebench 实测大图（2000²）上 512 与 256 耗时持平，
        // 且 x4plus 这类大模型在 512 下 DML 显存压力会顶到输出损坏甚至 GPU 掉线；
        // 512 只在小图（片数个位数）有收益。大图提速走写回并行化（run 内部）。
        tile_->setValue(256);
        tile_->setToolTip(SuperResPage::tr("切片大=快但占显存"));
        padding_ = new QSpinBox;
        padding_->setRange(0, 128);
        padding_->setValue(32);
        padding_->setToolTip(SuperResPage::tr("重叠像素，拼接无缝"));
        // 切片 / 重叠：一行两组，左右严格各占 50%。
        // ⚠️ 别自己拼 QWidget+QHBoxLayout（按 sizeHint 分宽一宽一窄、裸 QWidget 刷灰底）；addHalfRow 是 RowHalf 透明容器 + Ignored → 严格对半。
        const QPair<QHBoxLayout *, QHBoxLayout *> halves = card->addHalfRow(6);
        const auto putSpin = [](QHBoxLayout *half, const QString &name, QSpinBox *spin) {
            half->addWidget(new QLabel(name));
            half->addWidget(spin, 1);
        };
        putSpin(halves.first, SuperResPage::tr("切片"), tile_);
        putSpin(halves.second, SuperResPage::tr("重叠"), padding_);
        tileRow_ = halves.first->parentWidget();
        paddingRow_ = halves.second->parentWidget();
    }

    // 编辑卡（仅抠图模式显示，syncModeVisibility 控制显隐）：bgsub 网站同款 —— 擦除/复原画笔
    // 直接改产物 alpha，「复原」从原图取像素铺回；形状圆/方，尺寸即笔刷半径；第三档「智能笔」
    // 点一下按点中的主体整块处理（SAM 点提示分割，模型 = models/sam/）。
    // 掩膜 = 原图铺底 + 红色半透明叠加。参数不落盘（bgsub 网站也是会话态）。
    {
        auto *card = addCard(SuperResPage::tr("编辑"));
        editCard_ = card;

        // 方法两枚大按钮：图标在上文字在下，勾选态强调色底（截图同款）；E/R 快捷键切换。
        const auto shapeIcon = [](bool circle, const QColor &c) {
            QPixmap pm(18, 18);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            if (circle)
                p.drawEllipse(2, 2, 14, 14);
            else
                p.drawRect(2, 2, 14, 14);
            p.end();
            return QIcon(pm);
        };
        const auto makeMethod = [this](const QString &iconKey, const QString &text,
                                       const QString &acc) {
            auto *b = new QToolButton;
            b->setObjectName(QStringLiteral("EditMethodBtn"));
            b->setText(text);
            b->setIcon(theme::icon(iconKey, 28, QColor(theme::kText)));
            b->setIconSize(QSize(28, 28));
            b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            b->setCheckable(true);
            b->setEnabled(false);   // 有产物才可进编辑（syncEditButtons 打开）
            b->setAccessibleName(acc);
            b->setFixedWidth(76);
            return b;
        };
        eraseBtn_ = makeMethod(QStringLiteral("eraser"), SuperResPage::tr("擦除"),
                               SuperResPage::tr("擦除"));
        restoreBtn_ = makeMethod(QStringLiteral("brush"), SuperResPage::tr("复原"),
                                 SuperResPage::tr("复原"));
        auto *methodBox = new QHBoxLayout;
        methodBox->setContentsMargins(0, 0, 0, 0);
        methodBox->setSpacing(8);
        methodBox->addWidget(eraseBtn_);
        methodBox->addWidget(restoreBtn_);
        methodBox->addStretch(1);
        auto *methodWidget = new QWidget;
        methodWidget->setObjectName(QStringLiteral("ActionRow"));
        methodWidget->setLayout(methodBox);
        card->addRow(SuperResPage::tr("编辑方法"), methodWidget);

        // 形状三档与尺寸（= 笔刷半径）一行两组。圆 / 方是笔刷；智能笔点一下按点中的主体整块处理
        //（模型 = models/sam/，缺模型时置灰，见 syncEditParamsEnabled）。
        // editShape 属性存画布形状值，onEditShapeToggled 读它同步画布。
        const auto makeShape = [this](const QString &text, CompareCanvas::EditShape shape,
                                      const QIcon &icon, bool iconOnly = false) {
            auto *b = new QToolButton;
            b->setObjectName(QStringLiteral("EditShapeBtn"));
            b->setText(text);
            b->setToolButtonStyle(iconOnly ? Qt::ToolButtonIconOnly
                                           : Qt::ToolButtonTextBesideIcon);
            b->setCheckable(true);
            b->setAccessibleName(text);
            if (iconOnly)
                b->setToolTip(text);
            b->setProperty("editShape", int(shape));
            b->setIcon(icon);
            return b;
        };
        circleBtn_ = makeShape(SuperResPage::tr("圆形"), CompareCanvas::EditShape::Circle,
                               shapeIcon(true, QColor(theme::kText)), true);
        squareBtn_ = makeShape(SuperResPage::tr("方形"), CompareCanvas::EditShape::Square,
                               shapeIcon(false, QColor(theme::kText)), true);
        smartPenBtn_ = makeShape(SuperResPage::tr("智能笔"), CompareCanvas::EditShape::SmartPen,
                                 theme::icon(QStringLiteral("selSmartPen"), 18, QColor(theme::kText)));
        circleBtn_->setChecked(true);
        auto *shapeBox = new QHBoxLayout;
        shapeBox->setContentsMargins(0, 0, 0, 0);
        shapeBox->setSpacing(4);
        shapeBox->addWidget(circleBtn_);
        shapeBox->addWidget(squareBtn_);
        shapeBox->addWidget(smartPenBtn_);
        shapeBox->addStretch(1);
        auto *shapeWidget = new QWidget;
        shapeWidget->setObjectName(QStringLiteral("ActionRow"));
        shapeWidget->setLayout(shapeBox);

        brushSizeSlider_ = new QSlider(Qt::Horizontal);
        // 尺寸口径 = 屏幕像素（bgsub 网站同款 4..63），落到图像上按 zoom 换算。
        brushSizeSlider_->setRange(CompareCanvas::kEditRadiusMin, CompareCanvas::kEditRadiusMax);
        brushSizeSlider_->setValue(CompareCanvas::kEditRadiusDefault);
        brushSizeSlider_->setAccessibleName(SuperResPage::tr("笔刷尺寸"));
        brushSizeValueLabel_ = new QLabel(SuperResPage::tr("%1 px").arg(brushSizeSlider_->value()));
        brushSizeValueLabel_->setObjectName(QStringLiteral("Hint"));
        auto *sizeBox = new QHBoxLayout;
        sizeBox->setContentsMargins(0, 0, 0, 0);
        sizeBox->setSpacing(4);
        sizeBox->addWidget(brushSizeSlider_, 1);
        sizeBox->addWidget(brushSizeValueLabel_);
        auto *sizeWidget = new QWidget;
        sizeWidget->setObjectName(QStringLiteral("ActionRow"));
        sizeWidget->setLayout(sizeBox);
        card->addRow(SuperResPage::tr("形状"), shapeWidget);
        card->addRow(SuperResPage::tr("尺寸"), sizeWidget);

        maskViewCheck_ = ParamCard::makeCheck(SuperResPage::tr("掩膜"),
                                         SuperResPage::tr("看清擦除范围"));
        maskViewCheck_->setAccessibleName(SuperResPage::tr("掩膜视图"));
        // 掩膜 + 透明度同一行（bgsub 同款）：勾了掩膜才生效，滑杆 0..1、默认 0.2。
        const ParamSliderRow alphaRow = card->addSliderWith(
            maskViewCheck_, 0, 100, qRound(maskAlpha_ * 100),
            [this](int v) {
                maskAlpha_ = v / 100.0;
                if (canvas_)
                    canvas_->setEditMaskTransparency(maskAlpha_);
            },
            100.0);
        maskAlphaSlider_ = alphaRow.slider;
        maskAlphaValueLabel_ = alphaRow.valueLabel;   // 与滑杆同置灰（否则滑杆灰了数字还亮着）
        maskAlphaSlider_->setAccessibleName(SuperResPage::tr("掩膜透明度"));

        // 撤销 / 重做 / 确定三钮 2026-11-28 搬预览标题行（buildWorkArea，排在视图三钮左侧）。
    }

    // 输出卡（本页自建，不再走五页共用的 ui::OutputCard）：保存时弹对话框，默认建议路径为
    // 原图旁（outputPathFor：原名_功能.后缀，同名自动加序号），卡里只剩「质量」滑块 + 示例行。
    {
        auto *card = addCard(SuperResPage::tr("输出"));

        const auto qrow = card->addSlider(SuperResPage::tr("质量"), 10, 100, 90,
                                          [this](int) { touchParams(); });
        quality_ = qrow.slider;
        quality_->setAccessibleName(SuperResPage::tr("保存质量"));
        quality_->setToolTip(SuperResPage::tr("越高越清晰"));

        outHint_ = card->addHint(QString());
        outHint_->setWordWrap(false);
        syncOutputHint();
    }

    pageBox->addStretch(1);
}

void SuperResPage::buildActions()
{
    // 不提供「停止」：本地纯推理任务，中断价值低；取消能力留在 Engine::cancel()（tile 边界检查）。
    runBtn_ = addAction(SuperResPage::tr("开始处理"), QStringLiteral("run"),
                        SuperResPage::tr("按当前模式只处理当前选中的那张图片"));
    // 「保存结果」：引擎只出图不落盘，产物停在对比预览里，这颗钮弹对话框让用户选位置/文件名。
    saveBtn_ = addAction(SuperResPage::tr("保存结果"), QStringLiteral("save"),
                         SuperResPage::tr("弹出文件保存窗口，存下当前预览的结果\n默认建议：原名_功能.后缀"));
    saveBtn_->setEnabled(false);   // 没有产物可存；有产物后在 fileFinished 里点亮

    addResetAction(SuperResPage::tr("把除引擎目录外的全部参数恢复为软件初始值。"));
    requireImagesFor({runBtn_});
}

void SuperResPage::buildWorkArea()
{
    files_ = new ImageListPanel;
    // 批量入口整卡拆除（含左栏「范围」下拉）：本页只处理当前选中的那张，保存也只保存它。
    files_->setScopeSelectorVisible(false);
    // 底部横条口径：工具条并入标题行（按键收成小图标钮），列表高度全部让给缩略图。
    files_->setCompactToolbar(true);

    canvas_ = new CompareCanvas;
    // 预览只看结果：关掉鼠标缩放/拖拽和「适应窗口 / 1:1」按钮，图片贴合预览边缘。
    canvas_->setZoomEnabled(false);
    canvas_->setFitMargin(0);
    previewPane_ = makeCanvasPane(SuperResPage::tr("预览"), canvas_);
    previewPane_->setZoomControlsVisible(false);
    // 标题行与右栏操作带、下方图片列表标题行同高（kTallPaneHead），「标题 → 画布」间距压到 0，
    // 三处标题带齐平。
    previewPane_->setHeadHeight(theme::kTallPaneHead);
    previewPane_->setHeadSpacing(0);
    // 墨迹补偿：文字墨迹中心略高于几何中心，下移 1 落到条带正中。
    previewPane_->setHeadVShift(1);
    // 标题与视图切换钮离窗格边界 12px，别贴到角落。
    previewPane_->setHeadPadding(12);

    // 抠图编辑三钮（撤销 / 重做 / 确定）：挂在预览标题行、视图三钮左侧，空一格钮位；
    // 口径与右侧视图钮一致（ViewModeBtn QSS、30×30、20px 图标），禁用态走 iconDual 灰图
    //（单色 QIcon 在 setEnabled(false) 后 Qt 几乎不淡化，见 WorkbenchPage::addUndoHeadActions）。
    // 仅抠图模式显示（syncModeVisibility 控显隐）；「确定」= 完成编辑，提交并回对比态。
    editHeadRow_ = new QWidget;
    editHeadRow_->setObjectName(QStringLiteral("ActionRow"));   // 透明底（同 makeParamRow 口径）
    auto *editBox = new QHBoxLayout(editHeadRow_);
    editBox->setContentsMargins(0, 0, 30, 0);   // 右侧空一个钮位（30px）再接视图三钮
    editBox->setSpacing(4);
    const auto makeEditHeadBtn = [&](const QString &iconKey, const QString &acc) {
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("ViewModeBtn"));
        b->setIcon(theme::iconDual(iconKey, 20, QColor(theme::kText), QColor(theme::kTextMuted)));
        b->setIconSize(QSize(20, 20));
        b->setAccessibleName(acc);
        b->setToolTip(acc);
        b->setEnabled(false);   // 可用性跟画布编辑态/历史栈走（syncEditButtons）
        b->setFixedSize(30, 30);
        editBox->addWidget(b);
        editBox->setAlignment(b, Qt::AlignVCenter);
        return b;
    };
    undoBtn_ = makeEditHeadBtn(QStringLiteral("undoArc"), SuperResPage::tr("撤销"));
    redoBtn_ = makeEditHeadBtn(QStringLiteral("redoArc"), SuperResPage::tr("重做"));
    confirmEditBtn_ = makeEditHeadBtn(QStringLiteral("confirm"), SuperResPage::tr("确定"));
    previewPane_->addHeadWidget(editHeadRow_);

    // 透镜 / 滑块 / 分屏视图三枚图标切换钮：勾选态强调色底 + 白图标，恒一者选中；
    // 空画布下切换只改视图模式，提前选好的状态等产物出来直接生效。
    viewRow_ = new QWidget;
    viewRow_->setObjectName(QStringLiteral("ActionRow"));   // 透明底（同 makeParamRow 口径）
    auto *viewBox = new QHBoxLayout(viewRow_);
    viewBox->setContentsMargins(0, 0, 0, 0);
    viewBox->setSpacing(4);
    const auto makeViewBtn = [&](const QString &iconKey, const QString &acc) {
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("ViewModeBtn"));
        b->setIcon(theme::icon(iconKey, 20, QColor(theme::kText)));
        b->setIconSize(QSize(20, 20));
        b->setCheckable(true);
        b->setAccessibleName(acc);
        b->setToolTip(acc);
        b->setFixedSize(30, 30);
        viewBox->addWidget(b);
        return b;
    };
    lensBtn_ = makeViewBtn(QStringLiteral("lens"), SuperResPage::tr("透镜视图"));
    sliderBtn_ = makeViewBtn(QStringLiteral("slider"), SuperResPage::tr("滑块视图"));
    sideBtn_ = makeViewBtn(QStringLiteral("sideView"), SuperResPage::tr("分屏视图"));
    sliderBtn_->setChecked(true);   // 出厂 = 滑块视图（Upscayl viewType 出厂 "slider"）
    // 与标题墨迹同一条光学居中口径：视图钮在标题行内垂直居中。
    viewBox->setAlignment(lensBtn_, Qt::AlignVCenter);
    viewBox->setAlignment(sliderBtn_, Qt::AlignVCenter);
    previewPane_->addHeadWidget(viewRow_);
    connect(lensBtn_, &QAbstractButton::toggled, this, [this](bool on) {
        if (on) {
            for (QAbstractButton *other : {static_cast<QAbstractButton *>(sliderBtn_),
                                           static_cast<QAbstractButton *>(sideBtn_)}) {
                other->blockSignals(true);
                other->setChecked(false);
                other->blockSignals(false);
            }
            canvas_->setView(CompareCanvas::View::Lens);
        } else if (!sliderBtn_->isChecked() && !sideBtn_->isChecked()) {
            lensBtn_->blockSignals(true);   // 一者恒选中，不许全灭
            lensBtn_->setChecked(true);
            lensBtn_->blockSignals(false);
        }
        syncViewModeIcons();
    });
    connect(sliderBtn_, &QAbstractButton::toggled, this, [this](bool on) {
        if (on) {
            for (QAbstractButton *other : {static_cast<QAbstractButton *>(lensBtn_),
                                           static_cast<QAbstractButton *>(sideBtn_)}) {
                other->blockSignals(true);
                other->setChecked(false);
                other->blockSignals(false);
            }
            canvas_->setView(CompareCanvas::View::Slider);
        } else if (!lensBtn_->isChecked() && !sideBtn_->isChecked()) {
            sliderBtn_->blockSignals(true);
            sliderBtn_->setChecked(true);
            sliderBtn_->blockSignals(false);
        }
        syncViewModeIcons();
    });
    connect(sideBtn_, &QAbstractButton::toggled, this, [this](bool on) {
        if (on) {
            for (QAbstractButton *other : {static_cast<QAbstractButton *>(lensBtn_),
                                           static_cast<QAbstractButton *>(sliderBtn_)}) {
                other->blockSignals(true);
                other->setChecked(false);
                other->blockSignals(false);
            }
            canvas_->setView(CompareCanvas::View::Side);
        } else if (!lensBtn_->isChecked() && !sliderBtn_->isChecked()) {
            sideBtn_->blockSignals(true);
            sideBtn_->setChecked(true);
            sideBtn_->blockSignals(false);
        }
        syncViewModeIcons();
    });
    syncViewModeIcons();

    // 处理中遮罩盖在预览上（Upscayl 口径）：进度条不再摆到页头。
    runOverlay_ = new RunOverlay(canvas_);

    // 左列竖向分栏（上预览 / 下列表）+ 右参数区，版式细节见 SidebarPage。
    buildSidebarWorkArea(previewPane_, files_);
}

// 参数落盘（覆盖基类 WorkbenchPage::saveSettings）：统一入口 → config/superres.ini。
// 由基类在「停手 300ms」与「退出兜底」两个时机调用，本页不自己喊保存。
