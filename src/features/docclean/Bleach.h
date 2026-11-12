#pragma once

#include <QImage>

namespace algo {

enum class BleachMode {
    BlackWhite,
    Color,
};

enum class BleachAlgo {
    Realtime,
    Fast,
    Adaptive,    // 自适应阈值（Sauvola 风格）
};

// strength/depth 均为 0..100
// colorThreshold: 彩色模式下判定“彩色笔迹”的饱和度阈值 0..100
QImage bleach(const QImage &src, BleachMode mode, BleachAlgo algo,
              int strength, int depth, int colorThreshold = 35);

}
