#pragma once

#include <QImage>

#include <array>

namespace algo {

// 人像色彩调整（证照之星「色彩优化」复刻）。LUT 类操作跳过 alpha=0 像素 ⇒ 换底后的纯色背景不会被染色，只有人像被调整。
// 字段两组：页面快调（autoWb/brightness/temperature/smooth）与「图像增强」对话框组（复刻 TFRM_ADJUST）；⚠️ 两组共用 contrast/saturation/sharpen，量程必须一致...
struct AdjustParams {
    bool autoWb = false;
    int brightness = 0;
    int midtone = 0;
    int contrast = 0;
    bool darkAdjust = true;
    bool lightAdjust = true;
    int saturation = 0;
    int balanceR = 0;
    int balanceG = 0;
    int balanceB = 0;
    int temperature = 0;
    int sharpen = 0;
    int smooth = 0;
};

// 亮度+对比度合并一张表；darkAdjust/lightAdjust 是原软件「选项」勾选：关掉 ⇒ 暗部(<96)/亮部(>159) 几乎不参与拉伸（中间 smoothstep 过渡）；两个都勾时 w ≡ 1，与不做限幅的纯对比度曲...
std::array<uchar, 256> toneCurveLut(int brightness, int contrast,
                                    bool darkAdjust, bool lightAdjust);

// 中调（gamma）表：+64 ⇒ gamma 0.5（提亮中间调），-64 ⇒ 2.0（压暗）；0 ⇒ 恒等。
std::array<uchar, 256> midtoneLut(int midtone);

// 单通道色彩平衡表：out = clamp(in + balance)。0 ⇒ 恒等。
std::array<uchar, 256> colorBalanceLut(int balance);

QImage adjustBrightnessContrast(const QImage &src, int brightness, int contrast,
                                bool darkAdjust = true, bool lightAdjust = true);
QImage adjustMidtone(const QImage &src, int midtone);
QImage adjustColorBalance(const QImage &src, int r, int g, int b);
QImage adjustSaturation(const QImage &src, int delta);
QImage adjustTemperature(const QImage &src, int delta);
QImage autoWhiteBalance(const QImage &src);
QImage skinSmooth(const QImage &src, int strength);
// 转黑白（原 Item_RemoveColor）：整图去色 R=G=B=qGray(c)，alpha 原样保留。已全灰度输入原样
// 别名返回（O(1)）—— 上层「再点一次不动图、不记步」的守卫前提（与 rotategate 的 0° 恒等同思路）。
QImage toGrayscale(const QImage &src);
QImage runIdAdjust(const QImage &src, const AdjustParams &p);

} // namespace algo
