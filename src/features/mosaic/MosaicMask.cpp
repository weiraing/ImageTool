
#include "features/mosaic/MosaicMask.h"

#include "features/mosaic/Mosaic.h"

#include <QFileInfo>
#include <QtGlobal>

namespace algo {

MosaicMaskStats mosaicMaskStats(const QImage &mask, const QSize &out)
{
    MosaicMaskStats stats;
    if (mask.isNull() || out.isEmpty())
        return stats;

    const QVector<MaskRegion> regs = analyzeMask(mask, out, 24);
    stats.regions = regs.size();
    for (const MaskRegion &r : regs) {
        stats.maxRegion.setWidth(qMax(stats.maxRegion.width(), r.bounds.width()));
        stats.maxRegion.setHeight(qMax(stats.maxRegion.height(), r.bounds.height()));
    }
    return stats;
}

bool mosaicMaskNeedsAnalyze(const QSize &analyzedFor, const QSize &out)
{
    return analyzedFor != out;
}

bool mosaicMaskNeedsReload(const QString &loadedPath, const QString &maskPath)
{
    return loadedPath != maskPath;
}

MosaicMaskButtonView mosaicMaskButtonView(const QString &maskPath, bool hasImage,
                                          const QSize &maskSize, int regions,
                                          const QString &idleTip)
{
    MosaicMaskButtonView view;
    if (maskPath.isEmpty() || !hasImage) {
        view.text = QCoreApplication::translate("MosaicPage", "选择蒙板图…");
        view.tooltip = idleTip;
        return view;
    }
    view.text = QCoreApplication::translate("MosaicPage", "蒙板：%1")
                    .arg(QFileInfo(maskPath).fileName());
    view.tooltip = QCoreApplication::translate("MosaicPage", "%1\n%2 × %3 像素，%4 块色块")
                       .arg(maskPath)
                       .arg(maskSize.width())
                       .arg(maskSize.height())
                       .arg(regions);
    return view;
}

} // namespace algo
