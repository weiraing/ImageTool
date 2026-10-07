#pragma once

#include <QImage>
#include <QSize>

namespace algo {

// 缩放（重采样）算法。缩小时最影响观感的是「有没有锯齿 / 摩尔纹」，放大时最影响观感的是
// 「糊不糊、有没有振铃」—— 两种方向想要的核并不一样，所以给出选择而不是写死一种。
// 枚举顺序 = 界面下拉顺序（下标直接进 ini），改动顺序要同步改界面。
enum class ScaleAlgo {
    Auto = 0,   // 自动：缩小走面积平均、放大走双三次 —— 照片的通用最佳选择（出厂默认）
    Area,       // 面积平均（Box）：缩小最干净，既无锯齿也无振铃；放大时等于最近邻，别用于放大
    Bicubic,    // 双三次（Catmull-Rom）：放大细节清楚，边缘只有极轻的振铃
    Lanczos,    // Lanczos-3：最锐利，线条 / 文字放大最好；强边缘可能有轻微振铃
    Nearest,    // 最近邻：像素画、图标、已索引的小图，保留硬边与原始色值
};

// 把 src **精确**重采样到 target（不做任何比例保护，调用方负责算好 target）。
// 内部先转 ARGB32_Premultiplied 再算，半透明边缘不会渗出黑边 / 白边；返回 Format_ARGB32。
// src 为空、target 为空、或 target == src.size() 时按原图返回。
QImage resampleImage(const QImage &src, const QSize &target, ScaleAlgo algo);

}
