#pragma once

#include <QImage>
#include <QString>

namespace algo {

enum class PaperSize {
    Original,
    A4,
    B5,
};

QImage normalizeToPaper(const QImage &src, PaperSize paper, bool landscape, int dpi);

bool saveWithDpi(const QImage &img, const QString &path, int dpi, int jpegQuality = 100);

inline double mmToPx(double mm, int dpi) { return mm / 25.4 * dpi; }

}
