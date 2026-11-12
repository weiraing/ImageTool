#include "features/hwsim/HwSimControls.h"

namespace hwsim {

int hwsimInkIndexFor(const QColor &target, const QVector<QColor> &choices)
{
    for (int i = 0; i < choices.size(); ++i) {
        if (choices.at(i) == target)
            return i;
    }
    return choices.size();
}

TextLayout hwsimLayoutMode(bool verticalChecked, bool leftChecked)
{
    if (!verticalChecked)
        return TextLayout::Horizontal;
    return leftChecked ? TextLayout::VerticalLeft : TextLayout::VerticalRight;
}

HwSimLayoutAction hwsimLayoutActionFor(TextLayout m, bool leftNow, bool rightNow)
{
    HwSimLayoutAction a;
    const bool vertical = (m != TextLayout::Horizontal);
    a.verticalChecked = vertical;
    a.horizontalChecked = !vertical;
    if (vertical) {
        // 只动 directionLeft_；right 交给 autoExclusive 互斥（见头文件 ⚠️⚠️）
        a.setLeft = true;
        a.leftChecked = (m == TextLayout::VerticalLeft);
    } else if (!leftNow && !rightNow) {
        // 横版兜底：两个方向都没勾时才补一个「右侧起」（传统竖排）
        a.setRight = true;
        a.rightChecked = true;
    }
    return a;
}

} // namespace hwsim
