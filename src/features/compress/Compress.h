#pragma once

#include "core/image/Resample.h"

#include <QImage>
#include <QString>

namespace algo {

enum class OutFormat { Keep, Jpeg, Png, Webp };

// 输出方式：结果写到哪里。三档互斥（取代原来的「直接覆盖源文件」复选框 —— 它只是其中一档）。
//   Overwrite      覆盖原图片：输出路径就是源文件本身，不可撤销 → 批量前要确认、
//                  格式强制保持原格式（换了格式却写回原文件名会让扩展名与内容不符）、后缀不生效
//   RenameInPlace  原路径重命名：输出到**源文件所在目录**，文件名 = 原名 + 后缀（出厂默认）
//   PickDir        指定路径：输出到用户选的目录（未指定时回退「源目录/压缩输出」）
enum class OutputMode { Overwrite, RenameInPlace, PickDir };

// 是否写回源文件（不可撤销）。批量前弹确认框、强制原格式都看它。
inline bool overwritesSource(OutputMode m)
{
    return m == OutputMode::Overwrite;
}

// 输出尺寸的调整方式。三种互斥，**取界面上最后一次操作的那个控件**：
//   Percent  拖「缩放」滑块 → 每张图各自缩放到该百分比（保留各图原有的尺寸差异）
//   Width    直接填宽度     → 所有图统一缩放到这个宽度（高度按各图自身比例算）
//   Height   直接填高度     → 所有图统一缩放到这个高度（宽度按各图自身比例算）
// None = 不改变尺寸（出厂默认）。三种模式都允许放大。
enum class SizeMode { None, Percent, Width, Height };

struct CompressParams {
    OutFormat format = OutFormat::Keep;
    int quality = 80;          // 1-100，对三种格式通用
    bool pngQuantize = true;   // PNG 调色板量化（无损转有损的主要收益来源）
    int pngColors = 256;       // 4-256
    bool webpLossless = false;
    QString suffix = QStringLiteral("_min");
    // 输出方式（见 OutputMode）。「覆盖原图片」时强制保持原格式、忽略 suffix。
    OutputMode outputMode = OutputMode::RenameInPlace;
    // 输出尺寸（见 SizeMode）。在 prepareForFormat 里统一应用 →
    // 预览、预计大小、实际输出看到的是同一效果。
    SizeMode sizeMode = SizeMode::None;
    int scalePercent = 100;    // Percent：20~200（界面滑块范围），100 = 原样
    int outWidth = 0;          // Width：目标宽度（像素），<=0 表示未设置
    int outHeight = 0;         // Height：目标高度（像素），<=0 表示未设置
    // 缩放（重采样）算法，见 core/image/Resample.h。只影响观感，不影响输出尺寸。
    ScaleAlgo scaleAlgo = ScaleAlgo::Auto;
};

// 单张结果：字节数用于列表与总计展示
struct CompressResult {
    QString srcPath;           // 源文件（结果列表第一列）
    QString outPath;
    qint64 before = 0;
    qint64 after = 0;
    int outWidth = 0;          // 实际输出尺寸（按「输出尺寸」缩放后可能不等于原图）
    int outHeight = 0;
    bool ok = false;
    QString error;
};

QString formatSuffix(OutFormat fmt, const QString &sourcePath);

// 源文件后缀 → 实际格式（「保持原格式」与「覆盖源文件」都按它落地）。
// 枚举值与界面「输出格式」下拉的下标一一对应。
OutFormat formatOfSuffix(const QString &suffix);

// 按参数推算输出路径（不落盘）。批处理前用它判断「是否已存在」，避免重复劳动。
QString outputPathFor(const QString &srcPath, const QString &outDir, const CompressParams &params);

// 只编码到内存，用于「预计大小」实时预览
qint64 estimateSize(const QImage &img, OutFormat fmt, const QString &suffix,
                    const CompressParams &params);

QImage prepareForFormat(const QImage &img, OutFormat fmt, const CompressParams &params);

// 按参数真正「编码 → 解码」一次，用于预览压缩后的**真实效果**：
// JPEG/WebP 的有损压缩、PNG 调色板量化的色带，只有走一遍编解码才看得出来
// （只调 prepareForFormat 拿到的还是原像素）。失败返回空图。
QImage compressForPreview(const QImage &img, OutFormat fmt, const QString &sourceSuffix,
                          const CompressParams &params);

// 落盘一次压缩。`outDir` **只在 `params.outputMode == OutputMode::PickDir` 时生效**：
//   Overwrite     → 输出路径就是 srcPath 本身（outDir 忽略）
//   RenameInPlace → 输出到 srcPath 所在目录（outDir 忽略）
//   PickDir       → 输出到 outDir
// 调用方若想「就写到这个目录」，必须把 outputMode 设成 PickDir，否则会跟着源图走。
CompressResult compressFile(const QString &srcPath, const QString &outDir,
                            const CompressParams &params);

// 中位切分法生成自适应调色板
QVector<QRgb> medianCutPalette(const QImage &img, int maxColors);

}
