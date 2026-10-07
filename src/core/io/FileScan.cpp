#include "core/io/FileScan.h"

#include "core/io/ImageIO.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

#include <algorithm>

namespace algo {

namespace {

// 排除目录统一成「正斜杠 + 绝对路径 + 结尾斜杠」：QDirIterator 给出的路径一律是
// 正斜杠绝对路径，比前缀即可，不用管 Windows 下 \ 与 / 混用。
QStringList normalizeExcludes(const QStringList &dirs)
{
    QStringList out;
    for (const QString &d : dirs) {
        const QString a = QDir::fromNativeSeparators(QDir(d).absolutePath());
        if (a.isEmpty())
            continue;
        out << (a.endsWith(QLatin1Char('/')) ? a : a + QLatin1Char('/'));
    }
    return out;
}

bool excludedBy(const QString &path, const QStringList &excludes)
{
    for (const QString &e : excludes)
        if (path.startsWith(e, Qt::CaseInsensitive))
            return true;
    return false;
}

} // namespace

QVector<ImageScanEntry> scanImages(const QString &dir, bool recursive,
                                   const QStringList &excludeDirs)
{
    QVector<ImageScanEntry> out;
    const QDir root(dir);
    if (dir.isEmpty() || !root.exists())
        return out;

    const QStringList excludes = normalizeExcludes(excludeDirs);
    const QDirIterator::IteratorFlags flags =
        recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags;

    QDirIterator it(root.absolutePath(), QDir::Files, flags);
    while (it.hasNext()) {
        const QString path = it.next();
        if (!isImageFile(path))
            continue;
        if (!excludes.isEmpty() && excludedBy(QDir::fromNativeSeparators(path), excludes))
            continue;
        const QFileInfo info(path);
        out << ImageScanEntry{info.absoluteFilePath(),
                              qint64(info.lastModified().toMSecsSinceEpoch()),
                              int(out.size())};
    }

    std::sort(out.begin(), out.end(), [](const ImageScanEntry &a, const ImageScanEntry &b) {
        return QString::compare(a.path, b.path, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QStringList findImages(const QString &dir, bool recursive, const QStringList &excludeDirs)
{
    QStringList out;
    for (const ImageScanEntry &e : scanImages(dir, recursive, excludeDirs))
        out << e.path;
    return out;
}

QStringList expandImagePaths(const QStringList &paths)
{
    QStringList out;
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (info.isDir())
            out << findImages(info.absoluteFilePath(), true);
        else if (info.isFile() && isImageFile(path))
            out << info.absoluteFilePath();
    }
    return out;
}

QStringList dropLocalPaths(const QList<QUrl> &urls)
{
    QStringList paths;
    for (const QUrl &url : urls) {
        const QString local = url.toLocalFile();
        if (!local.isEmpty())
            paths << local;
    }
    return paths;
}

QStringList expandDropUrls(const QList<QUrl> &urls)
{
    return expandImagePaths(dropLocalPaths(urls));
}

QStringList filterOutSuffixedProducts(const QStringList &paths, const QStringList &suffixes)
{
    // 「输出落在源目录、文件名只比源文件多一个后缀」的产物（a.jpg → a_min.jpg），
    // 不拦的话每跑一次就多一层（a_min.jpg → a_min_min.jpg）。
    // 判据：去掉扩展名后**已经以某个后缀结尾**的，就是上一轮的产物，跳过。
    QStringList kept;
    kept.reserve(paths.size());
    for (const QString &p : paths) {
        const QString name = QFileInfo(p).completeBaseName();
        bool isProduct = false;
        for (const QString &s : suffixes) {
            if (!s.isEmpty() && name.endsWith(s)) {
                isProduct = true;
                break;
            }
        }
        if (!isProduct)
            kept.append(p);
    }
    return kept;
}

} // namespace algo
