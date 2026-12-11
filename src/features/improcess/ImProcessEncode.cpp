#include "features/improcess/ImProcess.h"

#include "features/improcess/ImProcessInternal.h"

#include "core/io/ImageIO.h"

#include <QBuffer>
#include <QByteArray>
#include <QImageWriter>

namespace algo {

namespace {

// 编码一份字节量（不落盘），目标体积档靠它二分。
qint64 encodedSize(const QImage &img, ImFormat fmt, int quality, bool progressive)
{
    if (fmt == ImFormat::Webp)
        return qint64(encodeWebp(img, quality, false).size());
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    QImageWriter writer(&buf, fmt == ImFormat::Jpeg ? "JPG" : "PNG");
    writer.setQuality(quality);
    if (fmt == ImFormat::Jpeg)
        writer.setProgressiveScanWrite(progressive);
    return writer.write(img) ? qint64(bytes.size()) : 0;
}

} // namespace

// ---------------------------------------------------------------- 编码

ImEncodePlan planEncode(const ImProcessParams &params, const QString &srcSuffix)
{
    ImEncodePlan plan;
    ImFormat fmt = params.format == ImFormat::Original ? formatOfSuffix(srcSuffix)
                                                       : params.format;
    if (!formatWritable(fmt))
        fmt = ImFormat::Jpeg;   // 源格式（heic/heif/gif…）本管线写不出来，落 JPEG
    plan.target = fmt;
    plan.quality = detail::clampInt(params.quality, 1, 100);
    plan.targetSize = params.qualityMode == ImQualityMode::TargetSize;
    plan.progressive = params.progressive && fmt == ImFormat::Jpeg;
    if (fmt == ImFormat::Png) {
        plan.quality = 100;
        plan.pngQuantize = params.pngQuantize;
        plan.pngColors = detail::clampInt(params.pngColors, 2, 256);
        plan.targetSize = false;   // PNG 没有码率旋钮，目标体积档对它无意义
        plan.pngOptimize = params.pngOptimize;
        plan.pngOptimizeLevel = detail::clampInt(params.pngOptimizeLevel, 1, 7);
    } else if (fmt == ImFormat::Webp && !plan.targetSize && plan.quality >= 100) {
        plan.webpLossless = true;   // WebP 质量拉满 = 真无损
    }
    // JPEG 无损优化只对 JPEG 输出有意义（WebP/BMP/TIFF 没有 Huffman 表可排）
    plan.jpegOptimize = params.jpegOptimize && fmt == ImFormat::Jpeg;
    if (params.keepOriginalQuality) {
        plan.quality = 100;        // 不加新的有损损失，压不压体积让位给「保品质」
        plan.targetSize = false;
        plan.pngQuantize = false;
    }
    return plan;
}

int qualityForTarget(const QImage &img, ImFormat fmt, int maxKb, bool progressive)
{
    if (img.isNull() || maxKb <= 0 || fmt == ImFormat::Png)
        return kDefaultQuality;
    const qint64 target = qint64(maxKb) * 1024;
    if (encodedSize(img, fmt, 100, progressive) <= target)
        return 100;
    if (encodedSize(img, fmt, 1, progressive) > target)
        return 1;   // 上限太小装不进：尽力而为
    int lo = 1, hi = 100;   // 不变量：lo 装得进、hi 装不进
    while (lo + 1 < hi) {
        const int mid = (lo + hi) / 2;
        if (encodedSize(img, fmt, mid, progressive) <= target)
            lo = mid;
        else
            hi = mid;
    }
    return lo;
}

} // namespace algo
