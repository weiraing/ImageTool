#pragma once

#include <QImage>
#include <QRectF>
#include <QSize>
#include <QRgb>

namespace algo {

// 纯色背景抠图（证照之星「抠图」的复刻，经典非 AI 路线）。
// 从图像四边种子泛洪标记背景，再对边缘做收缩/羽化，输出 ARGB32（背景 alpha=0）。
struct MattingParams {
    int tolerance = 40;    // 0..120 背景颜色容差
    int edgeFeather = 2;   // 0..8   边缘羽化半径（px）
    int maskShift = 0;     // -10..10 边缘收缩(+，把人像边缘往里收)/扩张(-)
};

QImage cutoutColorKey(const QImage &src, const MattingParams &p);

// ---- 背景合成 ----
QImage compositeOnColor(const QImage &cutout, QRgb color);
QImage compositeOnImage(const QImage &cutout, const QImage &background); // 背景按需缩放/裁切
QImage gradientBackground(const QSize &size, QRgb top, QRgb bottom, bool horizontal = false);

// ---- 智能裁剪（肤色启发式，无 AI 依赖）----
// 估计头部位置并按模板比例给出裁剪框：肤色最大连通域定位人脸，
// 逐行宽度突变估计肩线，让眼线落在 eyePct、头顶线落在 headTopPct。
// 头部不可信（无肤色块/占比异常）时返回空矩形，调用方回退到居中默认框。
QRectF estimateHeadCrop(const QImage &src, double aspect, int headTopPct, int eyePct);

} // namespace algo
