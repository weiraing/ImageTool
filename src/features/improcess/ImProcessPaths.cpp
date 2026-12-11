#include "features/improcess/ImProcess.h"

#include "core/io/ImageIO.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QStandardPaths>

#include <QtCore/private/qzipwriter_p.h>

namespace algo {

namespace {

const QString kSameDirText = QStringLiteral("<与原始文件同目录>");
const QString kLegacySameDirText = QStringLiteral("原图目录");
const QString kDesktopText = QStringLiteral("桌面");

bool isDirText(const QString &text, const QFileInfo &fi)
{
    if (text.endsWith(QLatin1Char('/')) || text.endsWith(QLatin1Char('\\')) || fi.isDir())
        return true;
    if (text.contains(QLatin1Char('%')))
        return false;
    static const QStringList kImageExts{QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                        QStringLiteral("png"), QStringLiteral("webp"),
                                        QStringLiteral("bmp"), QStringLiteral("tif"),
                                        QStringLiteral("tiff"), QStringLiteral("gif"),
                                        QStringLiteral("heic"), QStringLiteral("heif")};
    return !kImageExts.contains(fi.suffix().toLower());
}

QString defaultMask(const QString &srcPath, const ImProcessParams &params, int seq,
                    int total)
{
    const QFileInfo src(srcPath);
    QString mask = params.nameMask.trimmed();
    if (mask.isEmpty()) {
        // 老 ini 里改过 suffix 的沿用旧口径，没改过的走原版出厂掩码
        if (!params.suffix.isEmpty() && params.suffix != QStringLiteral("_out"))
            mask = QStringLiteral("%F") + params.suffix;
        else
            mask = maskDefaultFor(params.action);
    }
    QSize dims;
    if (mask.contains(QStringLiteral("%W")) || mask.contains(QStringLiteral("%H"))
        || mask.contains(QStringLiteral("%w")) || mask.contains(QStringLiteral("%h")))
        dims = planResize(params, imageSize(srcPath));
    QString name = expandMask(mask, src, dims, seq, total);
    if (name.isEmpty())
        name = src.completeBaseName();
    if (!name.contains(QLatin1Char('.'))) {
        if (params.action == ImAction::Rename)
            name += QLatin1Char('.') + src.suffix();
        else {
            const ImFormat fmt = params.format == ImFormat::Original
                                     ? formatOfSuffix(src.suffix())
                                     : params.format;
            name += QLatin1Char('.') + formatSuffix(formatWritable(fmt) ? fmt : ImFormat::Jpeg);
        }
    }
    return name;
}

} // namespace

// ---------------------------------------------------------------- 路径

QString outputPathFor(const QString &srcPath, const ImProcessParams &params, int seq,
                      int total)
{
    if (params.action == ImAction::Overwrite)
        return srcPath;
    const QFileInfo src(srcPath);
    const QString dest = params.destination.trimmed();
    QString dir;
    QString mask;
    if (dest.isEmpty()) {
        dir = params.outDir.isEmpty() ? src.absolutePath() : params.outDir;
        mask = defaultMask(srcPath, params, seq, total);
    } else if (dest == kSameDirText || dest == kLegacySameDirText
               || dest == QStringLiteral("<Same Folder as Original>")) {
        dir = src.absolutePath();
        mask = defaultMask(srcPath, params, seq, total);
    } else if (dest == kDesktopText || dest == QStringLiteral("<桌面>")
               || dest == QStringLiteral("<Desktop>")) {
        dir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        mask = defaultMask(srcPath, params, seq, total);
    } else {
        QString text = QDir::fromNativeSeparators(dest);
        if (text.startsWith(QLatin1String("./")))
            text = src.absolutePath() + text.mid(1);
        const QFileInfo fi(text);
        if (isDirText(text, fi)) {
            dir = text;
            mask = defaultMask(srcPath, params, seq, total);
        } else {
            dir = fi.absolutePath();
            mask = fi.fileName();
            if (mask.contains(QLatin1Char('%'))) {
                QSize dims;
                if (mask.contains(QStringLiteral("%W")) || mask.contains(QStringLiteral("%H")))
                    dims = planResize(params, imageSize(srcPath));
                mask = expandMask(mask, src, dims, seq, total);
            }
            if (!mask.contains(QLatin1Char('.')))
                mask += QLatin1Char('.') + src.suffix();
        }
    }
    return QDir::cleanPath(dir) + QLatin1Char('/') + mask;
}

QString archivePathFor(const QString &firstSrc, const ImProcessParams &params)
{
    const QFileInfo src(firstSrc);
    const bool zip = params.action == ImAction::Zip;
    const QString ext = zip ? QStringLiteral("zip") : QStringLiteral("pdf");
    const QString defName = zip ? QStringLiteral("已调整大小的图片.zip")
                                : QStringLiteral("输出.pdf");
    const QString dest = params.destination.trimmed();
    if (dest.isEmpty())
        return QDir::cleanPath(params.outDir.isEmpty() ? src.absolutePath() : params.outDir)
               + QLatin1Char('/') + defName;
    if (dest == kSameDirText || dest == kLegacySameDirText
        || dest == QStringLiteral("<Same Folder as Original>"))
        return QDir::cleanPath(src.absolutePath()) + QLatin1Char('/') + defName;
    if (dest == kDesktopText || dest == QStringLiteral("<桌面>")
        || dest == QStringLiteral("<Desktop>"))
        return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation))
               + QLatin1Char('/') + defName;

    QString text = QDir::fromNativeSeparators(dest);
    if (text.startsWith(QLatin1String("./")))
        text = src.absolutePath() + text.mid(1);
    const QFileInfo fi(text);
    if (fi.suffix().compare(ext, Qt::CaseInsensitive) == 0)
        return QDir::cleanPath(text);
    if (!fi.suffix().isEmpty())
        return QDir::cleanPath(fi.absolutePath()) + QLatin1Char('/') + fi.completeBaseName()
               + QLatin1Char('.') + ext;
    return QDir::cleanPath(text) + QLatin1Char('/') + defName;
}

QString writeZipArchive(const QString &zipPath,
                        const QVector<QPair<QString, QString>> &entries)
{
    if (entries.isEmpty())
        return QStringLiteral("没有可打包的图片");
    QZipWriter zip(zipPath);
    if (!zip.isWritable())
        return QStringLiteral("无法创建 ZIP");
    zip.setCompressionPolicy(QZipWriter::AlwaysCompress);
    for (const auto &entry : entries) {
        QFile file(entry.second);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        zip.addFile(entry.first, file.readAll());
    }
    zip.close();
    if (zip.status() != QZipWriter::NoError)
        return QStringLiteral("ZIP 写入失败");
    return QString();
}

QString writePdfDocument(const QString &pdfPath, const QStringList &images)
{
    if (images.isEmpty())
        return QStringLiteral("没有可合并的图片");
    QPdfWriter pdf(pdfPath);
    pdf.setPageSize(QPageSize(QPageSize::A4));
    pdf.setPageMargins(QMarginsF(0, 0, 0, 0));
    pdf.setResolution(150);
    QPainter painter;
    if (!painter.begin(&pdf))
        return QStringLiteral("无法创建 PDF");
    bool wrote = false;
    for (const QString &path : images) {
        const QImage img(path);
        if (img.isNull())
            continue;
        if (wrote)
            pdf.newPage();
        const QRectF page = painter.viewport();
        const QSizeF scaled = QSizeF(img.size()).scaled(page.size(), Qt::KeepAspectRatio);
        const QRectF target(page.center().x() - scaled.width() / 2.0,
                            page.center().y() - scaled.height() / 2.0,
                            scaled.width(), scaled.height());
        painter.drawImage(target, img);
        wrote = true;
    }
    painter.end();
    if (!wrote) {
        QFile::remove(pdfPath);
        return QStringLiteral("没有可合并的图片");
    }
    return QString();
}

QString resolveConflict(const QString &path, ImConflict conflict)
{
    if (path.isEmpty())
        return path;
    if (conflict == ImConflict::Overwrite)
        return path;
    if (!QFileInfo::exists(path))
        return path;
    if (conflict == ImConflict::Skip)
        return QString();
    const QFileInfo fi(path);
    for (int n = 1; n < 1000; ++n) {
        const QString cand = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName()
                             + QStringLiteral("_%1.").arg(n) + fi.suffix();
        if (!QFileInfo::exists(cand))
            return cand;
    }
    return path;
}

} // namespace algo
