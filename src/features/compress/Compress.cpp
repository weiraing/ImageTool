#include <QCoreApplication>

#include "features/compress/Compress.h"
#include "core/io/ImageIO.h"

#include <QBuffer>
#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QVector>

#include <algorithm>
#include <unordered_map>

namespace {

using algo::OutFormat;

struct ColorCount {
    QRgb rgb;
    quint32 count;
};

int channelOf(QRgb c, int axis)
{
    switch (axis) {
    case 0: return qRed(c);
    case 1: return qGreen(c);
    case 2: return qBlue(c);
    default: return qAlpha(c);
    }
}

struct Box {
    QVector<ColorCount> items;
    int axis = 0;
    int range = 0;
};

int longestAxis(const QVector<ColorCount> &items, int *rangeOut)
{
    int bestAxis = 0;
    int bestRange = -1;
    for (int axis = 0; axis < 4; ++axis) {
        int lo = 255, hi = 0;
        for (const ColorCount &cc : items) {
            const int v = channelOf(cc.rgb, axis);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
        if (hi - lo > bestRange) {
            bestRange = hi - lo;
            bestAxis = axis;
        }
    }
    if (rangeOut)
        *rangeOut = bestRange;
    return bestAxis;
}

QVector<QRgb> medianCut(const QVector<ColorCount> &colors, int maxColors)
{
    QVector<Box> boxes;
    boxes.push_back({colors, 0, 0});
    boxes[0].axis = longestAxis(colors, &boxes[0].range);

    while (boxes.size() < maxColors) {
        int pick = -1;
        for (int i = 0; i < boxes.size(); ++i) {
            if (boxes[i].items.size() < 2 || boxes[i].range == 0)
                continue;
            if (pick < 0 || boxes[i].range > boxes[pick].range)
                pick = i;
        }
        if (pick < 0)
            break;

        Box src = boxes[pick];
        std::sort(src.items.begin(), src.items.end(),
                  [axis = src.axis](const ColorCount &a, const ColorCount &b) {
                      return channelOf(a.rgb, axis) < channelOf(b.rgb, axis);
                  });
        quint64 total = 0;
        for (const ColorCount &cc : src.items)
            total += cc.count;
        quint64 acc = 0, half = qMax<quint64>(total / 2, 1);
        int cut = 1;
        for (int i = 0; i < src.items.size(); ++i) {
            acc += src.items[i].count;
            if (acc >= half) {
                cut = qBound(1, i + 1, int(src.items.size()) - 1);
                break;
            }
        }
        Box lo{src.items.mid(0, cut), 0, 0};
        Box hi{src.items.mid(cut), 0, 0};
        lo.axis = longestAxis(lo.items, &lo.range);
        hi.axis = longestAxis(hi.items, &hi.range);

        boxes.remove(pick);
        boxes.append(lo);
        boxes.append(hi);
    }

    QVector<QRgb> palette;
    palette.reserve(boxes.size());
    for (const Box &box : boxes) {
        quint64 r = 0, g = 0, b = 0, a = 0, w = 0;
        for (const ColorCount &cc : box.items) {
            r += quint32(qRed(cc.rgb)) * cc.count;
            g += quint32(qGreen(cc.rgb)) * cc.count;
            b += quint32(qBlue(cc.rgb)) * cc.count;
            a += quint32(qAlpha(cc.rgb)) * cc.count;
            w += cc.count;
        }
        if (w == 0)
            continue;
        palette.append(qRgba(int(r / w), int(g / w), int(b / w), int(a / w)));
    }
    return palette;
}

QVector<ColorCount> sampleColors(const QImage &img)
{
    const int pixels = img.width() * img.height();
    int stride = 1;
    while (quint64(pixels) / quint64(stride * stride) > 200000)
        stride *= 2;

    std::unordered_map<QRgb, quint32> counts;
    for (int y = 0; y < img.height(); y += stride) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); x += stride)
            ++counts[line[x]];
    }
    QVector<ColorCount> colors;
    colors.reserve(int(counts.size()));
    for (const auto &kv : counts)
        colors.push_back({kv.first, kv.second});
    return colors;
}

QImage flattenOnWhite(const QImage &img)
{
    QImage out(img.size(), QImage::Format_RGB32);
    out.fill(Qt::white);
    QPainter painter(&out);
    painter.drawImage(0, 0, img);
    painter.end();
    return out;
}

const char *qtFormatName(OutFormat fmt)
{
    switch (fmt) {
    case OutFormat::Jpeg: return "JPG";
    case OutFormat::Webp: return "WEBP";
    default: return "PNG";
    }
}

// 把「已 prepare 好」的图真正编码成字节流（内存中，不落盘）。
// 「预计大小」与「压缩预览」共用，避免两处各写一遍格式分支。
QByteArray encodeToBytes(const QImage &prepared, OutFormat target, const algo::CompressParams &params)
{
    if (prepared.isNull())
        return {};
    if (target == OutFormat::Webp)
        return algo::encodeWebp(prepared, params.quality, params.webpLossless);

    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!prepared.save(&buffer, qtFormatName(target), params.quality))
        return {};
    return bytes;
}

}

namespace algo {

OutFormat formatOfSuffix(const QString &suffix)
{
    if (suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg"))
        return OutFormat::Jpeg;
    if (suffix == QLatin1String("webp"))
        return OutFormat::Webp;
    return OutFormat::Png;
}

// 覆盖原图片 = 写回同一个路径、扩展名不变，编码器实际只会产这三种字节流；
// 「.bmp 里装 PNG 数据」的内容与扩展名不符的坏文件 —— 这类源必须拒改。
bool suffixOverwriteSafe(const QString &suffix)
{
    return suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")
        || suffix == QLatin1String("png") || suffix == QLatin1String("webp");
}

QString formatSuffix(OutFormat fmt, const QString &sourcePath)
{
    OutFormat resolved = fmt;
    if (resolved == OutFormat::Keep)
        resolved = formatOfSuffix(QFileInfo(sourcePath).suffix().toLower());
    switch (resolved) {
    case OutFormat::Jpeg: return QStringLiteral("jpg");
    case OutFormat::Webp: return QStringLiteral("webp");
    default: return QStringLiteral("png");
    }
}

// 按 params.sizeMode 把图像调整到目标尺寸。返回原图 = 不需要调整（或调整失败）。
// ⚠️ 必须排在格式预处理之前：量化要基于最终尺寸的颜色分布，先量化再缩放会把色带插值糊掉。
static QImage resizeForOutput(const QImage &img, const CompressParams &params)
{
    QSize target;
    switch (params.sizeMode) {
    case SizeMode::Percent: {
        const int pct = qBound(20, params.scalePercent, 200);
        if (pct == 100)
            return img;
        target = QSize(qMax(1, qRound(img.width() * pct / 100.0)),
                       qMax(1, qRound(img.height() * pct / 100.0)));
        break;
    }
    case SizeMode::Width: {
        if (params.outWidth <= 0 || params.outWidth == img.width())
            return img;
        target = QSize(params.outWidth,
                       qMax(1, qRound(double(img.height()) * params.outWidth / img.width())));
        break;
    }
    case SizeMode::Height: {
        if (params.outHeight <= 0 || params.outHeight == img.height())
            return img;
        target = QSize(qMax(1, qRound(double(img.width()) * params.outHeight / img.height())),
                       params.outHeight);
        break;
    }
    case SizeMode::None:
        return img;
    }
    // 宽高已按同一比例算好，交给重采样器按 IgnoreAspectRatio 落到精确目标尺寸；
    const QImage scaled = resampleImage(img, target, params.scaleAlgo);
    return scaled.isNull() ? img : scaled;   // 缩放失败就退回原图，别把整张丢掉
}

QImage prepareForFormat(const QImage &img, OutFormat fmt, const CompressParams &params)
{
    if (img.isNull())
        return img;

    QImage src = resizeForOutput(img, params);

    OutFormat resolved = fmt;
    if (resolved == OutFormat::Keep)
        resolved = OutFormat::Png;
    if (resolved == OutFormat::Jpeg)
        return src.hasAlphaChannel() ? flattenOnWhite(src)
                                     : src.convertToFormat(QImage::Format_RGB32);

    if (resolved == OutFormat::Png && params.pngQuantize && src.format() != QImage::Format_Indexed8) {
        const QImage argb = src.convertToFormat(QImage::Format_ARGB32);
        const QVector<QRgb> palette = medianCut(sampleColors(argb), params.pngColors);
        if (palette.size() >= 2) {
            const QImage indexed = argb.convertToFormat(
                QImage::Format_Indexed8, palette, Qt::ThresholdDither);
            if (!indexed.isNull())
                return indexed;
        }
    }
    return src;
}

QString outputPathFor(const QString &srcPath, const QString &outDir, const CompressParams &params)
{
    if (params.outputMode == OutputMode::Overwrite)
        return srcPath;
    const QString dir = params.outputMode == OutputMode::RenameInPlace
                            ? QFileInfo(srcPath).absolutePath()
                            : outDir;
    return dir + QLatin1Char('/') + QFileInfo(srcPath).completeBaseName() + params.suffix
           + QLatin1Char('.') + formatSuffix(params.format, srcPath);
}

qint64 estimateSize(const QImage &img, OutFormat fmt, const QString &suffix,
                    const CompressParams &params)
{
    if (img.isNull())
        return -1;
    // 覆盖档与 compressFile 同口径：目标格式强制按源后缀解析；不安全格式拿不出结果
    const bool overwrite = overwritesSource(params.outputMode);
    if (overwrite && !suffixOverwriteSafe(suffix))
        return -1;
    const OutFormat target = (overwrite || fmt == OutFormat::Keep) ? formatOfSuffix(suffix) : fmt;
    const QByteArray bytes = encodeToBytes(prepareForFormat(img, target, params), target, params);
    return bytes.isEmpty() ? -1 : qint64(bytes.size());
}

QImage compressForPreview(const QImage &img, OutFormat fmt, const QString &sourceSuffix,
                          const CompressParams &params)
{
    if (img.isNull())
        return {};
    // 同 estimateSize：覆盖档预览必须与实际写盘的字节流一致
    const bool overwrite = overwritesSource(params.outputMode);
    if (overwrite && !suffixOverwriteSafe(sourceSuffix))
        return {};
    const OutFormat target = (overwrite || fmt == OutFormat::Keep) ? formatOfSuffix(sourceSuffix) : fmt;
    const QByteArray bytes = encodeToBytes(prepareForFormat(img, target, params), target, params);
    if (bytes.isEmpty())
        return {};
    QImage decoded;
    if (!decoded.loadFromData(bytes))
        return {};
    return decoded;
}

CompressResult compressFile(const QString &srcPath, const QString &outDir,
                            const CompressParams &params)
{
    CompressResult res;
    res.srcPath = srcPath;
    res.before = QFileInfo(srcPath).size();

    const QImage img = loadImage(srcPath);
    if (img.isNull()) {
        res.error = QCoreApplication::translate("Compress", "无法读取图片");
        return res;
    }
    const QString srcSuffix = QFileInfo(srcPath).suffix().toLower();
    // 覆盖原图片时**强制保持原格式**：写回同一个路径，扩展名不能变，
    // 会被兜底编码成 PNG 写回原路径，这类源文件直接报错跳过。
    if (overwritesSource(params.outputMode) && !suffixOverwriteSafe(srcSuffix)) {
        res.error = QCoreApplication::translate("Compress", "覆盖原图片不支持 %1 格式").arg(srcSuffix);
        return res;
    }
    const OutFormat target = (overwritesSource(params.outputMode) || params.format == OutFormat::Keep)
        ? formatOfSuffix(srcSuffix)
        : params.format;

    const QImage prepared = prepareForFormat(img, target, params);
    const QByteArray bytes = encodeToBytes(prepared, target, params);
    if (bytes.isEmpty()) {
        res.error = QCoreApplication::translate("Compress", "编码失败");
        return res;
    }
    res.outWidth = prepared.width();
    res.outHeight = prepared.height();

    res.outPath = outputPathFor(srcPath, outDir, params);
    QDir().mkpath(QFileInfo(res.outPath).absolutePath());
    QSaveFile file(res.outPath);
    if (!file.open(QIODevice::WriteOnly)) {
        res.error = QCoreApplication::translate("Compress", "无法写入输出文件");
        res.outPath.clear();
        return res;
    }
    file.write(bytes);
    if (!file.commit()) {
        res.error = QCoreApplication::translate("Compress", "无法写入输出文件");
        res.outPath.clear();
        return res;
    }
    res.after = bytes.size();
    res.ok = true;
    return res;
}

QVector<QRgb> medianCutPalette(const QImage &img, int maxColors)
{
    const QImage argb = img.convertToFormat(QImage::Format_ARGB32);
    return medianCut(sampleColors(argb), maxColors);
}

}
