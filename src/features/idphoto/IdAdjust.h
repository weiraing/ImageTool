#pragma once

#include <QImage>

namespace algo {

// 人像色彩调整（证照之星「色彩优化」的复刻）。
// LUT 类操作（白平衡/色温/亮度对比度/饱和度）会跳过 alpha=0 的像素，
// 因此换底之后的纯色背景不会被染色 —— 只有人像被调整。
struct AdjustParams {
    bool autoWb = false;     // 自动白平衡（灰世界），只作用于换底前的原片
    int brightness = 0;      // -100..100
    int contrast = 0;        // -100..100
    int saturation = 0;      // -100..100
    int temperature = 0;     // -100..100（正=暖，负=冷）
    int sharpen = 0;         // 0..100
    int smooth = 0;          // 0..100 磨皮（肤色保护式平滑）
};

QImage adjustBrightnessContrast(const QImage &src, int brightness, int contrast);
QImage adjustSaturation(const QImage &src, int delta);
QImage adjustTemperature(const QImage &src, int delta);
QImage autoWhiteBalance(const QImage &src);
QImage skinSmooth(const QImage &src, int strength);
QImage runIdAdjust(const QImage &src, const AdjustParams &p);

} // namespace algo
