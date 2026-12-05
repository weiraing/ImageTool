#pragma once

#include <QImage>
#include <QSize>
#include <QString>

#include <atomic>
#include <functional>

namespace seam {

// 内容感知缩放引擎：liblqr 0.4.0 核心（third_party/liblqr，源码 vendored）。
//
// 与逐条缝整列增删的区别：liblqr 维护一张可变网格，删/插列都落在同一张网格上，
// 放大档靠「插虚拟像素 + 分摊」而不是复制一条缝，所以没有「内容右移 1 像素」的台阶；
// 能量图与最小路径图增量更新，成本 ≈ 面积 × 常数 × 缝数，比每缝重算整张能量图低一个量级。
//
// 本层纯函数无 UI 依赖；宽、高在同一次 lqr_carver_resize 里跑完，轴向顺序由 heightFirst 定。
struct LqrParams {
    QSize target;                     // 0 = 该方向保持
    QImage protectMask;               // 白 = 保护 → 正偏置（抬高该处能量，缝绕开）
    QImage removeMask;                // 白 = 优先压缩 → 负偏置（降低该处能量）
    bool debugSeams = true;           // 中间帧画红缝，只进预览不进成品
    bool faceDetect = false;          // 每次缩放检测一次人脸，并入保护偏置
    bool textDetect = false;          // 每次缩放检测一次文字，并入保护偏置
    bool heightFirst = false;         // 宽高都变时的轴向顺序：true = 先缩高度
    double previewScale = 0.0;        // 画布显示倍率；红缝线宽按它放大到屏幕可见
    double gaussianSigma = 1.5;       // 文字检测参数
    double cannyLow = 50.0;
    double cannyHigh = 120.0;
    std::atomic_bool *cancel = nullptr;
    // 每帧回调（工作线程；接方需自行切回 UI 线程）。已按 80ms 节流。
    std::function<void(const QImage &)> frame;
};

// 返回成品；失败返回空图并把原因写进 *error（成功时 *error 清空）。
// 取消时 *error 写 kCancelledMarker（见 SeamCarve.h）。
QImage lqrResize(const QImage &src, const LqrParams &p, QString *error = nullptr);

} // namespace seam
