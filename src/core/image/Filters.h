#pragma once

#include <QImage>

namespace algo {

QImage rotateLeft(const QImage &src);
QImage rotateRight(const QImage &src);
QImage adjustContrast(const QImage &src, int delta);
QImage autoQuantize(const QImage &src);
QImage adjustGamma(const QImage &src, double gamma);
QImage sharpen(const QImage &src, double amount);
QImage invert(const QImage &src);

QImage grayEnhance(const QImage &src, int strength);
QImage reduceNoise(const QImage &src, int strength);

QImage despeckle(const QImage &src, int maxRadius);
QImage makeTransparent(const QImage &src, int threshold);

}
