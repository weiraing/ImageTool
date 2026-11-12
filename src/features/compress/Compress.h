#pragma once

#include "core/image/Resample.h"

#include <QImage>
#include <QString>

namespace algo {

enum class OutFormat { Keep, Jpeg, Png, Webp };

// 输出方式：结果写到哪里，三档互斥。Overwrite = 覆盖原图片（不可撤销 → 批量前确认、格式强制原格式、后缀不生效）；
// RenameInPlace = 原路径重命名（源目录，原名+后缀，出厂默认）；PickDir = 指定路径（未选时回退「源目录/压缩输出」）。
enum class OutputMode { Overwrite, RenameInPlace, PickDir };

inline bool overwritesSource(OutputMode m)
{
    return m == OutputMode::Overwrite;
}

enum class SizeMode { None, Percent, Width, Height };

struct CompressParams {
    OutFormat format = OutFormat::Keep;
    int quality = 80;
    bool pngQuantize = true;
    int pngColors = 256;
    bool webpLossless = false;
    QString suffix = QStringLiteral("_min");
    OutputMode outputMode = OutputMode::RenameInPlace;
    // 输出尺寸（见 SizeMode）。在 prepareForFormat 里统一应用 →
    // 预览、预计大小、实际输出看到的是同一效果。
    SizeMode sizeMode = SizeMode::None;
    int scalePercent = 100;
    int outWidth = 0;
    int outHeight = 0;
    // 缩放（重采样）算法，见 core/image/Resample.h。只影响观感，不影响输出尺寸。
    ScaleAlgo scaleAlgo = ScaleAlgo::Auto;
};

struct CompressResult {
    QString srcPath;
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

qint64 estimateSize(const QImage &img, OutFormat fmt, const QString &suffix,
                    const CompressParams &params);

QImage prepareForFormat(const QImage &img, OutFormat fmt, const CompressParams &params);

// 按参数真正「编码 → 解码」一次，预览压缩后的真实效果（有损块效应、量化色带只有走一遍编解码才看得出来；
QImage compressForPreview(const QImage &img, OutFormat fmt, const QString &sourceSuffix,
                          const CompressParams &params);

// 落盘一次压缩。outDir 只在 outputMode == PickDir 时生效：Overwrite → 源文件本身；RenameInPlace → 源目录；PickDir → outDir。
// 想写到指定目录必须设 PickDir，否则跟着源图走。
CompressResult compressFile(const QString &srcPath, const QString &outDir,
                            const CompressParams &params);

QVector<QRgb> medianCutPalette(const QImage &img, int maxColors);

}
