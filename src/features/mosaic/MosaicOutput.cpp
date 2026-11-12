#include "features/mosaic/MosaicOutput.h"

#include <cmath>

namespace algo {

QString mosaicOutputPath(const QString &dir, const QString &stem, const QString &suffix,
                         const QString &ext, bool newFileMode,
                         const std::function<bool(const QString &)> &exists)
{
    QString path = dir + QLatin1Char('/') + stem + suffix
                   + QLatin1Char('.') + ext;

    if (newFileMode && exists(path)) {
        for (int n = 2; n < 1000; ++n) {
            const QString cand = dir + QLatin1Char('/')
                                 + QStringLiteral("%1%2_%3.%4")
                                       .arg(stem, suffix)
                                       .arg(n)
                                       .arg(ext);
            if (!exists(cand)) {
                path = cand;
                break;
            }
        }
    }
    return path;
}

bool mosaicSplitGrid(const QSize &result, SplitUnit unit, int wv, int hv,
                     const QSize &tilePx, int *cols, int *rows)
{
    const int W = qMax(1, result.width());
    const int H = qMax(1, result.height());

    int n = 0;
    int m = 0;

    if (unit == SplitUnit::ColumnsRows) {
        n = wv;
        m = hv;
    } else {
        int pw = 0;
        int ph = 0;
        if (unit == SplitUnit::Pixel) {
            pw = wv;
            ph = hv;
        } else {
            const QSize t = tilePx;
            pw = wv * qMax(1, t.width());
            ph = hv * qMax(1, t.height());
        }
        if (pw > 0 || ph > 0) {
            // 只填了一个时，另一个按成品宽高比推算（原版手册同此口径）。
            if (pw <= 0)
                pw = qMax(1, int(std::lround(double(ph) * W / double(H))));
            if (ph <= 0)
                ph = qMax(1, int(std::lround(double(pw) * H / double(W))));
            n = qMax(1, int(std::ceil(double(W) / double(pw))));
            m = qMax(1, int(std::ceil(double(H) / double(ph))));
        }
    }

    if (n <= 0 || m <= 0)
        return false;
    *cols = qBound(1, n, 200);
    *rows = qBound(1, m, 200);
    return true;
}

QString mosaicSplitPieceName(const QString &dir, const QString &base, int row1, int col1,
                             const QString &ext)
{
    return QStringLiteral("%1/%2_%3x%4.%5")
        .arg(dir, base)
        .arg(row1, 2, 10, QChar('0'))
        .arg(col1, 2, 10, QChar('0'))
        .arg(ext);
}

QString mosaicMaskFileName(const QString &dir, const QString &base)
{
    return dir + QLatin1Char('/') + base + QStringLiteral("_蒙板.png");
}

QString mosaicTilesSubdirName()
{
    return QStringLiteral("镶元");
}

QString mosaicTileListName()
{
    return QStringLiteral("镶元列表.txt");
}

} // namespace algo
