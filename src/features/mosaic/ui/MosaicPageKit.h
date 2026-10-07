#pragma once

// 马赛克页的「控件小工具」：卡片表单（MosaicPageCards.cpp）与页面主干
// （MosaicPage.cpp）都要用，所以单独一个头文件，函数一律 inline。
//
// 这里只放**造控件与读写控件**的无状态代码；带常量的运行参数（预览防抖、素材上限、
// 进程优先级…）留在主干的匿名 namespace 里，别顺手挪进来。

#include "features/mosaic/Mosaic.h"
#include "features/mosaic/ui/MosaicPage.h"
#include "ui/Theme.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QFontMetrics>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QVector>

namespace mosaicui {

// 「显示文字 → 数值」一一对应的下拉框，自动贴合内容宽度。
// 把枚举值顺序展开成 0..n-1 的下拉框（枚举定义顺序 = 下拉顺序）。
// ⚠️ addComboRow 只塞显示文字、不写 userData，凡是用 currentData() 读值的下拉框都得走这里。
template <typename F>
inline QComboBox *rangeCombo(int n, F nameOf)
{
    auto *c = new QComboBox;
    for (int i = 0; i < n; ++i)
        c->addItem(nameOf(i), i);
    ParamCard::hugContents(c);
    return c;
}

// ---- 「预设 + 可自定义输入」的数字下拉框 ------------------------------
// 复刻原版 ½ 镶元 / ¼ 镶元 / 复用次数 / 复用间距 / 颜色修改 这五个控件：
// 下拉里是一串档位（含「-- 大礼包 --」「-- 专业版 --」这类分组标题），
// 同时**可以直接敲数字**（原版最后一项就是「nnn %」这种占位）。
//
// 实现：QComboBox 设为可编辑，档位文字原样显示、数值放 userData；
// 分组标题用 Qt 的 insertSeparator（不可选中，视觉上与原版一致）。
constexpr int kNumSep = -1;      // 分组标题（分隔线）
constexpr int kNumCustom = -2;   // 原版的「nnn …」占位项：选中后清空输入框让用户自己敲

struct NumItem {
    QString text;
    int value;
    int unit = -1;   // 档位自带的单位（只有「分辨率」用；-1 = 不带单位）
};

// ⚠️ 可编辑下拉框**不能**用 hugContents 定宽：Qt 的 AdjustToContents 是按
//    「当前文字 + 输入框自带内边距」估宽的，换个更长的档位就会被裁字
//    （实测「无限次」只画出「限次」—— 输入框为了让光标可见把文字左移了）。
//    这里按「最长条目 + 输入框/箭头余量」显式定宽。
inline void hugEditableCombo(QComboBox *c)
{
    const QFontMetrics fm(c->font());
    int w = 0;
    for (int i = 0; i < c->count(); ++i)
        w = qMax(w, fm.horizontalAdvance(c->itemText(i)));
    // ⚠️ 占位提示（placeholderText）也要算进去：档位很短、占位很长时（如「分辨率」档位最长
    //    只有「1800」、占位是「自定义」），只按档位定宽会把清空后的提示裁掉。
    if (QLineEdit *le = c->lineEdit())
        w = qMax(w, fm.horizontalAdvance(le->placeholderText()));
    // 48 = 输入框左右内边距 + 输入框边框 + 下拉箭头 + 控件边框的余量
    c->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    c->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    c->setFixedWidth(w + 48);
    if (QAbstractItemView *v = c->view())
        v->setMinimumWidth(w + 36);   // 弹层按最长条目撑开，不受控件宽度限制
}

// ⚠️ 占位提示（placeholderText）只写「自定义」，**不带单位**。
//    hugEditableCombo 把占位文字也算进控件宽度，而「自定义 块」「自定义 次」「自定义%」
//    比任何一个档位文字都宽 —— 于是这些下拉框全都由**占位**决定宽度，凭空多占 10~24
//    物理像素。放进「一行两列」里就直接顶破卡片右边界：「½ 镶元 / ¼ 镶元」那行两组各
//    208 > 半栏 204，右侧下拉框的圆角边框被卡片裁掉（用户反馈过）。
//    单位由档位文字本身（「3 块」「10%」「500 次」）和 tooltip 表达，占位只负责
//    「这里可以自己敲」这一层意思，不需要重复单位。
inline QComboBox *numCombo(const QVector<NumItem> &items)
{
    auto *c = new QComboBox;
    c->setEditable(true);
    c->setInsertPolicy(QComboBox::NoInsert);
    for (const NumItem &it : items) {
        if (it.value == kNumSep) {
            c->insertSeparator(c->count());
            continue;
        }
        c->addItem(it.text, it.value);
        // 档位自带的单位放 UserRole+1 —— 「分辨率」要靠它区分 300 DPI 与 300 PPI
        // （两者数值相同，只看 userData 选不出正确档位）。
        if (it.unit >= 0)
            c->setItemData(c->count() - 1, it.unit, Qt::UserRole + 1);
    }
    c->lineEdit()->setPlaceholderText(MosaicPage::tr("自定义"));
    // 选中「nnn …」占位项 → 清空输入框并把焦点交给它，用户直接敲数字
    QObject::connect(c, &QComboBox::currentIndexChanged, c, [c](int i) {
        if (i >= 0 && c->itemData(i).toInt() == kNumCustom) {
            c->setEditText(QString());
            c->lineEdit()->setFocus();
        }
    });
    hugEditableCombo(c);
    return c;
}

// 读值。返回 -1 表示「当前停在 nnn 占位项 / 输入框是空的」——调用方应保持原值。
inline int numComboValue(const QComboBox *c)
{
    if (!c)
        return -1;
    const int idx = c->currentIndex();
    if (idx >= 0) {
        const QVariant d = c->itemData(idx);
        if (d.isValid()) {
            const int v = d.toInt();
            return v == kNumCustom ? -1 : v;
        }
    }
    // 用户手输：从文本里抠出第一段数字（"35%" → 35，"12 次" → 12）
    static const QRegularExpression re(QStringLiteral("(-?\\d+)"));
    const QRegularExpressionMatch m = re.match(c->currentText());
    return m.hasMatch() ? m.captured(1).toInt() : -1;
}

// 写值：优先选中 userData 正好等于 v 的档位；没有就把 v 作为自定义文本填进去
inline void setNumComboValue(QComboBox *c, int v, const QString &unit)
{
    if (!c || v < 0)
        return;
    const int idx = c->findData(v);
    if (idx >= 0) {
        c->setCurrentIndex(idx);
        return;
    }
    QSignalBlocker b(c);
    c->setCurrentIndex(-1);
    c->setEditText(QStringLiteral("%1%2").arg(v).arg(unit));
}

// 「分辨率」档位的写值：数值 **和** 单位都要对上。
// ⚠️ 不能直接用 setNumComboValue：300 DPI 与 300 PPI 数值相同，findData(300) 永远返回第一个
//    （「300 DPI」），于是默认值 / 读设置都会落到错误的组里。
inline void setResCombo(QComboBox *c, int v, algo::ResUnit u)
{
    if (!c || v < 0)
        return;
    for (int i = 0; i < c->count(); ++i) {
        if (c->itemData(i).toInt() == v && c->itemData(i, Qt::UserRole + 1).toInt() == int(u)) {
            c->setCurrentIndex(i);
            return;
        }
    }
    // 没有正好对上的档位（手输值）→ 清掉选中项，只把数字填进输入框。
    // ⚠️ 单位不进文本：它由框内右侧的小字后缀单独显示，写进文本用户就能删改。
    QSignalBlocker b(c);
    c->setCurrentIndex(-1);
    c->setEditText(QString::number(v));
}

// 蒙板图按钮的出厂文案。构造与「清空蒙板」两处共用，避免文案漂移。
inline QString maskButtonTip()
{
    return MosaicPage::tr("不规则马赛克的模板：每块连通同色区域变成一块镶元。\n"
                          "白 = 背景（不铺镶元，用边框色填）；黑 = 并入最近的镶元；\n"
                          "请用纯色、别带渐变，并保存为最高画质的 JPG");
}

// 「复用间距」的提示分可用/禁用两种，造控件（Cards）与联动刷新（主干）都要写，
// 集中在这里，避免两处文案漂移。
inline QString dupSpacingTip()
{
    return MosaicPage::tr("同一张素材两次出现至少隔开几块，建议 ≥3。\n"
                          "值太大而素材不够时会出现空缺。");
}

inline QString dupSpacingDisabledTip()
{
    return MosaicPage::tr("复用次数选了「不复用」，素材不会重复，这个间距没有意义");
}

} // namespace mosaicui
