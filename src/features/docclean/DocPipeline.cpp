#include "features/docclean/DocPipeline.h"

#include "core/image/Filters.h"

namespace algo {

QImage runDocPipeline(const QImage &src, const DocParams &p)
{
    QImage img = src;

    if (p.contrast != 0)
        img = adjustContrast(img, p.contrast);
    if (p.autoQuantize)
        img = autoQuantize(img);
    if (std::abs(p.gamma - 1.0) > 1e-3)
        img = adjustGamma(img, p.gamma);
    if (p.sharpenOn)
        img = sharpen(img, 1.0);
    if (p.grayEnhanceStrength > 0)
        img = grayEnhance(img, p.grayEnhanceStrength);
    if (p.reduceNoiseStrength > 0)
        img = reduceNoise(img, p.reduceNoiseStrength);

    if (p.bleachOn)
        img = bleach(img, p.bleachMode, p.bleachAlgo, p.strength, p.depth, p.colorThreshold);

    if (p.despeckleOn)
        img = despeckle(img, p.despeckleRadius);
    if (p.transparentOn)
        img = makeTransparent(img, p.transparentThreshold);

    if (p.paper != PaperSize::Original)
        img = normalizeToPaper(img, p.paper, p.landscape, p.dpi);

    return img;
}

}
