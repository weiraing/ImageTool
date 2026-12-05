#pragma once

#include <QImage>
#include <QSize>
#include <QString>

namespace algo {

// 输出格式档。下拉项走 userData=枚举值绑定（ParamBinder 的 data 模式），数值保留 1/2/3
// 是为了兼容旧 ini —— 旧值 0（已删除的「保持原格式」档）findData 落空，落到出厂默认 JPEG。
enum class ImOutFormat : int { Jpeg = 1, Png = 2, Webp = 3 };

// 尺寸调整方式（下拉下标即枚举值）：哪一档生效由 sizeMode 决定，其余输入置灰。
enum class ImSizeMode : int { Keep = 0, Percent = 1, Width = 2, Height = 3 };

// 输出方式（下标与 ui::OutputCard 的方式下拉一致）。
enum class ImOutputMode : int { Overwrite = 0, RenameInPlace = 1, PickDir = 2 };

// 压缩算法（平铺选项 id = 枚举值）：档位自带全部编码参数，界面不再暴露质量/颜色数。
enum class ImCompressAlgo : int { TinyPng = 0, PngLossless = 1, Webp = 2, Jpeg = 3 };

// 各算法固定参数（TinyPNG 口径 = 256 色 + 误差扩散；WebP/JPEG 固定质量）。
inline constexpr int kTinyPngColors = 256;
inline constexpr int kWebpQuality = 80;
inline constexpr int kJpegQuality = 85;

// 图像处理参数（Qt 原生管线：ImageIO 读写 + Resample 重采样）。键名即 config/improcess.ini 的绑定键。
struct ImProcessParams {
    ImOutFormat format = ImOutFormat::Jpeg;   // 出厂 = JPEG（旧 ini 的 Keep 档读取时落回默认）
    ImCompressAlgo algo = ImCompressAlgo::TinyPng;   // 压缩算法（出厂=TinyPNG 智能压缩）
    ImSizeMode sizeMode = ImSizeMode::Keep;      // 尺寸调整方式（下拉下标；出厂 = 保持原尺寸）
    int scalePercent = 100;         // 尺寸调整：按百分比（20..200；100 = 不缩放）
    int outWidth = 0;               // 统一输出宽（Width 档生效，高按比例）
    int outHeight = 0;              // 统一输出高（Height 档生效，宽按比例）
    QString suffix = QStringLiteral("_out");
    ImOutputMode outputMode = ImOutputMode::RenameInPlace;
    QString outDir;                 // 「指定路径」档的目标目录
};

// 源后缀 → 格式档（jpg/jpeg → Jpeg，webp → Webp，其余 → Png）。
// 唯一消费者是覆盖档的「目标格式强制回源格式」（ImProcessPage 预览流程）。
ImOutFormat formatOfSuffix(const QString &suffix);
// 压缩算法对应的输出格式：平铺选项与「格式转换」下拉是同一状态的两个视图。
ImOutFormat algoFormat(ImCompressAlgo algo);
// 覆盖源文件时格式被强制回源后缀，算法要跟着改成该格式的默认档。
ImCompressAlgo formatAlgo(ImOutFormat fmt);

bool overwritesSource(ImOutputMode mode);
// 覆盖原图片 = 写回同一路径、扩展名不变：源后缀必须真的是原生管线产得出的格式，否则拒改。
bool suffixOverwriteSafe(const QString &suffix);
// 目标后缀（Jpeg→jpg / Png→png / Webp→webp）。
QString formatSuffix(ImOutFormat fmt);
QString outputPathFor(const QString &srcPath, const QString &outDir,
                      const ImProcessParams &params);

// 编码计划（纯函数，improcessgate 断言对象）：按「输出格式 × 压缩算法」给出编码参数。
// 原生重编码一律不带元信息（无对应开关）。
struct ImEncodePlan {
    ImOutFormat target = ImOutFormat::Png;
    int quality = 80;               // JPEG/WebP 有损质量；无损档：JPEG=100、WebP 忽略
    bool webpLossless = false;      // WebP 无损档 = true（libwebp 真无损）
    bool pngQuantize = false;       // TinyPNG 档：调色板量化
    bool pngDither = false;         // TinyPNG 档：Floyd–Steinberg 误差扩散
    int pngColors = kTinyPngColors;
};
ImEncodePlan planEncode(const ImProcessParams &params);

// 尺寸调整目标（纯函数）：按 sizeMode 对 srcSize 算输出尺寸；宽高任一 <=0 = 不缩放。
QSize planResize(const ImProcessParams &params, const QSize &srcSize);

// 中位切分 + 调色板精修：压到 <= maxColors 的 8 位调色板；alpha<128 并入专用透明项。
// dither=true 走 Floyd–Steinberg 误差扩散（TinyPNG 智能压缩档）。
QImage quantizeImage(const QImage &src, int maxColors, bool dither = false);

// 同步处理一张图并写出（工作线程里调，主线程禁用）：读取 → 重采样 → 编码落盘。
// 失败返回错误文案；成功返回空串。
QString processImage(const ImProcessParams &params, const QString &srcPath,
                     const QString &dstPath);

} // namespace algo
