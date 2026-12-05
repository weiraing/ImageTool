#pragma once

#include <QImage>
#include <QRect>
#include <QVector>

namespace seam {

enum class TextDirection { Horizontal, Vertical };

struct TextDetectOptions {
    double gaussianSigma = 1.5;
    double cannyLow = 50.0;
    double cannyHigh = 120.0;
};

QVector<QRect> detectTextRegions(const QImage &src, const TextDetectOptions &options,
                                 TextDirection direction);

} // namespace seam
