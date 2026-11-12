// 形状拼图页的**参数表单**：9 张卡片（形状 / 尺寸 / 排布 / 背景 / 边界 / 预览 / 旋转 / 阴影 / 选项）的控件树在这里搭出来。
// ⚠️ 「自动 / 手动」按钮是**可勾选按钮**：文字随状态走（勾「自动」松「手动」）；⚠️ 每个 Tab **3 张卡**

#include "features/shape/ui/ShapePage.h"

#include "core/config/AppConfig.h"
#include "features/shape/ui/BgPhotoDropZone.h"
#include "features/shape/ui/ColorSwatchButton.h"
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

using shapecollage::Unit;
namespace limits = shapecollage::limits;

namespace {

constexpr int kBgRadioH = 24;
constexpr int kBgRowGap = 5;
constexpr int kDropSide = 60;
// 预览小样（原「预览」卡的画布，已并入背景卡右栏下部）：原版那块**小画布**基准 134×109，
// 绘制端（ShapePreviewPainter）把内容按基准比例缩放居中到控件里 ⇒ 控件可自由缩放不改绘制。
// 2026-11-07 压到 74×60：右栏「颜色行 + 尺寸行 + 小样」恰与左栏三行等高（118），小样不再撑高整卡。
constexpr int kPreviewW = 74;    // = 60 × 134/109，保持基准宽高比，画布正好铺满控件不留边
constexpr int kPreviewH = 60;
// 卡内容高 = max(左栏三行 118, 右栏「颜色行 + 尺寸行 + 预览小样」118)。
static_assert(kBgRadioH + kBgRowGap + kBgRadioH + kBgRowGap + kDropSide == 118,
              "背景卡左栏内容高变了 —— 回头核对卡片高度与相邻卡的等高关系");
static_assert(kBgRadioH + kBgRowGap + kBgRadioH + kBgRowGap + kPreviewH == 118,
              "背景卡右栏内容高变了 —— 应与左栏等高（小样不许再撑高整卡）");

QComboBox *makeUnitCombo()
{
    auto *combo = new QComboBox;
    combo->addItem(ShapePage::tr("像素"), int(Unit::Px));
    combo->addItem(ShapePage::tr("厘米"), int(Unit::Cm));
    combo->addItem(ShapePage::tr("英寸"), int(Unit::Inch));
    combo->addItem(ShapePage::tr("毫米"), int(Unit::Mm));

    // 尽量小（2026-11-07 用户要求）：QSS 基础规则（padding 0 5px + drop-down 16px）把两字
    // 单位下拉撑到 ~56px；控件级样式表收成 padding 0 2px + drop-down 12px（down-arrow 的
    // 图仍由全局规则给，控件级只覆盖宽度）→ 实宽 ~44px。
    // ⚠️ 弹层宽度也要跟控件对齐：hugContents 给弹层的 +36 余量会让弹层比控件宽出一截，
    //    四个选项全是两字根本用不上 —— 改成弹层最小宽 = 控件宽。
    combo->ensurePolished();   // 主题字体要在量文字前生效
    const int textW = QFontMetrics(combo->font()).horizontalAdvance(ShapePage::tr("毫米"));
    const int w = textW + 2 /*左边距*/ + 2 /*右边距*/ + 12 /*drop-down*/ + 2 /*左右边框*/ + 2 /*余量*/;
    combo->setStyleSheet(QStringLiteral("QComboBox { padding: 0px 2px; }"
                                        "QComboBox::drop-down { width: 12px; }"));
    combo->setFixedWidth(w);
    if (QAbstractItemView *v = combo->view())
        v->setMinimumWidth(w);
    return combo;
}

// 「自动 / 手动」模式按钮：勾选态 = 该项是自动的那一个（外观与马赛克「网格」开关同款）。
// ⚠️ 文字随状态切换（勾选 = 「自动」），与参考软件一致 —— 一眼能看出当前是哪种模式。
QPushButton *makeAutoButton(const QString &tip)
{
    auto *btn = new QPushButton(ShapePage::tr("自动"));
    btn->setProperty("compact", true);
    btn->setProperty("toggle", true);
    btn->setCheckable(true);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(tip);
    // 46 = 「自动/手动」两字 ~26 + QSS compact 左右 padding 14 + 边框 2，再加 4px 余量。
    // 原 58 有 16px 冗余 —— 1100 最小窗宽下「拼贴尺寸」一行挤不下，从这里回收（2026-11-07）。
    btn->setFixedWidth(46);
    return btn;
}

// 「颜色：」右边的纯色色块。原版是 40×23 的**宽矩形**色板；现**尺寸与观感全部对齐
ColorSwatchButton *makeColorButton(const QString &tip)
{
    auto *btn = new ColorSwatchButton;
    btn->setToolTip(tip);
    return btn;
}

QRadioButton *makeRadio(const QString &text, const QString &tip)
{
    auto *r = new QRadioButton(text);
    r->setToolTip(tip);
    return r;
}

} // namespace


ParamCard *ShapePage::buildShapeCard()
{
    auto *card = params()->addCard(ShapePage::tr("形状"));

    shapeGroup_ = new QButtonGroup(this);
    shapeRect_ = makeRadio(ShapePage::tr("长方形"), ShapePage::tr("整幅铺满，照片有机地散开"));
    shapeGrid_ = makeRadio(ShapePage::tr("格"), ShapePage::tr("整幅铺满，但照片严格落在规整的网格上"));
    shapeHeart_ = makeRadio(ShapePage::tr("心形"), ShapePage::tr("照片铺成一个心形"));
    shapeCircle_ = makeRadio(ShapePage::tr("圆形"), ShapePage::tr("照片铺成一个圆"));
    shapeText_ = makeRadio(ShapePage::tr("文字"), ShapePage::tr("把一段文字渲染成形状，照片铺在笔画上"));
    shapeMore_ = makeRadio(ShapePage::tr("更多"),
                           ShapePage::tr("自己画 / 挑预设 / 装黑白图当形状"));
    const QList<QRadioButton *> shapes{shapeRect_, shapeGrid_, shapeHeart_, shapeCircle_,
                                       shapeText_, shapeMore_};
    for (int i = 0; i < shapes.size(); ++i)
        shapeGroup_->addButton(shapes[i], i);
    shapeRect_->setChecked(true);

    // 形状组按参考软件排成 **2 列**：左列 4 个几何形状，右列「文字」与「更多」（带预览缩略图）。
    // ⚠️ 别改回单列 —— 参考软件就是这么排的，且「更多」旁的缩略图在窄列里也得有位置放。
    {
        auto *left = new QVBoxLayout;
        left->setSpacing(4);
        left->addWidget(shapeRect_);
        left->addWidget(shapeGrid_);
        left->addWidget(shapeHeart_);
        left->addWidget(shapeCircle_);
        left->addStretch(1);

        shapeTextEdit_ = new QLineEdit(QStringLiteral("K"));
        shapeTextEdit_->setAccessibleName(ShapePage::tr("形状文字"));
        shapeTextEdit_->setToolTip(ShapePage::tr("要铺成形状的文字"));
        shapeTextEdit_->setMinimumWidth(48);
        // 文字右侧的「...」按钮 —— 原版这里就是一颗省略号按钮（accName 实测 '...'，52x24），
        textDialogBtn_ = new QPushButton(QStringLiteral("..."));
        textDialogBtn_->setProperty("compact", true);
        textDialogBtn_->setFixedSize(34, 24);
        textDialogBtn_->setCursor(Qt::PointingHandCursor);
        textDialogBtn_->setToolTip(ShapePage::tr("字体/竖排/间距等选项"));
        textDialogBtn_->setAccessibleName(ShapePage::tr("形状字体"));

        // 「更多」旁的方框：原版是一块 60x60 物理方框，没定制过时**就是**两行灰字「订制 / 形状」
        // ⚠️ 无障碍名固定「订制形状」：测试契约 + 与原版文字一致，别跟着文字/图标改。
        customShapePreview_ = new QPushButton;
        customShapePreview_->setObjectName("ShapeCustomPreview");
        customShapePreview_->setProperty("compact", true);
        customShapePreview_->setFixedSize(40, 40);
        customShapePreview_->setIconSize(QSize(34, 34));
        customShapePreview_->setCursor(Qt::PointingHandCursor);
        customShapePreview_->setToolTip(ShapePage::tr("打开「订制拼贴形状」，此框即当前形状"));
        customShapePreview_->setAccessibleName(ShapePage::tr("订制形状"));

        auto *right = new QVBoxLayout;
        right->setSpacing(4);
        {
            auto *r1 = new QHBoxLayout;
            r1->setSpacing(6);
            r1->addWidget(shapeText_);
            r1->addWidget(shapeTextEdit_, 1);
            r1->addWidget(textDialogBtn_);
            right->addLayout(r1);
        }
        {
            auto *r2 = new QHBoxLayout;
            r2->setSpacing(6);
            r2->addWidget(shapeMore_);
            r2->addWidget(customShapePreview_);
            r2->addStretch(1);
            right->addLayout(r2);
        }
        right->addStretch(1);

        auto *row = card->addRowLayout(6);
        row->addLayout(left);
        row->addSpacing(14);
        row->addLayout(right, 1);
    }
    // ⚠️ 卡片上**没有**「字距 / 竖排」这一行 —— 原版把这些全放进「...」弹出的对话框里；
    //    加回来会让本卡比同分区其它卡高，多出的高度全变成别的卡的空档。
    refreshCustomPreview();
    return card;
}

// 「尺寸」与「排布」两卡合并（2026-11-07 用户要求）：四行 = 拼贴尺寸 / 照片尺寸 / 图片数目 / 图片间距。
// 前两行与后两行本是同一组「恒有一个自动」的参数（kAutoTip 同源），合卡才顺理成章。
ParamCard *ShapePage::buildSizeArrangeCard()
{
    auto *card = params()->addCard(ShapePage::tr("尺寸与排布"));

    const QString kAutoTip = ShapePage::tr("点一下把这项切成自动，自动项由其余算出");

    // 行 1：拼贴尺寸（名称 + 模式按钮 + 宽 × 高 + 单位，**挤一行**）。
    // ⚠️ 数字框用无箭头版 hugSpinBare、模式按钮收窄到 46、**不摆「宽」「高」独立标签**：
    //    1100 最小窗宽下卡片内容区只有 ~285，带标签的行最少 ~308 —— 怎么挤都裁字。
    //    去掉标签后 ~278 才放得下；「1280 × 800」本身即宽 × 高通用读法，语义无损
    //    （控件的 accessibleName「拼贴宽度/拼贴高度」保留，读屏不受影响）。
    autoCollageBtn_ = makeAutoButton(kAutoTip);
    autoCollageBtn_->setAccessibleName(ShapePage::tr("拼贴尺寸自动"));

    collageW_ = new QDoubleSpinBox;
    collageW_->setRange(16.0, 200000.0);
    collageW_->setDecimals(0);
    collageW_->setValue(1280.0);
    collageW_->setAccessibleName(ShapePage::tr("拼贴宽度"));
    ParamCard::hugSpinBare(collageW_);
    collageH_ = new QDoubleSpinBox;
    collageH_->setRange(16.0, 200000.0);
    collageH_->setDecimals(0);
    collageH_->setValue(800.0);
    collageH_->setAccessibleName(ShapePage::tr("拼贴高度"));
    ParamCard::hugSpinBare(collageH_);
    collageUnit_ = makeUnitCombo();
    collageUnit_->setAccessibleName(ShapePage::tr("拼贴尺寸单位"));
    {
        auto *row = card->addRowLayout(2);
        row->addWidget(new QLabel(ShapePage::tr("拼贴尺寸")));
        row->addWidget(autoCollageBtn_);
        row->addWidget(collageW_);
        row->addWidget(new QLabel(QStringLiteral("×")));
        row->addWidget(collageH_);
        row->addWidget(collageUnit_);
        // 行尾弹性：卡被拉宽时多余宽度全落到行尾（否则分给 × 等可成长项，行内被拉开出现大空档）。
        row->addStretch(1);
    }

    autoPhotoBtn_ = makeAutoButton(kAutoTip);
    autoPhotoBtn_->setAccessibleName(ShapePage::tr("照片尺寸自动"));
    photoSize_ = new QDoubleSpinBox;
    photoSize_->setRange(4.0, 20000.0);
    photoSize_->setDecimals(0);
    photoSize_->setValue(200.0);
    photoSize_->setAccessibleName(ShapePage::tr("照片尺寸值"));
    ParamCard::hugSpin(photoSize_);
    photoUnit_ = makeUnitCombo();
    photoUnit_->setAccessibleName(ShapePage::tr("照片尺寸单位"));
    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("照片尺寸")));
        row->addWidget(autoPhotoBtn_);
        row->addWidget(photoSize_);
        row->addWidget(photoUnit_);
        row->addStretch(1);
    }
    autoCountBtn_ = makeAutoButton(kAutoTip);
    autoCountBtn_->setAccessibleName(ShapePage::tr("图片数目自动"));

    // 「全部 / 手动」收成下拉（默认「全部」）。两颗单选的说明文案并进悬浮提示。
    countMode_ = new QComboBox;
    countMode_->addItem(ShapePage::tr("全部"));
    countMode_->addItem(ShapePage::tr("手动"));
    countMode_->setCurrentIndex(0);
    countMode_->setToolTip(ShapePage::tr("用列表全部照片；手动只用指定张数"));
    countMode_->setAccessibleName(ShapePage::tr("图片数目来源"));
    ParamCard::hugContents(countMode_);

    countSpin_ = ParamCard::makeSpin(1, 100000, 150, ShapePage::tr("手动指定用几张照片"));
    countSpin_->setAccessibleName(ShapePage::tr("图片数目值"));
    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("图片数目")));
        row->addWidget(autoCountBtn_);
        row->addWidget(countMode_);
        row->addWidget(countSpin_);
        row->addStretch(1);
    }

    // 行 4：图片间距（名称 + 模式按钮 + 滑块 + 只读数值，**挤一行**；滑块是唯一输入）。
    autoSpacingBtn_ = makeAutoButton(kAutoTip);
    autoSpacingBtn_->setAccessibleName(ShapePage::tr("图片间距自动"));

    spacingSlider_ = new QSlider(Qt::Horizontal);
    // 常态量程 25..200（原版实测），值超出去时由 growSpacingRange() 撑大，硬上限 500
    spacingSlider_->setRange(limits::kSpacingBaseMin, limits::kSpacingBaseMax);
    spacingSlider_->setValue(67);
    spacingSlider_->setAccessibleName(ShapePage::tr("图片间距"));
    spacingSlider_->setToolTip(ShapePage::tr("相邻照片间距，按照片尺寸的百分比"));
    spacingValueLabel_ = new QLabel(QStringLiteral("67 %"));
    spacingValueLabel_->setObjectName(QStringLiteral("Hint"));
    spacingValueLabel_->setAccessibleName(ShapePage::tr("图片间距值"));
    // 宽度按硬上限「500 %」算，值变不变宽都不跳。
    spacingValueLabel_->setFixedWidth(
        QFontMetrics(spacingValueLabel_->font()).horizontalAdvance(ShapePage::tr("500 %")) + 2);
    spacingValueLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("图片间距")));
        row->addWidget(autoSpacingBtn_);
        row->addWidget(spacingSlider_, 1);
        row->addWidget(spacingValueLabel_);
    }
    return card;
}

// 「排布」卡已并入「尺寸与排布」卡（2026-11-07）—— buildArrangeCard 连同本注释一并删除。


ParamCard *ShapePage::buildBackgroundCard()
{
    auto *card = params()->addCard(ShapePage::tr("背景和边框"));

    bgGroup_ = new QButtonGroup(this);
    // ⚠️ 三个选项**不带冒号**：「颜色」「透明」「照片」是并列的单选，不是「标签 + 控件」
    bgColorRadio_ = makeRadio(ShapePage::tr("颜色"), ShapePage::tr("用纯色当背景"));
    bgTransparentRadio_ = makeRadio(ShapePage::tr("透明"), ShapePage::tr("背景透明（存 PNG 才能保留）"));
    bgPhotoRadio_ = makeRadio(ShapePage::tr("照片"), ShapePage::tr("用一张照片当背景"));
    bgGroup_->addButton(bgColorRadio_, 0);
    bgGroup_->addButton(bgTransparentRadio_, 1);
    bgGroup_->addButton(bgPhotoRadio_, 2);
    bgColorRadio_->setChecked(true);

    bgColorBtn_ = makeColorButton(ShapePage::tr("背景颜色；点击打开取色器"));
    bgColorBtn_->setAccessibleName(ShapePage::tr("背景颜色色块"));

    // 「照片」右侧**不是按钮**：原版是一块白底描边小方框「把照片拉到这里」（role=41 静态文本 65×65 物理）。
    // 点它 = 选文件；拖图进来 = 直接当背景；无论哪个单选被选中都**始终可用**（原版 accState 无 UNAVAILABLE）。
    bgPhotoDrop_ = new BgPhotoDropZone;

    // 预览小样（原「预览」卡的控件，2026-11-07 并入本卡右栏下部）。
    // 控件尺寸 = 原版那块**小画布**的物理尺寸 134×109（内容区塞不下完整 331 宽的框）。
    previewSwatch_ = new QLabel;
    previewSwatch_->setObjectName(QStringLiteral("ShapePreviewSwatch"));
    previewSwatch_->setAlignment(Qt::AlignCenter);
    previewSwatch_->setFixedSize(kPreviewW, kPreviewH);
    previewSwatch_->setAccessibleName(ShapePage::tr("外观预览"));
    previewSwatch_->setToolTip(ShapePage::tr("背景 + 照片边框的实际效果小样"));

    // 左右等分两栏 + 中间一条竖分割线（2026-11-07 用户要求）：三个参数全部落在**左栏**竖排，
    // 右栏暂空（后续参数进右栏）。⚠️ 栏内仍是「上下排、控件紧跟单选」，**别改回 QGridLayout**：
    //    栅格两列拉到等宽 ⇒ 方块落到卡片水平中点、离「照片」97px，与「靠近参数」冲突；
    //    竖排后色块与方块都紧跟各自单选（x = 52），**两者天然对齐**。
    {
        auto *split = card->addRowLayout(10);
        auto *left = new QVBoxLayout;
        left->setContentsMargins(0, 0, 0, 0);
        left->setSpacing(kBgRowGap);
        {
            auto *row = new QHBoxLayout;
            row->setSpacing(4);
            row->addWidget(bgColorRadio_);
            row->addWidget(bgColorBtn_);
            row->addStretch(1);
            left->addLayout(row);
        }
        {
            auto *row = new QHBoxLayout;
            row->setSpacing(4);
            row->addWidget(bgTransparentRadio_);
            row->addStretch(1);
            left->addLayout(row);
        }
        // 照片行高 = 方块 60 > 单选 24，单选要顶对齐（否则掉到行的垂直中间）。
        {
            auto *row = new QHBoxLayout;
            row->setSpacing(4);
            row->addWidget(bgPhotoRadio_, 0, Qt::AlignTop);
            row->addWidget(bgPhotoDrop_, 0, Qt::AlignTop);
            row->addStretch(1);
            left->addLayout(row);
        }
        split->addLayout(left, 1);

        // 竖分割线：与 docclean「选区工具」的 #ToolSep 同款（QSS 给 {{muted}}，比横线明显一档）。
        auto *sep = new QWidget;
        sep->setObjectName(QStringLiteral("ToolSep"));
        sep->setFixedWidth(1);
        split->addWidget(sep);

        // 右栏：照片边框（原「边界」卡并入，2026-11-07 用户要求）。
        // 「尺寸」原来的可编辑数值框（QDoubleSpinBox）改成**只读数值显示**：滑块是唯一输入，
        // 右边只回显当前值 —— 不再要上下箭头、也不能敲数。
        borderColorBtn_ = makeColorButton(ShapePage::tr("照片边框颜色；点击打开取色器"));
        borderColorBtn_->setAccessibleName(ShapePage::tr("边框颜色色块"));
        borderSlider_ = new QSlider(Qt::Horizontal);
        // 整数百分比（2026-11-07 用户要求）：滑块直接 0..100，不再用 ×10 的十分之一精度
        //（kBorderMaxX10 那套随只读数值显示一并退役）。
        borderSlider_->setRange(0, 100);
        borderSlider_->setValue(3);
        borderSlider_->setAccessibleName(ShapePage::tr("边框尺寸"));
        borderSlider_->setToolTip(ShapePage::tr("边框宽度，按照片最长边的百分比"));
        borderValueLabel_ = new QLabel(QStringLiteral("3 %"));
        borderValueLabel_->setObjectName(QStringLiteral("Hint"));
        // 宽度按量程上限「100 %」算，值变不变宽都不跳。
        borderValueLabel_->setFixedWidth(
            QFontMetrics(borderValueLabel_->font()).horizontalAdvance(ShapePage::tr("100 %")) + 2);
        borderValueLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        {
            auto *right = new QVBoxLayout;
            right->setContentsMargins(0, 0, 0, 0);
            right->setSpacing(kBgRowGap);
            {
                auto *row = new QHBoxLayout;
                row->setSpacing(4);
                row->addWidget(new QLabel(ShapePage::tr("颜色：")));
                row->addWidget(borderColorBtn_);
                row->addStretch(1);
                right->addLayout(row);
            }
            {
                auto *row = new QHBoxLayout;
                row->setSpacing(4);
                row->addWidget(new QLabel(ShapePage::tr("尺寸：")));
                row->addWidget(borderSlider_, 1);
                row->addWidget(borderValueLabel_);
                right->addLayout(row);
            }
            // 预览小样（原「预览」卡的唯一控件，2026-11-07 并入右栏下部）：背景 + 照片边框的实际效果。
            // 高 60：与左栏三行等高（118），小样不再撑高整卡（顶部 static_assert 守卫）。
            {
                auto *row = new QHBoxLayout;
                row->setSpacing(0);
                // 左右居中（2026-11-07 用户要求）：两侧等量弹性，小样落在右栏水平中点。
                row->addStretch(1);
                row->addWidget(previewSwatch_, 0, Qt::AlignTop);
                row->addStretch(1);
                right->addLayout(row);
            }
            split->addLayout(right, 1);
        }
    }
    return card;
}

// 「边界」卡已并入背景卡右栏（2026-11-07）—— buildBorderCard 连同本注释一并删除。

// 「预览」卡已并入背景和边框卡右栏下部（2026-11-07）—— buildPreviewCard 连同本注释一并删除。


ParamCard *ShapePage::buildRotationCard()
{
    auto *card = params()->addCard(ShapePage::tr("旋转"));

    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("随机性")));
        row->addWidget(new QLabel(ShapePage::tr("无")));
        randomSlider_ = new QSlider(Qt::Horizontal);
        randomSlider_->setRange(0, limits::kRandomnessMax);
        randomSlider_->setValue(50);
        randomSlider_->setAccessibleName(ShapePage::tr("旋转随机性"));
        randomSlider_->setToolTip(ShapePage::tr("照片旋转角的随机程度"));
        row->addWidget(randomSlider_, 1);
        row->addWidget(new QLabel(ShapePage::tr("随机")));
    }
    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("平均角度")));
        avgAngleSlider_ = new QSlider(Qt::Horizontal);
        avgAngleSlider_->setRange(-limits::kAvgAngleMax, limits::kAvgAngleMax);
        avgAngleSlider_->setValue(0);
        avgAngleSlider_->setAccessibleName(ShapePage::tr("平均旋转角度"));
        avgAngleSlider_->setToolTip(ShapePage::tr("所有照片的平均旋转角度（正 = 逆时针）"));
        avgAngleValueLabel_ = new QLabel(QStringLiteral("0°"));
        avgAngleValueLabel_->setObjectName(QStringLiteral("Hint"));
        avgAngleValueLabel_->setAccessibleName(ShapePage::tr("平均旋转角度值"));
        // 宽度按量程下限「-180°」算，负号最长；⚠️ 原版数字和度号之间**没有空格**。
        avgAngleValueLabel_->setFixedWidth(
            QFontMetrics(avgAngleValueLabel_->font()).horizontalAdvance(ShapePage::tr("-180°")) + 2);
        avgAngleValueLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        row->addWidget(avgAngleSlider_, 1);
        row->addWidget(avgAngleValueLabel_);
    }
    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("最高角度")));
        maxAngleSlider_ = new QSlider(Qt::Horizontal);
        maxAngleSlider_->setRange(0, limits::kMaxAngleMax);
        maxAngleSlider_->setValue(60);
        maxAngleSlider_->setAccessibleName(ShapePage::tr("最高旋转角度"));
        maxAngleSlider_->setToolTip(ShapePage::tr("每张照片相对平均角度最多偏离多少度"));
        // 原版这一格是「± 60°」格式；「最高角度」是**相对平均角的双向偏离**（±），所以带 ± 号。
        maxAngleValueLabel_ = new QLabel(QStringLiteral("± 60°"));
        maxAngleValueLabel_->setObjectName(QStringLiteral("Hint"));
        maxAngleValueLabel_->setAccessibleName(ShapePage::tr("最高旋转角度值"));
        maxAngleValueLabel_->setFixedWidth(
            QFontMetrics(maxAngleValueLabel_->font()).horizontalAdvance(ShapePage::tr("± 180°")) + 2);
        maxAngleValueLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        row->addWidget(maxAngleSlider_, 1);
        row->addWidget(maxAngleValueLabel_);
    }
    return card;
}

ParamCard *ShapePage::buildShadowCard()
{
    auto *card = params()->addCard(ShapePage::tr("阴影"));

    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("偏移X")));
        shadowXSlider_ = new QSlider(Qt::Horizontal);
        // 常态量程 ±5%（原版如此）；读/输入更大的值时由 growShadowRange() 撑大
        shadowXSlider_->setRange(-limits::kShadowBaseX10, limits::kShadowBaseX10);
        shadowXSlider_->setValue(10);
        shadowXSlider_->setAccessibleName(ShapePage::tr("阴影水平偏移"));
        shadowXSlider_->setToolTip(ShapePage::tr("阴影水平偏移，按照片尺寸的百分比"));
        shadowXValueLabel_ = new QLabel(QStringLiteral("1.0 %"));
        shadowXValueLabel_->setObjectName(QStringLiteral("Hint"));
        shadowXValueLabel_->setAccessibleName(ShapePage::tr("阴影水平偏移值"));
        // 宽度按硬下限「-50.0 %」算（量程被 growShadowRange() 撑大时的最长样子）。
        shadowXValueLabel_->setFixedWidth(
            QFontMetrics(shadowXValueLabel_->font()).horizontalAdvance(ShapePage::tr("-50.0 %")) + 2);
        shadowXValueLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        row->addWidget(shadowXSlider_, 1);
        row->addWidget(shadowXValueLabel_);
    }
    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("偏移Y")));
        shadowYSlider_ = new QSlider(Qt::Horizontal);
        shadowYSlider_->setRange(-limits::kShadowBaseX10, limits::kShadowBaseX10);
        shadowYSlider_->setValue(10);
        shadowYSlider_->setAccessibleName(ShapePage::tr("阴影垂直偏移"));
        shadowYSlider_->setToolTip(ShapePage::tr("阴影垂直偏移，按照片尺寸的百分比"));
        shadowYValueLabel_ = new QLabel(QStringLiteral("1.0 %"));
        shadowYValueLabel_->setObjectName(QStringLiteral("Hint"));
        shadowYValueLabel_->setAccessibleName(ShapePage::tr("阴影垂直偏移值"));
        shadowYValueLabel_->setFixedWidth(
            QFontMetrics(shadowYValueLabel_->font()).horizontalAdvance(ShapePage::tr("-50.0 %")) + 2);
        shadowYValueLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        row->addWidget(shadowYSlider_, 1);
        row->addWidget(shadowYValueLabel_);
    }
    noShadowCheck_ = ParamCard::makeCheck(ShapePage::tr("没有阴影"));
    card->addWidget(noShadowCheck_);
    return card;
}

ParamCard *ShapePage::buildOptionCard()
{
    auto *card = params()->addCard(ShapePage::tr("选项"));

    // ⚠️ 口径按原版实测：**照片任何时候都不会被裁**，这一项管的是「形状还起不起作用」——
    //    勾上 = 照片不再往形状里聚、散满整张画布；原文案「边缘不再裁齐 / 越界照片保留」是错的。
    jaggedCheck_ = ParamCard::makeCheck(ShapePage::tr("锯齿边界"),
                                        ShapePage::tr("勾上则照片散满画布，不聚成形状"));
    sameSizeCheck_ = ParamCard::makeCheck(ShapePage::tr("所有照片的尺寸相同"),
                                          ShapePage::tr("勾上则照片最长边相同，取消保持相对大小"));
    sameSizeCheck_->setChecked(true);
    // 参考软件把这一项放在「选项」菜单里（出厂打开）。本模块没有菜单栏，
    // 摆到「高级 · 选项」这张卡里最贴近它的语义。
    animateCheck_ = ParamCard::makeCheck(ShapePage::tr("观赏布局动画"),
                                         ShapePage::tr("生成时回放照片逐张推到位的过程"));
    animateCheck_->setChecked(true);
    // 「形状剪影」：原版在生成动画里会压一层淡淡的形状轮廓；用户反馈那片灰底碍眼，
    silhouetteCheck_ = ParamCard::makeCheck(
        ShapePage::tr("形状剪影"),
        ShapePage::tr("预览里显示形状轮廓提示，不影响成品"));
    card->addWidget(jaggedCheck_);
    card->addWidget(sameSizeCheck_);
    card->addWidget(animateCheck_);
    card->addWidget(silhouetteCheck_);
    return card;
}
