#pragma once

// 马赛克页的「控件小工具」：卡片表单与页面主干都要用，单独一个头文件，函数一律 inline。

#include "features/mosaic/Mosaic.h"
#include "features/mosaic/ui/MosaicPage.h"

#include "ui/UiUtils.h"
#include "ui/Theme.h"
#include "ui/widgets/ParamCard.h"
// ⚠️ ParamTabs.h **不是**死 include：`params()` 来自基类 WorkbenchPage、返回 `ParamTabs *`。
#include "ui/widgets/ParamTabs.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QFontMetrics>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QVector>

namespace mosaicui {

// 「显示文字 → 数值」一一对应的下拉框，自动贴合内容宽度（枚举定义顺序 = 下拉顺序）。
// ⚠️ 凡是用 currentData() 读值的下拉框都得走这里（addComboRow 不写 userData）。
template <typename F>
inline QComboBox *rangeCombo(int n, F nameOf)
{
    auto *c = new QComboBox;
    for (int i = 0; i < n; ++i)
        c->addItem(nameOf(i), i);
    ParamCard::hugContents(c);
    return c;
}

// 复刻原版 ½ 镶元 / ¼ 镶元 / 复用次数 / 复用间距 / 颜色修改 五个控件：档位下拉 + **可直接敲数字**。
constexpr int kNumSep = -1;
constexpr int kNumCustom = -2;   // 原版的「nnn …」占位项：选中后清空输入框让用户自己敲

struct NumItem {
    QString text;
    int value;
    int unit = -1;   // 档位自带的单位（只有「分辨率」用；-1 = 不带单位）
};

// ⚠️ 可编辑下拉框**不能**用 hugContents 定宽：AdjustToContents 按「当前文字 + 内边距」估宽，会随内容飘。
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
    c->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    c->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    c->setFixedWidth(w + 48);
    if (QAbstractItemView *v = c->view())
        v->setMinimumWidth(w + 36);
}

// ⚠️ 占位提示只写「自定义」，**不带单位** —— hugEditableCombo 把占位也算进宽度，带单位的
//    占位比任何档位都宽，会让下拉框凭空变宽、顶破卡片右边界（用户反馈过）。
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
    static const QRegularExpression re(QStringLiteral("(-?\\d+)"));
    const QRegularExpressionMatch m = re.match(c->currentText());
    return m.hasMatch() ? m.captured(1).toInt() : -1;
}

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

// 「分辨率」档位的写值：数值 **和** 单位都要对上。⚠️ 不能直接用 setNumComboValue，单位要单独对。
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
    return ui::tipNamed(MosaicPage::tr("蒙板图"),
                        MosaicPage::tr("不规则马赛克的模板：每块连通同色区域变成一块镶元；"
                                       "白=背景（不铺镶元，用边框色填），黑=并入最近镶元。用纯色无渐变 JPG"));
}

// 「复用间距」的提示分可用/禁用两种，造控件（Cards）与联动刷新（主干）都要写，
// 集中在这里，避免两处文案漂移。
inline QString reuseSpacingTip()
{
    return ui::tipNamed(MosaicPage::tr("复用间距"),
                        MosaicPage::tr("同一素材两次出现至少隔开几块，建议 ≥3；值太大而素材不够会出现空缺"));
}

inline QString reuseSpacingDisabledTip()
{
    return ui::tipNamed(MosaicPage::tr("复用间距"),
                        MosaicPage::tr("复用次数选了「不复用」，素材不会重复，这个间距没有意义"));
}

} // namespace mosaicui
