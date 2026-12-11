#pragma once

#include "features/improcess/ImProcess.h"

#include <QImage>

namespace algo {
namespace detail {

inline int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// 水印合成：applyEffects 调，实现落在 ImProcessWatermark.cpp。
QImage applyWatermark(const QImage &src, const ImProcessParams &p, const QString &srcPath,
                      int seq, int total);

} // namespace detail
} // namespace algo
