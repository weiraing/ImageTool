#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

namespace algo {

// Qt 自带的图片插件缺少 WebP/TIFF/PSD，这里用静态编入的 libwebp 和自研的
// TiffPsdCodec 补齐读写能力；HEIC/HEIF 用静态链接的 libheif+libde265（只解码不编码）。
// 其余格式一律走 Qt 原生路径。
bool isWebp(const QString &path);
bool isTiff(const QString &path);
bool isHeic(const QString &path);
bool isPsd(const QString &path);

QImage loadImage(const QString &path);
// 只量尺寸不解码像素：Qt 格式走 QImageReader 头解析；webp 走 WebPGetInfo；heic 只解析容器 box；
// tiff 退回整图解码；都失败 → 无效 QSize。
// 给「列表尺寸列 / 统一宽高基准」这类只关心宽高的调用点用 —— 别拿它当读图。
QSize imageSize(const QString &path);
QImage loadThumbnail(const QString &path, const QSize &max);
// 同样保证结果不超过 max（等比），缩放策略 = 全尺寸解码后先快速砍半再平滑缩
QImage loadImageScaled(const QString &path, const QSize &max);
QByteArray encodeWebp(const QImage &img, int quality, bool lossless);
bool saveImage(const QImage &img, const QString &path, int quality = -1,
               bool lossless = false, bool progressive = false);
// 按「文件大小上限(KB)」二分降质：返回能装进上限的最高 JPEG 质量。maxKb<=0 → 100；
// 连质量 1 都装不进（噪声图/上限太小）→ 返回 1（上限尽力而为）。
int encodeQualityForLimit(const QImage &img, int maxKb);

// 「这个后缀到底写不写得出」的唯一真源（小写、不带点）。下拉框列格式档位前必须先问它。
bool canSaveSuffix(const QString &suffix);

QStringList supportedReadFilters();

const QStringList &imageSuffixes();
bool isImageFile(const QString &path);

}
