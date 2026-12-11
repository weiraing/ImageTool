#pragma once

#include <QColor>
#include <QFileInfo>
#include <QImage>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

namespace algo {

// 输出格式。Original = 跟随源后缀（源格式本管线写不出来时落 JPEG）。
enum class ImFormat : int { Original = 0, Jpeg = 1, Png = 2, Webp = 3, Bmp = 4, Tiff = 5 };

// 宽高单位：像素直接给边长，百分比给缩放比例（只读 scalePercent，宽高忽略、按比例推）。
enum class ImUnit : int { Pixel = 0, Percent = 1 };

// 尺寸适配：Fit 等比装进框（输出=缩放后尺寸）、Stretch 拉伸到框、Crop 填满后居中裁切、
// Center 装进框后居中铺在框大小的画布上（空白填底色）。
enum class ImFitMode : int { Fit = 0, Stretch = 1, Crop = 2, Center = 3 };

// 尺寸策略：只缩/只放档下不符合条件的图跳过（不写盘）。
enum class ImPolicy : int { Always = 0, OnlyReduce = 1, OnlyEnlarge = 2 };

// 有损格式的码率控制：固定质量 or 目标体积（二分搜索质量逼近）。
enum class ImQualityMode : int { Quality = 0, TargetSize = 1 };

// 落盘动作：副本 / 覆盖原图 / 移动（写完删源）/ 仅重命名 / 打包 ZIP / 合并 PDF。
enum class ImAction : int {
    Copy = 0,
    Overwrite = 1,
    Move = 2,
    Rename = 3,
    Zip = 4,
    Pdf = 5,
};

// 目标重名：自动加序号 / 跳过 / 直接覆盖。
enum class ImConflict : int { Rename = 0, Skip = 1, Overwrite = 2 };

enum class ImRotate : int { None = 0, Cw90 = 1, Ccw90 = 2, Half = 3 };
enum class ImFlip : int { None = 0, Horizontal = 1, Vertical = 2 };

// 水印类型：图片 / 文字（原版 WatermarkMode = wm_image / wm_text）。
enum class ImWatermarkMode : int { Image = 0, Text = 1 };
// 水印九宫格位置：0..6 与原版 WatermarkPosition 一致，7/8 补原版界面两侧的居中格。
enum class ImWmPosition : int {
    TopLeft = 0, TopCenter = 1, TopRight = 2,
    BottomLeft = 3, BottomCenter = 4, BottomRight = 5, Center = 6,
    LeftCenter = 7, RightCenter = 8,
};
// 边框单位：像素 / 百分比（原版边框对话框）。
enum class ImBorderUnit : int { Pixel = 0, Percent = 1 };
// 水印调整大小档（原版 frmWatermark.cbResize：None/Stretch/Proportional）。
enum class ImWmResize : int { None = 0, Stretch = 1, Proportional = 2, Tile = 3 };

// 重采样核。值刻意避开旧的 0..4（Auto/Lanczos/Bicubic/Area/Nearest）：老 ini 里的 filter
// 一律 findData 失配 ⇒ 落到当前默认档，不会被误读成别的算法。
enum class ImFilter : int {
    Lanczos = 10,      // 较慢，品质最佳
    Cubic = 11,        // 双三次，较慢，品质最佳
    Linear = 12,       // 双线性，较快，品质中等
    FastLinear = 13,   // 双线性不展宽，最快，缩小会混叠
    Nearest = 14,
};

inline constexpr int kDefaultQuality = 85;
inline constexpr int kDefaultTargetKb = 200;
inline constexpr int kDefaultPngColors = 256;
// OptiPNG 的 -o 档位（1..7），官方默认 2。
inline constexpr int kDefaultPngOptimizeLevel = 2;

// 图像处理参数。键名即 config/improcess.ini 的绑定键（ParamBinder 按字段名绑定）。
struct ImProcessParams {
    // 尺寸（出厂 = 百分比 100%，即不缩放）
    ImUnit unit = ImUnit::Percent;
    int width = 0;              // 像素档：宽（0 = 按高与源比例推）
    int height = 0;             // 像素档：高（0 = 按宽与源比例推）
    int scalePercent = 100;     // 百分比档：缩放比例
    ImFitMode fit = ImFitMode::Fit;
    ImPolicy policy = ImPolicy::Always;
    ImFilter filter = ImFilter::Lanczos;

    // 格式与编码
    ImFormat format = ImFormat::Original;
    ImQualityMode qualityMode = ImQualityMode::Quality;
    int quality = kDefaultQuality;
    int targetKb = kDefaultTargetKb;
    bool keepOriginalQuality = false;   // 尽量保持源图品质：质量拉满、不追体积
    bool progressive = false;           // JPEG 逐行扫描（多遍编码）
    bool pngQuantize = false;
    int pngColors = kDefaultPngColors;
    // 落盘后的无损优化（像素不变，只把字节压小）：PNG 走 OptiPNG，JPEG 重排 Huffman 表。
    bool pngOptimize = false;
    int pngOptimizeLevel = kDefaultPngOptimizeLevel;   // OptiPNG -o 档位 1..7
    bool jpegOptimize = false;

    // 效果
    bool grayscale = false;
    bool sepia = false;
    bool invert = false;
    bool autoEnhance = false;
    bool adjustLevels = false;  // 原版「调整亮度/对比度」总开关，关掉时下面两个值不生效
    int brightness = 0;         // -100..100
    int contrast = 0;           // -100..100
    ImRotate rotate = ImRotate::None;
    bool rotateEnabled = false; // 原版「旋转图像」勾选框；关闭时保留角度但不生效
    bool flipHorizontal = false;
    bool flipVertical = false;
    ImFlip flip = ImFlip::None;  // 由上面两个勾选框派生（互斥）

    // 水印（原版「效果」页 → 水印对话框；字段序数对齐 Watermark* 配置键语义）
    bool watermarkEnabled = false;
    ImWatermarkMode watermarkMode = ImWatermarkMode::Image;
    bool watermarkImageOn = false;
    bool watermarkTextOn = false;
    QString watermarkFile;      // 图片水印路径
    QString watermarkText;      // 文字水印
    int watermarkAlpha = 255;   // 0..255，255 = 不透明
    ImWmPosition watermarkPosition = ImWmPosition::Center;
    double watermarkAngle = 0.0;      // 度
    int watermarkOffsetX = 0;         // 像素
    int watermarkOffsetY = 0;
    int watermarkScale = 20;          // 图片水印缩放 %（原版 Scale:，出厂 20）
    ImWmResize watermarkResize = ImWmResize::None;  // 原版 cbResize：没有/拉伸/按比例
    // 文字水印样式（原版 frmWatermark：字体/样式/字色/背景/换行/缩小字型）
    QString watermarkFontFamily = QStringLiteral("Arial");
    int watermarkFontSize = 48;
    QColor watermarkTextColor = QColor(Qt::yellow);
    QColor watermarkBackground = QColor(Qt::transparent);  // 背景：透明/白/黑 三色块之一
    bool watermarkBold = false;
    bool watermarkItalic = false;
    bool watermarkUnderline = false;
    bool watermarkWordWrap = true;
    bool watermarkReduceFont = false;
    int watermarkFontScale = 0;       // 0 = 不按图像缩放字体；>0 = 百分比
    bool watermarkShadow = false;
    bool watermarkGlow = false;
    // 原版工具栏后两个 A 是选色器（选「没有」= 关）：阴影/描边各自带颜色。
    QColor watermarkShadowColor = QColor(0, 0, 0);
    QColor watermarkGlowColor = QColor(255, 214, 0);

    // 边框（原版「效果」页 → 边框对话框，四边独立 + 单位 + 颜色 + 同步）
    bool borderEnabled = false;
    int borderTop = 0;
    int borderLeft = 0;
    int borderRight = 0;
    int borderBottom = 0;
    ImBorderUnit borderUnit = ImBorderUnit::Pixel;
    QString borderColor = QStringLiteral("#000000");
    bool borderSync = false;

    // 圆边（原版 Round edges，像素；0 = 关）
    int roundEdges = 0;

    // 保存
    ImAction action = ImAction::Copy;
    QString outDir;             // 老 ini 的目录键；destination 为空时兜底
    QString suffix = QStringLiteral("_out");
    QString destination;        // 原版「输出目录」：目录 / 文件名掩码 / 预设 / .\相对
    QString nameMask;           // 原版「模板命名」：输出文件名掩码（%F 原文件名、%N 序号…），空则按动作取默认
    ImConflict conflict = ImConflict::Rename;
    bool keepFileDate = false;
};

// 编码计划（纯函数，improcessgate 断言对象）。
struct ImEncodePlan {
    ImFormat target = ImFormat::Jpeg;
    int quality = kDefaultQuality;   // 固定质量档；目标体积档在编码时再算
    bool targetSize = false;
    bool progressive = false;        // 仅 JPEG 有意义
    bool webpLossless = false;
    bool pngQuantize = false;
    int pngColors = kDefaultPngColors;
    // 无损优化档：只有 target 是 Png / Jpeg 时才会被置上（见 planEncode）。
    bool pngOptimize = false;
    int pngOptimizeLevel = kDefaultPngOptimizeLevel;
    bool jpegOptimize = false;
};

// 源后缀 → 格式档（jpg/jpeg → Jpeg，webp → Webp，bmp → Bmp，tif/tiff → Tiff，其余 → Png）。
ImFormat formatOfSuffix(const QString &suffix);
QString formatSuffix(ImFormat fmt);
// 本管线写得出这个格式（heic/heif 只进不出）。
bool formatWritable(ImFormat fmt);

// 目标画布（无效 = 不缩放）。Fit 档返回等比缩放后的实际尺寸，其余档返回 width×height。
QSize planResize(const ImProcessParams &params, const QSize &srcSize);
// 尺寸策略判定：false = 该图跳过（不写盘）。
bool policyAllows(const ImProcessParams &params, const QSize &srcSize);

// 旋转/翻转 + 颜色效果（灰度/棕褐/反色/自动增强/亮度/对比度）；无操作时原样返回。
// srcPath 给水印标签展开用（%F/%X-*/%I-* 等），seq/total 给 %N/%C。
QImage applyEffects(const QImage &src, const ImProcessParams &params,
                    const QString &srcPath = QString(), int seq = 1, int total = 1);

// 编码计划：格式跟随源后缀 / 质量或目标体积档。
ImEncodePlan planEncode(const ImProcessParams &params, const QString &srcSuffix);

// 中位切分 + 调色板精修：压到 <= maxColors 的 8 位调色板；alpha<128 并入专用透明项。
QImage quantizeImage(const QImage &src, int maxColors, bool dither = false);

// 目标体积档：二分搜索能满足 <= maxKb 的最高质量（JPEG/WebP；PNG 走量化，返回 100）。
int qualityForTarget(const QImage &img, ImFormat fmt, int maxKb, bool progressive = false);

// 目标路径（不含重名处理）：Overwrite 就是源路径，其余按 destination 解析；
// seq 给 %N 编号，total 给 %C 图像计数。
QString outputPathFor(const QString &srcPath, const ImProcessParams &params, int seq = 1,
                      int total = 1);
// 各动作的出厂「模板命名」：建立副本与重命名 = %F (复制)，其余 = %F。
QString maskDefaultFor(ImAction action);
// 原版日期格式（Delphi FormatDateTime）转 Qt：nn=分、mm 在日期段=月。
QString dateFormatToQt(const QString &fmt);
// 掩码展开：%F 原文件名 / %FUP / %FLO / %E 扩展名 / %DIR 文件夹 / %W %H 输出尺寸 /
// %N 序号（%NN 补零、%N=x 起编）/ %C 图像计数 / %D %M %YY %YYYY 日期 / %% 转义；%f %i 为旧写法别名。
// %FILE 带扩展名的文件名 / %OUTFILE 输出文件名 / %OUTF 输出标题（不含扩展名）。
// forFileName = true 时把 / \ : * ? " < > | 换成 _（文件名用）；水印文字传 false 保留原样。
QString expandMask(const QString &mask, const QFileInfo &src, const QSize &dims, int seq,
                   int total = 1, const QString &outFileName = QString(),
                   bool forFileName = true);
// 重名处理：Rename 追加 _1/_2，Overwrite 原样返回，Skip 返回空串。
QString resolveConflict(const QString &path, ImConflict conflict);

// ZIP / PDF 的单个输出路径：目标目录 + 默认文件名，或用户直接给的 .zip/.pdf 文件名。
QString archivePathFor(const QString &firstSrc, const ImProcessParams &params);

// 批量打包：entries = (包内文件名, 源文件)；返回错误文案，成功为空串。
QString writeZipArchive(const QString &zipPath,
                        const QVector<QPair<QString, QString>> &entries);
// 多张图合并成一个 PDF，每张一页、按页面等比居中。
QString writePdfDocument(const QString &pdfPath, const QStringList &images);

// 同步处理一张图并写出（工作线程里调，主线程禁用）：读取 → 旋转/翻转 → 缩放 → 效果 → 编码。
// 失败返回错误文案；成功返回空串。seq/total = 批内序号与总张数，水印里的 %N/%C 按它展开。
QString processImage(const ImProcessParams &params, const QString &srcPath,
                     const QString &dstPath, int seq = 1, int total = 1);

} // namespace algo
