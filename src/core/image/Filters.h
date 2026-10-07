#pragma once

#include <QImage>
#include <QRgb>

namespace algo {

// 七种预处理
QImage rotateLeft(const QImage &src);
QImage rotateRight(const QImage &src);
QImage adjustContrast(const QImage &src, int delta);   // -100..100
QImage autoQuantize(const QImage &src);               // 自动色阶/量化
QImage adjustGamma(const QImage &src, double gamma);  // 0.2..5
QImage sharpen(const QImage &src, double amount);     // 0..2
QImage invert(const QImage &src);

// 漂白前预处理（与参考软件的「灰度增强 / 降噪」对应）
QImage grayEnhance(const QImage &src, int strength);   // 灰度增强 0..100
QImage reduceNoise(const QImage &src, int strength);   // 降噪 0..100

// 漂白后处理
QImage despeckle(const QImage &src, int maxRadius);          // 去麻点（小孤立黑点）
QImage darkenGrayText(const QImage &src, int strength);      // 灰度加黑 0..100
QImage replaceBackground(const QImage &src, QRgb color, int tolerance); // 背景换色
QImage makeTransparent(const QImage &src, int threshold);    // 白底转透明（RGBA）

}
