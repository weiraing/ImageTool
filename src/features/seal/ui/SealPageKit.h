#pragma once

// 印章页的「常量契约表 + 控件小工具」：卡片装配（SealPageCards.cpp）与页面主干（SealPage.cpp）
// 共用，单独一个头文件，函数一律 inline。与 MosaicPageKit.h 同款分片范式。

#include "features/seal/ui/SealPage.h"

#include "ui/SwatchStyle.h"   // 色块尺寸/样式与手写「墨色」行/证件照「背景」卡同源
#include "ui/widgets/ParamCard.h"

#include <QComboBox>
#include <QFontDatabase>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QVector>

#include <functional>

namespace sealui {


constexpr int kAutoPreviewMs = 500;
// 右侧参数区固定宽（同 EditPage 的控制区思路：固定宽不让预览被挤）；360 而非 EditPage 的 300：本页参数多是成对 spinbox 同行，取原分栏初始宽度。
constexpr int kControlWidth = 360;
constexpr int kCardMinWidth = 280;   // 卡片最小宽 = 控制区宽 - 区块左右边距，兜住最挤的成对行
// 数字框统一宽：hugSpin 贴值域宽对 1~2 位上限的框太窄（外边线/内边线等），全卡钉同一宽才齐
constexpr int kSpinWidth = 72;

// ── 常量契约表（改任何一张表前先读注释）──────────────────

// 常见印章色。末项「自定义…」的 data 是空串 —— 用「空 / 非空」区分预设与自定义（表里加减颜色不用改判断）。
struct ColorPreset {
    const char *name;
    const char *hex;
};
constexpr ColorPreset kColorPresets[] = {
    {"深红", "#cc0000"}, {"红", "#E60012"}, {"蓝", "#0070C0"}, {"绿", "#00B050"}, {"紫", "#7030A0"},
};
constexpr int kColorPresetCount = 5;

// 中心图案预设名（贴图从原工具 ImageList 提取，resources/seal/patterns/p00..p24）；0 号 = 实心五角星（原工具出厂默认），
// 24 号 = 空白贴图（即「无图案」）。⚠️ 顺序即贴图索引即 ini 契约（= 原工具下拉顺序，已用原软件逐项选中截图核对），只许在表尾追加。
constexpr const char *kPatternNames[] = {
    "五角星·实心",
    "圆形徽章·一",
    "圆形徽章·二",
    "圆形徽章·三",
    "花环徽·一",
    "齿轮徽",
    "花环徽·二",
    "中国地图",
    "圆环徽·一",
    "圆环徽·二",
    "五角星·描边",
    "翼形徽",
    "星形徽·一",
    "星形徽·二",
    "圆形徽章·四",
    "圆形徽章·五",
    "团花徽·一",
    "团花徽·二",
    "团花徽·三",
    "镰刀锤子·一",
    "镰刀锤子·二",
    "镰刀锤子·三",
    "镰刀锤子·四",
    "镰刀锤子·五",
    "无图案",
};
constexpr int kPatternCount = 25;
constexpr int kPatternImageSentinel = 100;   // 「自定义图片」项的 combo data

// ── 控件构建辅助 ──────────────────────────────────────────

// 首项「默认字体」= 空族名（走应用默认字体）。⚠️ 出厂默认必须钉在这项：字体枚举随机器/平台变化
// （offscreen 下 families() 可能只有 1 项甚至名字是乱码），按枚举结果选默认会让 paramgate 契约不稳定；宋体等留给用户自选并持久化。
inline void fillFontCombo(QComboBox *combo,
                   const QVector<QPair<QString, QString>> &bundled)
{
    combo->addItem(SealPage::tr("默认字体"), QString());
    for (const QString &family : QFontDatabase::families())
        combo->addItem(family, family);
    // 打包字体不再构造期注册进 QFontDatabase（启动内存优化，见 loadBundledFonts），
    // families() 里看不到它们 —— 显式按扫描结果补在列表尾部（与旧版 families() 把
    // 应用字体追加在系统字体之后的顺序一致，paramgate 的下拉序契约不变）。
    for (const auto &pf : bundled) {
        if (combo->findData(pf.second) < 0)
            combo->addItem(pf.first, pf.second);
    }
    combo->setCurrentIndex(0);
}

// 等分行（addEvenLabeledRow）里的数字框：解锁 hugSpin 的钉宽 —— 数字框跟随
// 本格宽度（格宽 = 等分宽 − 对齐后的标签宽）。⚠️ 不要再钉下限：标签宽的格子会溢出被裁。
inline void sealStretchSpin(QSpinBox *spin)
{
    spin->setMaximumWidth(QWIDGETSIZE_MAX);
}

// 颜色 ⇄ ini 串：命中预设返回表内 hex（与旧颜色下拉的 data 完全一致），自定义返回 name()
//（小写，与旧「自定义…」项回填的 data 一致）—— 颜色键改 bindValue 后键名与取值格式不变。
inline QString sealColorState(const QColor &c)
{
    for (const ColorPreset &p : kColorPresets)
        if (QColor(QLatin1String(p.hex)) == c)
            return QString::fromLatin1(p.hex);
    return c.name();
}

// 颜色行：一行平铺「仿真印章色」预设色块，末位「自定义」开取色器（hwsim「墨色」行同款，
// cardSwatchStyle 与证件照「背景」卡同源）。色块不进 binder —— 颜色键走 bindValue（成员
// QColor ⇄ 上面 sealColorState 的串格式），键名与取值格式与旧下拉时代一致。
inline void addSealColorRow(ParamCard *card, QVector<QPushButton *> &swatches,
                     const QString &accessPrefix, int shapeIdx,
                     const std::function<void(int, int)> &onPick)
{
    auto *row = card->addRowLayout(6);
    row->addWidget(new QLabel(SealPage::tr("颜色")));
    for (int i = 0; i <= kColorPresetCount; ++i) {
        auto *sw = new QPushButton;
        sw->setFixedSize(cardSwatchSize());
        sw->setCheckable(true);
        sw->setFocusPolicy(Qt::NoFocus);
        sw->setCursor(Qt::PointingHandCursor);
        const bool preset = i < kColorPresetCount;
        sw->setStyleSheet(cardSwatchStyle(preset ? QColor(QLatin1String(kColorPresets[i].hex)).rgba()
                                                 : QRgb(0),
                                         preset, false));
        sw->setToolTip(preset
                           ? SealPage::tr("印章颜色：%1（%2）").arg(
                                 SealPage::tr(kColorPresets[i].name),
                                 QColor(QLatin1String(kColorPresets[i].hex)).name().toUpper())
                           : SealPage::tr("自定义颜色…；点击打开取色器"));
        sw->setAccessibleName(preset
                                  ? accessPrefix + SealPage::tr(" %1").arg(SealPage::tr(kColorPresets[i].name))
                                  : accessPrefix + SealPage::tr(" 自定义"));
        QObject::connect(sw, &QPushButton::clicked, sw,
                         [onPick, shapeIdx, i] { onPick(shapeIdx, i); });
        row->addWidget(sw);
        swatches.append(sw);
    }
    row->addStretch(1);
}

// 页签页竖排卡片 → 套滚动区兜住超长内容（页签内容高度 > 右栏可用高度）。
inline QScrollArea *wrapScroll(QWidget *page)
{
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    return scroll;
}

// 竖排参数面板里的一张卡：宽度交给面板（拉伸填满）。
inline ParamCard *addStackCard(QVBoxLayout *box, const QString &title)
{
    auto *card = new ParamCard(title);
    card->setMinimumWidth(kCardMinWidth);
    box->addWidget(card);
    return card;
}

// ── 类型标签 ⇄ 形状映射 ──
// 显示顺序沿用参考站（圆形/椭圆/方形/私章）；枚举序 paramgate 契约尾部追加（0圆 1方 2椭圆 3私章）；
// ⚠️ typeGroup_ 按钮 id = Shape 枚举值 = ini 的 shapePage（旧值 0/1 语义不变），栈页号 = 显示序。
constexpr seal::Shape kTypeOrder[] = {
    seal::Shape::Round, seal::Shape::Ellipse, seal::Shape::Square, seal::Shape::Personal,
};

inline int stackIndexFor(seal::Shape s)
{
    for (int i = 0; i < 4; ++i)
        if (kTypeOrder[i] == s)
            return i;
    return 0;
}

// 右栏标题 / 另存为默认文件名用
inline QString shapeTitle(seal::Shape s)
{
    switch (s) {
    case seal::Shape::Round: return SealPage::tr("圆形章");
    case seal::Shape::Ellipse: return SealPage::tr("椭圆章");
    case seal::Shape::Square: return SealPage::tr("方形章");
    case seal::Shape::Personal: return SealPage::tr("私章篆刻");
    }
    return SealPage::tr("圆形章");
}

inline QString shapeShortName(seal::Shape s)
{
    switch (s) {
    case seal::Shape::Round: return SealPage::tr("圆形");
    case seal::Shape::Ellipse: return SealPage::tr("椭圆");
    case seal::Shape::Square: return SealPage::tr("方形");
    case seal::Shape::Personal: return SealPage::tr("私章");
    }
    return SealPage::tr("圆形");
}


} // namespace sealui
