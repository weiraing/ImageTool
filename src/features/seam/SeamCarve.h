#pragma once

#include <QImage>
#include <QSet>
#include <QSize>
#include <QString>

#include <atomic>
#include <functional>

namespace seam {

// ═══ 内容感知缩放（能量驱动网格形变）═══
// 引擎 = liblqr 0.4.0（third_party/liblqr，源码 vendored），不起子进程。
// 与整列增删的区别：删列插列都落在同一张可变网格上，放大档没有「插一列 = 内容右移 1 像素」
// 的台阶；能量图与最小路径图增量更新，不必每条缝重算整张。
// face/text 保护：人脸走 pigo cascade、文字走 Canny+SWT，检测结果并入保护偏置。
// 本层纯函数无 UI 依赖（coretest 纯净性不受影响）。

// 目标尺寸口径：百分比（页面唯一入口）/ 像素（引擎与门禁仍支持）。
enum class ScaleMode { Percent = 0, Pixel = 1 };

// 百分比滑杆取值域（50%~200%，100 = 该方向不变）。
inline constexpr int kPercMin = 50, kPercMax = 200, kPercDefault = 100;
// 缩放硬钳位（两方向同口径）：缝裁跨度过大时变形断崖式恶化，超程一律钳回。
inline constexpr double kScaleMin = 0.5, kScaleMax = 2.0;

// 取消标记：resizeFile 把它写进 *error，调用方据此静默收尾、不弹失败框。
inline constexpr char kCancelledMarker[] = "__CANCELLED__";

// 按模式算出钳位后的目标尺寸。百分比按 cur 换算（四舍五入）；像素直接取输入（0 = 保持该方向）。
// ⚠️ 百分比恒在 C++ 侧换算成绝对像素喂引擎 —— 引擎只吃绝对尺寸。
QSize targetSize(QSize cur, ScaleMode mode, int percW, int percH, int pixW, int pixH);

// 输出路径：dir/stem+suffix+.'ext'，已存在则 _2.._999 避让（口径同 algo::mosaicOutputPath）。
// reserved = 本批次已分配但还没落盘的路径，防止同名源图在指定目录下相互覆盖。
QString outputPathFor(const QString &srcPath, const QString &dir, const QString &suffix,
                      const QString &ext, const QSet<QString> &reserved = QSet<QString>());

// 单张处理参数包（页面 UI 值的直通车；掩码由调用方持有，空 = 不传引擎）。
struct Params {
    ScaleMode mode = ScaleMode::Percent;
    int percW = kPercDefault;
    int percH = kPercDefault;
    int pixW = 0;   // 像素模式目标宽/高（0 = 保持该方向）
    int pixH = 0;
    bool faceProtect = false;
    bool textDetect = false;
    // 快速近似：按梯度重要性做一维重采样，不走 liblqr；大图要秒级出图时用。
    bool fastMode = false;
    // 宽高同时变化时的轴向顺序：true = 先按高度求解，false = 先按宽度（默认）。
    bool sequential = false;
};

// 逐帧预览：frame 在工作线程收到全分辨率中间图，接方自行切回 UI 线程绘制。
// showSeams 只管中间帧的红缝叠加；成品图与逐帧尺寸变化都不受影响。
struct PreviewHooks {
    std::function<void(const QImage &)> frame;
    bool showSeams = true;
    double previewScale = 0.0;  // 画布显示倍率；红缝线宽按它放大，缩略显示时也看得见
};

// 精确档的经验耗时（毫秒）：成本 ≈ 缝数 × 面积（liblqr 每条缝增量更新，常数很低）。
// 实测 1.7MP/600 缝 1.29s、6MP/600 缝 3.91s ⇒ seams × (面积/1e6)^0.95 × 1.25。
// 只用于运行前提示，不参与尺寸计算。
qint64 estimateRuntimeMs(QSize cur, QSize target);

// 单张完整管线：
//   1) algo::loadImage 读源图（全格式口径）；
//   2) 掩码按灰度线性并入偏置（白 = 满强度），尺寸与源图不符的层忽略；
//   3) lqrResize 跑 liblqr 网格形变：宽、高在同一次调用里跑完，轴向顺序由 p.sequential 定；
//      开跑前检测一次人脸/文字，结果并入保护偏置（liblqr 全程改同一张网格，
//      逐缝重跑检测既无意义又慢）；
//   4) 结果尺寸校验后按 destPath 后缀落盘（quality 仅 JPG 生效）。
// fastMode 时整条 liblqr 分支跳过，改走梯度重要性一维重采样：
// 低能量列多分到目标列、高能量列少分，全分辨率逐列双线性取样，不降采样整图，
// 因此细节保留但并非严格缝裁；face/text 保护在该档按源图检测一次后并入保护掩码。两档都把逐帧中间图
// 通过 preview->frame 送出去（快速档按尺寸分段，帧间留 80ms；showSeams 关掉时不画红缝）。
// 错误写入 *error（algo 层无 tr，中文走 fromUtf8）；成功返回 true 并把成品尺寸写入
// *outSize（可为空）。cancel 非空时引擎每算一条缝检查一次，取消写 kCancelledMarker。
// writeFile=false 时不写 destPath，只把成品放进 *outImage（页面「只预览不自动保存」口径）。
bool resizeFile(const QString &srcPath, const QString &destPath, const Params &p,
                const QImage &protectMask, const QImage &removeMask,
                int quality, QString *error, QSize *outSize = nullptr,
                std::atomic_bool *cancel = nullptr, const PreviewHooks *preview = nullptr,
                bool writeFile = true, QImage *outImage = nullptr);

} // namespace seam
