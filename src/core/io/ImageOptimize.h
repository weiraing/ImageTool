#pragma once

#include <QString>

namespace algo {

// 图像处理页「压缩」卡的两个无损优化开关（原版 Light Image Resizer 同款）：
// 编码落盘之后再压一遍，像素一个都不变，只是字节更少。

// OptiPNG 0.7.8（third_party/optipng）就地重压 PNG：试不同的 zlib 档位/策略/滤波组合，
// 取 IDAT 最小的那组重写。level = 1..7（OptiPNG 的 -o 档位，官方默认 2，6/7 很慢）。
// 返回 true = 文件确实变小并被改写；已是最优 / 读不出来 / 引擎报错都返回 false 且不动原文件。
bool optimizePngFile(const QString &path, int level);

// JPEG 无损优化：只重排熵编码用的 Huffman 表（optimize_coding），DCT 系数一个不改，
// 所有 APPn/COM 标记段原样搬过去，所以像素与元数据都完全不变。返回 true = 变小并被改写。
bool optimizeJpegFile(const QString &path);

} // namespace algo
