#pragma once

#include <QImage>

namespace algo {

enum class BleachMode {
    BlackWhite, // 黑白漂白
    Color,      // 彩色漂白（保留红/蓝笔、公章等彩色内容）
};

enum class BleachAlgo {
    Realtime,    // 实时：均值背景除法
    Fast,        // 快速：中值背景除法
    Adaptive,    // 自适应阈值（Sauvola 风格）
};

// strength/depth 均为 0..100
// colorThreshold: 彩色模式下判定“彩色笔迹”的饱和度阈值 0..100
QImage bleach(const QImage &src, BleachMode mode, BleachAlgo algo,
              int strength, int depth, int colorThreshold = 35);

}
