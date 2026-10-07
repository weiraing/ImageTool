// 马赛克页的**参数表单**：9 张卡片（画布尺寸 / 镶元与细分 / 颜色与边框 / 变形方式 /
// 匹配与优先级 / 输出位置与格式 / 附加产物 / 性能 / 素材与预设）的控件树在这里搭出来。
//
// 从 MosaicPage.cpp 里分出来的原因很实际：这一千行是**声明式排版**，改布局、调措辞、
// 挪控件都只动这个文件；主干那份是信号接线与运行流程，两边一起改的机会很少。
// 控件指针都是 MosaicPage 的成员（见 MosaicPage.h），这里只负责造出来、摆好、
// 挂上 tooltip —— 读参数、写参数一律在主干（applyParamsFromUi / syncEnabledState）。

#include "features/mosaic/ui/MosaicPage.h"
#include "features/mosaic/ui/MosaicPageKit.h"

#include "core/config/AppConfig.h"
#include "core/io/ImageIO.h"
#include "core/util/Format.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/FolderTreePanel.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

using namespace mosaicui;

namespace {

// 「分辨率」下拉弹层里的档位**带单位**（照抄原版：300 DPI / 50 PPI），
// 但输入框里只放数字 —— 单位由框内右侧的小字后缀单独显示（见 ui::attachUnitSuffix）。
//
// QComboBox 的 itemText 同时喂给「输入框」和「弹层列表」，没有显示/值分离：
//   · 写进 itemText → 输入框也跟着带单位（就变成可编辑内容了，正是要避免的）；
//   · 不写        → 弹层里也看不到单位，档位变成两串看不出区别的数字。
// 所以用 item delegate **只在弹层里**把单位补上（数值和单位都存在 itemData 里）。
//
// ⚠️ QComboBox 平时自己装了一个私有 delegate（QComboBoxDelegate）专门画
//    insertSeparator 加进去的**分隔线**；`setItemDelegate()` 会把它整个换掉，
//    分隔线就凭空消失（只剩一行空白）。所以这里必须**自己把分隔线补回来**。
class ResItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    static bool isSeparator(const QModelIndex &idx)
    {
        return idx.data(Qt::AccessibleDescriptionRole).toString() == QLatin1String("separator");
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        if (isSeparator(idx)) {
            p->save();
            // 用主题的边框色（和弹层自身的边框同一支笔），别用 palette 的 Disabled/Text —— 那条偏黑
            p->setPen(QPen(QColor(Theme::kBorder), 1, Qt::SolidLine));
            const int y = opt.rect.center().y();
            p->drawLine(opt.rect.left() + 4, y, opt.rect.right() - 4, y);
            p->restore();
            return;
        }
        QStyleOptionViewItem o = opt;
        initStyleOption(&o, idx);
        const QVariant u = idx.data(Qt::UserRole + 1);
        if (u.isValid())
            o.text = QStringLiteral("%1 %2").arg(o.text, algo::resUnitName(algo::ResUnit(u.toInt())));
        // 交给当前样式画，选中高亮等表现保持原生
        QStyle *st = o.widget ? o.widget->style() : QApplication::style();
        st->drawControl(QStyle::CE_ItemViewItem, &o, p, o.widget);
    }

    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        // 分隔线只要一条窄行（原生 QComboBoxDelegate 也是这么给的），别占一整行文字高度
        if (isSeparator(idx))
            return QSize(0, 7);
        return QStyledItemDelegate::sizeHint(opt, idx);
    }
};

} // namespace

// ---- Tab1 · 卡片 1：画布尺寸 -------------------------------------------

ParamCard *MosaicPage::buildCanvasCard()
{
    auto *card = params()->addCard(MosaicPage::tr("画布尺寸"));

    // 原版「马赛克图尺寸」下拉共 29 项，这里把 7 个「nnnn 单位」占位收成一个「自定义」
    // （单位交给下面的「尺寸单位」下拉），只留图片档位 → 19 个具名预设 + 自定义。
    paper_ = rangeCombo(int(algo::MosaicPaper::Custom) + 1, [](int i) {
        return algo::paperName(algo::MosaicPaper(i));
    });
    paper_->setCurrentIndex(int(algo::MosaicPaper::A3));   // 原版默认 42×29 cm
    paper_->setAccessibleName(MosaicPage::tr("马赛克图尺寸"));
    paper_->setToolTip(MosaicPage::tr("选一项会同时定下单位与宽高。\n"
                                      "纸张是上限尺寸：画布按源图比例等比装入，不拉伸。"));
    card->addRow(MosaicPage::tr("规格"), paper_);

    sizeW_ = new QDoubleSpinBox;
    sizeW_->setRange(0.1, 200000.0);
    sizeW_->setDecimals(2);
    sizeW_->setValue(42.0);   // A3 的默认值；选「蒙板文件」时不会走 onPaperChanged 回填
    ParamCard::hugSpin(sizeW_);
    sizeW_->setAccessibleName(MosaicPage::tr("宽"));
    sizeH_ = new QDoubleSpinBox;
    sizeH_->setRange(0.1, 200000.0);
    sizeH_->setDecimals(2);
    sizeH_->setValue(29.0);
    ParamCard::hugSpin(sizeH_);
    sizeH_->setAccessibleName(MosaicPage::tr("高"));
    // 「宽 | 高」与下面的「分辨率 | 单位」共用第一列宽度（见函数末尾的 alignPairColumns），
    // 故这里也用 addPairRowContent；两组都在半栏内，用 addPairRow 也能排，但两行第二列会差 16px。
    card->addPairRowContent(MosaicPage::tr("宽"), sizeW_, MosaicPage::tr("高"), sizeH_);

    // 原版 combo#2「分辨率」：11 项，**档位只有数字、单位画在框内右侧**。
    //   300/600/1200/1800 → 分隔线 → 50/100/150/200/300，每组末尾一个「nnn」占位
    //   表示手动输入（选中后清空输入框，单位沿用该组）。
    // ⚠️ 单位**不写进档位文字**：QComboBox 的 itemText 是「显示 + 可编辑」同一套文字，
    //    单位写进去就变成用户可以删改的内容。单位改由 ui::attachUnitSuffix() 画在
    //    框内右侧（小字、淡化、不可编辑），档位只负责「数值 + 属于哪一组」。
    // ⚠️ 旁边**不**放单独的「单位」下拉：留着它只会和档位所在组互相矛盾
    //    （选「1200」（DPI 组）而「单位」显示 PPI）。单位一律由档位所在组决定。
    resolution_ = numCombo({{QStringLiteral("300"), 300, int(algo::ResUnit::Dpi)},
                            {QStringLiteral("600"), 600, int(algo::ResUnit::Dpi)},
                            {QStringLiteral("1200"), 1200, int(algo::ResUnit::Dpi)},
                            {QStringLiteral("1800"), 1800, int(algo::ResUnit::Dpi)},
                            {QStringLiteral("nnn"), kNumCustom, int(algo::ResUnit::Dpi)},
                            {QString(), kNumSep},
                            {QStringLiteral("50"), 50, int(algo::ResUnit::Ppi)},
                            {QStringLiteral("100"), 100, int(algo::ResUnit::Ppi)},
                            {QStringLiteral("150"), 150, int(algo::ResUnit::Ppi)},
                            {QStringLiteral("200"), 200, int(algo::ResUnit::Ppi)},
                            {QStringLiteral("300"), 300, int(algo::ResUnit::Ppi)},
                            {QStringLiteral("nnn"), kNumCustom, int(algo::ResUnit::Ppi)}});
    // 弹层里把单位补回来（原版档位就是「300 DPI」「50 PPI」）——
    // itemText 只有数字，单位由 delegate 在弹层绘制时追加，输入框不受影响。
    resolution_->setItemDelegate(new ResItemDelegate(resolution_));
    // ⚠️ 必须在 numCombo（内部 hugEditableCombo 定宽）之后 —— 它按 combo->maximumWidth() 加宽。
    resUnitLabel_ = ui::attachUnitSuffix(resolution_, algo::resUnitName(algo::ResUnit::Ppi));
    setResCombo(resolution_, 300, algo::ResUnit::Ppi);   // 原版默认 300 PPI
    resolution_->setAccessibleName(MosaicPage::tr("分辨率"));
    resolution_->setToolTip(MosaicPage::tr("每英寸多少像素，决定成品的实际大小。\n"
                                           "上半组是 DPI、下半组是 PPI；选「nnn」可直接敲数字（36~4800）。"));
    // 记住「当前档位属于哪一组」，并把框内右侧的小字单位刷成同组的：
    // 选中「nnn」时输入框会被清空（文本里没有单位），之后手输的数字得靠它判断单位。
    connect(resolution_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i < 0)
            return;
        const QVariant u = resolution_->itemData(i, Qt::UserRole + 1);
        if (u.isValid())
            resUnitSel_ = algo::ResUnit(u.toInt());
        refreshResUnit();
    });
    // 8 项，顺序照抄原版：厘米/英寸/英尺/米/像素/兆像素/块镶元/蒙板文件。
    sizeUnit_ = rangeCombo(8, [](int i) { return algo::lenUnitName(algo::LenUnit(i)); });
    sizeUnit_->setAccessibleName(MosaicPage::tr("尺寸单位"));
    sizeUnit_->setToolTip(MosaicPage::tr("厘米/英寸/英尺/米 = 实际打印尺寸；像素 = 最长边上限；\n"
                                         "兆像素 = 总像素数；块镶元 = 宽高各几块；蒙板文件 = 尺寸由蒙板图决定"));
    // 「分辨率」与「尺寸单位」并排（用户要求双列）——
    // ⚠️ 左边那组（分辨率 228）本身就 > 半栏 204，只能用 addPairRowContent（按内容分宽）；
    //    用 addPairRow 的严格 50% 会把它挤出半栏、右侧被裁掉。
    //    压缩后两组 228 + 9 + 159 = 396 ≤ 卡内宽 417。
    //    省下的 36px 来自标签「尺寸单位」缩成「单位」（控件可访问名仍是「尺寸单位」，自动化不受影响）。
    card->addPairRowContent(MosaicPage::tr("分辨率"), resolution_,
                            MosaicPage::tr("单位"), sizeUnit_);

    // 蒙板图（原版手册 pp.33-39 的 Irregular Mosaics）：只有「尺寸单位 = 蒙板文件」时才启用
    maskBtn_ = Theme::glyphButton(QStringLiteral("image"), MosaicPage::tr("选择蒙板图…"));
    maskBtn_->setAccessibleName(MosaicPage::tr("蒙板图"));
    maskBtn_->setToolTip(maskButtonTip());
    card->addRow(MosaicPage::tr("蒙板"), maskBtn_);

    card->addHint(MosaicPage::tr("输出像素 = 宽高 × 分辨率；「马赛克图信息」里会实时显示。"));

    // 「宽 | 高」「分辨率 | 单位」两行共用同一个第一列宽度 → 两行第二列对齐
    card->alignPairColumns();

    binder_.bind("paper", paper_);
    binder_.bind("sizeUnit", sizeUnit_);
    binder_.bind("sizeW", sizeW_);
    binder_.bind("sizeH", sizeH_);
    // 可编辑下拉：停在自定义/空输入框时读出来是 -1 → 回退 params_ 里上次生效的值
    binder_.bindValue("resolution",
                      [this] { return resolutionValue(); },
                      [this](const QVariant &v) {
                          setResCombo(resolution_, v.toInt(), resUnitSel_);
                          refreshResUnit();
                      });
    // 「单位」已并入档位、没有控件了 —— 用一对回调接入（语义与控件绑定一致）。
    // 先记下单位，再按「当前数值 + 新单位」重选档位：这样无论 ini 里先读到 resolution
    // 还是先读到 resUnit，最终都会收敛到正确的组。
    binder_.bindValue("resUnit",
                      [this] { return int(resolutionUnit()); },
                      [this](const QVariant &v) {
                          resUnitSel_ = algo::ResUnit(v.toInt());
                          const int cur = numComboValue(resolution_);
                          if (cur >= 0)
                              setResCombo(resolution_, cur, resUnitSel_);
                          refreshResUnit();
                      });
    return card;
}

// ---- Tab1 · 卡片 2：镶元与细分 -----------------------------------------
// 原「镶元尺寸」+「细分与复用」合并：细分（½ / ¼）与复用次数都是「镶元怎么切、怎么复用」，
// 同属一块素材的配置，合成一张卡后 Tab1 仍是 3 张。

ParamCard *MosaicPage::buildTileCard()
{
    auto *card = params()->addCard(MosaicPage::tr("镶元与细分"));

    tileDirBtn_ = Theme::glyphButton(QStringLiteral("folder"), MosaicPage::tr("选择素材目录"));
    tileDirBtn_->setAccessibleName(MosaicPage::tr("素材目录"));
    tileDirBtn_->setToolTip(MosaicPage::tr("存放素材照片的文件夹（含子目录一起扫描）"));
    card->addWidget(tileDirBtn_);

    // 5 项，顺序照抄原版：厘米/英寸/像素/块镶元/块镶元 x 行
    tileUnit_ = rangeCombo(5, [](int i) { return algo::tileUnitName(algo::TileUnit(i)); });
    // ⚠️ 出厂默认必须是「块镶元 x 行」—— 原版设置文件里就是 TileUnit=tilesxrow TileSize=40。
    //    若停在枚举第 0 项「厘米」，配合下面的数值 40 会得到「40 厘米的镶元」，
    //    比 A3/信笺的画布还大 → 整张画布只排得下 1 块，成品与源图几乎一样，
    //    用户会以为「点了生成没反应」。（`MosaicParams::tileUnit` 的默认值也是 TilesPerRow，
    //    这里必须与它一致，否则 captureDefaults() 会把「厘米」记成出厂值。）
    tileUnit_->setCurrentIndex(int(algo::TileUnit::TilesPerRow));
    tileUnit_->setAccessibleName(MosaicPage::tr("镶元尺寸单位"));
    tileUnit_->setToolTip(MosaicPage::tr("镶元尺寸怎么量：厘米/英寸 = 单块打印尺寸；像素 = 单块像素宽；\n"
                                         "块镶元 = 全图共几块；块镶元 x 行 = 每行几块"));

    tileSize_ = new QDoubleSpinBox;
    tileSize_->setDecimals(0);
    // 上限 400 是照「厘米 / 英寸」这类绝对长度定的，但这个框在别的单位下量的是
    // **像素数**和**块数**（见上面的「单位」下拉）—— 填 1000 块镶元、1200 像素都合理，
    // 400 却连四位都敲不进去：QDoubleSpinBox 逐键校验，第 4 位会让文本超出 range
    // 且无法再变合法，于是那一键被静默吞掉，值停在 3 位数（实测想输 2014 只得到 201），
    // 界面不报错、也不弹提示。放宽到 9999（四位）覆盖全部单位。
    // 厘米/英寸下真填到千级只会得到「1 块镶元」——生成前的
    // 「单块镶元已经不小于整张画布」提示会拦住，不会静默出错。
    tileSize_->setRange(1, 9999);
    tileSize_->setValue(40);
    // ⚠️ hugSpin 必须在 setRange 之后：它按**取值域**的最长数字串定宽，
    //    先调会按旧上限（3 位数）算，改成 9999 后末位被裁。
    ParamCard::hugSpin(tileSize_);
    tileSize_->setAccessibleName(MosaicPage::tr("镶元尺寸"));
    tileSize_->setToolTip(MosaicPage::tr("这个数的含义随左边的「单位」而变，可填 1~9999。\n"
                                         "每块实际多大，看下方「马赛克图信息」。"));

    // 原版靠 4 个可执行文件提供 4 种镶元宽高比（AndreaMosaic / Cinescope / DSLR / Square），
    // 这里做成一个参数。⚠️ 它管**所有**样式的镶元形状 —— 花式/混合的「N横M竖」是块数
    // 比例（几块横的后面跟几块竖的），不是几何比例，别拿它去改镶元形状。
    tileAspect_ = rangeCombo(4, [](int i) { return algo::tileAspectName(algo::TileAspect(i)); });
    tileAspect_->setAccessibleName(MosaicPage::tr("镶元宽高比"));
    tileAspect_->setToolTip(MosaicPage::tr("每块镶元的形状：4:3 通用图、16:9 电影帧、3:2 单反、1:1 正方形。\n"
                                           "花式/混合里的「N横M竖」说的是块数比例，不是这个形状。"));

    // 原版「样式」下拉 32 项 = 31 个样式 + 1 条「-- 大礼包 --」分隔线（0 基下标 21）。
    pattern_ = rangeCombo(int(algo::allPatterns().size()), [](int i) {
        return algo::patternName(algo::allPatterns().at(i));
    });
    pattern_->insertSeparator(algo::patternBonusPackIndex());
    pattern_->setAccessibleName(MosaicPage::tr("样式"));
    pattern_->setToolTip(MosaicPage::tr("格子的排布方式，共 31 种：横版/竖版、花式（每行 N横+M竖）、\n"
                                        "混合（逐行交替）、混合2（逐列交替）。\n"
                                        "花式与混合都从画布中心那一格起排；分隔线以下是「大礼包」10 种。"));
    // 「单位 | 数值」+「样式 | 比例」+「½ | ¼」+「复用 | 间距」= 四行两列。
    // ⚠️ 四行**不能**严格对半：「样式」下拉最宽条目「混合2 （1横 6.7竖）」hug 出来 198
    //    物理像素，加标签 36 + 组内间距 4 = 238 > 半栏 204 —— 定宽控件超出份额时
    //    只溢出不缩（Qt 不报错），右边缘会被卡片裁掉。所以四行都按内容分宽
    //    （addPairRowContent），最后 alignPairColumns() 把第一列拉平成 238
    //    → 四行的第二列同一起点，看起来就是一张等距的两列表格。
    card->addPairRowContent(MosaicPage::tr("单位"), tileUnit_,
                            MosaicPage::tr("数值"), tileSize_);
    card->addPairRowContent(MosaicPage::tr("样式"), pattern_,
                            MosaicPage::tr("比例"), tileAspect_);

    // ---- 原「细分与复用」卡并入 ----
    // 原版 ½ 镶元 下拉：0/5/10%（大礼包）/15/20/30%（专业版）/40/50/60%
    halfTile_ = numCombo({{QStringLiteral("0%"), 0},
                          {QStringLiteral("5%"), 5},
                          {QStringLiteral("10%"), 10},
                          {QString(), kNumSep},
                          {QStringLiteral("15%"), 15},
                          {QStringLiteral("20%"), 20},
                          {QStringLiteral("30%"), 30},
                          {QString(), kNumSep},
                          {QStringLiteral("40%"), 40},
                          {QStringLiteral("50%"), 50},
                          {QStringLiteral("60%"), 60},
                          {QStringLiteral("nnn %"), kNumCustom}});
    setNumComboValue(halfTile_, 0, QStringLiteral("%"));
    halfTile_->setAccessibleName(MosaicPage::tr("½ 镶元"));
    halfTile_->setToolTip(MosaicPage::tr("把多少比例的格子横向切成 2 块，提高细节区的横向分辨率。\n"
                                         "可选档位，也可直接敲数字（如 12%）。"));

    // 原版 ¼ 镶元 下拉：0/5%（大礼包）/10/15/20/30%（专业版）/40/50/60%
    quarterTile_ = numCombo({{QStringLiteral("0%"), 0},
                             {QStringLiteral("5%"), 5},
                             {QString(), kNumSep},
                             {QStringLiteral("10%"), 10},
                             {QStringLiteral("15%"), 15},
                             {QStringLiteral("20%"), 20},
                             {QStringLiteral("30%"), 30},
                             {QString(), kNumSep},
                             {QStringLiteral("40%"), 40},
                             {QStringLiteral("50%"), 50},
                             {QStringLiteral("60%"), 60},
                             {QStringLiteral("nnn %"), kNumCustom}});
    setNumComboValue(quarterTile_, 0, QStringLiteral("%"));
    quarterTile_->setAccessibleName(MosaicPage::tr("¼ 镶元"));
    quarterTile_->setToolTip(MosaicPage::tr("把多少比例的格子 2×2 切成 4 块。\n"
                                            "可选档位，也可直接敲数字（如 8%）。"));
    card->addPairRowContent(MosaicPage::tr("½ 镶元"), halfTile_,
                            MosaicPage::tr("¼ 镶元"), quarterTile_);

    // 原版 复用次数 下拉：无限次 / 不复用 / 2…500 次 / nnn 次
    dupLimit_ = numCombo({{MosaicPage::tr("无限次"), 0},
                          {MosaicPage::tr("不复用"), 1},
                          {MosaicPage::tr("2 次"), 2},
                          {MosaicPage::tr("3 次"), 3},
                          {MosaicPage::tr("4 次"), 4},
                          {MosaicPage::tr("5 次"), 5},
                          {MosaicPage::tr("10 次"), 10},
                          {MosaicPage::tr("20 次"), 20},
                          {MosaicPage::tr("30 次"), 30},
                          {MosaicPage::tr("50 次"), 50},
                          {MosaicPage::tr("100 次"), 100},
                          {MosaicPage::tr("500 次"), 500},
                          {MosaicPage::tr("nnn 次"), kNumCustom}});
    setNumComboValue(dupLimit_, 0, MosaicPage::tr(" 次"));
    dupLimit_->setAccessibleName(MosaicPage::tr("复用次数"));
    dupLimit_->setToolTip(MosaicPage::tr("同一张素材最多用几次：无限次 = 不限，不复用 = 每张只用一次。\n"
                                         "也可以在文件名里写 MAX[n] 单独限制某张。"));

    // 原版 复用间距 下拉：无限制 / 不复用 / 2…15 块镶元以上 / nnn 块镶元以上
    // ⚠️ 条目文案从「N 块镶元以上」压成「N 块」（用户要求与「复用」并排成双列）——
    //    原文案 9 个字的档位下拉要 222 逻辑像素，加上标签「复用间距」共 300，
    //    和「复用」并排后总宽 501 > 卡内宽 417，只能压文案。行标签也压成「间距」
    //    （与左边「复用」同处一行，读作「复用 / 间距」，控件可访问名仍是「复用间距」）。
    //    完整语义留在 tooltip 里。
    dupSpacing_ = numCombo({{MosaicPage::tr("无限制"), 0},
                            {MosaicPage::tr("不复用"), 1},
                            {MosaicPage::tr("2 块"), 2},
                            {MosaicPage::tr("3 块"), 3},
                            {MosaicPage::tr("4 块"), 4},
                            {MosaicPage::tr("5 块"), 5},
                            {MosaicPage::tr("10 块"), 10},
                            {MosaicPage::tr("15 块"), 15},
                            {MosaicPage::tr("nnn 块"), kNumCustom}});
    setNumComboValue(dupSpacing_, 3, MosaicPage::tr(" 块"));
    dupSpacing_->setAccessibleName(MosaicPage::tr("复用间距"));
    dupSpacing_->setToolTip(dupSpacingTip());
    // 名称压到 2 个字：「复用次数」+ 档位下拉在半个卡宽里会被挤出去
    card->addPairRowContent(MosaicPage::tr("复用"), dupLimit_,
                            MosaicPage::tr("间距"), dupSpacing_);
    // 四行的第一列拉平 → 第二列同一起点（宽度取四行里最宽的那组，即「样式」238）
    card->alignPairColumns();

    // 提示压成两行（本卡是 Tab1 最高的一张，行数直接决定整页高度）：
    // 每行 ~22 个汉字，显式换行 —— 写成一句让它自动折会折成 3 行，把整页顶高一行。
    card->addHint(MosaicPage::tr("½ / ¼ = 被细分的格子比例（块数见信息栏）。\n"
                                 "竖图素材请勾「旋转 90 度」。"));

    binder_.bind("tileUnit", tileUnit_);
    binder_.bind("pattern", pattern_);
    binder_.bind("tileAspect", tileAspect_);
    binder_.bind("tileSize", tileSize_);
    // ⚠️ 可编辑下拉框在「停在 nnn 占位项 / 输入框被清空」时读出来是 -1（无有效值），
    //    这时回退到 params_ 里上一次生效的值 —— 否则会把 -1 写进设置文件。
    binder_.bindValue("halfTile",
                      [this] {
                          const int v = numComboValue(halfTile_);
                          return v >= 0 ? v : params_.halfTilePercent;
                      },
                      [this](const QVariant &v) {
                          setNumComboValue(halfTile_, v.toInt(), QStringLiteral("%"));
                      });
    binder_.bindValue("quarterTile",
                      [this] {
                          const int v = numComboValue(quarterTile_);
                          return v >= 0 ? v : params_.quarterTilePercent;
                      },
                      [this](const QVariant &v) {
                          setNumComboValue(quarterTile_, v.toInt(), QStringLiteral("%"));
                      });
    binder_.bindValue("dupLimit",
                      [this] {
                          const int v = numComboValue(dupLimit_);
                          return v >= 0 ? v : params_.duplicateLimit;
                      },
                      [this](const QVariant &v) {
                          setNumComboValue(dupLimit_, v.toInt(), MosaicPage::tr(" 次"));
                      });
    binder_.bindValue("dupSpacing",
                      [this] {
                          const int v = numComboValue(dupSpacing_);
                          return v >= 0 ? v : params_.duplicateSpacing;
                      },
                      [this](const QVariant &v) {
                          // ⚠️ 单位串必须与建控件时的档位文案一致（见 buildTileCard），
                          //    否则读 ini 时会把文本写成「5 块镶元以上」—— 匹配不到任何档位，
                          //    下拉停在自定义文本、numComboValue() 返回 -1，值看起来「读不回来」。
                          setNumComboValue(dupSpacing_, v.toInt(), MosaicPage::tr(" 块"));
                      });
    return card;
}

// ---- Tab2 · 卡片 3：颜色与边框 -----------------------------------------
// 原「颜色修改」+「通道权值」两张卡合并：四项都是「匹配时怎么看待颜色」——
// 改多少（修改）/ 力度多大（颜色权值）/ 三个通道各占多少（红绿蓝权值）。
// 本次再把原「镶元边框」并入：成品的颜色与描边是同一件事的两面。

ParamCard *MosaicPage::buildColorCard()
{
    auto *card = params()->addCard(MosaicPage::tr("颜色与边框"));

    // 原版 颜色修改 下拉：无修改 / 3/5/7/10/15/20/25/30/40/50/60/70/80% / nnn %
    colorChange_ = numCombo({{MosaicPage::tr("无修改"), 0},
                             {QStringLiteral("3%"), 3},
                             {QStringLiteral("5%"), 5},
                             {QStringLiteral("7%"), 7},
                             {QStringLiteral("10%"), 10},
                             {QStringLiteral("15%"), 15},
                             {QStringLiteral("20%"), 20},
                             {QStringLiteral("25%"), 25},
                             {QStringLiteral("30%"), 30},
                             {QStringLiteral("40%"), 40},
                             {QStringLiteral("50%"), 50},
                             {QStringLiteral("60%"), 60},
                             {QStringLiteral("70%"), 70},
                             {QStringLiteral("80%"), 80},
                             {QStringLiteral("nnn %"), kNumCustom}});
    setNumComboValue(colorChange_, 30, QStringLiteral("%"));   // 原版默认 ColorChange = 30
    colorChange_->setAccessibleName(MosaicPage::tr("颜色修改"));
    colorChange_->setToolTip(MosaicPage::tr("允许把素材颜色往目标格子偏多少：越大越贴合原图，\n"
                                            "但单张素材会出现伪彩。可直接敲数字。"));
    // 名称压到 2 个字：卡片标题已经点明是颜色了，行内不必重复
    colorPriority_ = rangeCombo(5, [](int i) {
        return algo::colorPriorityName(algo::ColorChangePriority(i));
    });
    // 原版默认 ColorChangePriority = balanced
    colorPriority_->setCurrentIndex(int(algo::ColorChangePriority::Balanced));
    colorPriority_->setAccessibleName(MosaicPage::tr("颜色权值修改"));
    colorPriority_->setToolTip(MosaicPage::tr("颜色修改的力度，共 5 档：偏「镶元品质」改得少，偏「高细节」改得多。"));
    // 两个都是短下拉 → 一行两列（原各占一行）
    card->addPairRow(MosaicPage::tr("修改"), colorChange_,
                     MosaicPage::tr("颜色权值"), colorPriority_);

    // 三个通道的匹配权重（原「通道权值」卡片）
    auto makeWeight = [](const QString &name) {
        auto *s = new QSpinBox;
        s->setRange(0, 100);
        s->setValue(1);
        s->setAccessibleName(name);
        s->setToolTip(MosaicPage::tr("三个通道在匹配打分里的权重（0~100）。\n"
                                     "想贴近人眼敏感度可以试 红 30 / 绿 59 / 蓝 11。"));
        ParamCard::hugSpin(s);   // 上限 100 是 3 位数：写死 56 会把「100」的末位裁掉
        return s;
    };
    wRed_ = makeWeight(MosaicPage::tr("红色权值"));
    wGreen_ = makeWeight(MosaicPage::tr("绿色权值"));
    wBlue_ = makeWeight(MosaicPage::tr("蓝色权值"));
    // 一行三个参数值 → 等分整行（各占 1/3），数字框紧贴各自的「红 / 绿 / 蓝」
    card->addEvenLabeledRow({MosaicPage::tr("红"), MosaicPage::tr("绿"), MosaicPage::tr("蓝")},
                            {wRed_, wGreen_, wBlue_});

    // ---- 原「镶元边框」卡并入 ----
    // 原版「边框颜色」11 项（黑色…灰色 + RGB 自定义），**没有「无边框」**——
    // 「无边框」在原版是「边框尺寸」下拉的第一项（等价于尺寸 = 0）。
    // 条目最长「nnn,nnn,nnn RGB值」→ 单独占一行。
    borderColor_ = rangeCombo(11, [](int i) { return algo::borderColorName(algo::BorderColor(i)); });
    borderColor_->setAccessibleName(MosaicPage::tr("边框颜色"));
    borderColor_->setToolTip(MosaicPage::tr("给每块镶元描一圈边；不要边框就把下面的「边框尺寸」设成 0。\n"
                                            "最后一项「nnn,nnn,nnn RGB值」会弹取色器自选。"));
    card->addRow(MosaicPage::tr("边框颜色"), borderColor_);

    // 原版 BorderSizeUnit 只有 像素 / 英寸 / 厘米 三种
    borderUnit_ = new QComboBox;
    borderUnit_->addItem(algo::lenUnitName(algo::LenUnit::Pixel), int(algo::LenUnit::Pixel));
    borderUnit_->addItem(algo::lenUnitName(algo::LenUnit::Inch), int(algo::LenUnit::Inch));
    borderUnit_->addItem(algo::lenUnitName(algo::LenUnit::Cm), int(algo::LenUnit::Cm));
    ParamCard::hugContents(borderUnit_);
    // 原版默认 BorderSizeUnit = pixel
    borderUnit_->setCurrentIndex(0);
    borderUnit_->setAccessibleName(MosaicPage::tr("边框尺寸单位"));

    borderSize_ = new QDoubleSpinBox;
    borderSize_->setRange(0.0, 100.0);
    borderSize_->setDecimals(2);
    borderSize_->setValue(0.0);
    ParamCard::hugSpin(borderSize_);
    borderSize_->setAccessibleName(MosaicPage::tr("边框尺寸"));
    borderSize_->setToolTip(MosaicPage::tr("描边宽度，0 = 无边框。选英寸/厘米时按分辨率换算成像素。"));
    // 「单位 + 尺寸」= 一行两个参数值 → 左右各占 50%
    card->addPairRow(MosaicPage::tr("边框单位"), borderUnit_,
                     MosaicPage::tr("边框尺寸"), borderSize_);

    // 提示压成两行（卡内宽只有 ~278 逻辑像素 ≈ 每行 23 个汉字，超了就自动折行、顶高整页）
    card->addHint(MosaicPage::tr("「颜色权值」在贴合原图与镶元保真间取舍。\n"
                                 "边框描边画在格子内侧，不会让镶元错位。"));

    binder_.bindValue("colorChange",
                      [this] {
                          const int v = numComboValue(colorChange_);
                          return v >= 0 ? v : params_.colorChange;
                      },
                      [this](const QVariant &v) {
                          setNumComboValue(colorChange_, v.toInt(), QStringLiteral("%"));
                      });
    binder_.bind("colorPriority", colorPriority_);
    binder_.bind("wRed", wRed_);
    binder_.bind("wGreen", wGreen_);
    binder_.bind("wBlue", wBlue_);
    binder_.bind("borderColor", borderColor_);
    binder_.bind("borderUnit", borderUnit_);
    binder_.bind("borderSize", borderSize_);
    return card;
}

// ---- Tab2 · 卡片 1：变形方式 -------------------------------------------

ParamCard *MosaicPage::buildVariantCard()
{
    auto *card = params()->addCard(MosaicPage::tr("变形方式"));

    auto makeBox = [](const QString &text, const QString &tip) {
        auto *b = new QCheckBox(text);
        b->setToolTip(tip);
        return b;
    };
    vOriginal_ = makeBox(MosaicPage::tr("原始镶元"), MosaicPage::tr("素材按原样使用（通常总是勾上）"));
    vMirror_ = makeBox(MosaicPage::tr("镜像"),
                       MosaicPage::tr("额外允许水平镜像。等效素材变多、成品更贴合，"
                                      "但素材里的文字会左右颠倒"));
    vFlipV_ = makeBox(MosaicPage::tr("垂直翻转"),
                      MosaicPage::tr("额外允许上下翻转。部分素材看起来会上下颠倒"));
    vRot90_ = makeBox(MosaicPage::tr("旋转 90 度"),
                      MosaicPage::tr("额外允许顺时针旋转 90 度。素材里有竖图时**必须勾上**"
                                     "（90 或 270 任一档），否则那些图不会被用到"));
    vRot180_ = makeBox(MosaicPage::tr("旋转 180 度"), MosaicPage::tr("额外允许旋转 180 度"));
    vRot270_ = makeBox(MosaicPage::tr("旋转 270 度"),
                       MosaicPage::tr("额外允许旋转 270 度。与「旋转 90 度」各管一个朝向，"
                                      "两档都放开时竖图上下两种摆法都能用"));
    vIntegral_ = makeBox(MosaicPage::tr("整块铺满（IntegralTiles）"),
                         MosaicPage::tr("默认不勾：镶元按格子**铺满后居中裁掉边缘**，画面绝不拉伸变形。\n"
                                        "花式/收边格子的宽高比与镶元不完全一致时，差值靠裁切消化 —— "
                                        "这是原版对「比例不够」的处理方式。\n"
                                        "勾上则保留完整画面铺满格子，代价是宽高比不匹配时会轻微拉伸"));

    // 出厂默认 = 原始 + 镜像 + 旋转 90 + 旋转 270，对应参考软件 TileVariants=103 的多朝向思路：
    // 覆盖横图/竖图，素材利用率最高。
    // ⚠️ 必须显式 setChecked —— QCheckBox 默认不勾，光靠 loadSettings 的「缺省取当前值」
    //    在首次运行（没有配置文件）时会全部落空，变成「只允许原图」。
    // 「整块铺满」刻意**不勾**：镶元铺进格子时宁可裁边，不要在某个方向上压扁。
    vOriginal_->setChecked(true);
    vMirror_->setChecked(true);
    vRot90_->setChecked(true);
    vRot270_->setChecked(true);

    const QList<QPair<QCheckBox *, QCheckBox *>> rows{
        {vOriginal_, vMirror_}, {vRot90_, vRot180_}, {vRot270_, vFlipV_}};
    for (const auto &pair : rows) {
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(pair.first);
        halves.first->addStretch(1);
        halves.second->addWidget(pair.second);
        halves.second->addStretch(1);
    }
    card->addWidget(vIntegral_);
    card->addHint(MosaicPage::tr("勾得越多可选朝向越多、成品越贴合原图，"
                                 "但素材里的文字/人脸会被转过去。"));

    binder_.bind("vOriginal", vOriginal_);
    binder_.bind("vMirror", vMirror_);
    binder_.bind("vFlipV", vFlipV_);
    binder_.bind("vRot90", vRot90_);
    binder_.bind("vRot180", vRot180_);
    binder_.bind("vRot270", vRot270_);
    binder_.bind("vIntegral", vIntegral_);
    return card;
}

// ---- Tab2 · 卡片 2：匹配与优先级 ---------------------------------------
// 原「匹配与处理」+ 原「镶元优先级」合并：都在回答「每块镶元从哪些候选里、按什么规则挑」。

ParamCard *MosaicPage::buildMatchCard()
{
    auto *card = params()->addCard(MosaicPage::tr("匹配与优先级"));

    imageCompare_ = rangeCombo(3, [](int i) {
        return algo::imageCompareName(algo::ImageCompare(i));
    });
    // 原版默认 ImageCompare = best（下拉第 1 项）
    imageCompare_->setCurrentIndex(int(algo::ImageCompare::Best));
    imageCompare_->setAccessibleName(MosaicPage::tr("图像反差"));
    imageCompare_->setToolTip(MosaicPage::tr("颜色在匹配打分里的权重：最佳品质 = 均衡，\n"
                                             "较强更看重整体色彩，较弱更看重画面结构。"));

    imageDetail_ = rangeCombo(8, [](int i) {
        return algo::imageDetailName(algo::ImageDetail(i));
    });
    imageDetail_->setAccessibleName(MosaicPage::tr("图像细节"));
    imageDetail_->setToolTip(MosaicPage::tr("每块镶元从多少张候选素材里精挑：无细节只看 1 张，最高看全部。\n"
                                            "越大越贴合原图，也越慢。"));
    card->addPairRow(MosaicPage::tr("反差"), imageCompare_,
                     MosaicPage::tr("细节"), imageDetail_);

    // 「中等细节」是「图像细节」的手工覆盖值（原版 Advanced.ImageCompare.MediumDetail）——
    // 放在紧挨着它的下一行，别塞进「颜色与边框」那张卡。
    mediumDetail_ = new QSpinBox;
    mediumDetail_->setRange(-1, 100);
    mediumDetail_->setValue(-1);
    mediumDetail_->setSpecialValueText(MosaicPage::tr("-1 自动"));
    mediumDetail_->setAccessibleName(MosaicPage::tr("中等细节"));
    mediumDetail_->setToolTip(MosaicPage::tr("直接指定候选素材占总数百分比，覆盖上面的「图像细节」。\n"
                                             "-1 = 不覆盖。"));
    ParamCard::hugSpin(mediumDetail_);   // 最长串是「-1 自动」，比上限值 100 还宽

    // 原版没有这个下拉（是本工具自加的）：条目短 → 与「中等细节」挤在同一行（原各占一行）
    tileOrder_ = rangeCombo(4, [](int i) { return algo::tileOrderName(algo::TileOrder(i)); });
    tileOrder_->setAccessibleName(MosaicPage::tr("放置顺序"));
    tileOrder_->setToolTip(MosaicPage::tr("勾选「使用全部图片」后才生效，决定未用素材的补位次序。\n"
                                          "素材数不超过格子数时，按此顺序每张各占一格，这些格子不再配色。\n"
                                          "文件夹=读取次序 序列=文件名次序 按日期=新→旧 随机=洗牌"));
    card->addPairRow(MosaicPage::tr("中等细节"), mediumDetail_,
                     MosaicPage::tr("顺序"), tileOrder_);

    // 「处理模式」下拉已删除：原版那 5 档里，前 2 档（高品质 / 快速）是品质档位、
    // 后 3 档是「镶元变形的来源」，而本实现的匹配只有一条路径 —— 品质由「反差 / 细节」
    // 决定，变形来源由「变形方式」那 6 个勾选决定。留一个改了没反应的下拉只会误导。

    // ---- 原「镶元优先级」卡并入（同为「挑哪张素材」的打分参数）----
    tileArea_ = rangeCombo(6, [](int i) {
        return algo::tileAreaName(algo::TilePriorityArea(i));
    });
    tileArea_->setAccessibleName(MosaicPage::tr("镶元位置优先级"));
    tileArea_->setToolTip(MosaicPage::tr("成品的哪一部分拿到最好的镶元：中央优先 / 边缘优先 / 全部不加权。"));

    useAllImages_ = ParamCard::makeCheck(MosaicPage::tr("使用全部图片"), MosaicPage::tr("让素材列表里每张图至少出现一次，即使略微降低成品质量。"));
    // 一行两列（原各占一行）：两个都是「每块镶元挑哪张素材」的口径。
    // 右列名称留空 → 复选框自己的文字兼作名称。
    card->addEvenLabeledRow({MosaicPage::tr("位置优先级"), QString()},
                            {tileArea_, useAllImages_});
    // 提示压成两行（卡内宽只有 ~278 逻辑像素 ≈ 每行 23 个汉字，超了就自动折行、顶高整页）
    card->addHint(MosaicPage::tr("素材几十张时「图像细节 = 自动」就够。\n"
                                 "位置优先级只影响挑素材，不改颜色结构。"));

    binder_.bind("imageCompare", imageCompare_);
    binder_.bind("imageDetail", imageDetail_);
    binder_.bind("mediumDetail", mediumDetail_);
    binder_.bind("tileOrder", tileOrder_);
    binder_.bind("useAllImages", useAllImages_);
    binder_.bind("tileArea", tileArea_);
    return card;
}

// ---- Tab1 · 卡片 3：输出位置与格式 -------------------------------------
// 原「输出位置」+「文件格式」+「完成后」三张卡合并：都在回答「成品写到哪、写成什么、
// 写完之后做什么」。原来「文件格式」只有 1 行、单独占一张卡很浪费。
// 本次从原「输出」页移入 Tab1 —— 输出目录与格式同属「生成前必设」，放在这里最顺手。

ParamCard *MosaicPage::buildOutputCard()
{
    auto *card = params()->addCard(MosaicPage::tr("输出位置与格式"));

    // 行序与批量压缩的「输出」卡同构：方式（子目录 / 文件名）→ 命名（后缀 | 结束动作）
    // → 格式 → 目录按钮 → 一行实时示例。
    subdir_ = rangeCombo(3, [](int i) { return algo::subdirModeName(algo::SubdirMode(i)); });
    subdir_->setAccessibleName(MosaicPage::tr("子目录"));
    subdir_->setToolTip(MosaicPage::tr("不建 = 直接写进输出目录；按源图 = 每张源图一个同名子目录；\n"
                                       "每次新建 = 每次生成新建一层，不覆盖上次的成品"));

    fileNameMode_ = rangeCombo(2, [](int i) { return algo::fileNameModeName(algo::FileNameMode(i)); });
    fileNameMode_->setAccessibleName(MosaicPage::tr("文件名模式"));
    fileNameMode_->setToolTip(MosaicPage::tr("新建文件 = 同名时自动加序号，不覆盖旧成品；覆盖已有 = 始终用同一个文件名"));

    suffix_ = new QLineEdit(MosaicPage::tr("_马赛克"));
    suffix_->setAccessibleName(MosaicPage::tr("文件名后缀"));
    suffix_->setToolTip(MosaicPage::tr("追加在输出文件名后：a.jpg → a_马赛克.jpg"));

    // 文件格式：按 outFormatOrder 的展示顺序列，并且只列本机真写得出的档位
    // （判定收在 core/io/ImageIO::canSaveSuffix，与批量压缩共用一份）。原版的
    // PSB / RAW 一族写不出，列出来就是个会报错的假选项，所以压根不在 order 表里；
    // 这里的过滤是兜底 —— 换台机器少了某个 Qt 插件，下拉也不会列出个按下去就失败的档。
    fileFormat_ = new QComboBox;
    int fmtCount = 0;
    const algo::OutFileFormat *fmtOrder = algo::outFormatOrder(&fmtCount);
    for (int i = 0; i < fmtCount; ++i) {
        const auto f = fmtOrder[i];
        if (!algo::canSaveSuffix(algo::outFormatSuffix(f)))
            continue;
        fileFormat_->addItem(algo::outFormatName(f), int(f));
    }
    // 原版默认 FileFormat = 96 →「高品质 (.JPG 95%)」
    const int defIdx = fileFormat_->findData(int(algo::OutFileFormat::Jpg95));
    if (defIdx >= 0)
        fileFormat_->setCurrentIndex(defIdx);
    ParamCard::hugContents(fileFormat_);
    fileFormat_->setAccessibleName(MosaicPage::tr("文件格式"));
    fileFormat_->setToolTip(MosaicPage::tr("输出文件格式。默认「高品质 (.JPG 95%)」。\n"
                                           "TIFF / PSD 是 8 位无损、不分层，留着后续修图用；\n"
                                           "WebP 同画质最小，但有些看图软件打不开。大批量建议用 JPEG。"));

    // 结束动作（原「完成后」卡片）
    finalAction_ = rangeCombo(3, [](int i) { return algo::finalActionName(algo::FinalAction(i)); });
    finalAction_->setAccessibleName(MosaicPage::tr("结束动作"));
    finalAction_->setToolTip(MosaicPage::tr("成品保存完之后做什么：什么都不做、给出提示，或打开输出目录。"));

    // ⚠️ 本卡原在「输出」页（2 卡/行，卡内宽 ~434 → 半栏 214），现移到 Tab1（3 卡/行，
    //    卡内宽 ~290 → 半栏只有 ~138）。并排的判据跟着变了：
    //    「子目录 + 不建立子目录」154、「文件名 + 保存一个新的马赛克图」174 都 > 138，
    //    再并排会被 QComboBox **静默**省略号裁字（不报错、不加红框，只看到「保存一个新的」）。
    //    故「子目录」「文件名」各占一行；只有「后缀 | 结束动作」（112 ✓）还能并排。
    card->addRow(MosaicPage::tr("子目录"), subdir_);
    card->addRow(MosaicPage::tr("文件名"), fileNameMode_);
    card->addPairRow(MosaicPage::tr("后缀"), suffix_,
                     MosaicPage::tr("结束动作"), finalAction_);
    // ⚠️「格式」只能单独占一整行：最长的两个条目「超高品质 (.JPG  100%)」和
    //    「Photoshop (.PSD)」本身就超过半栏 138，并排必被裁字。
    card->addRow(MosaicPage::tr("格式"), fileFormat_);

    // 实时示例说明行（口径同批量压缩页的 outputHint_）：结果写到哪里，用具体文件名写出来
    outputHint_ = new QLabel;
    outputHint_->setObjectName(QStringLiteral("Hint"));
    outputHint_->setWordWrap(true);
    card->addWidget(outputHint_);
    connect(subdir_, &QComboBox::currentIndexChanged, this, [this] { updateOutputHint(); });
    connect(suffix_, &QLineEdit::textChanged, this, [this] { updateOutputHint(); });

    outDirBtn_ = Theme::glyphButton(QStringLiteral("folder"),
                                    MosaicPage::tr("输出目录：马赛克输出"));
    outDirBtn_->setAccessibleName(MosaicPage::tr("输出目录"));
    outDirBtn_->setToolTip(MosaicPage::tr("成品与附加文件的存放目录（默认在源图同级的「马赛克输出」）"));
    card->addWidget(outDirBtn_);

    // 只留一行实时示例（「只预览 vs 落盘」已在「生成 / 保存」按钮的提示里说清；
    // 「大批量建议用 JPEG」并进「格式」的提示）—— 两条静态 hint 会让这张卡比同排的高一截
    outputHint_ = new QLabel;
    outputHint_->setObjectName(QStringLiteral("Hint"));
    outputHint_->setWordWrap(true);
    card->addWidget(outputHint_);
    connect(subdir_, &QComboBox::currentIndexChanged, this, [this] { updateOutputHint(); });
    connect(suffix_, &QLineEdit::textChanged, this, [this] { updateOutputHint(); });

    binder_.bind("subdir", subdir_);
    binder_.bind("fileNameMode", fileNameMode_);
    binder_.bind("fileFormat", fileFormat_);
    binder_.bind("finalAction", finalAction_);
    return card;
}

// ---- Tab3 · 卡片 2：附加产物 -------------------------------------------

ParamCard *MosaicPage::buildExtraCard()
{
    auto *card = params()->addCard(MosaicPage::tr("附加产物"));

    individualTiles_ = ParamCard::makeCheck(
        MosaicPage::tr("保存独立镶元"),
        MosaicPage::tr("把本次用到的每张素材单独复制一份到「镶元」子目录，方便打印后手工拼贴"));

    splitMosaic_ = ParamCard::makeCheck(MosaicPage::tr("分割马赛克图"), MosaicPage::tr("保存时把成品切成多张小图，文件名形如 名称_01x01.jpg"));
    createMaskFile_ = ParamCard::makeCheck(MosaicPage::tr("生成蒙板"), MosaicPage::tr("额外生成一张灰度蒙板图，可用图像软件修饰后当模板用"));

    // 分割口径（原版手册：「set the Width and the Height in one of the three available
    // units: pixels, tiles or columns/rows」）
    splitUnit_ = rangeCombo(3, [](int i) { return algo::splitUnitName(algo::SplitUnit(i)); });
    splitUnit_->setAccessibleName(MosaicPage::tr("分割单位"));
    splitUnit_->setToolTip(MosaicPage::tr("像素 = 每片指定像素尺寸；镶元数 = 每片含多少块镶元；\n"
                                          "行列数 = 总共切几列几行（各片等大）"));

    auto mkSplit = [](const QString &name, const QString &tip) {
        auto *s = new QSpinBox;
        s->setRange(0, 100000);
        s->setValue(0);
        s->setSpecialValueText(MosaicPage::tr("自动"));
        s->setAccessibleName(name);
        s->setToolTip(tip);
        ParamCard::hugSpin(s);   // 上限 100000 是 6 位数
        return s;
    };
    splitW_ = mkSplit(MosaicPage::tr("分割宽"),
                      MosaicPage::tr("原版 Split Mosaic 的宽；0 = 按高自动推算"));
    splitH_ = mkSplit(MosaicPage::tr("分割高"),
                      MosaicPage::tr("原版 Split Mosaic 的高；0 = 按宽自动推算"));

    // 本卡 6 项（3 个开关 + 分割单位/宽/高）→ 两列优先，剩下的按内容分宽。
    // ⚠️ 合并后本页变 3 张卡，每张只剩 ~278 逻辑像素（原来 2 卡时是 ~419），
    //    三列每列只剩 ~84px —— 而「分割单位 + 像素」需要 108px，会直接裁字，故最多两列。
    // ⚠️ 带标签的下拉/数字框**不能**用等分列（addEvenLabeledRow）：可编辑下拉的最小宽度
    //    撑不住半栏，实测右边缘会超出卡片。按内容分宽（addPairRowContent）。
    // 名称留空的那一列由复选框自己兼作名称（addEvenLabeledRow 对空名称不建 QLabel）。
    const QStringList noName{QString(), QString()};
    card->addEvenLabeledRow(noName, {individualTiles_, createMaskFile_});
    card->addWidget(splitMosaic_);
    card->addRow(MosaicPage::tr("分割单位"), splitUnit_);
    card->addPairRowContent(MosaicPage::tr("分割宽"), splitW_,
                            MosaicPage::tr("分割高"), splitH_);
    card->alignPairColumns();

    card->addHint(MosaicPage::tr("以上都只在「保存结果」时生效。"));

    binder_.bind("individualTiles", individualTiles_);
    binder_.bind("splitMosaic", splitMosaic_);
    binder_.bind("createMaskFile", createMaskFile_);
    binder_.bind("splitUnit", splitUnit_);
    binder_.bind("splitW", splitW_);
    binder_.bind("splitH", splitH_);
    return card;
}

// ---- Tab3 · 卡片 3：性能 -----------------------------------------------

ParamCard *MosaicPage::buildPerfCard()
{
    auto *card = params()->addCard(MosaicPage::tr("性能"));

    threadCount_ = new QSpinBox;
    threadCount_->setRange(0, 64);
    threadCount_->setValue(0);
    threadCount_->setSpecialValueText(MosaicPage::tr("自动"));
    ParamCard::hugSpin(threadCount_);
    threadCount_->setAccessibleName(MosaicPage::tr("进程数"));
    threadCount_->setToolTip(MosaicPage::tr("载入素材时并行解码的线程数，0 = 按 CPU 核心数。\n"
                                            "改动后下次重新载入素材才生效。"));

    memoryMax_ = new QSpinBox;
    memoryMax_->setRange(64, 64000);
    memoryMax_->setValue(1500);
    memoryMax_->setSingleStep(100);
    ParamCard::hugSpin(memoryMax_);
    // 同上：单位走框内右侧小字，不进输入框文本。
    ui::attachUnitSuffix(memoryMax_, QStringLiteral("MB"));
    memoryMax_->setAccessibleName(MosaicPage::tr("内存上限"));
    memoryMax_->setToolTip(MosaicPage::tr("成品位图允许占用的内存上限。超过时全尺寸生成会被拦下，\n"
                                          "请降低分辨率或纸张尺寸。"));

    priority_ = rangeCombo(8, [](int i) { return algo::procPriorityName(algo::ProcPriority(i)); });
    priority_->setAccessibleName(MosaicPage::tr("进程优先级"));
    priority_->setToolTip(MosaicPage::tr("生成过程的 CPU 优先级；想让它在后台跑就选「最低」。"));

    // 「内存块」（原版分块分配位图的粒度）与「低画质快速预览」已删除：本实现的成品是
    // 一整张位图、匹配只有一条路径，这两个值算法从头到尾没读过 —— 改了没反应的开关比
    // 少一个开关更糟。「内存上限」是真拦事的（超限会挡下全尺寸生成），保留。
    // 剩下 3 项排成「内存上限 | 进程数」+「优先级」整行。
    card->addPairRow(MosaicPage::tr("内存上限"), memoryMax_,
                     MosaicPage::tr("进程数"), threadCount_);
    card->addRow(MosaicPage::tr("优先级"), priority_);

    card->addHint(MosaicPage::tr("「进程数」只影响载入素材的速度，不影响成品。"));

    binder_.bind("threadCount", threadCount_);
    binder_.bind("memoryMax", memoryMax_);
    binder_.bind("priority", priority_);
    return card;
}

// ---- Tab3 · 卡片 2：素材与预设 -----------------------------------------
// 原「素材列表」+「参数预设」合并：都是「列表 / 预设的存与取」——
// 镶元列表.txt 存的是素材清单，命名预设存的是整套参数。

ParamCard *MosaicPage::buildPresetCard()
{
    auto *card = params()->addCard(MosaicPage::tr("素材与预设"));

    // ---- 原「素材列表」卡并入 ----
    // 原版 Tile Images Window 有 Include / Required / Exclude 三个目录列表；
    // 本工具只处理静态图片，保留这三个语义。
    tileDirMode_ = rangeCombo(3, [](int i) { return algo::tileDirModeName(algo::TileDirMode(i)); });
    tileDirMode_->setAccessibleName(MosaicPage::tr("素材目录模式"));
    tileDirMode_->setToolTip(MosaicPage::tr("含子目录 = 素材目录及其全部子目录；仅本目录 = 不进子目录；\n"
                                            "排除指定 = 含子目录，但跳过「排除目录」里的路径"));
    excludeDirBtn_ = Theme::glyphButton(QStringLiteral("remove"), MosaicPage::tr("排除目录…"));
    excludeDirBtn_->setAccessibleName(MosaicPage::tr("排除目录"));
    excludeDirBtn_->setToolTip(MosaicPage::tr("要跳过的子目录（可多选）。"
                                              "只有「目录模式 = 排除指定」时才生效"));
    // 一行两列（原各占一行）：「排除目录」是「目录模式 = 排除指定」的配套按钮，
    // 拆开两行时看不出它俩的关系。右列名称留空 → 按钮自己的文字兼作名称。
    card->addEvenLabeledRow({MosaicPage::tr("目录模式"), QString()},
                            {tileDirMode_, excludeDirBtn_});

    tileListLoad_ = new QCheckBox(MosaicPage::tr("载入镶元列表"));
    tileListLoad_->setToolTip(MosaicPage::tr("只用素材目录下「镶元列表.txt」里记过的素材"
                                             "（没有这个文件时此项无效）"));
    tileListSave_ = new QCheckBox(MosaicPage::tr("保存镶元列表"));
    tileListSave_->setToolTip(MosaicPage::tr("全尺寸生成后，把本次用到的素材清单写成"
                                             "素材目录下的「镶元列表.txt」"));
    // 两个复选框 → 一行两列（原各占一行）
    card->addEvenLabeledRow({QString(), QString()}, {tileListLoad_, tileListSave_});

    // ---- 原「参数预设」卡并入 ----
    preset_ = new QComboBox;
    preset_->setAccessibleName(MosaicPage::tr("参数预设"));
    preset_->setToolTip(MosaicPage::tr("整套参数。出厂预设随软件分发、只读；\n"
                                       "「另存为…」存的预设放在 data/mosaic/presets/user。"));
    ParamCard::hugContents(preset_);
    // ⚠️ 预设条目是**运行时**才加的（refreshPresets），而 hugContents 是在**空表**上调的 ——
    //    算出来的宽度只够画一个空框，「（选择预设）」的最后一个「）」会被静默裁掉
    //    （Qt 不加省略号、不报错，就是少一个字）。这里按占位项显式垫一个最小宽度；
    //    出厂预设名最长也是 6 个字（使用全部图片），与占位项等宽；
    //    用户自己的预设名比它长时交给 Qt 省略号 —— 名字长度不可控，不能让它撑破半栏。
    preset_->setMinimumWidth(
        QFontMetrics(preset_->font()).horizontalAdvance(MosaicPage::tr("（选择预设）")) + 36);

    autoSave_ = new QCheckBox(MosaicPage::tr("记住上次设置"));
    autoSave_->setChecked(true);   // 出厂默认开启（参考软件会把上次设置留在设置文件里）
    autoSave_->setToolTip(MosaicPage::tr("关掉后每次启动都回到出厂默认值"
                                         "（预设不受影响，仍可随时载入）"));
    // 「预设」下拉短、复选框也短 → 挤一行（右半栏的名称为空，复选框自己兼作名称）
    card->addPairRow(MosaicPage::tr("预设"), preset_, QString(), autoSave_);

    presetSaveBtn_ = Theme::glyphButton(QStringLiteral("save"), MosaicPage::tr("另存为…"));
    presetSaveBtn_->setAccessibleName(MosaicPage::tr("保存预设"));
    presetSaveBtn_->setToolTip(MosaicPage::tr("把当前全部参数（含素材目录、蒙板图）存成一个命名预设"));
    presetLoadBtn_ = Theme::glyphButton(QStringLiteral("load"), MosaicPage::tr("载入"));
    presetLoadBtn_->setAccessibleName(MosaicPage::tr("载入预设"));
    presetLoadBtn_->setToolTip(MosaicPage::tr("把下拉里选中的预设套用到界面上"));
    presetDelBtn_ = Theme::glyphButton(QStringLiteral("remove"), MosaicPage::tr("删除"));
    presetDelBtn_->setAccessibleName(MosaicPage::tr("删除预设"));
    presetDelBtn_->setToolTip(MosaicPage::tr("删掉下拉里选中的预设（出厂预设不可删除）"));
    {
        // 三个按钮并排：裸 QWidget + 水平布局（和 addHalfRow 同理，不能直接塞进卡片）
        auto *row = new QWidget;
        row->setObjectName(QStringLiteral("ActionRow"));
        auto *hb = new QHBoxLayout(row);
        hb->setContentsMargins(0, 0, 0, 0);
        hb->setSpacing(6);
        hb->addWidget(presetSaveBtn_, 1);
        hb->addWidget(presetLoadBtn_, 1);
        hb->addWidget(presetDelBtn_, 1);
        card->addWidget(row);
    }

    card->addHint(MosaicPage::tr("预设存整套参数，载入后界面整体被替换；\n"
                                 "复刻参考软件的出厂预设只读，可用「另存为…」存副本。"));

    binder_.bind("tileDirMode", tileDirMode_);
    binder_.bind("tileListLoad", tileListLoad_);
    binder_.bind("tileListSave", tileListSave_);
    binder_.bind("autoSave", autoSave_);
    return card;
}
