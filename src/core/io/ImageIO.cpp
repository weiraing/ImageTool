#include <QCoreApplication>

#include "core/io/ImageIO.h"

#include <QBuffer>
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

QSize imageSize(const QString &path)
{
    if (isWebp(path)) {
        const QByteArray data = readAllBytes(path);
        const auto *buf = reinterpret_cast<const uint8_t *>(data.constData());
        int w = 0, h = 0;
        if (WebPGetInfo(buf, size_t(data.size()), &w, &h))
            return QSize(w, h);
        return {};
    }
    if (isTiff(path)) {
        // TIFF 没有独立的「只读头」入口（IFD 解析长在 decodeTiff 内部），
        // 量尺寸只能整图解码 —— 调用点都是「选中一个文件量一次」，可接受。
        return loadTiff(path).size();
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    return reader.size();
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
    // ⚠️ 只缩不放：scaled(max, KeepAspectRatio) 在原图比 max 小时会放大 —— 既糊掉，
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

    auto shrink = [&max](QImage img) {
        if (img.isNull())
            return img;
        // 用 ||：只要有一边超过目标 2 倍就砍（极端长宽比的全景图 / 长截图也走快路径），
        // qMax 兜底保证另一边不会被砍过头。
        while (img.width() > max.width() * 2 || img.height() > max.height() * 2) {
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
    if (isTiff(path))
        return writeAllBytes(path, encodeTiff(img));
    if (isPsd(path))
        return writeAllBytes(path, encodePsd(img));
    return img.save(path, nullptr, quality);
}

int encodeQualityForLimit(const QImage &img, int maxKb)
{
    if (maxKb <= 0)
        return 100;
    const qint64 target = qint64(maxKb) * 1024;
    const auto sizeAt = [&img](int q) -> qint64 {
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "JPG", q);
        return qint64(bytes.size());
    };
    if (sizeAt(100) <= target)
        return 100;
    if (sizeAt(1) > target)
        return 1;   // 尽力而为：噪声图/上限太小时装不进也返回 1
    int lo = 1, hi = 100;   // 不变量：lo 装得进、hi 装不进
    while (lo + 1 < hi) {
        const int mid = (lo + hi) / 2;
        if (sizeAt(mid) <= target)
            lo = mid;
        else
            hi = mid;
    }
    return lo;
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
