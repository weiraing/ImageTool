#pragma once

#include <QImage>
#include <QPoint>
#include <QRect>
#include <QVector>

namespace algo {

// 抹除（去水印）的五种去除模式，语义差别只在「怎么用选区外的像素把选区填回来」。
enum class RemoveMode {
    Smooth,
    Edge,      // 边缘填充（rdFix_Fast）：边界环播种 + 按邻域颜色偏差排序 + 两趟均值内推
    Texture,
    Ai,
    Texture2,  // 纹理修补(2)（HitPaw）：与 Texture 不是同一个算法，不能互相替代
    Count,     // ⚠️ 哨兵（非真实模式）：加新模式插到本行之前，kRemoveModes/modeDefs/switch 都从它推导
};

// 选区掩码：白色 = 要抹掉的区域（0 表示保留）。尺寸必须与目标图一致。
struct RemoveOptions {
    RemoveMode mode = RemoveMode::Texture;
    // 掩码外扩像素数（0 = 严格按掩码）。
    int dilate = 0;
    // 接缝羽化宽度。⚠️ 界面恒传 0（逐像素复刻原版硬切；开羽化会把 IDW 的「最近非洞
    // 且离线回归基线就是硬切，别改。
    int feather = 0;
};

QImage removeRegion(const QImage &img, const QImage &mask, const RemoveOptions &opt = {});

// 「纹理修补」(RemoveMode::Texture) 在**洞外也会改动一圈**像素 —— 这是原版引擎的行为。
int textureOutsideBand(int w, int h);

QImage makeMask(const QSize &size);
void maskDrawCircle(QImage &mask, const QPoint &center, int radius);
void maskEraseCircle(QImage &mask, const QPoint &center, int radius);
// 在掩码上画一条宽 radius*2 的线段（两点之间补齐，避免快速拖动出现断点）
void maskDrawLine(QImage &mask, const QPoint &a, const QPoint &b, int radius);
void maskEraseLine(QImage &mask, const QPoint &a, const QPoint &b, int radius);
void maskFillRect(QImage &mask, const QRect &rect);
void maskFillPolygon(QImage &mask, const QVector<QPoint> &points);
bool maskIsEmpty(const QImage &mask);

} // namespace algo
