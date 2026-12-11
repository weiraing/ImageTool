
#include "core/io/ImageIO.h"

#include <QBuffer>
#include <QByteArray>
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>

#include "core/io/TiffPsdCodec.h"

#include <webp/decode.h>
#include <webp/encode.h>

#include <libheif/heif.h>

#include <cstring>

namespace {

QString suffixOf(const QString &path)
{
    return QFileInfo(path).suffix().toLower();
}

// Qt 的插件表里没有、由本程序自己解码的后缀。写路径的这几处判断必须和 saveImage 的分发保持一致
// （heic 只进不出：saveImage/canSaveSuffix 都不收，仅读路径自解码）。
bool selfDecoded(const QString &path)
{
    return algo::isWebp(path) || algo::isTiff(path) || algo::isHeic(path);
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

// 打开 HEIC 容器取 primary 图 handle（多图/Live Photo 取主图）；失败返回 nullptr。
// 用完调用方负责 heif_image_handle_release(handle) + heif_context_free(ctx)。
heif_image_handle *heifOpenPrimary(const QByteArray &data, heif_context **ctxOut)
{
    *ctxOut = heif_context_alloc();
    if (!*ctxOut)
        return nullptr;
    heif_error err = heif_context_read_from_memory(*ctxOut, data.constData(), size_t(data.size()), nullptr);
    if (err.code != heif_error_Ok)
        return nullptr;
    heif_image_handle *handle = nullptr;
    err = heif_context_get_primary_image_handle(*ctxOut, &handle);
    if (err.code != heif_error_Ok)
        return nullptr;
    return handle;
}

QImage loadHeic(const QString &path)
{
    // 走内存读取而非 heif_context_read_from_file：后者内部 fopen 对非 ASCII 路径会栽在
    // Windows 代码页上，Qt 的 UTF-8 文件名绕不开，读全文件交给库（与 loadWebp 同款）。
    const QByteArray data = readAllBytes(path);
    if (data.isEmpty())
        return {};

    QImage result;
    heif_context *ctx = nullptr;
    heif_image_handle *handle = heifOpenPrimary(data, &ctx);
    if (handle) {
        // alpha 档决定 interleaved 布局；拍摄方向（irot/imir）由 libheif 解码时自动应用，
        // HDR 10bit 也由库转 8bit sRGB 输出。
        const bool alpha = heif_image_handle_has_alpha_channel(handle);
        heif_image *img = nullptr;
        heif_error err = heif_decode_image(handle, &img, heif_colorspace_RGB,
                                           alpha ? heif_chroma_interleaved_RGBA
                                                 : heif_chroma_interleaved_RGB, nullptr);
        if (err.code == heif_error_Ok) {
            size_t stride = 0;
            const uint8_t *plane = heif_image_get_plane_readonly2(img, heif_channel_interleaved, &stride);
            const int w = heif_image_get_primary_width(img);
            const int h = heif_image_get_primary_height(img);
            if (plane && w > 0 && h > 0) {
                // 行距不保证 = 宽×像素字节数，逐行拷进 QImage；收口与 loadWebp 同款（→ARGB32）。
                QImage src(w, h, alpha ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
                for (int y = 0; y < h; ++y)
                    memcpy(src.scanLine(y), plane + size_t(y) * stride, size_t(w) * (alpha ? 4 : 3));
                result = src.convertToFormat(QImage::Format_ARGB32);
                // 文件里带 ICC 就挂上（后续转 JPG 保存时随图带出，色彩不漂移）。
                // 上限 4MB 只防坏文件宣出的巨型 box，正常 profile 都在几百 KB 内。
                const size_t iccSize = heif_image_handle_get_raw_color_profile_size(handle);
                if (iccSize > 0 && iccSize <= (4u << 20)) {
                    QByteArray icc(int(iccSize), Qt::Uninitialized);
                    if (heif_image_handle_get_raw_color_profile(handle, icc.data()).code == heif_error_Ok) {
                        const QColorSpace cs = QColorSpace::fromIccProfile(icc);
                        if (cs.isValid())
                            result.setColorSpace(cs);
                    }
                }
            }
            heif_image_release(img);
        }
        heif_image_handle_release(handle);
    }
    heif_context_free(ctx);
    return result;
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

bool isHeic(const QString &path)
{
    const QString s = suffixOf(path);
    return s == QLatin1String("heic") || s == QLatin1String("heif");
}

bool isPsd(const QString &path)
{
    return suffixOf(path) == QLatin1String("psd");
}

QImage loadImage(const QString &path)
{
    if (isWebp(path))
        return loadWebp(path);
    if (isHeic(path))
        return loadHeic(path);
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
    if (isHeic(path)) {
        // 只解析容器 box 不解码像素，handle 宽高已含 irot/imir（与解码图一致）；失败 → 无效 QSize。
        const QByteArray data = readAllBytes(path);
        QSize size;
        heif_context *ctx = nullptr;
        heif_image_handle *handle = data.isEmpty() ? nullptr : heifOpenPrimary(data, &ctx);
        if (handle) {
            size = QSize(heif_image_handle_get_width(handle), heif_image_handle_get_height(handle));
            heif_image_handle_release(handle);
        }
        heif_context_free(ctx);
        return size;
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

// 缩略图重采样：⚠️ 必须显式 SmoothTransformation。
// QImage::scaled 默认是 FastTransformation（最近邻），细纹/棋盘格上会出摩尔纹（WebP/TIFF/HEIC 踩过）；
// QImageReader::setScaledSize 把口径交给解码器（JPEG DCT 缩放会明显发糊），观感同样不可控。
// 平滑缩放按目标像素采样，成本跟目标尺寸走，不必为省时间先做有损的逐级折半。
QImage smoothShrink(const QImage &img, const QSize &max)
{
    if (img.isNull() || max.isEmpty())
        return img;
    if (img.width() <= max.width() && img.height() <= max.height())
        return img;
    const QSize fitted = img.size().scaled(max, Qt::KeepAspectRatio);
    // 极端长宽比会算出 0 边长（10000×1 缩到 168×112），scaled(0) 会给空图。
    const QSize target(qMax(1, fitted.width()), qMax(1, fitted.height()));
    return img.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QImage loadThumbnail(const QString &path, const QSize &max)
{
    if (selfDecoded(path))
        return smoothShrink(loadImage(path), max);
    QImageReader reader(path);
    reader.setAutoTransform(true);
    // 让解码器先做有界降采样、再平滑收尾：直出目标尺寸由解码器快缩口径决定（JPEG 发糊），
    // 全分辨率解码又慢一倍多（12MP 实测 99ms → 34ms）。
    // ⚠️ 中间尺寸按「目标 × 6 为上限、× 4 为下限，逐级折半」取 —— 固定 3 倍在竖屏上会因为
    //    目标本身窄（74×112）而把解码压到原图的 1/3.6，比横屏多糊一档（边缘能量 0.85 vs 0.97）。
    const QSize orig = reader.size();
    if (!orig.isEmpty() && !max.isEmpty()) {
        const QSize target = orig.scaled(max, Qt::KeepAspectRatio);
        if (target.width() < orig.width() || target.height() < orig.height()) {
            const QSize lo(target.width() * 4, target.height() * 4);
            const QSize hi(target.width() * 6, target.height() * 6);
            QSize mid = orig;
            while (mid.width() > hi.width() || mid.height() > hi.height()) {
                const QSize half(qMax(lo.width(), mid.width() / 2),
                                 qMax(lo.height(), mid.height() / 2));
                if (half == mid)
                    break;
                mid = half;
            }
            if (mid != orig)
                reader.setScaledSize(mid);
        }
    }
    return smoothShrink(reader.read(), max);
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

bool saveImage(const QImage &img, const QString &path, int quality, bool lossless,
               bool progressive)
{
    if (img.isNull())
        return false;
    if (isWebp(path))
        return saveWebp(img, path, quality < 0 ? 80 : quality, lossless);
    if (isTiff(path))
        return writeAllBytes(path, encodeTiff(img));
    if (isPsd(path))
        return writeAllBytes(path, encodePsd(img));
    if (progressive) {
        // QImage::save 没有逐行扫描档：只有 QImageWriter 暴露 setProgressiveScanWrite。
        QImageWriter writer(path);
        writer.setQuality(quality);
        writer.setProgressiveScanWrite(true);
        return writer.write(img);
    }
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
                                       QStringLiteral("tif"), QStringLiteral("tiff"),
                                       QStringLiteral("heic"), QStringLiteral("heif")};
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
    formats << QStringLiteral("webp") << QStringLiteral("heic") << QStringLiteral("heif");
    formats.removeDuplicates();
    QStringList patterns;
    for (const QString &f : formats)
        patterns << QStringLiteral("*.") + f;
    return {QString::fromUtf8("图片文件 (%1)").arg(patterns.join(QLatin1Char(' '))),
            "所有文件 (*)"};
}

}
