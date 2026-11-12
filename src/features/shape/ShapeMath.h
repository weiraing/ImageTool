#pragma once

#include <cmath>

namespace shapecollage {

inline double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// 原版的 `round()`：「+0.5 后截断」= 半进一（**不是** round-half-even）；实测 16.5 → 17、26.4 → 26。
inline int roundHalfUp(double x)
{
    return int(std::floor(x + 0.5));
}

} // namespace shapecollage
