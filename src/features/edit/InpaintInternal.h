#pragma once

// 抹除算法的模块内部共享件（对外接口 Inpaint.h）：kDir 邻域表（顺序决定 BFS，不能改）、
// M2Rand（MSVC rand 复刻）、各填充入口。⚠️ 在 algo::detail 而非匿名 ns：要被跨 TU 调用。

#include "features/edit/Inpaint.h"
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
void fillTextureHitpaw(QImage &img, const std::vector<quint8> &bits, int w, int h);
void fillSample(QImage &img, const std::vector<quint8> &bits, int w, int h);
// AI 模型修补（LaMa / MI-GAN，见 FillModel.cpp）。失败返回 false 并写 lastInpaintModelError。
// auxHole = 修补时添加辅助选区（单一选区时远处加只进模型、不写回的辅助洞）。
bool fillModel(QImage &img, const std::vector<quint8> &bits, int w, int h, RemoveMode mode,
               bool auxHole);
// 目标软件默认抹除（标准 ONNX + 512² ROI 管线，见 FillPhotoRetouch.cpp）。失败返回 false
// 并设置 lastInpaintModelError，img 保持不变。
bool fillPhotoRetouch(QImage &img, const std::vector<quint8> &bits, int w, int h);
// 模型修补错误串（所有模型类抹除共用一个，UI 在工作线程随结果一起读）。
void setInpaintModelError(const QString &e);
// 清空模型修补错误串（removeRegion 进入时调用，防上一轮的失败残留误报）。
void resetInpaintModelError();
// 释放驻留的模型会话（界面空闲定时 / 切页时调）；工作线程在途推理不受影响。
void releaseModelSessions();
void releasePhotoRetouchSession();
// 当前驻留会话数（memgate 自断言用）
int modelSessionCount();
int photoRetouchSessionCount();

} // namespace detail
} // namespace algo
