#pragma once

#include <QColor>
#include <QVector>

#include "features/hwsim/HwSim.h"

// 手写模拟：两个「小控制器」的纯逻辑（墨色下拉反查 / 排版方向读写）。
// 控件操作（QSignalBlocker、setChecked、setCurrentIndex、刷新禁用态）一律留页面，本 TU 只做决策。
namespace hwsim {

int hwsimInkIndexFor(const QColor &target, const QVector<QColor> &choices);

// 由两个单选组读出当前排版方向。⚠️ 只有「竖版」选中时「方向」才有意义，
// 横版一律返回 Horizontal（方向行的选择保留着，切回竖版时不会丢）。
TextLayout hwsimLayoutMode(bool verticalChecked, bool leftChecked);

// 反填两个单选组应有的动作（读 ini / 读预设都走它）；页面只在 QSignalBlocker 下照单执行。
// ⚠️⚠️ setLeft/setRight 是「要不要动这个按钮」而非目标值（autoExclusive 硬约束，H4 门禁抓过此回归）：竖版只动 left、right 交给互斥，横版仅在两方向都没勾时才动 right 兜底；方向未定...
struct HwSimLayoutAction {
    bool verticalChecked = false;
    bool horizontalChecked = false;
    bool setLeft = false;
    bool leftChecked = false;
    bool setRight = false;
    bool rightChecked = false;
};
HwSimLayoutAction hwsimLayoutActionFor(TextLayout m, bool leftNow, bool rightNow);

} // namespace hwsim
