#pragma once

#include <QImage>
#include <QPoint>
#include <QRect>
#include <QVector>

namespace algo {

// 抹除（去水印）的去除模式，语义差别只在「怎么用选区外的像素把选区填回来」。
// ⚠️ 只能末尾追加（插在 Count 之前）：枚举值会落 ini（removeMode）与历史步骤，
//    插中间会让既有持久化值全部错位。
enum class RemoveMode {
    Smooth,
    Edge,      // 边缘填充（rdFix_Fast）：边界环播种 + 按邻域颜色偏差排序 + 两趟均值内推
    Texture,
    Sample,    // 取样修补（AntiWatermark rdAI / mode 3）：图内块匹配纹理合成，非神经网络
    Texture2,  // 纹理修补(2)（HitPaw）：与 Texture 不是同一个算法，不能互相替代
    AiLama,    // AI 模型修补（big-lama ONNX，质量优先；需 models/inpaint/lama_fp32.onnx）
    AiMigan,   // AI 模型修补（MI-GAN ONNX，轻量快速；需 models/inpaint/migan512.onnx）
    AiAnime,   // AI 模型修补（LaMa 漫画微调，动漫/线稿特化；需 models/inpaint/lama_manga.onnx）
    AiAot,     // AI 模型修补（AOT-GAN Places2 权重 ONNX，轻量均衡；需 models/inpaint/aotgan.onnx）
    AiMat,     // AI 模型修补（MAT Transformer Places512 权重 ONNX，大洞质量优先；需 models/inpaint/
               //   mat_places512_single.onnx，恒走 CPU 专用运行时，DML 不支持）
    PhotoRetouch, // 目标软件默认抹除（标准 ONNX + 512² ROI 管线，见 FillPhotoRetouch.cpp）
    AiBigLama, // smile-forge big-lama ONNX（动态尺寸 8 倍数，输入 rgb/mask、输出 inpainted）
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
    // 修补时添加辅助选区：单一选区时在远处规划一个只进模型、不写回的辅助洞，提升
    // AI 修补质量（五档 AI 模式共用；非 AI 模式忽略）。界面默认勾选。
    bool auxHole = true;
};

QImage removeRegion(const QImage &img, const QImage &mask, const RemoveOptions &opt = {});

// 模型修补模式（AiLama / AiMigan）失败原因。removeRegion 每次进入都会清空；
// 模型缺失 / 加载失败 / 推理出错时置为非空，removeRegion 对这两种模式原样返回输入图。
// ⚠️ removeRegion 在工作线程跑：UI 线程要在工作线程里读它（随结果一起带回来），别跨线程抢。
QString lastInpaintModelError();

// 及时释放本进程内驻留的抹除模型会话（六档 AI + 目标软件默认抹除）。
// 由界面在推理结束后的空闲定时 / 切走编辑页时调用；工作线程正在用的会话会活到本次推理结束。
void releaseInpaintSessions();
// 当前驻留的模型会话数（memgate 自断言用，产品代码不要依赖）
int inpaintSessionCountForGate();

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
