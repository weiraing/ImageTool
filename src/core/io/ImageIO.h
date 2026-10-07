#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

namespace algo {

// Qt 自带的图片插件缺少 WebP/TIFF/PSD，这里用静态编入的 libwebp 和自研的
// TiffPsdCodec 补齐读写能力。其余格式一律走 Qt 原生路径。
bool isWebp(const QString &path);
bool isTiff(const QString &path);
bool isPsd(const QString &path);

QImage loadImage(const QString &path);
// 读图并**等比缩到不超过 max**（只缩不放：原图比 max 小就原样返回）。
// 走解码器自带缩放（JPEG 的 DCT 缩放，省掉全尺寸解码），适合列表缩略图。
QImage loadThumbnail(const QString &path, const QSize &max);
// 同样保证结果不超过 max（等比），区别是缩放策略：
//   · 全尺寸解码后再缩，需要时先快速砍半再平滑缩 ——
//     直接把 4000px 平滑缩到 60px 会慢十倍以上，砍半几次再平滑就快得多
// 素材库要处理成百上千张图，这里省下的时间是数量级的。
QImage loadImageScaled(const QString &path, const QSize &max);
QByteArray encodeWebp(const QImage &img, int quality, bool lossless);
bool saveImage(const QImage &img, const QString &path, int quality = -1,
               bool lossless = false);

// 「这个后缀到底写不写得出」的唯一真源（小写、不带点）。
// 下拉框列格式档位前必须先问它 —— Qt 的插件表里有没有全凭装机情况，
// 写不出的档位列出来就是一个会报错的假选项。
// WebP / TIFF / PSD 是三个例外：它们走本程序自带的编码器（见 isWebp/isTiff/isPsd）。
bool canSaveSuffix(const QString &suffix);

QStringList supportedReadFilters();

// 「哪些后缀算图片」的唯一真源（小写、不带点）：目录树、文件列表、素材扫描都读它。
const QStringList &imageSuffixes();
bool isImageFile(const QString &path);

}
