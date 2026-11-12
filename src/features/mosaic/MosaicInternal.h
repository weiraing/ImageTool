#pragma once

// 马赛克拼图模块的内部实现细节：被 Names / Size / Library / Build 四个切分文件共用但不对外暴露
#include "features/mosaic/Mosaic.h"

#include <QImage>
#include <QRect>
#include <QVector>
#include <QPair>
#include <QSize>
#include <cmath>
#include <algorithm>
#include <limits>

namespace algo {

inline constexpr int kFeature = 8;
inline constexpr int kFeatureDims = kFeature * kFeature * 3;
inline constexpr int kShortlist = 32;
// 源图缩到的工作分辨率上限。采样每个格子只要 8×8，没必要拿全尺寸图。
inline constexpr int kMaxWorkEdge = 2400;

// 样式表（原版「样式」下拉的逐条定义）。供 patternDef() 查表，对外通过 patternName()
// 等函数访问；界面只按下标存设置，这里的结构不影响已存的参数。
struct PatternDef {
    MosaicPattern p;
    const char *name;     // 中文原文（原版 UI 文案），显示前一律过 patternName() 翻译
    double aspect;
    int rowSpan;
    int kind;
};

const PatternDef &patternDef(MosaicPattern p);
// 花式样式的「N横 M竖」块数（枚举名本身带着这两个数，直接列出来，别反推）
QPair<int, int> parquetCounts(MosaicPattern p);
QPair<int, int> mixedBandCycle(MosaicPattern p);

QVector<float> featureFromScaled(const QImage &img);
QVector<float> readFeature(const QImage &img);
void avgOf(const QVector<float> &f, float *avg);
float colorDist2(const float *a, const float *b, const float *w);
float featureDist2(const QVector<float> &a, const QVector<float> &b, const float *w);
QRect mapRect(const QRect &r, const QSize &out, const QSize &work);
void applyShift(QImage &img, const int shift[3]);
bool variantSwapsOrientation(int v);
bool patternUsesPortraitGrid(MosaicPattern p);
void tileAspectUnits(TileAspect v, int &pu, int &qu);

// 单块镶元的像素尺寸，**只由「镶元尺寸」参数决定**（与画布尺寸无关）。
// 「块镶元 / 块镶元 x 行」这类相对口径在画布未知时无解 → 取 2 厘米的名义值。
QSize tilePixelSizeAbsolute(const MosaicParams &p);

// 原版尺寸口径的核心几何（见 MosaicSize.cpp / MosaicBuild.cpp 共用的注释）：
// 上限尺寸、源图比例装入正方形、基准镶元、行列数与成品对齐。
struct MosaicMetrics {
    QSize canvas;
    QSize tile;
    int cols = 0;
    int rows = 0;
    QSize output;
};
MosaicMetrics mosaicMetrics(const MosaicParams &p);

} // namespace algo
