#pragma once

#include <QImage>
#include <QPolygonF>
#include <QRgb>

namespace algo {

// 肤色优化（证照之星「基于肤色修正」+「肤色参数设置」，两窗体一套机制）：TFRM_COLOR 设目标肤色（R/G/B 与 L/a/b 六框是同一颜色的两种表示，改一边立刻换算另一边；点「设置参数」落盘跨会话有效）；TFRM_SKINR...
struct SkinParams {
    int r = 0, g = 0, b = 0;   // 目标肤色的 RGB（与下面 Lab 是同一个颜色）
    int l = 0;
    int a = 0, bb = 0;
};

struct SkinLab {
    double l = 0.0, a = 0.0, b = 0.0;
};

SkinLab rgbToLab(int r, int g, int b);
SkinLab rgbToLab(QRgb c);
// 反变换；通道夹到 0..255（Lab 域里 sRGB 色域外的颜色在这里裁回来）。
QRgb labToRgb(const SkinLab &lab);

// 与 IdMatting::estimateHeadCrop 逐字相同的 YCbCr 宽域判据（cb 77..135 / cr 133..180）—— 两处判据必须一致，否则「裁剪认得出是脸、肤色优化认不出」；共用实现在 IdSkin....
bool isSkinLike(QRgb c);

struct SkinMeasure {
    bool ok = false;
    qint64 pixels = 0;
    double meanR = 0.0, meanG = 0.0, meanB = 0.0;
    SkinLab mean;
                                //   避免 Lab 里 hue 环绕造成的均值漂移，六框也好复算）
};

// 在 regions（图像坐标系）圈出的范围里测**肤色**均值；regions 为空 ⇒ 对**整图**取肤色均值
SkinMeasure measureSkin(const QImage &src, const QPolygonF &region);
SkinMeasure measureSkin(const QImage &src, const QVector<QPolygonF> &regions);


// ⚠️ 与 measureSkin 不同：不筛肤色，取区内全部像素均值 —— 正是原版口径（套索区域整块当"脸部色"）；regions 全空 ⇒ 整图。
struct RegionMean {
    bool ok = false;
    qint64 pixels = 0;
    double r = 0.0, g = 0.0, b = 0.0;
};
RegionMean measureRegionMean(const QImage &src, const QVector<QPolygonF> &regions);

QImage applySkinCorrect(const QImage &src, const SkinParams &target,
                        const QPolygonF &region);
QImage applySkinCorrect(const QImage &src, const SkinParams &target,
                        const QVector<QPolygonF> &regions);

} // namespace algo
