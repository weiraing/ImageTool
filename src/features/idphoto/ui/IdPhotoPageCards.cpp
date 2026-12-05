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
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

// 预览链路：参数/裁剪框变化 → onParamChanged()（防抖 240ms）→ schedulePreview() 后台跑 algo::runIdPipeline 落图。

// 证件照页卡片/骨架装配（buildParamPages / 就绪态 / 规格·色调 / buildActions）：
// 自 IdPhotoPage.cpp 分片拆出（MosaicPageCards 同款范式）。底色预设表/常量在 IdPhotoPageKit.h；
// 对话框接线/管线/撤销/输出/打印主干仍在 IdPhotoPage.cpp，成员与接线契约不变。
#include "features/idphoto/ui/IdPhotoPageKit.h"

using namespace idphotoui;

void IdPhotoPage::buildParamPages()
{
    buildSpecPage();
    buildColorAdjustPage();
    buildActions();

    collectNeedImageWidgets();
}


// 菜单入口 ⇒ 菜单下的处理项无图时同样不可达，所以卡内的对话框入口也要一起禁。
void IdPhotoPage::collectNeedImageWidgets()
{
    needImage_.clear();
    if (oneBtn_)
        needImage_ << oneBtn_;
    if (saveBtn_)
        needImage_ << saveBtn_;
    // 其余按 objectName 收集（与门禁同一套定位口径）；这些名字是门禁的定位锚点，改名会同时打断门禁 ⇒ 保持不动。
    static const char *kNames[] = {
        "Btn_AutoCut", "Btn_ManualCut",
        "Btn_SheetPrint",
        "Btn_RotateAuto", "Btn_RotateDegree",
        "Btn_RotateCW90", "Btn_RotateCCW90",
        "Btn_SkinRegion", "Btn_Adjust", "Btn_BlackWhite",
        "Btn_BackEdit",
        "Btn_AiBack",
        "Btn_OneClickSmooth", "Btn_Rubber", "Btn_Highlight",
        "Btn_Stain", "Btn_Shoulder", "Btn_Cloth",
    };
    for (const char *n : kNames) {
        if (auto *w = findChild<QWidget *>(QString::fromLatin1(n)))
            needImage_ << w;
    }
    // 恒可用的「系统设置」类入口（不登记，仅在此备注意图）：规格设置 / 肤色参数设置
}

bool IdPhotoPage::uiReady() const
{
    if (gateReady_ >= 0)
        return gateReady_ != 0;   // 门禁强制态（见 setUiReadyForGate）
    if (curPath_.isEmpty())
        return false;
    const auto it = items_.constFind(curPath_);
    // 后台解码中（base 还是空）也算未就绪：此时点动作入口会被各处的空图守卫静默拦下（不弹框）。
    return it != items_.constEnd() && !it.value().base.isNull();
}

void IdPhotoPage::setUiReadyForGate(bool ready)
{
    gateReady_ = ready ? 1 : 0;
    syncUiEnabled();
}

void IdPhotoPage::syncUiEnabled()
{
    // 后台解码窗口内保持原态（门禁强制态除外）：换图不清灰，解码落地或失败时再按真实状态落定。
    // 离开的旧图原图缓存已释放 ⇒ 每次换图都要重新解码，先清灰再恢复会让右栏入口整片闪一下。
    // 窗口内入口仍可点，由各入口的空图守卫拦下（等同禁用）。
    if (gateReady_ < 0 && !baseLoading_.isEmpty())
        return;
    const bool ready = uiReady();
    for (QWidget *w : std::as_const(needImage_)) {
        if (w)
            w->setEnabled(ready);
    }
}

// 「参数」页首段：规格模板 / 抠图与旋转 / 背景 三卡，纵向堆叠在右栏页签里。
void IdPhotoPage::buildSpecPage()
{
    addControlTab(IdPhotoPage::tr("参数"));

    auto *cardSpec = addCard(IdPhotoPage::tr("规格模板"));
    spec_ = new QComboBox;
    ParamCard::hugContents(spec_);
    spec_->setAccessibleName(IdPhotoPage::tr("规格"));
    refillSpecCombo();
    connect(spec_, &QComboBox::currentIndexChanged, this, &IdPhotoPage::onSpecChanged);
    // 「规格设置…」是规格数据的唯一编辑入口（原软件从菜单「系统设置 → 证照规格设置」进）；不进绑定表：纯入口按钮，点了弹对话框，没有可持久化的状态。
    auto *specSetBtn = new QPushButton(IdPhotoPage::tr("规格设置"));
    specSetBtn->setAccessibleName(IdPhotoPage::tr("规格设置"));
    specSetBtn->setToolTip(IdPhotoPage::tr("增删改规格"));
    connect(specSetBtn, &QPushButton::clicked, this, &IdPhotoPage::onSizeDialog);
    {
        auto *specRow = cardSpec->addRowLayout(4);
        specRow->addWidget(new QLabel(IdPhotoPage::tr("规格")));
        specRow->addWidget(spec_);
        specRow->addStretch(1);
        specRow->addWidget(specSetBtn);
    }

    specInfo_ = new QLabel;
    specInfo_->setTextFormat(Qt::RichText);
    specInfo_->setWordWrap(true);
    specInfo_->setStyleSheet(QStringLiteral("color:%1").arg(QColor(theme::kTextSecondary).name()));
    cardSpec->addWidget(specInfo_);

    // 照片裁切：原版主菜单 PM_PhotoCut 的可见两项 ——「自动裁切」（一次性动作）与「手动裁切」
    auto *autoCutBtn = new QPushButton(IdPhotoPage::tr("自动裁切"));
    autoCutBtn->setObjectName(QStringLiteral("Btn_AutoCut"));   // 门禁（framecutgate/readygate）按它定位
    autoCutBtn->setAccessibleName(IdPhotoPage::tr("自动裁切"));
    autoCutBtn->setToolTip(IdPhotoPage::tr("自动摆框"));
    connect(autoCutBtn, &QPushButton::clicked, this, &IdPhotoPage::onAutoCrop);

    auto *manualCutBtn = new QPushButton(IdPhotoPage::tr("手动裁切"));
    manualCutBtn->setObjectName(QStringLiteral("Btn_ManualCut"));
    manualCutBtn->setAccessibleName(IdPhotoPage::tr("手动裁切"));
    manualCutBtn->setToolTip(IdPhotoPage::tr("拖框，双击完成"));
    connect(manualCutBtn, &QPushButton::clicked, this, &IdPhotoPage::onManualCut);


    auto *cardEdit = addCard(IdPhotoPage::tr("旋转"));

    auto *cardBg = addCard(IdPhotoPage::tr("背景"));
    // 渐变/图片背景在「默认背景设置」对话框里；bgKind 由 int 成员承载（binder 键不变）。

    auto *swRow = cardBg->addRowLayout(6);
    for (const BgPreset &p : kBgPresets) {
        auto *sw = new QPushButton;
        sw->setFixedSize(cardSwatchSize());
        sw->setToolTip(IdPhotoPage::tr("底色：%1").arg(bgPresetDisplayName(p)));
        sw->setAccessibleName(IdPhotoPage::tr("底色%1").arg(bgPresetDisplayName(p)));
        connect(sw, &QPushButton::clicked, this, [this, rgb = p.rgb] {
            bgColor_ = rgb;
            bgKind_ = int(algo::IdBgKind::Color);
            syncBgButtons();
            onBgChanged();
            pushUndo(IdPhotoPage::tr("底色"));
        });
        bgSwatches_ << qMakePair(p.rgb, sw);
        swRow->addWidget(sw);
    }
    swRow->addStretch(1);



    // 「默认背景设置…」（复刻 TFRM_BACKSET）：本项目无菜单壳 ⇒ 放在「背景」卡。
    auto *backSetBtn = new QPushButton(IdPhotoPage::tr("默认背景设置"));
    backSetBtn->setObjectName(QStringLiteral("Btn_BackSet"));   // 门禁（backsetgate）按它定位
    backSetBtn->setAccessibleName(IdPhotoPage::tr("默认背景设置"));
    backSetBtn->setToolTip(IdPhotoPage::tr("选底色/背景图"));
    connect(backSetBtn, &QPushButton::clicked, this, &IdPhotoPage::onBackSetDialog);

    // 「智能背景替换…」（复刻 TFRM_BACK）：它自己抠图（魔术擦涂粘合区 → 处理 → 挑背景），不沿用页面抠图参数；
    auto *backEditBtn = new QPushButton(IdPhotoPage::tr("智能背景替换"));
    backEditBtn->setObjectName(QStringLiteral("Btn_BackEdit"));   // 门禁（backeditgate）按它定位
    backEditBtn->setAccessibleName(IdPhotoPage::tr("智能背景替换"));
    backEditBtn->setToolTip(IdPhotoPage::tr("涂满后挑背景"));
    connect(backEditBtn, &QPushButton::clicked, this, &IdPhotoPage::onBackEditDialog);
    // 「AI复杂背景」（复刻原版 PM_Back → Item_ComBack）：点击即处理（原版无对话框/无进度窗），AI 抠图+所选底色再点关闭；原版破坏性处理一次，本项目落成管线状态（预览即成品口径）。
    aiBackBtn_ = new QPushButton(IdPhotoPage::tr("AI复杂背景"));
    aiBackBtn_->setObjectName(QStringLiteral("Btn_AiBack"));   // 门禁（combackgate）按它定位
    aiBackBtn_->setAccessibleName(IdPhotoPage::tr("AI复杂背景"));
    aiBackBtn_->setCheckable(true);
    aiBackBtn_->setToolTip(IdPhotoPage::tr("AI 抠图换底"));
    connect(aiBackBtn_, &QPushButton::clicked, this, &IdPhotoPage::onAiBack);
    cardBg->addEvenRow({aiBackBtn_, backEditBtn, backSetBtn});

    auto *rotAuto = new QPushButton(IdPhotoPage::tr("自动倾斜矫正"));
    rotAuto->setObjectName(QStringLiteral("Btn_RotateAuto"));
    rotAuto->setAccessibleName(IdPhotoPage::tr("自动倾斜矫正"));
    rotAuto->setToolTip(IdPhotoPage::tr("自动转正"));
    connect(rotAuto, &QPushButton::clicked, this, &IdPhotoPage::onRotateAuto);
    cardEdit->addEvenRow({rotAuto});

    // ⚠️ 「行内按钮 ≤2 汉字」是操作区 156 单列的口径；卡内宽 ~380 ⇒ 每钮 ~150px，4 汉字放得下。
    {
        auto *cutRow = cardEdit->addRowLayout(4);
        for (auto *b : {autoCutBtn, manualCutBtn})
            b->setSizePolicy(QSizePolicy::Ignored, b->sizePolicy().verticalPolicy());
        cutRow->addWidget(autoCutBtn, 1);
        cutRow->addWidget(manualCutBtn, 1);
    }

    // 标题行图标钮（2026-11-28 收进一行 ActionRow、风格与超分 ViewModeBtn 统一：30×30、
    // 20px 图标、无边框悬停底；原先 iconButton 描边框与超分平底钮混排不协调）。
    // objectName/accessibleName 保持原动作名（门禁按它们定位），类型仍 QPushButton。
    auto *rotRow = new QWidget;
    rotRow->setObjectName(QStringLiteral("ActionRow"));
    auto *rotBox = new QHBoxLayout(rotRow);
    rotBox->setContentsMargins(0, 0, 0, 0);
    rotBox->setSpacing(4);
    const auto makeRotBtn = [&rotBox](const QString &glyph, const QString &objName,
                                      const QString &acc, const QString &tip) {
        auto *b = new QPushButton;
        b->setObjectName(objName);
        b->setProperty("viewBtn", true);
        b->setIcon(theme::icon(glyph, 20, QColor(theme::kText)));
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(30, 30);
        b->setToolTip(tip);
        b->setAccessibleName(acc);
        b->setCursor(Qt::PointingHandCursor);
        rotBox->addWidget(b, 0, Qt::AlignVCenter);
        return b;
    };
    rotDegreeBtn_ = makeRotBtn(QStringLiteral("rotateFree"), QStringLiteral("Btn_RotateDegree"),
                               IdPhotoPage::tr("任意角度"),
                               ui::tipNamed(IdPhotoPage::tr("任意角度"),
                                            IdPhotoPage::tr("拖拽调角，Shift 15° 吸附")));
    rotDegreeBtn_->setCheckable(true);
    connect(rotDegreeBtn_, &QPushButton::clicked, this, &IdPhotoPage::onRotateDegree);

    auto *rotCw = makeRotBtn(QStringLiteral("rotateR"), QStringLiteral("Btn_RotateCW90"),
                             IdPhotoPage::tr("顺时针90度"),
                             ui::tipNamed(IdPhotoPage::tr("顺时针90度"), IdPhotoPage::tr("旋转后宽高互换")));
    connect(rotCw, &QPushButton::clicked, this, &IdPhotoPage::onRotateCW90);

    auto *rotCcw = makeRotBtn(QStringLiteral("rotateL"), QStringLiteral("Btn_RotateCCW90"),
                              IdPhotoPage::tr("逆时针90度"),
                              ui::tipNamed(IdPhotoPage::tr("逆时针90度"), IdPhotoPage::tr("旋转后宽高互换")));
    connect(rotCcw, &QPushButton::clicked, this, &IdPhotoPage::onRotateCCW90);

    // 撤销/重做接在旋转三钮后面（变换工具在左、撤销/恢复收尾，与图像编辑页迷你工具条
    // 同口径）；契约名/快捷键与原文字钮版一致（undogate 不受扰）。
    addUndoHeadActions(rotBox);
    srcPane_->addHeadWidget(rotRow);
}

// 「参数」页后段：色彩优化 / 皮肤处理（含形体）两卡，纵向堆叠；⚠️ 锐化上限 200 与「图像增强」TB_Sharp 对齐（同一份数据，收窄会夹掉对话框设的值）。
void IdPhotoPage::buildColorAdjustPage()
{
    // 键名与出厂默认不变 ⇒ paramgate 基线零变化。
    auto *cardTone = addCard(IdPhotoPage::tr("色彩优化"));

    autoWb_ = new QCheckBox(IdPhotoPage::tr("自动色彩修正"));
    autoWb_->setObjectName(QStringLiteral("Chk_AutoColor"));
    autoWb_->setAccessibleName(IdPhotoPage::tr("自动色彩修正"));
    autoWb_->setToolTip(IdPhotoPage::tr("自动校正偏色"));
    connect(autoWb_, &QCheckBox::toggled, this, &IdPhotoPage::onParamChanged);

    //    `PM_Color` 色彩优化菜单的第二项。⚠️ 文字/提示/无障碍名逐字不变（skingate 冻着）。
    auto *skinRegionBtn = new QPushButton(IdPhotoPage::tr("基于肤色修正"));
    skinRegionBtn->setObjectName(QStringLiteral("Btn_SkinRegion"));   // 门禁（skingate）按它定位
    skinRegionBtn->setAccessibleName(IdPhotoPage::tr("基于肤色修正"));
    skinRegionBtn->setToolTip(IdPhotoPage::tr("圈脸校正肤色"));
    connect(skinRegionBtn, &QPushButton::clicked, this, &IdPhotoPage::onSkinRegionDialog);

    auto *adjustBtn = new QPushButton(IdPhotoPage::tr("图像增强"));
    adjustBtn->setObjectName(QStringLiteral("Btn_Adjust"));   // 门禁（adjustgate）按它定位入口
    adjustBtn->setAccessibleName(IdPhotoPage::tr("图像增强"));
    connect(adjustBtn, &QPushButton::clicked, this, &IdPhotoPage::onAdjustDialog);

    auto *bwBtn = new QPushButton(IdPhotoPage::tr("转黑白照片"));
    bwBtn->setObjectName(QStringLiteral("Btn_BlackWhite"));   // 门禁（bwgate）按它定位
    bwBtn->setAccessibleName(IdPhotoPage::tr("转黑白照片"));
    bwBtn->setToolTip(IdPhotoPage::tr("可撤销恢复"));
    connect(bwBtn, &QPushButton::clicked, this, &IdPhotoPage::onBlackWhite);
    cardTone->addEvenRow({autoWb_});
    cardTone->addEvenRow({adjustBtn, bwBtn});

    auto *skinColorBtn = new QPushButton(IdPhotoPage::tr("肤色参数设置"));
    skinColorBtn->setObjectName(QStringLiteral("Btn_SkinColor"));     // 门禁（skingate）按它定位（objectName 不随显示名改）
    skinColorBtn->setAccessibleName(IdPhotoPage::tr("肤色参数设置"));
    skinColorBtn->setToolTip(IdPhotoPage::tr("可从标准照取样"));
    connect(skinColorBtn, &QPushButton::clicked, this, &IdPhotoPage::onSkinColorDialog);
    cardTone->addEvenRow({skinRegionBtn, skinColorBtn});

    //「一键磨皮」「精细橡皮擦…」= 原 PM_Other 前两项。门禁按 objectName 定位。
    auto *cardSkin = addCard(IdPhotoPage::tr("皮肤处理"));


    auto *smoothBtn = new QPushButton(IdPhotoPage::tr("一键磨皮"));
    smoothBtn->setObjectName(QStringLiteral("Btn_OneClickSmooth"));
    smoothBtn->setAccessibleName(IdPhotoPage::tr("一键磨皮"));
    smoothBtn->setToolTip(IdPhotoPage::tr("磨皮调到 50"));
    connect(smoothBtn, &QPushButton::clicked, this, &IdPhotoPage::onOneClickSmooth);
    auto *rubberBtn = new QPushButton(IdPhotoPage::tr("精细橡皮擦"));
    rubberBtn->setObjectName(QStringLiteral("Btn_Rubber"));
    rubberBtn->setAccessibleName(IdPhotoPage::tr("精细橡皮擦"));
    rubberBtn->setToolTip(IdPhotoPage::tr("可撤销/恢复/重载"));
    connect(rubberBtn, &QPushButton::clicked, this, &IdPhotoPage::onRubberDialog);
    cardSkin->addEvenRow({smoothBtn, rubberBtn});

    // 去高光/去斑点同为皮肤类操作（原 PM_Other 两项），皮肤类全在一张卡；破坏性编辑对话框入口，门禁按 objectName 定位。
    auto *hlBtn = new QPushButton(IdPhotoPage::tr("去除皮肤高光"));
    hlBtn->setObjectName(QStringLiteral("Btn_Highlight"));
    hlBtn->setAccessibleName(IdPhotoPage::tr("去除皮肤高光"));
    hlBtn->setToolTip(IdPhotoPage::tr("只压肤色区高光"));
    connect(hlBtn, &QPushButton::clicked, this, &IdPhotoPage::onHighlightDialog);
    auto *stainBtn = new QPushButton(IdPhotoPage::tr("去除皮肤斑点"));
    stainBtn->setObjectName(QStringLiteral("Btn_Stain"));
    stainBtn->setAccessibleName(IdPhotoPage::tr("去除皮肤斑点"));
    stainBtn->setToolTip(IdPhotoPage::tr("滚轮调大小"));
    connect(stainBtn, &QPushButton::clicked, this, &IdPhotoPage::onStainDialog);
    cardSkin->addEvenRow({hlBtn, stainBtn});

    // 破坏性编辑入口（复刻 TFRM_SHOULDER / TFRM_CLOTH），门禁按 objectName 定位。
    auto *shoulderBtn = new QPushButton(IdPhotoPage::tr("调整肩膀高低"));
    shoulderBtn->setObjectName(QStringLiteral("Btn_Shoulder"));   // 门禁（shouldergate）按它定位
    shoulderBtn->setAccessibleName(IdPhotoPage::tr("调整肩膀高低"));
    shoulderBtn->setToolTip(IdPhotoPage::tr("摆牌拉平肩膀"));
    connect(shoulderBtn, &QPushButton::clicked, this, &IdPhotoPage::onShoulderDialog);
    auto *clothBtn = new QPushButton(IdPhotoPage::tr("证照服装替换"));
    clothBtn->setObjectName(QStringLiteral("Btn_Cloth"));   // 门禁（clothgate）按它定位
    clothBtn->setAccessibleName(IdPhotoPage::tr("证照服装替换"));
    clothBtn->setToolTip(IdPhotoPage::tr("画横线自动换装"));
    connect(clothBtn, &QPushButton::clicked, this, &IdPhotoPage::onClothDialog);
    cardSkin->addEvenRow({shoulderBtn, clothBtn});

    refreshCustomPapers();
}

void IdPhotoPage::buildActions()
{
    oneBtn_ = addAction(IdPhotoPage::tr("一键完成"), QStringLiteral("run"),
                        IdPhotoPage::tr("智能裁剪 + 调色 + 换底，按规格一步到位"));
    connect(oneBtn_, &QPushButton::clicked, this, &IdPhotoPage::onOneClick);
    // ⚠️ 行内每钮 ≈67 逻辑像素 ⇒ 文字最多 2 个汉字：可见文字缩 2 字，setAccessibleName() 保住原名（无障碍契约不变）。
    saveBtn_ = addAction(IdPhotoPage::tr("保存"), QStringLiteral("save"),
                         IdPhotoPage::tr("成品另存为图片（JPG / PNG）"));
    saveBtn_->setAccessibleName(IdPhotoPage::tr("保存成品"));
    connect(saveBtn_, &QPushButton::clicked, this, &IdPhotoPage::onSave);
    auto *sheetBtn = addAction(IdPhotoPage::tr("打印"), QStringLiteral("print"),
                               IdPhotoPage::tr("排版预览、打印与保存整版图"));
    sheetBtn->setAccessibleName(IdPhotoPage::tr("排版打印"));
    sheetBtn->setObjectName(QStringLiteral("Btn_SheetPrint"));
    connect(sheetBtn, &QPushButton::clicked, this, &IdPhotoPage::onSheetDialog);
    // 右栏操作带三键等宽横排（SidebarPage 统一口径）。
    addResetAction(IdPhotoPage::tr("全部参数恢复为软件初始值（背景图路径会保留）"));
}
