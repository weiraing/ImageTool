#pragma once

// 抹除算法的模块内部共享件（对外接口 Inpaint.h）：kDir 邻域表（顺序决定 BFS，不能改）、
// M2Rand（MSVC rand 复刻）、五个填充入口。⚠️ 在 algo::detail 而非匿名 ns：要被跨 TU 调用。

#include "features/edit/MsvcSort.h"

#include <QImage>
#include <QRect>

#include <vector>

namespace algo {
namespace detail {

// 8 邻域偏移，从正上方开始顺时针。⚠️ 顺序决定入队/BFS 顺序，不能改。
constexpr int kDir[8][2] = { { 0, -1 }, { 1, -1 }, { 1, 0 },  { 1, 1 },
                             { 0, 1 },  { -1, 1 }, { -1, 0 }, { -1, -1 } };

// MSVC CRT 的 rand()（FUN_100162ec）
struct M2Rand {
    quint32 s;
    explicit M2Rand(quint32 seed) : s(seed) {}
    int next()
    {
        s = s * 0x343fdu + 0x269ec3u;
        return int((s >> 16) & 0x7fffu);
    }
};

// 都只读 bits（「原本哪些像素是洞」的不变事实），只写 img。
void fillSmooth(QImage &img, const std::vector<quint8> &bits, int w, const QRect &bounds);
void fillEdge(QImage &img, const std::vector<quint8> &bits, int w, const QRect &bounds);
void fillTexture(QImage &img, const std::vector<quint8> &bits, int w, int h);
void fillTexture2(QImage &img, const std::vector<quint8> &bits, int w, int h);
void fillAi(QImage &img, const std::vector<quint8> &bits, int w, int h);

} // namespace detail
} // namespace algo
