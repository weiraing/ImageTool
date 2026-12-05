#include "features/seal/ui/SealPage.h"

// 印章页四型卡片装配（圆/椭/方/私章 + 做旧卡）：自 SealPage.cpp 分片拆出（MosaicPageCards 范式）。
// 主干（骨架/类型栏/接线/绑定/渲染/保存）仍在 SealPage.cpp —— 分片只搬装配代码，成员与接线契约不变。
#include "features/seal/ui/SealPageKit.h"

#include "core/config/AppConfig.h"
#include "ui/ImageCanvas.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QAbstractScrollArea>
#include <QButtonGroup>
#include <QCheckBox>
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
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

using namespace sealui;

void SealPage::buildRoundCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    roundBox_ = box;    // 共享「做旧设置」卡的 reparent 目标
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("主体设置"));

        // 印章正文小类：正文文字/字体/排版参数，只作用于上弧主文字
        mainText_ = new QLineEdit(SealPage::tr("某某有限公司"));
        mainText_->setAccessibleName(SealPage::tr("主文字"));
        card->addRow(SealPage::tr("印章正文"), mainText_);

        // 选择字体独占一行（拉伸填满，私章卡同款）
        fontCombo_ = new QComboBox;
        fontCombo_->setAccessibleName(SealPage::tr("印章字体"));
        fillFontCombo(fontCombo_, personalFonts_);
        card->addRow(SealPage::tr("选择字体"), fontCombo_);

        fontSize_ = ParamCard::makeSpin(8, 200, 44, SealPage::tr("正文字号（像素）"));
        sealStretchSpin(fontSize_);
        charSpacing_ = ParamCard::makeSpin(0, 40, 2, SealPage::tr("额外空隙（像素）"));
        sealStretchSpin(charSpacing_);
        card->addEvenLabeledRow({SealPage::tr("正文尺寸"), SealPage::tr("字距")},
                                {fontSize_, charSpacing_});

        // 字符宽是百分比 ⇒ 滑杆（全宽伸缩，与椭圆章老化强度同款）
        auto *charWRow = card->addRowLayout(6);
        charWRow->addWidget(new QLabel(SealPage::tr("字符宽")));
        const ParamSliderRow charW = card->appendSlider(charWRow, 50, 200, 100, nullptr);
        charWidth_ = charW.slider;
        charWidth_->setAccessibleName(SealPage::tr("主文字字符宽度"));
        charWidth_->setToolTip(SealPage::tr("字形横向拉伸 %"));

        // 夹角 | 边距（主文字到外环圈的距离）两等分；原版 偏移/水平移/上下移 三参数已按用户要求拆除
        arcAngle_ = ParamCard::makeSpin(30, 360, 240, SealPage::tr("主文字弧覆盖的总角度"));
        arcAngle_->setSuffix(QStringLiteral("°"));
        sealStretchSpin(arcAngle_);
        textMargin_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("主文字到外环距离"));
        sealStretchSpin(textMargin_);
        card->addEvenLabeledRow({SealPage::tr("夹角"), SealPage::tr("边距")},
                                {arcAngle_, textMargin_});

        card->addSeparator();

        // 下弧文字小类：文字独占一行 + 字号|字距|字宽 三等分 + 中心位移半行（与附文同
        // 像素口径）；位置锚定环底内侧，不随附文堆叠或正文参数移动
        bottomText_ = new QLineEdit;
        bottomText_->setAccessibleName(SealPage::tr("下弧文字"));
        bottomText_->setToolTip(SealPage::tr("常配对比线"));
        card->addRow(SealPage::tr("下弧文字"), bottomText_);
        bottomSize_ = ParamCard::makeSpin(8, 100, 20, SealPage::tr("下弧文字字号（像素）"));
        sealStretchSpin(bottomSize_);
        bottomSpacing_ = ParamCard::makeSpin(-20, 60, 0, SealPage::tr("0 = 紧排，负 = 重叠"));
        sealStretchSpin(bottomSpacing_);
        bottomCharWidth_ = ParamCard::makeSpin(20, 400, 100, SealPage::tr("下弧文字字符宽度（% 字形横向拉伸）"));
        sealStretchSpin(bottomCharWidth_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("字宽")},
                                {bottomSize_, bottomSpacing_, bottomCharWidth_});
        bottomDist_ = ParamCard::makeSpin(0, 460, 150, SealPage::tr("行中心到章心距离"));
        sealStretchSpin(bottomDist_);
        const auto bottomHalf = card->addSplitHalfRow(true, 8);
        bottomHalf.first->addWidget(new QLabel(SealPage::tr("中心位移")));
        bottomHalf.first->addWidget(bottomDist_, 1);

        card->addSeparator();

        // 对比线小类：贴着下弧文字行两侧（线位移相对其微调），下弧文字为空时按默认间距画
        guideLines_ = ParamCard::makeCheck(SealPage::tr("对比线"),
                                           SealPage::tr("在下弧文字两侧画横线"));
        guideShift_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("正下移 / 负上移"));
        guideShift_->setEnabled(false);
        sealStretchSpin(guideShift_);
        card->addEvenLabeledRow({QString(), SealPage::tr("线位移")},
                                {guideLines_, guideShift_});

        guideLineLength_ = ParamCard::makeSpin(0, 300, 70, SealPage::tr("0 = 不画"));
        guideLineWidth_ = ParamCard::makeSpin(1, 20, 2, SealPage::tr("对比线线宽（像素）"));
        guideLineLength_->setEnabled(false);   // 出厂未勾选，勾上后由 toggled 联动启用
        guideLineWidth_->setEnabled(false);
        sealStretchSpin(guideLineLength_);
        sealStretchSpin(guideLineWidth_);
        card->addEvenLabeledRow({SealPage::tr("线长"), SealPage::tr("线宽")},
                                {guideLineLength_, guideLineWidth_});
    }
    {
        // 附文设置卡：附文一/二/三逐条独立参数，与主体/内环互不影响
        auto *card = addStackCard(box, SealPage::tr("附文设置"));

        // 附文一/二/三各自成块（逐条独立参数）：行1 附文N ☐ + 内容（不等分：开关窄、内容拉伸）；
        // 行2 字号|字距|字宽 三等分；行3 排列（弧形/水平，独立容器保证三组互斥）| 中心位移 两等分。
        // 开关未勾 ⇒ 该块全部置灰且不渲染
        rider1On_ = ParamCard::makeCheck(SealPage::tr("附文一"), SealPage::tr("启用附文一"));
        rider1On_->setChecked(true);
        rider1_ = new QLineEdit(SealPage::tr("附文一"));
        rider1_->setAccessibleName(SealPage::tr("附文一"));
        {
            auto *row = card->addRowLayout(6);
            row->addWidget(rider1On_);
            row->addWidget(new QLabel(SealPage::tr("内容")));
            row->addWidget(rider1_, 1);
        }
        rider1Size_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("附文一的字号（像素）"));
        sealStretchSpin(rider1Size_);
        rider1Spacing_ = ParamCard::makeSpin(-20, 60, 0, SealPage::tr("0 = 紧排，负 = 重叠"));
        sealStretchSpin(rider1Spacing_);
        rider1CharWidth_ = ParamCard::makeSpin(20, 400, 100, SealPage::tr("附文一字符宽度（% 字形横向拉伸）"));
        sealStretchSpin(rider1CharWidth_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("字宽")},
                                {rider1Size_, rider1Spacing_, rider1CharWidth_});

        rider1Arc_ = new QRadioButton(SealPage::tr("弧形"));
        rider1Parallel_ = new QRadioButton(SealPage::tr("水平"));
        rider1Parallel_->setChecked(true);   // 出厂 = 水平（原版渲染口径）
        auto *rider1Lay = new QWidget;       // 独立父级 ⇒ 三个附文的单选各自成组
        auto *rider1LayL = new QHBoxLayout(rider1Lay);
        rider1LayL->setContentsMargins(0, 0, 0, 0);
        rider1LayL->setSpacing(4);
        rider1LayL->addWidget(rider1Arc_);
        rider1LayL->addWidget(rider1Parallel_);
        rider1LayL->addStretch(1);
        rider1Dist_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("弧形=半径偏移；水平=上下"));
        sealStretchSpin(rider1Dist_);
        const auto halves1 = card->addSplitHalfRow(true, 8);
        halves1.first->addWidget(new QLabel(SealPage::tr("排列")));
        halves1.first->addWidget(rider1Lay, 1);
        halves1.second->addWidget(new QLabel(SealPage::tr("中心位移")));
        halves1.second->addWidget(rider1Dist_, 1);

        card->addSeparator();

        rider2On_ = ParamCard::makeCheck(SealPage::tr("附文二"), SealPage::tr("启用附文二"));
        rider2On_->setChecked(true);
        rider2_ = new QLineEdit(SealPage::tr("附文二"));
        rider2_->setAccessibleName(SealPage::tr("附文二"));
        {
            auto *row = card->addRowLayout(6);
            row->addWidget(rider2On_);
            row->addWidget(new QLabel(SealPage::tr("内容")));
            row->addWidget(rider2_, 1);
        }
        rider2Size_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("附文二的字号（像素）"));
        sealStretchSpin(rider2Size_);
        rider2Spacing_ = ParamCard::makeSpin(-20, 60, 0, SealPage::tr("0 = 紧排，负 = 重叠"));
        sealStretchSpin(rider2Spacing_);
        rider2CharWidth_ = ParamCard::makeSpin(20, 400, 100, SealPage::tr("附文二字符宽度（% 字形横向拉伸）"));
        sealStretchSpin(rider2CharWidth_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("字宽")},
                                {rider2Size_, rider2Spacing_, rider2CharWidth_});

        rider2Arc_ = new QRadioButton(SealPage::tr("弧形"));
        rider2Parallel_ = new QRadioButton(SealPage::tr("水平"));
        rider2Parallel_->setChecked(true);   // 出厂 = 水平（原版渲染口径）
        auto *rider2Lay = new QWidget;       // 独立父级 ⇒ 三个附文的单选各自成组
        auto *rider2LayL = new QHBoxLayout(rider2Lay);
        rider2LayL->setContentsMargins(0, 0, 0, 0);
        rider2LayL->setSpacing(4);
        rider2LayL->addWidget(rider2Arc_);
        rider2LayL->addWidget(rider2Parallel_);
        rider2LayL->addStretch(1);
        rider2Dist_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("弧形=半径偏移；水平=上下"));
        sealStretchSpin(rider2Dist_);
        const auto halves2 = card->addSplitHalfRow(true, 8);
        halves2.first->addWidget(new QLabel(SealPage::tr("排列")));
        halves2.first->addWidget(rider2Lay, 1);
        halves2.second->addWidget(new QLabel(SealPage::tr("中心位移")));
        halves2.second->addWidget(rider2Dist_, 1);

        card->addSeparator();

        rider3On_ = ParamCard::makeCheck(SealPage::tr("附文三"), SealPage::tr("启用附文三"));
        rider3On_->setChecked(true);
        rider3_ = new QLineEdit(SealPage::tr("公司财务章"));
        rider3_->setAccessibleName(SealPage::tr("附文三"));
        {
            auto *row = card->addRowLayout(6);
            row->addWidget(rider3On_);
            row->addWidget(new QLabel(SealPage::tr("内容")));
            row->addWidget(rider3_, 1);
        }
        rider3Size_ = ParamCard::makeSpin(8, 100, 24, SealPage::tr("附文三的字号（像素）"));
        sealStretchSpin(rider3Size_);
        rider3Spacing_ = ParamCard::makeSpin(-20, 60, 0, SealPage::tr("0 = 紧排，负 = 重叠"));
        sealStretchSpin(rider3Spacing_);
        rider3CharWidth_ = ParamCard::makeSpin(20, 400, 100, SealPage::tr("附文三字符宽度（% 字形横向拉伸）"));
        sealStretchSpin(rider3CharWidth_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("字宽")},
                                {rider3Size_, rider3Spacing_, rider3CharWidth_});

        rider3Arc_ = new QRadioButton(SealPage::tr("弧形"));
        rider3Parallel_ = new QRadioButton(SealPage::tr("水平"));
        rider3Parallel_->setChecked(true);   // 出厂 = 水平（原版渲染口径）
        auto *rider3Lay = new QWidget;       // 独立父级 ⇒ 三个附文的单选各自成组
        auto *rider3LayL = new QHBoxLayout(rider3Lay);
        rider3LayL->setContentsMargins(0, 0, 0, 0);
        rider3LayL->setSpacing(4);
        rider3LayL->addWidget(rider3Arc_);
        rider3LayL->addWidget(rider3Parallel_);
        rider3LayL->addStretch(1);
        rider3Dist_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("弧形=半径偏移；水平=上下"));
        sealStretchSpin(rider3Dist_);
        const auto halves3 = card->addSplitHalfRow(true, 8);
        halves3.first->addWidget(new QLabel(SealPage::tr("排列")));
        halves3.first->addWidget(rider3Lay, 1);
        halves3.second->addWidget(new QLabel(SealPage::tr("中心位移")));
        halves3.second->addWidget(rider3Dist_, 1);
    }
    {
        // 内环设置卡（用户版式）：内环文字整行；内环 ☐|厚度|距离 与 字号|字距|加粗 两个
        // 三等分行；旋转角度占半行（0~180°，整段文字绕章心旋转）。距离 = 文字中心到章心的
        // 距离（绝对量，与下弧中心位移同口径），跨度按字宽自动推导——不设夹角/偏移参数
        auto *card = addStackCard(box, SealPage::tr("内环设置"));

        innerText_ = new QLineEdit(SealPage::tr("版权所有"));
        innerText_->setAccessibleName(SealPage::tr("内环文字"));
        innerText_->setToolTip(SealPage::tr("勾「内环」后显示"));
        innerText_->setObjectName(QStringLiteral("SealInnerText"));
        card->addRow(SealPage::tr("内环文字"), innerText_);

        innerRing_ = ParamCard::makeCheck(QString(), SealPage::tr("在主文字内侧加一圈细环"));
        innerRingWidth_ = ParamCard::makeSpin(1, 20, 2, SealPage::tr("内环环线的粗细（像素）"));
        sealStretchSpin(innerRingWidth_);
        innerRadius_ = ParamCard::makeSpin(0, 460, 71, SealPage::tr("0~章半径"));
        sealStretchSpin(innerRadius_);
        card->addEvenLabeledRow({SealPage::tr("内环"), SealPage::tr("厚度"), SealPage::tr("半径")},
                                {innerRing_, innerRingWidth_, innerRadius_});

        innerFontSize_ = ParamCard::makeSpin(8, 100, 18, SealPage::tr("内环文字字号（像素）"));
        sealStretchSpin(innerFontSize_);
        innerSpacing_ = ParamCard::makeSpin(-20, 60, 2, SealPage::tr("0 = 紧排，负 = 重叠"));
        sealStretchSpin(innerSpacing_);
        innerBold_ = ParamCard::makeCheck(QString(), SealPage::tr("内环文字加粗"));
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字距"), SealPage::tr("加粗")},
                                {innerFontSize_, innerSpacing_, innerBold_});

        // 位置（内环内上弧/下弧，独立父级成组，出厂下弧）| 距离（距心距离）两等分
        innerPosTop_ = new QRadioButton(SealPage::tr("上弧"));
        innerPosBottom_ = new QRadioButton(SealPage::tr("下弧"));
        innerPosBottom_->setChecked(true);
        innerPosBox_ = new QWidget;
        auto *posLay = new QHBoxLayout(innerPosBox_);
        posLay->setContentsMargins(0, 0, 0, 0);
        posLay->setSpacing(4);
        posLay->addWidget(innerPosTop_);
        posLay->addWidget(innerPosBottom_);
        posLay->addStretch(1);
        const auto posHalf = card->addSplitHalfRow(true, 8);
        posHalf.first->addWidget(new QLabel(SealPage::tr("位置")));
        posHalf.first->addWidget(innerPosBox_, 1);
        innerDist_ = ParamCard::makeSpin(0, 460, 60, SealPage::tr("文字中心到章心距离"));
        sealStretchSpin(innerDist_);
        posHalf.second->addWidget(new QLabel(SealPage::tr("距离")));
        posHalf.second->addWidget(innerDist_, 1);

        // 门禁按 objectName 找内环依赖控件（sealwiregate F 节），重排后仍要挂上
        innerRing_->setObjectName(QStringLiteral("SealInnerRing"));
        innerRingWidth_->setObjectName(QStringLiteral("SealInnerRingWidth"));
        innerFontSize_->setObjectName(QStringLiteral("SealInnerFontSize"));
        innerBold_->setObjectName(QStringLiteral("SealInnerBold"));
        innerSpacing_->setObjectName(QStringLiteral("SealInnerSpacing"));
        innerPosBox_->setObjectName(QStringLiteral("SealInnerPosition"));
        innerDist_->setObjectName(QStringLiteral("SealInnerDist"));
    }
    {
        auto *card = addStackCard(box, SealPage::tr("图案与样式"));

        addSealColorRow(card, rColorSwatches_, SealPage::tr("印章颜色"),
                        int(seal::Shape::Round), [this](int shapeIdx, int i) { onSealColorClicked(shapeIdx, i); });

        // 中心图案（下拉）| 图案大小（% 滑杆）两等分
        centerCombo_ = new QComboBox;
        centerCombo_->setAccessibleName(SealPage::tr("中心图案"));
        centerCombo_->setToolTip(SealPage::tr("按印章色染色"));
        centerCombo_->setIconSize(QSize(24, 24));
        for (int i = 0; i < kPatternCount; ++i) {
            centerCombo_->addItem(SealPage::tr(kPatternNames[i]), i);
            const QString file = QStringLiteral("%1/p%2.png")
                                     .arg(patternDir_)
                                     .arg(i, 2, 10, QLatin1Char('0'));
            if (QFileInfo::exists(file)) {
                // 下拉图标染成经典红（原工具红色 ImageList 的观感）；预览按当前印章色实时染
                const QImage tile(file);
                if (!tile.isNull())
                    centerCombo_->setItemIcon(
                        i, QPixmap::fromImage(
                               seal::tintPatternTile(tile, QColor(0xE6, 0x00, 0x12))));
            }
        }
        centerCombo_->addItem(SealPage::tr("自定义图片"), kPatternImageSentinel);
        centerCombo_->setCurrentIndex(centerCombo_->findData(0));   // 出厂默认 = 首项实心五角星
        ui::hugCombo(centerCombo_, 64);

        // 图案大小滑杆 + 值标签包一层透明容器再进等分行（collect/几何断言按行收集）
        auto *sizeBox = new QWidget;
        sizeBox->setObjectName(QStringLiteral("ActionRow"));
        auto *sizeLay = new QHBoxLayout(sizeBox);
        sizeLay->setContentsMargins(0, 0, 0, 0);
        sizeLay->setSpacing(4);
        const ParamSliderRow centerSz = card->appendSlider(sizeLay, 10, 100, 50, nullptr);
        centerSize_ = centerSz.slider;
        centerSize_->setAccessibleName(SealPage::tr("中心图案大小"));
        centerSize_->setToolTip(SealPage::tr("占半径比例 %"));
        card->addEvenLabeledRow({SealPage::tr("中心图案"), SealPage::tr("图案大小")},
                                {centerCombo_, sizeBox});

        centerImgBtn_ = theme::glyphButton(QStringLiteral("image"), SealPage::tr("导入图片…"));
        centerImgBtn_->setAccessibleName(SealPage::tr("导入中心图片"));
        centerImgBtn_->setToolTip(SealPage::tr("选自定义图片后导入"));
        clearImgBtn_ = theme::glyphButton(QStringLiteral("clear"), SealPage::tr("删除导入"),
                                          SealPage::tr("清掉已导入的中心图片"));
        clearImgBtn_->setAccessibleName(SealPage::tr("删除中心图片"));
        card->addEvenRow({centerImgBtn_, clearImgBtn_}, 5);
        refreshCenterImageEnabled();

        card->addSeparator();

        // 印章厚度 | 双外环 两等分（左半厚度、右半开关）
        ringWidth_ = ParamCard::makeSpin(1, 30, 6, SealPage::tr("外环的线宽（像素）"));
        sealStretchSpin(ringWidth_);
        doubleRing_ = ParamCard::makeCheck(SealPage::tr("双外环"), SealPage::tr("外环再加一圈细环"));
        card->addEvenLabeledRow({SealPage::tr("印章厚度"), QString()},
                                {ringWidth_, doubleRing_});

        // 印章宽度|高度（% 画布，小于 100 = 椭圆章）两等分
        roundW_ = ParamCard::makeSpin(20, 100, 100, SealPage::tr("印章宽度（% 画布，小于 100 = 椭圆章）"));
        sealStretchSpin(roundW_);
        roundH_ = ParamCard::makeSpin(20, 100, 100, SealPage::tr("印章高度（% 画布，小于 100 = 椭圆章）"));
        sealStretchSpin(roundH_);
        card->addEvenLabeledRow({SealPage::tr("印章宽度"), SealPage::tr("印章高度")},
                                {roundW_, roundH_});

        // 输出行统一口径：一行三组
        rWidth_ = ParamCard::makeSpin(100, 2000, 420, SealPage::tr("输出图片宽度（像素）"));
        sealStretchSpin(rWidth_);
        rHeight_ = ParamCard::makeSpin(100, 2000, 420, SealPage::tr("输出图片高度（像素）"));
        sealStretchSpin(rHeight_);
        rDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("Word 按物理尺寸插入"));
        sealStretchSpin(rDpi_);
        card->addEvenLabeledRow({SealPage::tr("宽度"), SealPage::tr("高度"), SealPage::tr("输出 DPI")},
                                {rWidth_, rHeight_, rDpi_});

    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

// 圆/椭/方各建一套独立「做旧设置」卡：参数互不共享，切 tab 各读各的值。
// 老化（applyAging：油墨擦除/加深 + 空白噪渍 + 噪线）与斑点腐蚀（applySpotAging
// drawstamp maker 口径圆形擦除斑）两效果可叠加；开关置灰联动。
void SealPage::buildAgingCards()
{
    buildAgingCard(aging_[0]);   // 圆
    buildAgingCard(aging_[2]);   // 椭
    buildAgingCard(aging_[1]);   // 方
    roundBox_->insertWidget(roundBox_->count() - 1, aging_[0].card);
    ellipseBox_->insertWidget(ellipseBox_->count() - 1, aging_[2].card);
    squareBox_->insertWidget(squareBox_->count() - 1, aging_[1].card);
}

void SealPage::buildAgingCard(AgingWidgets &w)
{
    // mm 精度小数框（drawstamp 参数口径：宽度/长度/概率都是小数滑杆）。
    // ⚠️ 不钉宽：等分行三等分后输入框填满本格（与附文/下弧行的 spin 同口径），钉宽必越邻格。
    const auto makeDSpin = [](double lo, double hi, double val, int dec, double step,
                              const QString &tip) {
        auto *spin = new QDoubleSpinBox;
        spin->setRange(lo, hi);
        spin->setValue(val);
        spin->setDecimals(dec);
        spin->setSingleStep(step);
        spin->setToolTip(tip);
        return spin;
    };

    w.card = new ParamCard(SealPage::tr("做旧设置"));
    w.card->setMinimumWidth(kCardMinWidth);

    // 老化（applyAging 站方 applyRoughEffect 口径）与斑点（applySpotAging drawstamp 口径）
    w.aging = ParamCard::makeCheck(SealPage::tr("老化"), SealPage::tr("擦除+噪渍+噪线"));
    w.level = ParamCard::makeSpin(0, 100, 55, SealPage::tr("老化强度"));
    sealStretchSpin(w.level);
    w.card->addEvenLabeledRow({QString(), SealPage::tr("强度")}, {w.aging, w.level});

    w.spot = ParamCard::makeCheck(SealPage::tr("斑点"), SealPage::tr("圆形腐蚀斑"));
    w.spotLevel = ParamCard::makeSpin(0, 100, 50, SealPage::tr("越高越密"));
    sealStretchSpin(w.spotLevel);
    w.card->addEvenLabeledRow({QString(), SealPage::tr("强度")}, {w.spot, w.spotLevel});

    w.card->addSeparator();

    // 毛边（applyRoughEdge drawstamp 口径）：边界擦除斑 —— 开关|宽度|高度 + 概率|偏移|点数
    w.rough = ParamCard::makeCheck(SealPage::tr("毛边"), SealPage::tr("边界咬出缺口"));
    w.roughWidth = makeDSpin(0.05, 0.5, 0.2, 2, 0.05, SealPage::tr("基础斑径（mm）"));
    w.roughHeight = makeDSpin(0.1, 5.0, 5.0, 1, 0.1, SealPage::tr("次级随机深度"));
    w.card->addEvenLabeledRow({QString(), SealPage::tr("宽度"), SealPage::tr("高度")},
                              {w.rough, w.roughWidth, w.roughHeight});
    w.roughProb = makeDSpin(0.0, 1.0, 0.3, 2, 0.05, SealPage::tr("值越大缺口越少"));
    w.roughShift = makeDSpin(-10.0, 10.0, 0.0, 1, 0.5, SealPage::tr("0=咬半齿，正=向外"));
    w.roughPoints = ParamCard::makeSpin(100, 1000, 360, SealPage::tr("沿边界等分采样数"));
    sealStretchSpin(w.roughPoints);
    w.card->addEvenLabeledRow({SealPage::tr("概率"), SealPage::tr("偏移"), SealPage::tr("点数")},
                              {w.roughProb, w.roughShift, w.roughPoints});

    w.card->addSeparator();

    // 防伪纹路（applySecurityPattern drawstamp 口径）：环切向擦除短线 = 刻痕断口
    w.sec = ParamCard::makeCheck(SealPage::tr("纹路"), SealPage::tr("防伪刻痕断口"));
    w.secCount = ParamCard::makeSpin(1, 50, 5, SealPage::tr("纹路数量"));
    sealStretchSpin(w.secCount);
    w.secLength = makeDSpin(0.5, 8.0, 3.0, 1, 0.5, SealPage::tr("纹路长度（mm）"));
    w.card->addEvenLabeledRow({QString(), SealPage::tr("数量"), SealPage::tr("长度")},
                              {w.sec, w.secCount, w.secLength});
    w.secWidth = makeDSpin(0.05, 1.0, 0.15, 2, 0.05, SealPage::tr("擦除线粗细（mm）"));
    w.secAngle = makeDSpin(0.0, 90.0, 40.0, 0, 5.0, SealPage::tr("相对切向抖动幅度"));
    w.card->addEvenLabeledRow({SealPage::tr("纹路宽度"), SealPage::tr("角度范围")},
                              {w.secWidth, w.secAngle});
}

void SealPage::buildSquareCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    squareBox_ = box;    // 共享「做旧设置」卡的 reparent 目标
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("印章正文"));

        sqText_ = new QLineEdit(SealPage::tr("特普朗印"));
        sqText_->setAccessibleName(SealPage::tr("方形章正文"));
        sqText_->setToolTip(SealPage::tr("2~4 字两列、5~9 字三列"));
        card->addRow(SealPage::tr("印章文字"), sqText_);

        sqFontSize_ = ParamCard::makeSpin(0, 200, 0, SealPage::tr("0 = 按格子适配"));
        sqFontSize_->setFixedWidth(kSpinWidth);
        sqFontCombo_ = new QComboBox;
        sqFontCombo_->setAccessibleName(SealPage::tr("方形章字体"));
        // 站方方形章字体单：系统四体钉头 + 打包书法/篆隶按站方下拉顺序（缺文件的自动不出现）
        sqFontCombo_->addItem(SealPage::tr("宋体"), QStringLiteral("宋体"));
        sqFontCombo_->addItem(SealPage::tr("楷体"), QStringLiteral("楷体"));
        sqFontCombo_->addItem(SealPage::tr("黑体"), QStringLiteral("黑体"));
        sqFontCombo_->addItem(SealPage::tr("仿宋"), QStringLiteral("仿宋"));
        static constexpr const char *kSquareFontOrder[] = {
            "马善政楷书", "刘建毛草", "龙藏行书", "志莽行草", "峄山碑篆", "青柳隶书",
            "崇羲小篆", "说文解字篆", "中山王篆", "霞鹜篆书",
            "ZCOOL小薇体", "KleeOne手写体", "Shippori古典明朝体", "ZenAntique古印刷体",
        };
        QVector<bool> used(personalFonts_.size(), false);
        for (const char *name : kSquareFontOrder) {
            for (int i = 0; i < personalFonts_.size(); ++i) {
                if (!used[i] && personalFonts_[i].first == QLatin1String(name)) {
                    used[i] = true;
                    sqFontCombo_->addItem(personalFonts_[i].first, personalFonts_[i].second);
                }
            }
        }
        for (int i = 0; i < personalFonts_.size(); ++i) {
            if (!used[i])
                sqFontCombo_->addItem(personalFonts_[i].first, personalFonts_[i].second);
        }
        sqFontCombo_->setCurrentIndex(0);   // 出厂钉「宋体」（站方默认，paramgate 契约稳定）
        ui::hugCombo(sqFontCombo_, 60);
        card->addPairRowContent(SealPage::tr("字号"), sqFontSize_, SealPage::tr("字体"), sqFontCombo_);

        addSealColorRow(card, sqColorSwatches_, SealPage::tr("方形章颜色"),
                        int(seal::Shape::Square), [this](int shapeIdx, int i) { onSealColorClicked(shapeIdx, i); });
    }
    {
        auto *card = addStackCard(box, SealPage::tr("边框与输出"));

        // 边框组一行三等分 + 尺寸|输出 DPI 一行两等分（用户版式；双线边框开关独行行首）
        sqDouble_ = ParamCard::makeCheck(SealPage::tr("双线边框"), SealPage::tr("外边线内再加一圈内边线"));
        sqDouble_->setChecked(true);
        {
            auto *dblRow = card->addRowLayout(6);
            dblRow->addWidget(sqDouble_);
        }
        sqOuter_ = ParamCard::makeSpin(1, 10, 4, SealPage::tr("外边线宽（像素）"));
        sealStretchSpin(sqOuter_);
        sqInner_ = ParamCard::makeSpin(0, 5, 1, SealPage::tr("0 = 不画内线"));
        sealStretchSpin(sqInner_);
        sqGap_ = ParamCard::makeSpin(0, 30, 3, SealPage::tr("与外边线间距"));
        sealStretchSpin(sqGap_);
        card->addEvenLabeledRow({SealPage::tr("外边线"), SealPage::tr("内边线"), SealPage::tr("双线间距")},
                                {sqOuter_, sqInner_, sqGap_});

        // 尺寸档位（站方 180~400px 下拉）：画布 = 尺寸+20（印面四周 10px 透明 padding）。
        // 与私章同款：宽高 spin 隐藏保活喂 binder（ini 契约键不减），挂到页上不进布局
        sqSize_ = new QComboBox;
        sqSize_->setAccessibleName(SealPage::tr("方形章尺寸"));
        sqSize_->setToolTip(SealPage::tr("画布 = 尺寸 + 20"));
        sqSize_->addItem(SealPage::tr("自定义"), -1);
        for (int size : {180, 200, 220, 240, 280, 320, 400})
            sqSize_->addItem(SealPage::tr("%1 px").arg(size), size);
        sqSize_->setCurrentIndex(sqSize_->findData(240));   // 出厂 = 240（站方表单默认）
        ui::hugCombo(sqSize_, 64);
        sqWidth_ = ParamCard::makeSpin(100, 2000, 260, SealPage::tr("输出图片宽度（像素）"));
        sqHeight_ = ParamCard::makeSpin(100, 2000, 260, SealPage::tr("输出图片高度（像素）"));
        sqWidth_->setParent(this);
        sqHeight_->setParent(this);
        sqWidth_->hide();
        sqHeight_->hide();

        sqDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("Word 按物理尺寸插入"));
        sealStretchSpin(sqDpi_);
        card->addEvenLabeledRow({SealPage::tr("尺寸"), SealPage::tr("输出 DPI")}, {sqSize_, sqDpi_});
    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

void SealPage::buildEllipseCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    ellipseBox_ = box;    // 共享「做旧设置」卡的 reparent 目标
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("外圈与中心"));

        eCompany_ = new QLineEdit(SealPage::tr("上海科技有限责任公司"));
        eCompany_->setAccessibleName(SealPage::tr("椭圆章外圈文字"));
        eCompany_->setToolTip(SealPage::tr("建议 ≤12 字"));
        card->addRow(SealPage::tr("公司名称"), eCompany_);

        eCompanySize_ = ParamCard::makeSpin(8, 100, 26, SealPage::tr("外圈文字字号（像素）"));
        sealStretchSpin(eCompanySize_);
        eCompanySpacing_ = ParamCard::makeSpin(0, 60, 18, SealPage::tr("外圈文字间距（像素）"));
        sealStretchSpin(eCompanySpacing_);
        eCompanyMargin_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("相对外环内缩"));
        sealStretchSpin(eCompanyMargin_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("字间距"), SealPage::tr("边距")},
                                {eCompanySize_, eCompanySpacing_, eCompanyMargin_});

        card->addSeparator();

        eCenterType_ = new QComboBox;
        eCenterType_->setAccessibleName(SealPage::tr("椭圆章中心内容"));
        eCenterType_->addItem(SealPage::tr("★ 五角星"), int(seal::EllipseCenter::Star));
        eCenterType_->addItem(SealPage::tr("自定义文字"), int(seal::EllipseCenter::Text));
        eCenterType_->addItem(SealPage::tr("无"), int(seal::EllipseCenter::None));
        ui::hugCombo(eCenterType_, 64);
        eCenterSize_ = ParamCard::makeSpin(10, 100, 50, SealPage::tr("五角星半径=大小×0.5"));
        sealStretchSpin(eCenterSize_);
        card->addEvenLabeledRow({SealPage::tr("中心内容"), SealPage::tr("大小")},
                                {eCenterType_, eCenterSize_});

        eCenterText_ = new QLineEdit;
        eCenterText_->setAccessibleName(SealPage::tr("椭圆章中心文字"));
        eCenterText_->setPlaceholderText(SealPage::tr("选「自定义文字」后填写"));
        eCenterText_->setEnabled(false);
        card->addRow(SealPage::tr("中心文字"), eCenterText_);

        eCenterOffsetY_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("正下移 / 负上移"));
        sealStretchSpin(eCenterOffsetY_);
        eCenterOffsetX_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("正右移 / 负左移"));
        sealStretchSpin(eCenterOffsetX_);
        card->addEvenLabeledRow({SealPage::tr("上下偏移"), SealPage::tr("左右偏移")},
                                {eCenterOffsetY_, eCenterOffsetX_});
    }
    {
        auto *card = addStackCard(box, SealPage::tr("章名与防伪码"));

        eStampName_ = new QLineEdit(SealPage::tr("发票专用章"));
        eStampName_->setAccessibleName(SealPage::tr("椭圆章章名"));
        eStampName_->setToolTip(SealPage::tr("留空则不显示"));
        card->addRow(SealPage::tr("章名"), eStampName_);

        eStampNameSize_ = ParamCard::makeSpin(8, 100, 20, SealPage::tr("章名字号（像素）"));
        sealStretchSpin(eStampNameSize_);
        eStampNameOffsetY_ = ParamCard::makeSpin(-100, 100, 40, SealPage::tr("正下移 / 负上移"));
        sealStretchSpin(eStampNameOffsetY_);
        eStampNameOffsetX_ = ParamCard::makeSpin(-100, 100, 0, SealPage::tr("正右移 / 负左移"));
        sealStretchSpin(eStampNameOffsetX_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("上下"), SealPage::tr("左右")},
                                {eStampNameSize_, eStampNameOffsetY_, eStampNameOffsetX_});

        card->addSeparator();

        eSecurity_ = new QLineEdit(SealPage::tr("01234567890"));
        eSecurity_->setAccessibleName(SealPage::tr("椭圆章防伪码"));
        eSecurity_->setToolTip(SealPage::tr("留空则不显示"));
        card->addRow(SealPage::tr("防伪码"), eSecurity_);

        eSecuritySize_ = ParamCard::makeSpin(8, 60, 14, SealPage::tr("防伪码字号（像素）"));
        sealStretchSpin(eSecuritySize_);
        eSecuritySpacing_ = ParamCard::makeSpin(0, 40, 2, SealPage::tr("防伪码间距（像素）"));
        sealStretchSpin(eSecuritySpacing_);
        eSecurityMargin_ = ParamCard::makeSpin(0, 40, 4, SealPage::tr("防伪码弧的内缩（像素）"));
        sealStretchSpin(eSecurityMargin_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("间距"), SealPage::tr("边距")},
                                {eSecuritySize_, eSecuritySpacing_, eSecurityMargin_});
    }
    {
        auto *card = addStackCard(box, SealPage::tr("边线与输出"));

        // 一行两参数 = 严格两等分（空名称 = 该半栏只有控件，如「显示内边线」开关）
        eOuterBorder_ = ParamCard::makeSpin(1, 30, 8, SealPage::tr("外边线宽（像素）"));
        sealStretchSpin(eOuterBorder_);
        eShowInner_ = ParamCard::makeCheck(SealPage::tr("显示内边线"), SealPage::tr("外环内侧再加一圈细线"));
        card->addEvenLabeledRow({SealPage::tr("外边线"), QString()},
                                {eOuterBorder_, eShowInner_});

        eInnerBorder_ = ParamCard::makeSpin(1, 20, 1, SealPage::tr("内边线宽（像素）"));
        sealStretchSpin(eInnerBorder_);
        eBorderGap_ = ParamCard::makeSpin(0, 60, 6, SealPage::tr("与外边线间距"));
        sealStretchSpin(eBorderGap_);
        eInnerBorder_->setEnabled(false);
        eBorderGap_->setEnabled(false);
        card->addEvenLabeledRow({SealPage::tr("内边线"), SealPage::tr("间距")},
                                {eInnerBorder_, eBorderGap_});

        card->addSeparator();

        addSealColorRow(card, eColorSwatches_, SealPage::tr("椭圆章颜色"),
                        int(seal::Shape::Ellipse), [this](int shapeIdx, int i) { onSealColorClicked(shapeIdx, i); });

        // 输出行统一口径（与圆形/方形章同款）
        eWidth_ = ParamCard::makeSpin(100, 2000, 320, SealPage::tr("输出图片宽度（像素）"));
        sealStretchSpin(eWidth_);
        eHeight_ = ParamCard::makeSpin(100, 2000, 236, SealPage::tr("输出图片高度（像素）"));
        sealStretchSpin(eHeight_);
        eDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("Word 按物理尺寸插入"));
        sealStretchSpin(eDpi_);
        ParamCard::hugSpinBare(eWidth_);
        ParamCard::hugSpinBare(eHeight_);
        ParamCard::hugSpinBare(eDpi_);
        card->addEvenLabeledRow({SealPage::tr("宽度"), SealPage::tr("高度"), SealPage::tr("输出 DPI")},
                                {eWidth_, eHeight_, eDpi_});
    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}

void SealPage::buildPersonalCards()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(2, 4, 2, 2);
    box->setSpacing(8);
    {
        auto *card = addStackCard(box, SealPage::tr("印面与输出"));

        // 印面模板：4×3 缩略钮阵列（站方同款矩形预览选块，非长条下拉）。
        // ⚠️ 按钮 id 0..11 = 模板号 1..12 = shapes/s01..s12.png（ini 键 pTemplate 语义不变），只许尾部追加。
        static constexpr const char *kTemplateNames[] = {
            "001 随形白文", "002 八角单框",
            "003 随形单框", "004 窄身随形",
            "005 整面白文", "006 四格白文",
            "007 单框朱文", "008 双框四格",
            "009 椭圆白文", "010 随形云纹",
            "011 长条叶形", "012 圆环朱文",
        };
        auto *gridWrap = new QWidget;
        gridWrap->setObjectName(QStringLiteral("ActionRow"));   // 裸容器别吃全局灰底
        auto *grid = new QGridLayout(gridWrap);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(6);
        pTemplateGroup_ = new QButtonGroup(gridWrap);
        pTemplateGroup_->setExclusive(true);
        for (int i = 0; i < 12; ++i) {
            auto *btn = new QPushButton;
            btn->setCheckable(true);
            btn->setChecked(i == 9);   // 出厂 = 010 随形云纹（站方默认）
            btn->setProperty("sealTemplate", true);
            btn->setIconSize(QSize(44, 44));
            btn->setFixedSize(56, 56);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setToolTip(SealPage::tr(kTemplateNames[i]));
            btn->setAccessibleName(SealPage::tr("印面模板 %1").arg(i + 1, 3, 10, QLatin1Char('0')));
            const QString file = QStringLiteral("%1/s%2.png")
                                     .arg(shapesDir_)
                                     .arg(i + 1, 2, 10, QLatin1Char('0'));
            const QImage tile(file);
            if (!tile.isNull()) {
                // 2× 超采样图标（88 画 44），印蜕纹理缩到拇指大小仍可辨
                btn->setIcon(QPixmap::fromImage(
                    tile.scaled(88, 88, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
            } else {
                btn->setText(SealPage::tr("%1").arg(i + 1, 3, 10, QLatin1Char('0')));   // 无资源环境兜底显示编号
            }
            pTemplateGroup_->addButton(btn, i);
            grid->addWidget(btn, i / 4, i % 4);
        }
        card->addRow(SealPage::tr("印面模板"), gridWrap);

        pText_ = new QLineEdit(SealPage::tr("金恩正印"));
        pText_->setAccessibleName(SealPage::tr("私章文字"));
        pText_->setToolTip(SealPage::tr("最多 4 字，右起排布"));
        card->addRow(SealPage::tr("印章文字"), pText_);

        pFontCombo_ = new QComboBox;
        pFontCombo_->setAccessibleName(SealPage::tr("私章字体"));
        pFontCombo_->setToolTip(SealPage::tr("字体放 data/seal/fonts"));
        // 出厂钉「默认字体」第一项（paramgate 契约稳定，见 fillFontCombo 注释）；打包字体按站方下拉顺序列出（缺文件的自动不出现），文件名茎 = 站方显示名。
        pFontCombo_->addItem(SealPage::tr("默认字体"), QString());
        static constexpr const char *kSiteFontOrder[] = {
            "崇羲小篆", "说文解字篆", "峄山碑篆", "中山王篆", "青柳隶书",
            "马善政楷书", "刘建毛草", "龙藏行书", "志莽行草", "霞鹜篆书",
        };
        QVector<bool> used(personalFonts_.size(), false);
        for (const char *name : kSiteFontOrder) {
            for (int i = 0; i < personalFonts_.size(); ++i) {
                if (!used[i] && personalFonts_[i].first == QLatin1String(name)) {
                    used[i] = true;
                    pFontCombo_->addItem(personalFonts_[i].first, personalFonts_[i].second);
                }
            }
        }
        for (int i = 0; i < personalFonts_.size(); ++i) {
            if (!used[i])
                pFontCombo_->addItem(personalFonts_[i].first, personalFonts_[i].second);
        }
        pFontCombo_->addItem(SealPage::tr("楷体"), QStringLiteral("楷体"));
        pFontCombo_->addItem(SealPage::tr("宋体"), QStringLiteral("宋体"));
        pFontCombo_->addItem(SealPage::tr("黑体"), QStringLiteral("黑体"));
        pFontCombo_->setCurrentIndex(0);
        // 选择字体独占一行（不 hug，拉伸填满整行，站方字体名较长）；其后参数两列等分
        card->addRow(SealPage::tr("选择字体"), pFontCombo_);

        // 文字排版一行三等分 + 尺寸|输出 DPI 一行两等分（用户版式；钉宽全去掉防越邻格）
        pFontSize_ = ParamCard::makeSpin(8, 200, 55, SealPage::tr("印章文字字号（像素）"));
        sealStretchSpin(pFontSize_);
        pSpacingX_ = ParamCard::makeSpin(-50, 100, 0, SealPage::tr("正 = 拉开列距"));
        sealStretchSpin(pSpacingX_);
        pSpacingY_ = ParamCard::makeSpin(-50, 100, 10, SealPage::tr("正 = 拉开行距"));
        sealStretchSpin(pSpacingY_);
        card->addEvenLabeledRow({SealPage::tr("字号"), SealPage::tr("左右间距"), SealPage::tr("上下间距")},
                                {pFontSize_, pSpacingX_, pSpacingY_});

        // 尺寸档位（站方 180~400px 下拉）：画布 = 尺寸+24（印蜕四周 12px 呼吸边）。选档即定画布，
        // 宽高不再外露；pWidth_/pHeight_ 两个 spin 保活喂 binder（ini 契约键不减）与渲染，挂到页上不进布局
        pSize_ = new QComboBox;
        pSize_->setAccessibleName(SealPage::tr("私章尺寸"));
        pSize_->setToolTip(SealPage::tr("画布 = 尺寸 + 24"));
        pSize_->addItem(SealPage::tr("自定义"), -1);
        for (int size : {180, 200, 220, 240, 280, 320, 400})
            pSize_->addItem(SealPage::tr("%1 px").arg(size), size);
        pSize_->setCurrentIndex(pSize_->findData(220));   // 出厂 = 220（站方默认）
        ui::hugCombo(pSize_, 64);
        pWidth_ = ParamCard::makeSpin(100, 2000, 244, SealPage::tr("输出图片宽度（像素）"));
        pHeight_ = ParamCard::makeSpin(100, 2000, 244, SealPage::tr("输出图片高度（像素）"));
        pWidth_->setParent(this);
        pHeight_->setParent(this);
        pWidth_->hide();
        pHeight_->hide();

        pDpi_ = ParamCard::makeSpin(72, 500, 96, SealPage::tr("Word 按物理尺寸插入"));
        sealStretchSpin(pDpi_);
        card->addEvenLabeledRow({SealPage::tr("尺寸"), SealPage::tr("输出 DPI")}, {pSize_, pDpi_});

        // 颜色单独一行（平铺色块，末位「自定义」开取色器）——色块行占宽超过半栏，不塞进两列等分
        addSealColorRow(card, pColorSwatches_, SealPage::tr("私章颜色"),
                        int(seal::Shape::Personal),
                        [this](int shapeIdx, int i) { onSealColorClicked(shapeIdx, i); });
    }
    box->addStretch(1);
    typeStack_->addWidget(wrapScroll(page));
}
