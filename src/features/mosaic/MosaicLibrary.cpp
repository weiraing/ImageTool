#include "features/mosaic/Mosaic.h"
#include "features/mosaic/MosaicInternal.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFuture>
#include <QHash>
#include <QMap>
#include <QPainter>
#include <QPair>
#include <QRandomGenerator>
#include <QRegion>
#include <QSemaphore>
#include <QSet>
#include <QSharedPointer>
#include <QThread>
#include <QTransform>
#include <QtConcurrent>
#include <QThreadPool>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <limits>

namespace algo {

void MosaicLibrary::clear()
{
    tiles_.clear();
    skipped_.clear();
    folder_.clear();
    tileSize_ = QSize();
}

void MosaicLibrary::filterByPaths(const QStringList &paths)
{
    if (paths.isEmpty() || tiles_.isEmpty())
        return;

    QSet<QString> keep;
    keep.reserve(paths.size());
    for (const QString &p : paths) {
        const QString abs = QFileInfo(p).absoluteFilePath();
        keep.insert(abs);
        keep.insert(QDir::toNativeSeparators(abs));
    }

    QVector<MosaicTileSource> filtered;
    filtered.reserve(tiles_.size());
    for (const MosaicTileSource &t : tiles_) {
        if (keep.contains(t.path) || keep.contains(QDir::toNativeSeparators(t.path)))
            filtered << t;
    }
    // 一个都没匹配上（比如列表是别的目录生成的）→ 保持原样，别把库清空
    if (!filtered.isEmpty())
        tiles_ = filtered;
}

bool MosaicLibrary::loadFromFolder(const QString &dir, const QSize &tileSize, int maxTiles,
                                   const std::function<bool(int, int)> &progress,
                                   const std::function<bool()> &cancel,
                                   TileDirMode mode, const QStringList &excludeDirs,
                                   QThreadPool *pool)
{
    clear();
    if (dir.isEmpty() || tileSize.isEmpty())
        return false;

    QDir root(dir);
    if (!root.exists())
        return false;

    folder_ = root.absolutePath();
    tileSize_ = tileSize;

    // 扫描（后缀过滤 / 排除目录 / 按路径排序）与批量压缩、文件列表共用 core/io/FileScan。
    // 只有「排除指定」档才应用 excludeDirs —— 另两档下原版不看这个列表。
    QVector<ImageScanEntry> files = algo::scanImages(
        dir, mode != TileDirMode::OnlyRoot,
        mode == TileDirMode::Exclude ? excludeDirs : QStringList {});

    if (files.size() > maxTiles)
        files = files.mid(0, maxTiles);

    // 并行解码 + 预处理（上千张图串行纯粹在等磁盘和 libjpeg；每个任务只碰自己的图，线程安全）。
    //    十几条线程峰值就是几 GB。
    const int decoders = qBound(2, QThread::idealThreadCount() / 3, 6);
    auto gate = QSharedPointer<QSemaphore>::create(decoders);
    auto loader = [&tileSize, gate](const ImageScanEntry &e) {
        QSemaphoreReleaser slot(gate.data());
        MosaicTileSource t;
        t.path = e.path;
        t.groupKey = tileGroupKey(e.path);
        t.scanSeq = e.scanSeq;
        t.mtimeMs = e.mtimeMs;
        // 直接让解码器缩到镶元尺寸附近（长边贴合镶元框、保持比例、不裁剪），别先解全图再缩；
        const QImage fit = loadImageScaled(e.path, tileSize);
        if (fit.isNull() || fit.width() < 4 || fit.height() < 4)
            return t;

        t.image = fit.convertToFormat(QImage::Format_RGB32);

        // 先缩到 8×8 再取各变形特征（旋转/镜像 = 纯置换），与绘制用同一 QTransform，朝向严格一致。
        const QImage f8 = t.image.scaled(kFeature, kFeature, Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation)
                              .convertToFormat(QImage::Format_RGB32);
        t.feature = featureFromScaled(f8);
        avgOf(t.feature, t.avg);
        t.variantFeature.resize(8);
        for (int v = 0; v < 8; ++v)
            t.variantFeature[v] = featureFromScaled(
                f8.transformed(mosaicVariantTransform(v), Qt::FastTransformation));
        return t;
    };

    QFuture<MosaicTileSource> fut = QtConcurrent::mapped(
        pool ? pool : QThreadPool::globalInstance(), files, loader);
    while (!fut.isFinished()) {
        QThread::msleep(100);
        if ((progress && !progress(fut.progressValue(), files.size()))
            || (cancel && cancel())) {
            fut.cancel();
            break;
        }
    }
    fut.waitForFinished();

    const QList<MosaicTileSource> loaded = fut.results();
    for (const MosaicTileSource &t : loaded) {
        if (t.image.isNull())
            skipped_ << t.path;
        else
            tiles_ << t;
    }
    if (loaded.size() < files.size()) {
        for (int i = loaded.size(); i < files.size(); ++i)
            skipped_ << files[i].path;
    }

    return !tiles_.empty();
}

} // namespace algo
