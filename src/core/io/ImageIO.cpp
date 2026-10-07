#include <QCoreApplication>

#include "core/io/ImageIO.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>

#include "core/io/TiffPsdCodec.h"

#include <webp/decode.h>
#include <webp/encode.h>

namespace {

QString suffixOf(const QString &path)
{
    return QFileInfo(path).suffix().toLower();
}

// Qt 的插件表里没有、由本程序自己解码的后缀。这几处判断必须和 saveImage 的分发保持一致，
// 否则「存得出去、缩略图打不开」这种半拉子行为就会冒出来。
bool selfDecoded(const QString &path)
{
    return algo::isWebp(path) || algo::isTiff(path);
}

QByteArray readAllBytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

bool writeAllBytes(const QString &path, const QByteArray &bytes)
{
    if (bytes.isEmpty())
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(bytes) == bytes.size();
}

QImage loadWebp(const QString &path)
{
    const QByteArray data = readAllBytes(path);
    if (data.isEmpty())
        return {};
    const auto *buf = reinterpret_cast<const uint8_t *>(data.constData());

    int w = 0, h = 0;
    if (!WebPGetInfo(buf, size_t(data.size()), &w, &h))
        return {};

    QImage img(w, h, QImage::Format_RGBA8888);
    const size_t needed = size_t(img.sizeInBytes());
    if (WebPDecodeRGBAInto(buf, size_t(data.size()), img.bits(), needed,
                           img.bytesPerLine()) == 0)
        return {};
    return img.convertToFormat(QImage::Format_ARGB32);
}

QImage loadTiff(const QString &path)
{
    return algo::decodeTiff(readAllBytes(path));
}

bool saveWebp(const QImage &img, const QString &path, int quality, bool lossless)
{
    return writeAllBytes(path, algo::encodeWebp(img, quality, lossless));
}

}

namespace algo {

bool isWebp(const QString &path)
{
    return suffixOf(path) == QLatin1String("webp");
}

bool isTiff(const QString &path)
{
    const QString s = suffixOf(path);
    return s == QLatin1String("tif") || s == QLatin1String("tiff");
}

bool isPsd(const QString &path)
{
    return suffixOf(path) == QLatin1String("psd");
}

QImage loadImage(const QString &path)
{
    if (isWebp(path))
        return loadWebp(path);
    if (isTiff(path))
        return loadTiff(path);
    QImageReader reader(path);
    reader.setAutoTransform(true);
    return reader.read();
}

QByteArray encodeWebp(const QImage &img, int quality, bool lossless)
{
    if (img.isNull())
        return {};
    const QImage rgba = img.convertToFormat(QImage::Format_RGBA8888);
    const auto *pixels = reinterpret_cast<const uint8_t *>(rgba.constBits());
    uint8_t *out = nullptr;
    const size_t n = lossless
        ? WebPEncodeLosslessRGBA(pixels, rgba.width(), rgba.height(),
                                 rgba.bytesPerLine(), &out)
        : WebPEncodeRGBA(pixels, rgba.width(), rgba.height(), rgba.bytesPerLine(),
                         float(quality), &out);
    if (out == nullptr || n == 0) {
        WebPFree(out);
        return {};
    }
    QByteArray bytes(reinterpret_cast<const char *>(out), qint64(n));
    WebPFree(out);
    return bytes;
}

QImage loadThumbnail(const QString &path, const QSize &max)
{
    // ⚠️ 只缩不放：QSize::scaled(max, KeepAspectRatio) 在「原图比 max 小」时会把图**放大**，
    //    512×512 的小图会被撑成 1400×1400 —— 既糊掉，又让调用方（压缩预览、画布信息条、
    //    「输出尺寸」的换算基准）拿到的尺寸全是错的。目标尺寸要跟原图尺寸取较小者。
    const auto fitWithin = [&max](const QSize &native) {
        if (native.isEmpty() || max.isEmpty())
            return native;
        const QSize fitted = native.scaled(max, Qt::KeepAspectRatio);
        return QSize(qMin(fitted.width(), native.width()), qMin(fitted.height(), native.height()));
    };

    if (selfDecoded(path)) {
        const QImage img = loadImage(path);
        const QSize target = fitWithin(img.size());
        return target == img.size() ? img : img.scaled(target, Qt::KeepAspectRatio);
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize target = fitWithin(reader.size());
    if (!target.isEmpty())
        reader.setScaledSize(target);
    return reader.read();
}

QImage loadImageScaled(const QString &path, const QSize &max)
{
    if (max.isEmpty())
        return loadImage(path);

    // 先把长边快速砍到目标的 2 倍以内，再做一次平滑缩。
    // 直接从 4000px 平滑缩到 60px 的开销是「砍半几次 + 平滑」的十几倍。
    auto shrink = [&max](QImage img) {
        if (img.isNull())
            return img;
        while (img.width() > max.width() * 2 && img.height() > max.height() * 2) {
            img = img.scaled(qMax(max.width(), img.width() / 2),
                             qMax(max.height(), img.height() / 2),
                             Qt::KeepAspectRatio, Qt::FastTransformation);
        }
        if (img.width() > max.width() || img.height() > max.height())
            img = img.scaled(max, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return img;
    };

    if (selfDecoded(path))
        return shrink(loadImage(path));

    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    if (orig.isValid() && !orig.isEmpty()) {
        const QSize target = orig.scaled(max, Qt::KeepAspectRatio);
        if (target.width() < orig.width() || target.height() < orig.height())
            reader.setScaledSize(target);
    }
    return shrink(reader.read());
}

bool saveImage(const QImage &img, const QString &path, int quality, bool lossless)
{
    if (img.isNull())
        return false;
    if (isWebp(path))
        return saveWebp(img, path, quality < 0 ? 80 : quality, lossless);
    // TIFF / PSD 走自研编码器（见 TiffPsdCodec.h 的适用范围）。两个都是无损的，quality 忽略。
    if (isTiff(path))
        return writeAllBytes(path, encodeTiff(img));
    if (isPsd(path))
        return writeAllBytes(path, encodePsd(img));
    return img.save(path, nullptr, quality);
}

bool canSaveSuffix(const QString &suffix)
{
    const QString s = suffix.toLower();
    // 这三个不在 Qt 的插件表里：WebP 靠静态编进来的 libwebp，TIFF / PSD 靠 TiffPsdCodec。
    if (s == QLatin1String("webp") || s == QLatin1String("tif")
        || s == QLatin1String("tiff") || s == QLatin1String("psd"))
        return true;
    return QImageWriter::supportedImageFormats().contains(s.toLatin1());
}

const QStringList &imageSuffixes()
{
    static const QStringList kSuffixes{QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                       QStringLiteral("png"), QStringLiteral("bmp"),
                                       QStringLiteral("gif"), QStringLiteral("webp"),
                                       QStringLiteral("tif"), QStringLiteral("tiff")};
    return kSuffixes;
}

bool isImageFile(const QString &path)
{
    return imageSuffixes().contains(suffixOf(path));
}

QStringList supportedReadFilters()
{
    QStringList formats;
    for (const QByteArray &fmt : QImageReader::supportedImageFormats())
        formats << QString::fromLatin1(fmt).toLower();
    formats << QStringLiteral("webp");
    formats.removeDuplicates();
    QStringList patterns;
    for (const QString &f : formats)
        patterns << QStringLiteral("*.") + f;
    return {QCoreApplication::translate("ImageIO", "图片文件 (%1)").arg(patterns.join(QLatin1Char(' '))),
            QCoreApplication::translate("ImageIO", "所有文件 (*)")};
}

}
