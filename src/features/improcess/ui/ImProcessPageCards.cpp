#include "features/improcess/ui/ImProcessPage.h"

#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/ParamCard.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <array>

namespace {

// 枚举下拉：每项带 userData = 枚举值，ParamBinder 自动走 data 模式（ini 存值不存下标）。
QComboBox *makeEnumCombo(const QVector<QPair<QString, int>> &items)
{
    auto *combo = new QComboBox;
    for (const auto &item : items)
        combo->addItem(item.first, item.second);
    ParamCard::hugContents(combo);
    return combo;
}

QToolButton *makeHelpButton(const QString &tip, const QString &accessibleName)
{
    auto *button = new QToolButton;
    button->setAutoRaise(true);
    button->setObjectName(QStringLiteral("ParamHelpBtn"));
    button->setAccessibleName(accessibleName);
    button->setToolTip(tip);
    button->setStyleSheet(QStringLiteral("QToolButton { background: transparent; border: none; }"));
    button->setIcon(theme::icon(QStringLiteral("help"), 14));
    button->setIconSize(QSize(14, 14));
    button->setFixedSize(18, 18);
    button->setCursor(Qt::WhatsThisCursor);
    return button;
}

// 原版「定位」卡两行：标签列等宽，两行控件左缘对齐；帮助钮钉在行尾。
void addTargetRow(ParamCard *card, QLabel *label, QWidget *control,
                  const QList<QWidget *> &tail)
{
    auto *row = card->addRowLayout(4);
    row->addWidget(label);
    row->addWidget(control, 1);
    for (QWidget *w : tail)
        row->addWidget(w);
}

} // namespace

QString ImProcessPage::actionDescription(algo::ImAction act)
{
    switch (act) {
    case algo::ImAction::Copy:
        return ImProcessPage::tr("创建目标文件夹中的图像的副本。");
    case algo::ImAction::Overwrite:
        return ImProcessPage::tr("替换（目标锁定）的原始图像。");
    case algo::ImAction::Move:
        return ImProcessPage::tr("移动图像到目标文件夹。");
    case algo::ImAction::Rename:
        return ImProcessPage::tr("仅重命名文件而不更改图像内容。");
    case algo::ImAction::Zip:
        return ImProcessPage::tr("压缩图像到目的 zip 文件。");
    case algo::ImAction::Pdf:
        return ImProcessPage::tr("所有图像创建一个单一的 PDF 文档。\n"
                                 "注意：按列表顺序每张图一页（A4），不另设 PDF 选项。");
    }
    return QString();
}

void ImProcessPage::buildParamPages()
{
    QVBoxLayout *pageBox = addControlTab(ImProcessPage::tr("处理设置"));
    Q_UNUSED(pageBox);

    {
        auto *card = addCard(ImProcessPage::tr("尺寸调节"));
        processCards_ << card;

        // 百分比（出厂，100% = 不缩放）/ 像素 两档互斥，各带自己那档的控件 —— 与压缩卡同一版式。
        unitPercent_ = new QRadioButton(ImProcessPage::tr("百分比:"));
        unitPercent_->setToolTip(ImProcessPage::tr("100% = 不缩放"));
        unitPercent_->setAccessibleName(ImProcessPage::tr("按百分比缩放"));
        unitPixel_ = new QRadioButton(ImProcessPage::tr("像素:"));
        unitPixel_->setToolTip(ImProcessPage::tr("0 = 按另一边比例推"));
        unitPixel_->setAccessibleName(ImProcessPage::tr("按像素缩放"));
        unitGroup_ = new QButtonGroup(this);   // 显式分组，别靠父控件 autoExclusive
        unitGroup_->addButton(unitPercent_, int(algo::ImUnit::Percent));
        unitGroup_->addButton(unitPixel_, int(algo::ImUnit::Pixel));
        unitPercent_->ensurePolished();
        unitPixel_->ensurePolished();
        const int unitW = qMax(unitPercent_->sizeHint().width(),
                               unitPixel_->sizeHint().width()) + 4;
        unitPercent_->setFixedWidth(unitW);
        unitPixel_->setFixedWidth(unitW);
        unitPercent_->setChecked(true);

        auto *scaleRow = card->addRowLayout(4);
        scaleRow->addWidget(unitPercent_);
        scale_ = new QSlider(Qt::Horizontal);
        scale_->setRange(20, 200);
        scale_->setValue(100);
        scale_->setSingleStep(5);
        scale_->setPageStep(20);
        scale_->setAccessibleName(ImProcessPage::tr("缩放比例"));
        scaleValue_ = new QLabel(QStringLiteral("100%"));
        scaleValue_->setObjectName(QStringLiteral("Hint"));
        scaleValue_->ensurePolished();
        scaleValue_->setFixedWidth(
            QFontMetrics(scaleValue_->font()).horizontalAdvance(QStringLiteral("200%")) + 2);
        scaleValue_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        scaleRow->addWidget(scale_, 1);
        scaleRow->addWidget(scaleValue_);
        connect(scale_, &QSlider::valueChanged, this, [this](int v) {
            scaleValue_->setText(QStringLiteral("%1%").arg(v));
        });

        // 像素档：宽 × 高 两框紧跟在单选钮后。hugSpin 量出来只有 ~41px（「30000」刚好放下），
        // 一行里还有单选钮和 ×，定到 64 既看得清也不挤。
        constexpr int kSizeSpinWidth = 64;
        width_ = ParamCard::makeSpin(0, 30000, 0, ImProcessPage::tr("0 = 按高与源比例推"));
        width_->setSpecialValueText(ImProcessPage::tr("自动"));
        width_->setKeyboardTracking(false);
        width_->setAccessibleName(ImProcessPage::tr("宽"));
        height_ = ParamCard::makeSpin(0, 30000, 0, ImProcessPage::tr("0 = 按宽与源比例推"));
        height_->setSpecialValueText(ImProcessPage::tr("自动"));
        height_->setKeyboardTracking(false);
        height_->setAccessibleName(ImProcessPage::tr("高"));
        width_->setFixedWidth(kSizeSpinWidth);
        height_->setFixedWidth(kSizeSpinWidth);
        // 宽高之间的「保持宽高比」：出厂勾上，改一边另一边按源图比例跟（逻辑在 ImProcessPage::syncAspect）
        lockRatio_ = new QPushButton;
        lockRatio_->setObjectName(QStringLiteral("AspectLock"));
        lockRatio_->setCheckable(true);
        lockRatio_->setChecked(true);
        lockRatio_->setAccessibleName(ImProcessPage::tr("保持宽高比"));
        lockRatio_->setToolTip(ui::tipNamed(ImProcessPage::tr("保持宽高比"),
                                           ImProcessPage::tr("改一边，另一边按比例跟")));
        ui::paintMonoIconOnInteraction(lockRatio_, QStringLiteral("link"), 16, false, true);
        auto *sizeRow = card->addRowLayout(4);
        sizeRow->addWidget(unitPixel_);
        sizeRow->addWidget(width_);
        sizeRow->addWidget(lockRatio_);
        sizeRow->addWidget(height_);
        sizeRow->addStretch(1);

        fit_ = makeEnumCombo({{ImProcessPage::tr("适合（等比装进框）"), int(algo::ImFitMode::Fit)},
                              {ImProcessPage::tr("拉伸（强制到框）"), int(algo::ImFitMode::Stretch)},
                              {ImProcessPage::tr("裁剪（填满后居中裁）"), int(algo::ImFitMode::Crop)},
                              {ImProcessPage::tr("居中（装进框留白）"), int(algo::ImFitMode::Center)}});
        card->addRow(ImProcessPage::tr("适配"), fit_);

        // 原则：条目按参考程序的顺序（总是 → 仅放大 → 仅缩小），右列说明进条目 tooltip。
        policy_ = makeEnumCombo({{ImProcessPage::tr("总是重新调整尺寸"), int(algo::ImPolicy::Always)},
                                 {ImProcessPage::tr("仅放大"), int(algo::ImPolicy::OnlyEnlarge)},
                                 {ImProcessPage::tr("仅缩小"), int(algo::ImPolicy::OnlyReduce)}});
        policy_->setItemData(0, ImProcessPage::tr("重新调整所有图片，不论原始大小为何。"),
                             Qt::ToolTipRole);
        policy_->setItemData(1, ImProcessPage::tr("重新调整比指定分辨率还小的图片。"),
                             Qt::ToolTipRole);
        policy_->setItemData(2, ImProcessPage::tr("重新调整比指定分辨率还大的图片。"),
                             Qt::ToolTipRole);
        card->addRow(ImProcessPage::tr("原则"), policy_);

        // 五档与 Light Image Resizer 一致：条目文本自带速度/品质特点（用户要求照参考程序的写法）。
        // 括号用全角逗号，跟参考程序一模一样；最长一条刚好塞进右栏，别再加字。
        filter_ = makeEnumCombo(
            {{ImProcessPage::tr("Fast Linear（最快，品质最低）"), int(algo::ImFilter::FastLinear)},
             {ImProcessPage::tr("Linear（较快，品质中等）"), int(algo::ImFilter::Linear)},
             {ImProcessPage::tr("Lanczos（较慢，品质最佳）"), int(algo::ImFilter::Lanczos)},
             {ImProcessPage::tr("Cubic（较慢，品质最佳）"), int(algo::ImFilter::Cubic)},
             {ImProcessPage::tr("最近邻"), int(algo::ImFilter::Nearest)}});
        // 条目按参考程序的顺序排（Fast Linear 在最上），但出厂档是 Lanczos —— 老 ini 的
        // filter=0..4 全部失配，落到这里定的默认档，而不是最差档。
        filter_->setCurrentIndex(filter_->findData(int(algo::ImFilter::Lanczos)));
        card->addRow(ImProcessPage::tr("重采样"), filter_);
    }

    {
        auto *card = addCard(ImProcessPage::tr("压缩"));
        processCards_ << card;

        // 格式两档：JPEG / PNG，展开成单选（不藏在下拉里）。
        // ⚠️ 同一张卡里有多组单选，autoExclusive 默认按**父控件**分组 —— 不显式建 QButtonGroup
        // 的话「格式」和「品质/大小」会串成一组，点格式就把品质踢掉（2026-12-08 实测）。
        formatJpeg_ = new QRadioButton(QStringLiteral("JPEG"));
        formatJpeg_->setAccessibleName(ImProcessPage::tr("输出 JPEG"));
        formatPng_ = new QRadioButton(QStringLiteral("PNG"));
        formatPng_->setToolTip(ImProcessPage::tr("无损，透明区保留"));
        formatPng_->setAccessibleName(ImProcessPage::tr("输出 PNG"));
        formatGroup_ = new QButtonGroup(this);
        formatGroup_->addButton(formatJpeg_, int(algo::ImFormat::Jpeg));
        formatGroup_->addButton(formatPng_, int(algo::ImFormat::Png));
        formatJpeg_->setChecked(true);
        card->addInlineRow({new QLabel(ImProcessPage::tr("格式")), formatJpeg_,
                            formatPng_}, 8);

        // 品质 / 大小 两档互斥（与格式各建一组 QButtonGroup，互不干扰）。
        // 前置单选钮当名称列用：两颗按同一宽度钉死，滑块与体积框的左缘才对得上。
        qualityRadio_ = new QRadioButton(ImProcessPage::tr("品质:"));
        qualityRadio_->setToolTip(ImProcessPage::tr("1 体积小，100 更保真"));
        qualityRadio_->setAccessibleName(ImProcessPage::tr("按品质压缩"));
        sizeRadio_ = new QRadioButton(ImProcessPage::tr("大小:"));
        sizeRadio_->setToolTip(ImProcessPage::tr("尽量接近此体积"));
        sizeRadio_->setAccessibleName(ImProcessPage::tr("按目标体积压缩"));
        qualityGroup_ = new QButtonGroup(this);
        qualityGroup_->addButton(qualityRadio_, int(algo::ImQualityMode::Quality));
        qualityGroup_->addButton(sizeRadio_, int(algo::ImQualityMode::TargetSize));
        qualityRadio_->ensurePolished();   // QSS 字体 polish 后才生效，先量再钉宽
        sizeRadio_->ensurePolished();
        const int radioW = qMax(qualityRadio_->sizeHint().width(),
                                sizeRadio_->sizeHint().width()) + 4;
        qualityRadio_->setFixedWidth(radioW);
        sizeRadio_->setFixedWidth(radioW);
        qualityRadio_->setChecked(true);

        auto *qualityRow = card->addRowLayout(4);
        qualityRow->addWidget(qualityRadio_);
        quality_ = new QSlider(Qt::Horizontal);
        quality_->setRange(1, 100);
        quality_->setValue(algo::kDefaultQuality);
        quality_->setAccessibleName(ImProcessPage::tr("输出品质"));
        qualityValue_ = new QLabel(QStringLiteral("%1%").arg(algo::kDefaultQuality));
        qualityValue_->setObjectName(QStringLiteral("Hint"));
        qualityValue_->ensurePolished();
        // 宽度按「100%」钉死：不定宽的话 5% → 100% 会把滑块越挤越短
        qualityValue_->setFixedWidth(
            QFontMetrics(qualityValue_->font()).horizontalAdvance(QStringLiteral("100%")) + 2);
        qualityValue_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        qualityRow->addWidget(quality_, 1);
        qualityRow->addWidget(qualityValue_);
        connect(quality_, &QSlider::valueChanged, this, [this](int v) {
            qualityValue_->setText(QStringLiteral("%1%").arg(v));
        });

        targetKb_ = ParamCard::makeSpin(1, 100000, algo::kDefaultTargetKb,
                                        ImProcessPage::tr("压到不超过这个体积"));
        targetKb_->setSuffix(QStringLiteral(" KB"));
        targetKb_->setKeyboardTracking(false);
        auto *sizeRow = card->addRowLayout(4);
        sizeRow->addWidget(sizeRadio_);
        sizeRow->addWidget(targetKb_);
        sizeRow->addStretch(1);

        keepQuality_ = ParamCard::makeCheck(ImProcessPage::tr("保持原始品质"),
                                            ImProcessPage::tr("尽量保持与源图相同的品质：质量拉满、不追体积"));
        card->addWidget(keepQuality_);
        progressive_ = ParamCard::makeCheck(ImProcessPage::tr("逐行扫描"),
                                            ImProcessPage::tr("JPEG 多遍编码，细节逐层显现"));
        card->addWidget(progressive_);

        // 两档落盘后的无损优化（照参考程序）：像素一个都不变，只是字节更少。
        pngOptimize_ = ParamCard::makeCheck(
            ImProcessPage::tr("使用 OptiPNG 优化 PNG 文件"),
            ImProcessPage::tr("PNG 写完再用 OptiPNG 重压一遍：像素与透明区完全不变，只把体积压小"));
        card->addWidget(pngOptimize_);

        pngOptimizeLevel_ = makeEnumCombo(
            {{QStringLiteral("1"), 1},
             {ImProcessPage::tr("2 (推荐)"), 2},
             {QStringLiteral("3"), 3},
             {QStringLiteral("4"), 4},
             {QStringLiteral("5"), 5},
             {QStringLiteral("6"), 6},
             {QStringLiteral("7"), 7}});
        pngOptimizeLevel_->setCurrentIndex(pngOptimizeLevel_->findData(algo::kDefaultPngOptimizeLevel));
        pngOptimizeLevel_->setAccessibleName(ImProcessPage::tr("OptiPNG 优化等级"));
        pngOptimizeLevel_->setToolTip(
            ImProcessPage::tr("1 最快，7 压缩最强；大图更慢"));
        auto *levelLabel = new QLabel(ImProcessPage::tr("等级："));
        ParamCard::hugLabel(levelLabel);
        pngOptimizeLevelLabel_ = levelLabel;
        auto *levelRow = card->addRowLayout(4);
        levelRow->addSpacing(20);   // 与勾选框的指示器对齐，视觉上挂在 OptiPNG 那一条下面
        levelRow->addWidget(levelLabel);
        levelRow->addWidget(pngOptimizeLevel_);
        levelRow->addStretch(1);

        jpegOptimize_ = ParamCard::makeCheck(
            ImProcessPage::tr("优化 JPEG 压缩"),
            ImProcessPage::tr("JPEG 写完再重排一遍熵编码表（Huffman）：像素与元数据完全不变，只把体积压小"));
        card->addWidget(jpegOptimize_);

        formatHint_ = card->addHint(QString());
        formatHint_->setWordWrap(true);
    }

    {
        auto *card = addCard(ImProcessPage::tr("定位"));

        auto *actionLabel = new QLabel(ImProcessPage::tr("操作："));
        auto *destLabel = new QLabel(ImProcessPage::tr("输出目录："));
        ParamCard::hugLabel(actionLabel);
        ParamCard::hugLabel(destLabel);
        const int labelWidth = qMax(actionLabel->sizeHint().width(),
                                    destLabel->sizeHint().width()) + 2;
        actionLabel->setFixedWidth(labelWidth);
        destLabel->setFixedWidth(labelWidth);

        action_ = new QComboBox;
        action_->addItem(ImProcessPage::tr("建立副本"), int(algo::ImAction::Copy));
        action_->addItem(ImProcessPage::tr("替换原件"), int(algo::ImAction::Overwrite));
        action_->addItem(ImProcessPage::tr("调整并移动图像文件到..."), int(algo::ImAction::Move));
        action_->addItem(ImProcessPage::tr("重命名"), int(algo::ImAction::Rename));
        action_->addItem(ImProcessPage::tr("压缩 (ZIP)"), int(algo::ImAction::Zip));
        action_->addItem(ImProcessPage::tr("创建 PDF"), int(algo::ImAction::Pdf));
        action_->setAccessibleName(ImProcessPage::tr("操作"));
        action_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        // 说明逐项挂在条目上（弹层里悬停即见），收起态由 refreshActionHelp 跟着选中项换
        for (int i = 0; i < action_->count(); ++i)
            action_->setItemData(
                i, actionDescription(algo::ImAction(action_->itemData(i).toInt())),
                Qt::ToolTipRole);
        action_->setToolTip(actionDescription(algo::ImAction(action_->itemData(0).toInt())));
        actionHelp_ = makeHelpButton(ImProcessPage::tr("操作将被执行在您的图片上\n")
                                         + action_->toolTip(),
                                     ImProcessPage::tr("操作帮助"));

        dest_ = new QComboBox;
        dest_->setEditable(true);
        dest_->setInsertPolicy(QComboBox::NoInsert);
        dest_->addItem(ImProcessPage::tr("<与原始文件同目录>"));
        dest_->addItem(ImProcessPage::tr("桌面"));
        dest_->addItem(ImProcessPage::tr("自定义目录"));
        dest_->setAccessibleName(ImProcessPage::tr("输出目录"));
        dest_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        dest_->setToolTip(ImProcessPage::tr(
            "内置项或输入路径；相对原图用 .\\ 前缀，ZIP/PDF 可填文件名"));
        dest_->lineEdit()->setPlaceholderText(ImProcessPage::tr("输出目录（相对原图用 .\\ 前缀）"));

        addTargetRow(card, actionLabel, action_, {actionHelp_});
        addTargetRow(card, destLabel, dest_, {});

        // 原版「模板命名」：重命名档才出现在定位卡里，其余动作原版放在高级页签。
        maskLabel_ = new QLabel(ImProcessPage::tr("模板命名："));
        ParamCard::hugLabel(maskLabel_);
        maskLabel_->setFixedWidth(labelWidth);

        mask_ = new QComboBox;
        mask_->setEditable(true);
        mask_->setInsertPolicy(QComboBox::NoInsert);
        mask_->addItem(QStringLiteral("%F (复制)"));
        mask_->addItem(QStringLiteral("%F [%P]"));
        mask_->addItem(QStringLiteral("%F %M-%D-%YYYY"));
        mask_->addItem(QStringLiteral("Image_%N"));
        mask_->setAccessibleName(ImProcessPage::tr("模板命名"));
        mask_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        mask_->lineEdit()->setPlaceholderText(QStringLiteral("%F (复制)"));
        mask_->setToolTip(ImProcessPage::tr("文件名模板；标签见帮助按钮"));
        maskHelp_ = makeHelpButton(ImProcessPage::tr("查看全部标签"), ImProcessPage::tr("模板命名帮助"));

        maskRow_ = new QWidget;
        maskRow_->setObjectName(QStringLiteral("MaskRow"));
        maskRow_->setStyleSheet(QStringLiteral("#MaskRow { background: transparent; }"));
        auto *maskRowLayout = new QHBoxLayout(maskRow_);
        maskRowLayout->setContentsMargins(0, 0, 0, 0);
        maskRowLayout->setSpacing(4);
        maskRowLayout->addWidget(maskLabel_);
        maskRowLayout->addWidget(mask_, 1);
        maskRowLayout->addWidget(maskHelp_);
        card->addRowLayout(4)->addWidget(maskRow_);
        maskRow_->hide();

        keepDate_ = ParamCard::makeCheck(
            ImProcessPage::tr("保留原始的文件日期"),
            ImProcessPage::tr("输出文件沿用源文件的修改时间"));
        keepDate_->setAccessibleName(ImProcessPage::tr("保留原始的文件日期"));
        card->addRowLayout(4)->addWidget(keepDate_);
    }

    // 原版「高级」区的「效果 / 旋转」两页合成一个参数页签（用户口径）：
    // 效果页按原版逐行排开关，旋转页是「旋转图像 + 角度 / 水平 / 垂直」三个勾选。
    addControlTab(ImProcessPage::tr("效果"));
    {
        auto *card = addCard(ImProcessPage::tr("效果"));
        processCards_ << card;

        // 原版效果页逐行顺序（Advanced→Effects 截图 + 反编译 profile 字段偏移）：
        // 添加水印 / 反转颜色 / 转换为灰度 / 深褐色效果 / 边框效果 / 圆边 / 自动增强 /
        // 调整亮度/对比度。水印与边框右侧各一颗参数钮，圆边右侧是像素数字框。
        auto paramButton = [card](const QString &text, const QString &tip,
                                  const QString &icon, const QString &obj) {
            auto *b = new QPushButton(text, card);
            b->setObjectName(obj);
            b->setProperty("compact", true);
            b->setIcon(theme::icon(icon, 14));
            b->setIconSize(QSize(14, 14));
            b->setToolTip(tip);
            b->setAccessibleName(tip);
            b->setCursor(Qt::PointingHandCursor);
            return b;
        };
        auto checkRow = [card](QCheckBox *c) {
            card->addRowLayout(4)->addWidget(c);
        };

        watermarkCheck_ = ParamCard::makeCheck(ImProcessPage::tr("添加水印"),
                                               ImProcessPage::tr("添加自定义水印图案或文字"));
        watermarkBtn_ = paramButton(ImProcessPage::tr("水印"),
                                    ImProcessPage::tr("水印设置"),
                                    QStringLiteral("text"),
                                    QStringLiteral("WatermarkBtn"));
        {
            auto *row = card->addRowLayout(4);
            row->addWidget(watermarkCheck_);
            row->addStretch(1);
            row->addWidget(watermarkBtn_);
        }

        invert_ = ParamCard::makeCheck(ImProcessPage::tr("反转颜色"), QString());
        grayscale_ = ParamCard::makeCheck(ImProcessPage::tr("转换为灰度"), QString());
        sepia_ = ParamCard::makeCheck(ImProcessPage::tr("深褐色效果"), QString());
        checkRow(invert_);
        checkRow(grayscale_);
        checkRow(sepia_);

        borderCheck_ = ParamCard::makeCheck(ImProcessPage::tr("边框效果（画布大小）"),
                                            ImProcessPage::tr("在图像四周加边框，改变画布大小"));
        borderBtn_ = paramButton(ImProcessPage::tr("边框"),
                                 ImProcessPage::tr("边框设置"),
                                 QStringLiteral("corners"),
                                 QStringLiteral("BorderBtn"));
        {
            auto *row = card->addRowLayout(4);
            row->addWidget(borderCheck_);
            row->addStretch(1);
            row->addWidget(borderBtn_);
        }

        roundCheck_ = ParamCard::makeCheck(ImProcessPage::tr("圆边"), QString());
        roundSpin_ = ParamCard::makeSpin(0, 999, 0, ImProcessPage::tr("圆角半径（像素）"));
        roundSpin_->setObjectName(QStringLiteral("RoundSpin"));
        {
            auto *row = card->addRowLayout(4);
            row->addWidget(roundCheck_);
            row->addStretch(1);
            row->addWidget(roundSpin_);
            auto *unit = new QLabel(ImProcessPage::tr("像素"), card);
            row->addWidget(unit);
        }

        autoEnhance_ = ParamCard::makeCheck(ImProcessPage::tr("自动增强"),
                                            ImProcessPage::tr("自动拉色阶，去掉发灰"));
        adjustLevels_ = ParamCard::makeCheck(ImProcessPage::tr("调整亮度/对比度"),
                                             ImProcessPage::tr("勾上后下面两个滑块才生效"));
        checkRow(autoEnhance_);
        checkRow(adjustLevels_);

        const auto bright = card->addSlider(ImProcessPage::tr("亮度"), -100, 100, 0,
                                            [this](int) { applyParamsFromUi(); });
        brightness_ = bright.slider;
        brightnessValue_ = bright.valueLabel;
        const auto contrast = card->addSlider(ImProcessPage::tr("对比度"), -100, 100, 0,
                                              [this](int) { applyParamsFromUi(); });
        contrast_ = contrast.slider;
        contrastValue_ = contrast.valueLabel;
    }
    {
        auto *card = addCard(ImProcessPage::tr("旋转"));
        processCards_ << card;

        rotateEnabled_ = ParamCard::makeCheck(ImProcessPage::tr("旋转图像"), QString());
        rotateEnabled_->setObjectName(QStringLiteral("RotateEnableCheck"));
        rotateEnabled_->setStyleSheet(QStringLiteral(
            "QCheckBox#RotateEnableCheck { min-height:24px; max-height:24px; }"));
        rotate_ = makeEnumCombo({{ImProcessPage::tr("不旋转"), int(algo::ImRotate::None)},
                                 {ImProcessPage::tr("顺时针 90°"), int(algo::ImRotate::Cw90)},
                                 {ImProcessPage::tr("逆时针 90°"), int(algo::ImRotate::Ccw90)},
                                 {ImProcessPage::tr("180°"), int(algo::ImRotate::Half)}});
        auto *rotateRow = card->addRowLayout(4);
        rotateRow->addWidget(rotateEnabled_);
        rotateRow->addSpacing(8);
        rotateRow->addWidget(rotate_, 1);

        flipH_ = ParamCard::makeCheck(ImProcessPage::tr("水平翻转图像"), QString());
        flipV_ = ParamCard::makeCheck(ImProcessPage::tr("垂直翻转图像"), QString());
        card->addRowLayout(4)->addWidget(flipH_);
        card->addRowLayout(4)->addWidget(flipV_);
        // 原版两项互斥；显式成组，避免同父 autoExclusive 把它和别的勾选框串成一组。
        auto *flipGroup = new QButtonGroup(card);
        flipGroup->setExclusive(true);
        flipGroup->addButton(flipH_);
        flipGroup->addButton(flipV_);
    }

    binder_.bindValue("unit",
                      [this] {
                          return int(unitPercent_->isChecked() ? algo::ImUnit::Percent
                                                              : algo::ImUnit::Pixel);
                      },
                      [this](const QVariant &v) {
                          // 同父 autoExclusive 单选不能 setChecked(false)：只勾该勾的那颗
                          const bool pct = algo::ImUnit(v.toInt()) == algo::ImUnit::Percent;
                          (pct ? unitPercent_ : unitPixel_)->setChecked(true);
                      });
    binder_.bind("width", width_);
    binder_.bind("height", height_);
    binder_.bind("scalePercent", scale_);
    binder_.bind("fit", fit_);
    binder_.bind("policy", policy_);
    binder_.bind("filter", filter_);
    binder_.bindValue("format",
                      [this] { return int(chosenFormat()); },
                      [this](const QVariant &v) {
                          // 引擎仍认 Original/Webp/Bmp/Tiff，界面只有 JPEG / PNG ⇒ 一律兜底 JPEG
                          const bool png = algo::ImFormat(v.toInt()) == algo::ImFormat::Png;
                          (png ? formatPng_ : formatJpeg_)->setChecked(true);
                      });
    binder_.bindValue("qualityMode",
                      [this] {
                          return int(qualityRadio_->isChecked() ? algo::ImQualityMode::Quality
                                                                : algo::ImQualityMode::TargetSize);
                      },
                      [this](const QVariant &v) {
                          // 同父 autoExclusive 单选不能 setChecked(false)：只勾该勾的那颗
                          const bool bySize =
                              algo::ImQualityMode(v.toInt()) == algo::ImQualityMode::TargetSize;
                          (bySize ? sizeRadio_ : qualityRadio_)->setChecked(true);
                      });
    binder_.bind("quality", quality_);
    binder_.bind("targetKb", targetKb_);
    binder_.bind("keepOriginalQuality", keepQuality_);
    binder_.bind("progressive", progressive_);
    binder_.bind("pngOptimize", pngOptimize_);
    binder_.bind("pngOptimizeLevel", pngOptimizeLevel_);
    binder_.bind("jpegOptimize", jpegOptimize_);
    binder_.bind("grayscale", grayscale_);
    binder_.bind("sepia", sepia_);
    binder_.bind("invert", invert_);
    binder_.bind("autoEnhance", autoEnhance_);
    binder_.bind("adjustLevels", adjustLevels_);
    binder_.bind("brightness", brightness_);
    binder_.bind("contrast", contrast_);
    binder_.bind("watermarkEnabled", watermarkCheck_);
    binder_.bind("borderEnabled", borderCheck_);
    binder_.bind("roundEdges", roundSpin_);
    // 对话框详情字段直接绑 params_：binder 负责 ini 持久化与回填，对话框只改 params_。
    binder_.bindValue("watermarkMode", &params_.watermarkMode);
    binder_.bindValue("watermarkImageOn", &params_.watermarkImageOn);
    binder_.bindValue("watermarkTextOn", &params_.watermarkTextOn);
    binder_.bindValue("watermarkFile", &params_.watermarkFile);
    binder_.bindValue("watermarkText", &params_.watermarkText);
    binder_.bindValue("watermarkAlpha", &params_.watermarkAlpha);
    binder_.bindValue("watermarkPosition", &params_.watermarkPosition);
    binder_.bindValue("watermarkAngle", &params_.watermarkAngle);
    binder_.bindValue("watermarkOffsetX", &params_.watermarkOffsetX);
    binder_.bindValue("watermarkOffsetY", &params_.watermarkOffsetY);
    binder_.bindValue("watermarkScale", &params_.watermarkScale);
    binder_.bindValue("watermarkResize", &params_.watermarkResize);
    binder_.bindValue("watermarkFontFamily", &params_.watermarkFontFamily);
    binder_.bindValue("watermarkFontSize", &params_.watermarkFontSize);
    binder_.bindValue("watermarkTextColor", &params_.watermarkTextColor);
    binder_.bindValue("watermarkBackground", &params_.watermarkBackground);
    binder_.bindValue("watermarkBold", &params_.watermarkBold);
    binder_.bindValue("watermarkItalic", &params_.watermarkItalic);
    binder_.bindValue("watermarkUnderline", &params_.watermarkUnderline);
    binder_.bindValue("watermarkWordWrap", &params_.watermarkWordWrap);
    binder_.bindValue("watermarkReduceFont", &params_.watermarkReduceFont);
    binder_.bindValue("watermarkFontScale", &params_.watermarkFontScale);
    binder_.bindValue("watermarkShadow", &params_.watermarkShadow);
    binder_.bindValue("watermarkGlow", &params_.watermarkGlow);
    binder_.bindValue("watermarkShadowColor", &params_.watermarkShadowColor);
    binder_.bindValue("watermarkGlowColor", &params_.watermarkGlowColor);
    binder_.bindValue("borderTop", &params_.borderTop);
    binder_.bindValue("borderLeft", &params_.borderLeft);
    binder_.bindValue("borderRight", &params_.borderRight);
    binder_.bindValue("borderBottom", &params_.borderBottom);
    binder_.bindValue("borderUnit", &params_.borderUnit);
    binder_.bindValue("borderColor", &params_.borderColor);
    binder_.bindValue("borderSync", &params_.borderSync);
    binder_.bind("rotateEnabled", rotateEnabled_);
    binder_.bind("rotate", rotate_);
    binder_.bind("flipHorizontal", flipH_);
    binder_.bind("flipVertical", flipV_);
    binder_.bind("action", action_);
    binder_.bindValue("conflict", &params_.conflict);
    binder_.bindValue("keepFileDate", &params_.keepFileDate);
    binder_.bindPath("destination", &destination_, QString());
    binder_.bindValue("nameMask",
                      [this] { return mask_ ? mask_->currentText() : QString(); },
                      [this](const QVariant &v) {
                          if (mask_)
                              mask_->setEditText(v.toString());
                      });
    binder_.bindPath("outDir", &outDir_, QString());
    // 建卡过程中 addControlTab 会把当前页签挪到新建的那页；出厂仍停在「处理设置」。
    if (paramTabs()->count() > 0)
        paramTabs()->setCurrentIndex(0);
}
