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

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QSizePolicy>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

namespace limits = shapecollage::limits;

namespace {

constexpr int kBgRadioH = 24;
constexpr int kBgRowGap = 5;
constexpr int kDropSide = 60;
constexpr int kSizeControlWidth = 58;
// 预览小样（原「预览」卡的画布，已并入背景卡右栏下部）：原版那块**小画布**基准 134×109，
// 绘制端（ShapePreviewPainter）把内容按基准比例缩放居中到控件里 ⇒ 控件可自由缩放不改绘制。
// 74×60 = 60 × 134/109：右栏「颜色行 + 尺寸行 + 小样」恰与左栏三行等高（118），不撑高整卡。
constexpr int kPreviewW = 74;    // = 60 × 134/109，保持基准宽高比，画布正好铺满控件不留边
constexpr int kPreviewH = 60;
// 卡内容高 = max(左栏三行 118, 右栏「颜色行 + 尺寸行 + 预览小样」118)。
static_assert(kBgRadioH + kBgRowGap + kBgRadioH + kBgRowGap + kDropSide == 118,
              "背景卡左栏内容高变了 —— 回头核对卡片高度与相邻卡的等高关系");
static_assert(kBgRadioH + kBgRowGap + kBgRadioH + kBgRowGap + kPreviewH == 118,
              "背景卡右栏内容高变了 —— 应与左栏等高（小样不许再撑高整卡）");

// 「自动 / 手动」模式按钮：勾选态 = 该项是自动的那一个（外观与马赛克「网格」开关同款）。
// ⚠️ 文字随状态切换（勾选 = 「自动」），与参考软件一致 —— 一眼能看出当前是哪种模式。
QPushButton *makeAutoButton(const QString &tip)
{
    auto *btn = new QPushButton(ShapePage::tr("自动"));
    btn->setProperty("toggle", true);
    btn->setCheckable(true);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(tip);
    // 46 = 「自动/手动」两字 ~26 + QSS 左右 padding 16 + 边框 2，再加 2px 余量；
    // 不用 compact：那会把外框压到 20 高，与同行的 24 高输入框参差。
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
    auto *card = addCard(ShapePage::tr("形状"));

    shapeGroup_ = new QButtonGroup(this);
    shapeRect_ = makeRadio(ShapePage::tr("长方形"), ShapePage::tr("照片有机散开"));
    shapeGrid_ = makeRadio(ShapePage::tr("格"), ShapePage::tr("严格网格排列"));
    shapeHeart_ = makeRadio(ShapePage::tr("心形"), ShapePage::tr("照片铺成一个心形"));
    shapeCircle_ = makeRadio(ShapePage::tr("圆形"), ShapePage::tr("照片铺成一个圆"));
    shapeText_ = makeRadio(ShapePage::tr("文字"), ShapePage::tr("照片铺文字笔画"));
    shapeMore_ = makeRadio(ShapePage::tr("更多"),
                           ShapePage::tr("自画/预设/黑白图"));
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
        shapeTextEdit_->setMinimumWidth(48);
        // 文字右侧的「...」按钮 —— 原版这里就是一颗省略号按钮（accName 实测 '...'，52x24）。
        textDialogBtn_ = new QPushButton(QStringLiteral("..."));
        textDialogBtn_->setProperty("compact", true);
        textDialogBtn_->setFixedSize(34, 24);
        textDialogBtn_->setCursor(Qt::PointingHandCursor);
        textDialogBtn_->setToolTip(ShapePage::tr("字体/竖排/间距"));
        textDialogBtn_->setAccessibleName(ShapePage::tr("形状字体"));

        // 「更多」旁的方框：原版是一块 60x60 物理方框，没定制过时**就是**两行灰字「订制 / 形状」
        // ⚠️ 无障碍名固定「订制形状」：测试契约 + 与原版文字一致，别跟着文字/图标改。
        customShapePreview_ = new QPushButton;
        customShapePreview_->setObjectName("ShapeCustomPreview");
        customShapePreview_->setProperty("compact", true);
        customShapePreview_->setFixedSize(40, 40);
        customShapePreview_->setIconSize(QSize(34, 34));
        customShapePreview_->setCursor(Qt::PointingHandCursor);
        customShapePreview_->setToolTip(ShapePage::tr("此框 = 当前形状"));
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
    // ⚠️ 卡片上**没有**「字距 / 竖排」行 —— 原版把这些全放进「...」对话框里；加回来会让本卡比同分区其它卡高，多出的高度全变成别的卡的空档。
    refreshCustomPreview();
    return card;
}

// 「尺寸」与「排布」两卡合并：四行 = 拼贴尺寸 / 照片尺寸 / 图片数目 / 图片间距。
// 前两行与后两行本是同一组「恒有一个自动」的参数（kAutoTip 同源），合卡才顺理成章。
ParamCard *ShapePage::buildSizeArrangeCard()
{
    auto *card = addCard(ShapePage::tr("尺寸与排布"));

    const QString kAutoTip = ShapePage::tr("切成自动，由其余算出");

    // 两行共用一个网格：列宽取两行最大值，名称/模式/数值严格对齐；单位固定像素，底部信息条回显。
    auto *collageName = new QLabel(ShapePage::tr("拼贴尺寸"));
    collageName->setAccessibleName(ShapePage::tr("拼贴尺寸名称"));
    auto *photoName = new QLabel(ShapePage::tr("照片尺寸"));
    photoName->setAccessibleName(ShapePage::tr("照片尺寸名称"));

    autoCollageBtn_ = makeAutoButton(kAutoTip);
    autoCollageBtn_->setAccessibleName(ShapePage::tr("拼贴尺寸自动"));

    collageW_ = new QDoubleSpinBox;
    collageW_->setRange(16.0, 20000.0);
    collageW_->setDecimals(0);
    collageW_->setValue(2560.0);
    collageW_->setAccessibleName(ShapePage::tr("拼贴宽度"));
    ParamCard::hugSpinBare(collageW_);
    collageW_->setFixedWidth(kSizeControlWidth);
    collageW_->setObjectName(QStringLiteral("RowSpin"));
    collageH_ = new QDoubleSpinBox;
    collageH_->setRange(16.0, 20000.0);
    collageH_->setDecimals(0);
    collageH_->setValue(1600.0);
    collageH_->setAccessibleName(ShapePage::tr("拼贴高度"));
    ParamCard::hugSpinBare(collageH_);
    collageH_->setFixedWidth(kSizeControlWidth);
    collageH_->setObjectName(QStringLiteral("RowSpin"));

    autoPhotoBtn_ = makeAutoButton(kAutoTip);
    autoPhotoBtn_->setAccessibleName(ShapePage::tr("照片尺寸自动"));
    photoSize_ = new QDoubleSpinBox;
    photoSize_->setRange(4.0, 20000.0);
    photoSize_->setDecimals(0);
    photoSize_->setValue(200.0);
    photoSize_->setAccessibleName(ShapePage::tr("照片尺寸值"));
    ParamCard::hugSpin(photoSize_);
    photoSize_->setFixedWidth(kSizeControlWidth);
    photoSize_->setObjectName(QStringLiteral("RowSpin"));

    auto *sizeGrid = new QWidget;
    sizeGrid->setObjectName(QStringLiteral("ActionRow"));
    sizeGrid->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *grid = new QGridLayout(sizeGrid);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(5);
    grid->addWidget(collageName, 0, 0);
    grid->addWidget(autoCollageBtn_, 0, 1);
    grid->addWidget(collageW_, 0, 2);
    grid->addWidget(new QLabel(QStringLiteral("×")), 0, 3, Qt::AlignCenter);
    grid->addWidget(collageH_, 0, 4);
    grid->addWidget(photoName, 1, 0);
    grid->addWidget(autoPhotoBtn_, 1, 1);
    grid->addWidget(photoSize_, 1, 2);
    sizeGrid->setMinimumWidth(grid->sizeHint().width() + 4);
    card->addWidget(sizeGrid);
    autoCountBtn_ = makeAutoButton(kAutoTip);
    autoCountBtn_->setAccessibleName(ShapePage::tr("图片数目自动"));

    // 「全部 / 手动」收成下拉（默认「全部」）。两颗单选的说明文案并进悬浮提示。
    countMode_ = new QComboBox;
    countMode_->addItem(ShapePage::tr("全部"));
    countMode_->addItem(ShapePage::tr("手动"));
    countMode_->setCurrentIndex(0);
    countMode_->setToolTip(ShapePage::tr("手动=只用指定张数"));
    countMode_->setAccessibleName(ShapePage::tr("图片数目来源"));
    ParamCard::hugContents(countMode_);
    countMode_->setFixedWidth(kSizeControlWidth);

    countSpin_ = ParamCard::makeSpin(1, 20000, 150, ShapePage::tr("手动指定用几张照片"));
    countSpin_->setAccessibleName(ShapePage::tr("图片数目值"));
    countSpin_->setFixedWidth(kSizeControlWidth);
    countSpin_->setObjectName(QStringLiteral("RowSpin"));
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
    spacingSlider_->setToolTip(ShapePage::tr("按照片尺寸百分比"));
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

ParamCard *ShapePage::buildBackgroundCard()
{
    auto *card = addCard(ShapePage::tr("背景和边框"));

    bgGroup_ = new QButtonGroup(this);
    // ⚠️ 三个选项**不带冒号**：「颜色」「透明」「照片」是并列的单选，不是「标签 + 控件」
    bgColorRadio_ = makeRadio(ShapePage::tr("颜色"), ShapePage::tr("用纯色当背景"));
    bgTransparentRadio_ = makeRadio(ShapePage::tr("透明"), ShapePage::tr("存 PNG 才保留"));
    bgPhotoRadio_ = makeRadio(ShapePage::tr("照片"), ShapePage::tr("用一张照片当背景"));
    bgGroup_->addButton(bgColorRadio_, 0);
    bgGroup_->addButton(bgTransparentRadio_, 1);
    bgGroup_->addButton(bgPhotoRadio_, 2);
    bgColorRadio_->setChecked(true);

    bgColorBtn_ = makeColorButton(ShapePage::tr("点击打开取色器"));
    bgColorBtn_->setAccessibleName(ShapePage::tr("背景颜色色块"));

    // 「照片」右侧**不是按钮**：原版是一块白底描边小方框「把照片拉到这里」（role=41 静态文本 65×65 物理）。
    // 点它 = 选文件；拖图进来 = 直接当背景；无论哪个单选被选中都**始终可用**（原版 accState 无 UNAVAILABLE）。
    bgPhotoDrop_ = new BgPhotoDropZone;

    // 预览小样（原「预览」卡的控件，并入本卡右栏下部）；控件尺寸 = 原版那块**小画布**的物理尺寸 134×109（内容区塞不下完整 331 宽的框）。
    previewSwatch_ = new QLabel;
    previewSwatch_->setObjectName(QStringLiteral("ShapePreviewSwatch"));
    previewSwatch_->setAlignment(Qt::AlignCenter);
    previewSwatch_->setFixedSize(kPreviewW, kPreviewH);
    previewSwatch_->setAccessibleName(ShapePage::tr("外观预览"));
    previewSwatch_->setToolTip(ShapePage::tr("实际效果小样"));

    // 左右两栏 + 中间一条竖分割线（右栏略宽：尺寸滑块需要长度）：三个参数全部落在**左栏**竖排，
    // 右栏暂空（后续参数进右栏）。⚠️ 栏内仍是「上下排、控件紧跟单选」，**别改回 QGridLayout**：
    //    栅格两列拉到等宽 ⇒ 方块落到水平中点、离「照片」97px，与「靠近参数」冲突；竖排后色块与方块都紧跟各自单选（x = 52），**两者天然对齐**。
    {
        auto *split = card->addRowLayout(6);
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

        // 右栏：照片边框（原「边界」卡并入）。
            // 「尺寸」原来的可编辑数值框（QDoubleSpinBox）改成**只读数值显示**：滑块是唯一输入，右边只回显当前值 —— 不要上下箭头、不能敲数。
        borderColorBtn_ = makeColorButton(ShapePage::tr("点击打开取色器"));
        borderColorBtn_->setAccessibleName(ShapePage::tr("边框颜色色块"));
        borderSlider_ = new QSlider(Qt::Horizontal);
        // 整数百分比：滑块直接 0..100，不用 ×10 的十分之一精度。
        borderSlider_->setRange(0, 100);
        borderSlider_->setValue(3);
        borderSlider_->setAccessibleName(ShapePage::tr("边框尺寸"));
        borderSlider_->setToolTip(ShapePage::tr("按照片最长边百分比"));
        borderValueLabel_ = new QLabel(QStringLiteral("3%"));
        borderValueLabel_->setObjectName(QStringLiteral("Hint"));
        // 宽度按量程上限「100 %」算，值变不变宽都不跳。
        borderValueLabel_->setFixedWidth(
            QFontMetrics(borderValueLabel_->font()).horizontalAdvance(ShapePage::tr("100%")) + 2);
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
                row->setSpacing(2);
                row->addWidget(new QLabel(ShapePage::tr("尺寸")));
                row->addWidget(borderSlider_, 1);
                row->addWidget(borderValueLabel_);
                right->addLayout(row);
            }
            // 预览小样（原「预览」卡的唯一控件，并入右栏下部）：背景 + 照片边框的实际效果。
            // 高 60：与左栏三行等高（118），小样不再撑高整卡（顶部 static_assert 守卫）。
            {
                auto *row = new QHBoxLayout;
                row->setSpacing(0);
                // 左右居中：两侧等量弹性，小样落在右栏水平中点。
                row->addStretch(1);
                row->addWidget(previewSwatch_, 0, Qt::AlignTop);
                row->addStretch(1);
                right->addLayout(row);
            }
            split->addLayout(right, 9);
        }
    }
    return card;
}

ParamCard *ShapePage::buildRotationCard()
{
    auto *card = addCard(ShapePage::tr("旋转"));

    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("随机性")));
        row->addWidget(new QLabel(ShapePage::tr("无")));
        randomSlider_ = new QSlider(Qt::Horizontal);
        randomSlider_->setRange(0, limits::kRandomnessMax);
        randomSlider_->setValue(50);
        randomSlider_->setAccessibleName(ShapePage::tr("旋转随机性"));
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
        avgAngleSlider_->setToolTip(ShapePage::tr("正 = 逆时针"));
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
        maxAngleSlider_->setToolTip(ShapePage::tr("相对平均角最大偏离"));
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
    auto *card = addCard(ShapePage::tr("阴影"));

    {
        auto *row = card->addRowLayout(6);
        row->addWidget(new QLabel(ShapePage::tr("偏移X")));
        shadowXSlider_ = new QSlider(Qt::Horizontal);
        // 常态量程 ±5%（原版如此）；读/输入更大的值时由 growShadowRange() 撑大
        shadowXSlider_->setRange(-limits::kShadowBaseX10, limits::kShadowBaseX10);
        shadowXSlider_->setValue(10);
        shadowXSlider_->setAccessibleName(ShapePage::tr("阴影水平偏移"));
        shadowXSlider_->setToolTip(ShapePage::tr("按照片尺寸百分比"));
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
        shadowYSlider_->setToolTip(ShapePage::tr("按照片尺寸百分比"));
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
    auto *card = addCard(ShapePage::tr("选项"));

    // ⚠️ 口径按原版实测：**照片任何时候都不会被裁**，这一项管的是「形状还起不起作用」——
    //    勾上 = 照片不再往形状里聚、散满整张画布；原文案「边缘不再裁齐 / 越界照片保留」是错的。
    jaggedCheck_ = ParamCard::makeCheck(ShapePage::tr("锯齿边界"),
                                        ShapePage::tr("照片散满画布"));
    sameSizeCheck_ = ParamCard::makeCheck(ShapePage::tr("所有照片的尺寸相同"),
                                          ShapePage::tr("最长边相同"));
    sameSizeCheck_->setChecked(true);
    // 参考软件把这一项放在「选项」菜单里（出厂打开）；本模块没有菜单栏，摆到「高级 · 选项」这张卡里最贴近它的语义。
    animateCheck_ = ParamCard::makeCheck(ShapePage::tr("观赏布局动画"),
                                         ShapePage::tr("回放逐张推位过程"));
    animateCheck_->setChecked(true);
    // 「形状剪影」：原版在生成动画里会压一层淡淡的形状轮廓；用户反馈那片灰底碍眼，故做成可勾选。
    silhouetteCheck_ = ParamCard::makeCheck(
        ShapePage::tr("形状剪影"),
        ShapePage::tr("不影响成品"));
    card->addWidget(jaggedCheck_);
    card->addWidget(sameSizeCheck_);
    card->addWidget(animateCheck_);
    card->addWidget(silhouetteCheck_);
    return card;
}
