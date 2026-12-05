#pragma once

#include <QImage>
#include <QVector>

namespace seam {

struct FaceDetection {
    int row = 0;
    int col = 0;
    int scale = 0;
    float q = 0.0f;
};

QVector<FaceDetection> detectFacesPigo(const QImage &src, int minSize, int maxSize,
                                       double shiftFactor, double scaleFactor,
                                       double angle, bool *ok = nullptr);

} // namespace seam
