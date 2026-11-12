// 马赛克页的**参数表单**：9 张卡片（画布尺寸 / 镶元与细分 / 颜色与边框 / 变形方式 /
// 匹配与优先级 / 输出位置与格式 / 附加产物 / 性能 / 素材与预设）的控件树在这里搭出来。
// 控件指针都是 MosaicPage 的成员（见 MosaicPage.h）：这里只造出来、摆好、挂 tooltip，读/写参数一律在主干。

#include "features/mosaic/ui/MosaicPage.h"
#include "features/mosaic/ui/MosaicPageKit.h"

#include "core/config/AppConfig.h"
#include "core/io/ImageIO.h"
#include "core/util/Format.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/OutputCard.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
// ⚠️ QSplitter 是 MosaicPage.h 前置声明的成员类型
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

using namespace mosaicui;

namespace {

// 「分辨率」下拉弹层里的档位**带单位**（照抄原版：300 DPI / 50 PPI），但输入框只放数字 ——
// itemText 同时喂「输入框」和「弹层列表」，没有显示/值分离，所以用 item delegate **只在弹层里**补单位。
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


ParamCard *MosaicPage::buildCanvasCard()
{
    auto *card = params()->addCard(MosaicPage::tr("画布尺寸"));

    // 原版「马赛克图尺寸」下拉共 29 项，这里把 7 个「nnnn 单位」占位收成一个「自定义」
    paper_ = rangeCombo(int(algo::MosaicPaper::Custom) + 1, [](int i) {
        return algo::paperName(algo::MosaicPaper(i));
    });
    paper_->setCurrentIndex(int(algo::MosaicPaper::A3));   // 原版默认 42×29 cm
    paper_->setAccessibleName(MosaicPage::tr("马赛克图尺寸"));
    paper_->setToolTip(MosaicPage::tr("选定单位与宽高，画布按源图比例装入不拉伸"));
    card->addRow(MosaicPage::tr("规格"), paper_);

    sizeW_ = new QDoubleSpinBox;
    sizeW_->setRange(0.1, 200000.0);
    sizeW_->setDecimals(2);
    sizeW_->setValue(42.0);
    ParamCard::hugSpin(sizeW_);
    sizeW_->setAccessibleName(MosaicPage::tr("宽"));
    sizeH_ = new QDoubleSpinBox;
    sizeH_->setRange(0.1, 200000.0);
    sizeH_->setDecimals(2);
    sizeH_->setValue(29.0);
    ParamCard::hugSpin(sizeH_);
    sizeH_->setAccessibleName(MosaicPage::tr("高"));
    // 「宽 | 高」与下面的「分辨率 | 单位」共用第一列宽度（见函数末尾的 alignPairColumns），
    card->addPairRowContent(MosaicPage::tr("宽"), sizeW_, MosaicPage::tr("高"), sizeH_);

    // 原版 combo#2「分辨率」：11 项，**档位只有数字、单位画在框内右侧**；
    // ⚠️ 单位**不写进档位文字**（itemText 是「显示 + 可编辑」同一套，写进去会被删改）；⚠️ 也不放单独的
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
    resolution_->setToolTip(MosaicPage::tr("每英寸像素数，定成品实际大小；可手输 36~4800"));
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
    sizeUnit_->setToolTip(MosaicPage::tr("各单位含义：打印尺寸、最长边、总像素、块数、蒙板"));
    //    用 addPairRow 的严格 50% 会挤出半栏、右侧被裁。
    card->addPairRowContent(MosaicPage::tr("分辨率"), resolution_,
                            MosaicPage::tr("单位"), sizeUnit_);

    // 蒙板图（原版手册 pp.33-39 的 Irregular Mosaics）：只有「尺寸单位 = 蒙板文件」时才启用
    maskBtn_ = Theme::glyphButton(QStringLiteral("image"), MosaicPage::tr("选择蒙板图…"));
    maskBtn_->setAccessibleName(MosaicPage::tr("蒙板图"));
    maskBtn_->setToolTip(maskButtonTip());
    card->addRow(MosaicPage::tr("蒙板"), maskBtn_);

    // 这行提示的口径随模式变（蒙板模式下宽 × 分辨率不参与）—— 见 syncEnabledState()
    canvasHint_ = card->addHint(MosaicPage::tr("输出像素 = 宽高 × 分辨率"));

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


ParamCard *MosaicPage::buildTileCard()
{
    auto *card = params()->addCard(MosaicPage::tr("镶元与细分"));

    tileDirBtn_ = Theme::glyphButton(QStringLiteral("folder"), MosaicPage::tr("选择镶元图片文件夹"));
    tileDirBtn_->setAccessibleName(MosaicPage::tr("素材目录"));
    card->addWidget(tileDirBtn_);

    // 5 项，顺序照抄原版：厘米/英寸/像素/块镶元/块镶元 x 行
    tileUnit_ = rangeCombo(5, [](int i) { return algo::tileUnitName(algo::TileUnit(i)); });
    // ⚠️ 出厂默认必须是「块镶元 x 行」—— 原版设置文件就是 TileUnit=tilesxrow TileSize=40；
    //    必须与 MosaicParams::tileUnit 默认值一致，否则 captureDefaults() 会把「厘米」记成出厂值。
    tileUnit_->setCurrentIndex(int(algo::TileUnit::TilesPerRow));
    tileUnit_->setAccessibleName(MosaicPage::tr("镶元尺寸单位"));
    tileUnit_->setToolTip(MosaicPage::tr("决定「数值」怎么量：打印尺寸/像素宽/总块数/每行块数"));

    tileSize_ = new QDoubleSpinBox;
    tileSize_->setDecimals(0);
    // 上限 400 是照「厘米 / 英寸」定的，但这个框在别的单位下量的是**像素数/块数** —— 填 1000 块都合理，
    // 400 却连四位都敲不进：QDoubleSpinBox 逐键校验，第 4 位超 range 被静默吞掉（实测想输 2014 只得到 201）。
    tileSize_->setRange(1, 9999);
    tileSize_->setValue(40);
    // ⚠️ hugSpin 必须在 setRange 之后：它按**取值域**的最长数字串定宽，
    ParamCard::hugSpin(tileSize_);
    tileSize_->setAccessibleName(MosaicPage::tr("镶元尺寸"));
    tileSize_->setToolTip(MosaicPage::tr("含义随「单位」而变；可填 1~9999"));

    // 原版靠 4 个可执行文件提供 4 种镶元宽高比（AndreaMosaic / Cinescope / DSLR / Square），这里做成一个参数。
    // ⚠️ 它管**所有**样式的镶元形状 —— 花式/混合的「N横M竖」是块数比例，不是几何比例，别拿它改镶元形状。
    tileAspect_ = rangeCombo(4, [](int i) { return algo::tileAspectName(algo::TileAspect(i)); });
    tileAspect_->setAccessibleName(MosaicPage::tr("镶元宽高比"));
    tileAspect_->setToolTip(MosaicPage::tr("每块镶元的形状；花式里的「N横M竖」是块数比例"));

    // 原版「样式」下拉 32 项 = 31 个样式 + 1 条「-- 大礼包 --」分隔线（0 基下标 21）。
    pattern_ = rangeCombo(int(algo::allPatterns().size()), [](int i) {
        return algo::patternName(algo::allPatterns().at(i));
    });
    pattern_->insertSeparator(algo::patternBonusPackIndex());
    pattern_->setAccessibleName(MosaicPage::tr("样式"));
    pattern_->setToolTip(MosaicPage::tr("格子排布方式，共 31 种；花式与混合从中心起排"));
    // 「单位 | 数值」+「样式 | 比例」+「½ | ¼」+「复用 | 间距」= 四行两列。
    // ⚠️ 四行**不能**严格对半：「样式」最宽条目 hug 出 238 > 半栏 204 —— 定宽控件超份额只溢出不缩
    card->addPairRowContent(MosaicPage::tr("单位"), tileUnit_,
                            MosaicPage::tr("数值"), tileSize_);
    card->addPairRowContent(MosaicPage::tr("样式"), pattern_,
                            MosaicPage::tr("比例"), tileAspect_);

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
    halfTile_->setToolTip(MosaicPage::tr("按比例把格子横切成 2 块；可直接敲数字"));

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
    quarterTile_->setToolTip(MosaicPage::tr("按比例把格子 2×2 切成 4 块；可敲数字"));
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
    dupLimit_->setToolTip(MosaicPage::tr("单张素材复用上限；文件名写 MAX[n] 可单独限"));

    // 原版 复用间距 下拉：无限制 / 不复用 / 2…15 块镶元以上 / nnn 块镶元以上。
    //    完整语义留在 tooltip，行标签压成「间距」，控件可访问名仍是「复用间距」。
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
    card->addPairRowContent(MosaicPage::tr("复用"), dupLimit_,
                            MosaicPage::tr("间距"), dupSpacing_);
    // 四行的第一列拉平 → 第二列同一起点（宽度取四行里最宽的那组，即「样式」238）
    card->alignPairColumns();

    binder_.bind("tileUnit", tileUnit_);
    binder_.bind("pattern", pattern_);
    binder_.bind("tileAspect", tileAspect_);
    binder_.bind("tileSize", tileSize_);
    // ⚠️ 可编辑下拉框在「停在 nnn 占位项 / 输入框被清空」时读出来是 -1（无有效值），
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
                          // ⚠️ 单位串必须与建控件时的档位文案一致（见 buildTileCard），否则读 ini 会写成
                          setNumComboValue(dupSpacing_, v.toInt(), MosaicPage::tr(" 块"));
                      });
    return card;
}


ParamCard *MosaicPage::buildPresetCard()
{
    auto *card = params()->addCard(MosaicPage::tr("素材与预设"));

    // 本工具只处理静态图片，保留这三个语义。
    tileDirMode_ = rangeCombo(3, [](int i) { return algo::tileDirModeName(algo::TileDirMode(i)); });
    tileDirMode_->setAccessibleName(MosaicPage::tr("素材目录模式"));
    tileDirMode_->setToolTip(MosaicPage::tr("设定扫描范围；排除指定跳过「排除目录」"));
    excludeDirBtn_ = Theme::glyphButton(QStringLiteral("remove"), MosaicPage::tr("排除目录…"));
    excludeDirBtn_->setAccessibleName(MosaicPage::tr("排除目录"));
    excludeDirBtn_->setToolTip(MosaicPage::tr("要跳过的子目录；仅「排除指定」模式生效"));
    card->addEvenLabeledRow({MosaicPage::tr("目录模式"), QString()},
                            {tileDirMode_, excludeDirBtn_});

    tileListLoad_ = new QCheckBox(MosaicPage::tr("载入镶元列表"));
    tileListLoad_->setToolTip(MosaicPage::tr("只用「镶元列表.txt」里记过的素材"));
    tileListSave_ = new QCheckBox(MosaicPage::tr("保存镶元列表"));
    tileListSave_->setToolTip(MosaicPage::tr("把用到的素材清单存成「镶元列表.txt」"));
    card->addEvenLabeledRow({QString(), QString()}, {tileListLoad_, tileListSave_});

    card->addSeparator();

    preset_ = new QComboBox;
    preset_->setAccessibleName(MosaicPage::tr("参数预设"));
    preset_->setToolTip(MosaicPage::tr("整套参数，选中即套用；出厂预设只读"));
    ParamCard::hugContents(preset_);
    // ⚠️ 预设条目是**运行时**才加的（refreshPresets），而 hugContents 在**空表**上调 —— 宽度只够空框，
    //    占位项末字被静默裁掉（Qt 不报错）。
    // 2026-11-08：原来垫「占位项宽 + 36」且策略留在 Fixed —— 1100 最小窗宽下「预设」半栏只有
    //    ~108px，组合框按 sizeHint 撑到 ~114，右端下拉箭头被裁。改成 **Preferred + 垫 24**：
    //    宽窗下仍按内容自适应（占位项完整显示），窄窗下允许压到最小宽（占位项出省略号），
    //    控件本身（含箭头）始终完整可见；更长的用户预设名照旧交给省略号。
    preset_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    preset_->setMinimumWidth(
        QFontMetrics(preset_->font()).horizontalAdvance(MosaicPage::tr("（选择预设）")) + 24);

    autoSave_ = new QCheckBox(MosaicPage::tr("记住上次设置"));
    autoSave_->setChecked(true);
    autoSave_->setToolTip(MosaicPage::tr("关掉后启动回到出厂默认值"));
    card->addPairRow(MosaicPage::tr("预设"), preset_, QString(), autoSave_);

    presetSaveBtn_ = Theme::glyphButton(QStringLiteral("save"), MosaicPage::tr("另存为新预设"));
    presetSaveBtn_->setAccessibleName(MosaicPage::tr("保存预设"));
    presetSaveBtn_->setToolTip(MosaicPage::tr("把当前全部参数存成命名预设"));
    presetDelBtn_ = Theme::glyphButton(QStringLiteral("remove"), MosaicPage::tr("删除预设"));
    presetDelBtn_->setAccessibleName(MosaicPage::tr("删除预设"));
    presetDelBtn_->setToolTip(MosaicPage::tr("删除选中的预设；出厂预设不可删"));
    {
        // 两个按钮并排：裸 QWidget + 水平布局（和 addHalfRow 同理，不能直接塞进卡片）
        auto *row = new QWidget;
        row->setObjectName(QStringLiteral("ActionRow"));
        auto *hb = new QHBoxLayout(row);
        hb->setContentsMargins(0, 0, 0, 0);
        hb->setSpacing(6);
        hb->addWidget(presetSaveBtn_, 1);
        hb->addWidget(presetDelBtn_, 1);
        card->addWidget(row);
    }

    binder_.bind("tileDirMode", tileDirMode_);
    binder_.bind("tileListLoad", tileListLoad_);
    binder_.bind("tileListSave", tileListSave_);
    binder_.bind("autoSave", autoSave_);
    return card;
}

// 原「颜色修改」+「通道权值」+「镶元边框」合并：改多少 / 力度多大 / 三通道各占多少 / 怎么描边。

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
    colorChange_->setToolTip(MosaicPage::tr("颜色向目标格子偏移的幅度；过大出现伪彩"));
    colorPriority_ = rangeCombo(5, [](int i) {
        return algo::colorPriorityName(algo::ColorChangePriority(i));
    });
    // 原版默认 ColorChangePriority = balanced
    colorPriority_->setCurrentIndex(int(algo::ColorChangePriority::Balanced));
    colorPriority_->setAccessibleName(MosaicPage::tr("颜色权值修改"));
    colorPriority_->setToolTip(MosaicPage::tr("颜色修改的力度：偏品质改得少，偏细节改得多"));
    card->addPairRow(MosaicPage::tr("修改"), colorChange_,
                     MosaicPage::tr("颜色权值"), colorPriority_);

    // 三个通道的匹配权重（原「通道权值」卡片）
    auto makeWeight = [](const QString &name) {
        auto *s = new QSpinBox;
        s->setRange(0, 100);
        s->setValue(1);
        s->setAccessibleName(name);
        s->setToolTip(MosaicPage::tr("匹配打分中该通道的权重 0~100"));
        ParamCard::hugSpin(s);
        return s;
    };
    wRed_ = makeWeight(MosaicPage::tr("红色权值"));
    wGreen_ = makeWeight(MosaicPage::tr("绿色权值"));
    wBlue_ = makeWeight(MosaicPage::tr("蓝色权值"));
    card->addEvenLabeledRow({MosaicPage::tr("红"), MosaicPage::tr("绿"), MosaicPage::tr("蓝")},
                            {wRed_, wGreen_, wBlue_});

    card->addSeparator();

    // 原版「边框颜色」11 项（黑色…灰色 + 自定义），**没有「无边框」**（那是「边框尺寸」= 0）。
    borderColor_ = rangeCombo(11, [](int i) { return algo::borderColorName(algo::BorderColor(i)); });
    borderColor_->setAccessibleName(MosaicPage::tr("边框颜色"));
    borderColor_->setToolTip(MosaicPage::tr("给每块镶元描边；不要边框就把边框尺寸设 0"));

    // 右侧色块：实时显示**当前会画出来的**边框色（照抄 HwSimPage::syncInkSwatch：纯图标按钮 + 14×14 图标）。
    // 点它也能开调色板 —— 下拉选中同一项不发 currentIndexChanged，想再改自定义色没有别的入口。
    borderSwatch_ = Theme::iconButton(QStringLiteral("image"),
                                      MosaicPage::tr("当前边框颜色；点击打开取色器"),
                                      24);
    borderSwatch_->setAccessibleName(MosaicPage::tr("边框颜色色块"));
    // 「名称 + 下拉 + 色块」三者一行：addRow 只收一个控件，所以手工排（同 addComboRow 的写法）。
    {
        auto *row = card->addRowLayout(4);
        row->addWidget(new QLabel(MosaicPage::tr("边框颜色")));
        row->addWidget(borderColor_);
        row->addWidget(borderSwatch_);
        row->addStretch(1);   // 余量甩到行末，三件套仍然紧贴左边缘
    }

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
    borderSize_->setToolTip(MosaicPage::tr("描边宽度，0=无边框；英寸/厘米按分辨率换算"));
    card->addPairRow(MosaicPage::tr("边框单位"), borderUnit_,
                     MosaicPage::tr("边框尺寸"), borderSize_);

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
                       MosaicPage::tr("允许水平镜像；素材文字会左右颠倒"));
    vFlipV_ = makeBox(MosaicPage::tr("垂直翻转"),
                      MosaicPage::tr("允许上下翻转，部分素材会上下颠倒"));
    vRot90_ = makeBox(MosaicPage::tr("旋转 90 度"),
                      MosaicPage::tr("允许旋转 90 度；有竖图须勾上本项或 270 度"));
    vRot180_ = makeBox(MosaicPage::tr("旋转 180 度"), QString());
    vRot270_ = makeBox(MosaicPage::tr("旋转 270 度"),
                       MosaicPage::tr("允许旋转 270 度；与 90 度各管一个朝向"));
    vIntegral_ = makeBox(MosaicPage::tr("整块铺满（IntegralTiles）"),
                         MosaicPage::tr("默认裁边防拉伸；勾上则铺满但可能轻微拉伸"));

    // 出厂默认 = 原始 + 镜像 + 旋转 90 + 旋转 270（对应 TileVariants=103 的多朝向思路，覆盖横竖图）。
    // ⚠️ 必须显式 setChecked —— QCheckBox 默认不勾，首次运行（无配置文件）会全部落空变成「只允许原图」。
    // 「整块铺满」刻意**不勾**：宁可裁边，不要在某个方向上压扁。
    vOriginal_->setChecked(true);
    vMirror_->setChecked(true);
    vRot90_->setChecked(true);
    vRot270_->setChecked(true);

    // 6 个朝向开关排成**三列等分**（2 行 × 3 列）：第一行「不旋转」、第二行「旋转」；名称留空由复选框兼作。
    // ⚠️ 三列列宽实测 ~130 物理像素，「旋转 180/270 度」的 sizeHint 已到 130~132 —— 文案再加一个字
    //    就被**静默裁掉**（Qt 不报错），改文案前先量一遍控件实际尺寸。
    const QStringList noName{QString(), QString(), QString()};
    card->addEvenLabeledRow(noName, {vOriginal_, vMirror_, vFlipV_});
    card->addEvenLabeledRow(noName, {vRot90_, vRot180_, vRot270_});
    card->addWidget(vIntegral_);
    card->addHint(MosaicPage::tr("勾得越多朝向越多，但文字/人脸会被转过去。"));

    binder_.bind("vOriginal", vOriginal_);
    binder_.bind("vMirror", vMirror_);
    binder_.bind("vFlipV", vFlipV_);
    binder_.bind("vRot90", vRot90_);
    binder_.bind("vRot180", vRot180_);
    binder_.bind("vRot270", vRot270_);
    binder_.bind("vIntegral", vIntegral_);
    return card;
}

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
    imageCompare_->setToolTip(MosaicPage::tr("颜色在打分中的权重；较强重色彩，较弱重结构"));

    imageDetail_ = rangeCombo(8, [](int i) {
        return algo::imageDetailName(algo::ImageDetail(i));
    });
    imageDetail_->setAccessibleName(MosaicPage::tr("图像细节"));
    imageDetail_->setToolTip(MosaicPage::tr("每格精挑的候选数；越大越贴合也越慢"));
    card->addPairRow(MosaicPage::tr("反差"), imageCompare_,
                     MosaicPage::tr("细节"), imageDetail_);

    // 「中等细节」是「图像细节」的手工覆盖值（原版 Advanced.ImageCompare.MediumDetail）——
    // 放在紧挨着它的下一行，别塞进「颜色与边框」那张卡。
    mediumDetail_ = new QSpinBox;
    mediumDetail_->setRange(-1, 100);
    mediumDetail_->setValue(-1);
    mediumDetail_->setSpecialValueText(MosaicPage::tr("-1 自动"));
    mediumDetail_->setAccessibleName(MosaicPage::tr("中等细节"));
    mediumDetail_->setToolTip(MosaicPage::tr("候选占比，覆盖「图像细节」；-1 不覆盖"));
    ParamCard::hugSpin(mediumDetail_);

    // 原版没有这个下拉（是本工具自加的）：条目短 → 与「中等细节」挤在同一行（原各占一行）
    tileOrder_ = rangeCombo(4, [](int i) { return algo::tileOrderName(algo::TileOrder(i)); });
    tileOrder_->setAccessibleName(MosaicPage::tr("放置顺序"));
    tileOrder_->setToolTip(MosaicPage::tr("「使用全部图片」时未用素材的补位次序"));
    card->addPairRow(MosaicPage::tr("中等细节"), mediumDetail_,
                     MosaicPage::tr("顺序"), tileOrder_);

    // 自定义镶元变体 = 高品质之上 + `名字___变体.jpg` 当同一张图的变体（手册 p.14：3 文件 × 8 变形 = 24 张）。
    // 本实现差别在**选图次序**：高品质先备候选清单再按稀缺度从差到好分配；两档**打分函数完全相同**（Mosaic.cpp 的 scoreOf）。
    processing_ = rangeCombo(3, [](int i) {
        return algo::mosaicProcessingName(algo::MosaicProcessing(i));
    });
    // 原版默认 = High Quality
    processing_->setCurrentIndex(int(algo::MosaicProcessing::HighQuality));
    processing_->setAccessibleName(MosaicPage::tr("处理模式"));
    processing_->setToolTip(MosaicPage::tr("高品质更好更占内存，快速省内存质量较低"));
    card->addRow(MosaicPage::tr("处理模式"), processing_);

    tileArea_ = rangeCombo(6, [](int i) {
        return algo::tileAreaName(algo::TilePriorityArea(i));
    });
    tileArea_->setAccessibleName(MosaicPage::tr("镶元位置优先级"));
    tileArea_->setToolTip(MosaicPage::tr("成品哪部分优先用好镶元；只影响挑素材"));

    useAllImages_ = ParamCard::makeCheck(MosaicPage::tr("使用全部图片"), MosaicPage::tr("让素材列表里每张图至少出现一次，即使略微降低成品质量。"));
    // 一行两列（原各占一行）：两个都是「每块镶元挑哪张素材」的口径。
    card->addEvenLabeledRow({MosaicPage::tr("位置优先级"), QString()},
                            {tileArea_, useAllImages_});

    binder_.bind("imageCompare", imageCompare_);
    binder_.bind("imageDetail", imageDetail_);
    binder_.bind("mediumDetail", mediumDetail_);
    binder_.bind("tileOrder", tileOrder_);
    binder_.bind("useAllImages", useAllImages_);
    binder_.bind("tileArea", tileArea_);
    binder_.bind("processing", processing_);
    return card;
}


ParamCard *MosaicPage::buildExtraCard()
{
    auto *card = params()->addCard(MosaicPage::tr("附加产物"));

    individualTiles_ = ParamCard::makeCheck(
        MosaicPage::tr("保存独立镶元"),
        MosaicPage::tr("把本次用到的每张素材单独复制一份到「镶元」子目录，方便打印后手工拼贴"));

    splitMosaic_ = ParamCard::makeCheck(MosaicPage::tr("分割马赛克图"), MosaicPage::tr("保存时把成品切成多张小图，文件名形如 名称_01x01.jpg"));
    createMaskFile_ = ParamCard::makeCheck(MosaicPage::tr("生成蒙板"), MosaicPage::tr("额外生成一张灰度蒙板图，可用图像软件修饰后当模板用"));

    // 分割口径（原版手册：「set the Width and the Height in one of the three available
    splitUnit_ = rangeCombo(3, [](int i) { return algo::splitUnitName(algo::SplitUnit(i)); });
    splitUnit_->setAccessibleName(MosaicPage::tr("分割单位"));
    splitUnit_->setToolTip(MosaicPage::tr("每片按像素/镶元数/行列数计"));

    auto mkSplit = [](const QString &name, const QString &tip) {
        auto *s = new QSpinBox;
        s->setRange(0, 100000);
        s->setValue(0);
        s->setSpecialValueText(MosaicPage::tr("自动"));
        s->setAccessibleName(name);
        s->setToolTip(tip);
        ParamCard::hugSpin(s);
        return s;
    };
    splitW_ = mkSplit(MosaicPage::tr("分割宽"), MosaicPage::tr("为 0 时按高自动推算"));
    splitH_ = mkSplit(MosaicPage::tr("分割高"), MosaicPage::tr("为 0 时按宽自动推算"));

    const QStringList noName{QString(), QString()};
    card->addEvenLabeledRow(noName, {individualTiles_, createMaskFile_});

    card->addSeparator();

    // 分割 4 项排成 **2 列 × 2 行（两列等分）**：左列「开关 + 宽」，右列「单位 + 高」。
    //    等分的前提是每列放得下（半栏 135，当前各条 ~99~110），文案变长要重量。
    card->addEvenLabeledRow({QString(), MosaicPage::tr("分割单位")},
                            {splitMosaic_, splitUnit_});
    card->addEvenLabeledRow({MosaicPage::tr("分割宽"), MosaicPage::tr("分割高")},
                            {splitW_, splitH_});

    card->addHint(MosaicPage::tr("以上都只在「保存结果」时生效。"));

    binder_.bind("individualTiles", individualTiles_);
    binder_.bind("splitMosaic", splitMosaic_);
    binder_.bind("createMaskFile", createMaskFile_);
    binder_.bind("splitUnit", splitUnit_);
    binder_.bind("splitW", splitW_);
    binder_.bind("splitH", splitH_);
    return card;
}


ParamCard *MosaicPage::buildPerfCard()
{
    auto *card = params()->addCard(MosaicPage::tr("性能"));

    threadCount_ = new QSpinBox;
    threadCount_->setRange(0, 64);
    threadCount_->setValue(0);
    threadCount_->setSpecialValueText(MosaicPage::tr("自动"));
    ParamCard::hugSpin(threadCount_);
    threadCount_->setAccessibleName(MosaicPage::tr("进程数"));
    threadCount_->setToolTip(MosaicPage::tr("并行解码线程数，0=按核心数，重新载入才生效"));

    memoryMax_ = new QSpinBox;
    memoryMax_->setRange(64, 64000);
    memoryMax_->setValue(1500);
    memoryMax_->setSingleStep(100);
    ParamCard::hugSpin(memoryMax_);
    // 同上：单位走框内右侧小字，不进输入框文本。
    ui::attachUnitSuffix(memoryMax_, QStringLiteral("MB"));
    memoryMax_->setAccessibleName(MosaicPage::tr("内存上限"));
    memoryMax_->setToolTip(MosaicPage::tr("成品位图内存上限；超过会拦下全尺寸生成"));

    priority_ = rangeCombo(8, [](int i) { return algo::procPriorityName(algo::ProcPriority(i)); });
    priority_->setAccessibleName(MosaicPage::tr("进程优先级"));
    priority_->setToolTip(MosaicPage::tr("生成时的 CPU 优先级；后台跑选「最低」"));

    //    addPairRow 严格 50% 会把数字框右边界盖掉（用户反馈「边框显示不出来」）。
    card->addPairRowContent(MosaicPage::tr("内存上限"), memoryMax_,
                            MosaicPage::tr("进程数"), threadCount_);
    card->addRow(MosaicPage::tr("优先级"), priority_);
    card->alignPairColumns();

    binder_.bind("threadCount", threadCount_);
    binder_.bind("memoryMax", memoryMax_);
    binder_.bind("priority", priority_);
    return card;
}


ParamCard *MosaicPage::buildOutputCard()
{
    // 整张卡交给 ui::OutputCard（五页共用的深模块）；留在这里的只有**本页特有**四项：
    // 档位表、出厂后缀「_马赛克」、目录回退名「马赛克输出」、「指定路径」之上叠的「同名子目录」规则（→ dirOverride）。
    ui::OutputSpec spec;
    spec.cardTitle = MosaicPage::tr("输出位置与格式");
    spec.modeLabel = MosaicPage::tr("输出方式");
    // 出厂默认「原路径重命名」：结果落在源图旁边，不要求先选目录（口径同批量压缩页）。
    spec.modes = {{MosaicPage::tr("原路径重命名"), false}, {MosaicPage::tr("指定路径"), true}};
    spec.suffixLabel = MosaicPage::tr("后缀");
    spec.suffixDefault = MosaicPage::tr("_马赛克");
    spec.suffixAccessibleName = MosaicPage::tr("文件名后缀");
    spec.dirAccessibleName = MosaicPage::tr("输出目录");
    spec.dirFallbackName = MosaicPage::tr("马赛克输出");
    spec.syncDirButton = [](QPushButton *btn, bool pick, const QString &dir) {
        // 非「指定路径」档固定显示「源目录」—— 免得一个灰掉的按钮上写着
        if (pick)
            ui::syncDirButton(btn, dir, MosaicPage::tr("输出目录"),
                              MosaicPage::tr("输出目录：马赛克输出"));
        else
            ui::syncDirButton(btn, QString(), MosaicPage::tr("输出目录"),
                              MosaicPage::tr("源目录"));
    };
    spec.suffixText = [](const QString &raw) {
        return raw.isEmpty() ? MosaicPage::tr("_马赛克") : raw;
    };
    spec.hintText = [](int mode, const QString &sfx, bool) {
        return mode == 0 ? MosaicPage::tr("写在源图旁：a.jpg → a%1.jpg").arg(sfx)
                         : MosaicPage::tr("写到上面选的目录，原图不动");
    };
    // 「格式」是标准行序里没有的额外行（后缀行之后、目录按钮之前）；按 outFormatOrder 列、
    // 只列本机真写得出的档位（判定在 core/io/ImageIO::canSaveSuffix，与批量压缩共用一份）。
    spec.extraRows = [this](ParamCard *card) {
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
        fileFormat_->setToolTip(MosaicPage::tr("TIFF/PSD 无损利修图，WebP 最小但兼容差"));
        // ⚠️「格式」只能单独占一整行：最长的两个条目「超高品质 (.JPG  100%)」和
        card->addRow(MosaicPage::tr("格式"), fileFormat_);
    };
    // 目录口径：「指定路径」之上还叠了「同名子目录」规则（含「每次新建」的重名避让）
    // → 整条覆盖掉，模块的默认口径对本页不适用。
    spec.dirOverride = [this](const QString &sourcePath) {
        // 「原路径重命名」：源图所在目录（口径同批量压缩页，也就是模块的默认口径）
        if (outCard_->modeIndex() == 0) {
            return sourcePath.isEmpty() ? QDir::currentPath()
                                        : QFileInfo(sourcePath).absolutePath();
        }
        QString base = ui::defaultOutputDir(outCard_->pickedDir(), curPath_,
                                            MosaicPage::tr("马赛克输出"));
        if (curPath_.isEmpty())
            return base;
        const QString stem = QFileInfo(curPath_).completeBaseName();
        if (params_.subdir == algo::SubdirMode::Create) {
            base += QLatin1Char('/') + stem;
        } else if (params_.subdir == algo::SubdirMode::New) {
            QString dir = base + QLatin1Char('/') + stem;
            for (int n = 2; n < 1000 && QDir(dir).exists(); ++n)
                dir = base + QLatin1Char('/') + stem + QStringLiteral("_%1").arg(n);
            base = dir;
        }
        return base;
    };

    outCard_ = std::make_unique<ui::OutputCard>(params(), spec);

    outCard_->modeCombo()->setToolTip(MosaicPage::tr("原路径写在源图旁；指定路径写到所选目录"));
    outCard_->suffixEdit()->setToolTip(MosaicPage::tr("追加在输出文件名末尾"));
    outCard_->dirButton()->setToolTip(MosaicPage::tr("成品与附加文件的存放目录"));

    outCard_->setOnChanged([this] { saveSettings(); });

    binder_.bind("outMode", outCard_->modeCombo());
    binder_.bind("fileFormat", fileFormat_);
    return outCard_->card();
}
