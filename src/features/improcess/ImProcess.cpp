#include "features/improcess/ImProcess.h"

#include "core/image/Resample.h"
#include "core/io/ImageIO.h"
#include "core/io/ImageOptimize.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>

#include <cmath>

namespace algo {

namespace {

ScaleAlgo scaleAlgoOf(ImFilter filter)
{
    switch (filter) {
    case ImFilter::Cubic: return ScaleAlgo::Bicubic;
    case ImFilter::Linear: return ScaleAlgo::Linear;
    case ImFilter::FastLinear: return ScaleAlgo::FastLinear;
    case ImFilter::Nearest: return ScaleAlgo::Nearest;
    default: return ScaleAlgo::Lanczos;
    }
}

// 透明图存 JPEG 会把透明区压成黑块：先垫白底再交编码器。
QImage flattenOnWhite(const QImage &img)
{
    if (!img.hasAlphaChannel())
        return img;
    QImage out(img.size(), QImage::Format_RGB32);
    out.fill(Qt::white);
    QPainter p(&out);
    p.drawImage(0, 0, img);
    p.end();
    return out;
}

QImage centerOnCanvas(const QImage &scaled, const QSize &canvas)
{
    QImage out(canvas, QImage::Format_ARGB32);
    out.fill(scaled.hasAlphaChannel() ? Qt::transparent : QColor(Qt::white));
    QPainter p(&out);
    p.drawImage((canvas.width() - scaled.width()) / 2, (canvas.height() - scaled.height()) / 2,
                scaled);
    p.end();
    return out;
}

QImage cropCentered(const QImage &img, const QSize &target)
{
    const int x = (img.width() - target.width()) / 2;
    const int y = (img.height() - target.height()) / 2;
    return img.copy(QRect(x, y, target.width(), target.height()));
}

} // namespace

// ---------------------------------------------------------------- 格式

ImFormat formatOfSuffix(const QString &suffix)
{
    const QString s = suffix.toLower();
    if (s == QLatin1String("jpg") || s == QLatin1String("jpeg"))
        return ImFormat::Jpeg;
    if (s == QLatin1String("webp"))
        return ImFormat::Webp;
    if (s == QLatin1String("bmp"))
        return ImFormat::Bmp;
    if (s == QLatin1String("tif") || s == QLatin1String("tiff"))
        return ImFormat::Tiff;
    if (s == QLatin1String("png"))
        return ImFormat::Png;
    return ImFormat::Original;
}

QString formatSuffix(ImFormat fmt)
{
    switch (fmt) {
    case ImFormat::Jpeg: return QStringLiteral("jpg");
    case ImFormat::Png: return QStringLiteral("png");
    case ImFormat::Webp: return QStringLiteral("webp");
    case ImFormat::Bmp: return QStringLiteral("bmp");
    case ImFormat::Tiff: return QStringLiteral("tif");
    default: return QStringLiteral("jpg");
    }
}

bool formatWritable(ImFormat fmt)
{
    return fmt == ImFormat::Jpeg || fmt == ImFormat::Png || fmt == ImFormat::Webp
        || fmt == ImFormat::Bmp || fmt == ImFormat::Tiff;
}

// ---------------------------------------------------------------- 尺寸

QSize planResize(const ImProcessParams &params, const QSize &srcSize)
{
    const int sw = qMax(1, srcSize.width());
    const int sh = qMax(1, srcSize.height());

    int tw = 0, th = 0;
    if (params.unit == ImUnit::Percent) {
        const int pct = params.scalePercent;
        if (pct > 0 && pct != 100) {
            tw = qMax(1, qRound(sw * pct / 100.0));
            th = qMax(1, qRound(sh * pct / 100.0));
        }
    } else {
        tw = params.width;
        th = params.height;
        if (tw > 0 && th <= 0)
            th = qMax(1, qRound(sh * double(tw) / double(sw)));
        else if (th > 0 && tw <= 0)
            tw = qMax(1, qRound(sw * double(th) / double(sh)));
    }
    if (tw <= 0 || th <= 0)
        return QSize();

    switch (params.fit) {
    case ImFitMode::Stretch:
    case ImFitMode::Crop:
    case ImFitMode::Center:
        return QSize(tw, th);
    case ImFitMode::Fit:
    default: {
        const double scale = qMin(double(tw) / double(sw), double(th) / double(sh));
        return QSize(qMax(1, qRound(sw * scale)), qMax(1, qRound(sh * scale)));
    }
    }
}

bool policyAllows(const ImProcessParams &params, const QSize &srcSize)
{
    if (params.policy == ImPolicy::Always)
        return true;
    const QSize target = planResize(params, srcSize);
    if (!target.isValid() || target.isEmpty())
        return true;   // 不改尺寸就不受策略约束
    const qint64 srcArea = qint64(srcSize.width()) * srcSize.height();
    const qint64 dstArea = qint64(target.width()) * target.height();
    if (params.policy == ImPolicy::OnlyReduce)
        return dstArea < srcArea;
    return dstArea > srcArea;
}

// ---------------------------------------------------------------- 处理

QString processImage(const ImProcessParams &params, const QString &srcPath,
                     const QString &dstPath, int seq, int total)
{
    const QImage src = loadImage(srcPath);
    if (src.isNull())
        return QStringLiteral("无法读取图片：%1").arg(QDir::toNativeSeparators(srcPath));

    QImage img = applyEffects(src, params, srcPath, seq, total);

    // 目标尺寸按「旋转/翻转之后」的朝向算：竖图转 90° 后宽高互换，用源尺寸会算反。
    const QSize target = planResize(params, img.size());
    if (target.isValid() && target != img.size()) {
        const ScaleAlgo kernel = scaleAlgoOf(params.filter);
        switch (params.fit) {
        case ImFitMode::Stretch:
            img = resampleImage(img, target, kernel);
            break;
        case ImFitMode::Crop: {
            const double scale = qMax(double(target.width()) / double(img.width()),
                                      double(target.height()) / double(img.height()));
            const QSize scaled(qMax(1, qRound(img.width() * scale)),
                               qMax(1, qRound(img.height() * scale)));
            img = resampleImage(img, scaled, kernel);
            img = cropCentered(img, target);
            break;
        }
        case ImFitMode::Center: {
            const double scale = qMin(double(target.width()) / double(img.width()),
                                      double(target.height()) / double(img.height()));
            const QSize scaled(qMax(1, qRound(img.width() * scale)),
                               qMax(1, qRound(img.height() * scale)));
            img = resampleImage(img, scaled, kernel);
            img = centerOnCanvas(img, target);
            break;
        }
        case ImFitMode::Fit:
        default:
            img = resampleImage(img, target, kernel);
            break;
        }
    }

    const ImEncodePlan plan = planEncode(params, QFileInfo(srcPath).suffix());
    int quality = plan.quality;
    if (plan.targetSize)
        quality = qualityForTarget(img, plan.target, params.targetKb, plan.progressive);

    bool ok = false;
    switch (plan.target) {
    case ImFormat::Png:
        ok = saveImage(plan.pngQuantize ? quantizeImage(img, plan.pngColors, true) : img,
                       dstPath, 100);
        break;
    case ImFormat::Webp:
        ok = saveImage(img, dstPath, plan.webpLossless ? -1 : quality, plan.webpLossless);
        break;
    case ImFormat::Jpeg:
        ok = saveImage(flattenOnWhite(img), dstPath, quality, false, plan.progressive);
        break;
    default:   // BMP / TIFF：无质量旋钮
        ok = saveImage(img, dstPath, -1);
        break;
    }
    if (!ok)
        return QStringLiteral("写出失败：%1").arg(QDir::toNativeSeparators(dstPath));

    // 落盘后再过一遍无损优化：压不小（或引擎出错）时它自己不动文件，所以这里不看返回值。
    if (plan.target == ImFormat::Png && plan.pngOptimize)
        optimizePngFile(dstPath, plan.pngOptimizeLevel);
    else if (plan.target == ImFormat::Jpeg && plan.jpegOptimize)
        optimizeJpegFile(dstPath);

    if (params.keepFileDate) {
        const QDateTime stamp = QFileInfo(srcPath).lastModified();
        QFile written(dstPath);
        if (stamp.isValid() && written.open(QIODevice::ReadWrite))
            written.setFileTime(stamp, QFileDevice::FileModificationTime);
    }
    return {};
}

} // namespace algo
