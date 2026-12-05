#pragma once

#include <QImage>

namespace triangleart {

enum class Wireframe { None, With, Only };

struct Params {
    int blurRadius = 2;
    int sobelThreshold = 10;
    int blurFactor = 1;
    int edgeFactor = 6;
    int pointsThreshold = 10;
    double pointRate = 0.075;
    int maxPoints = 2500;
    int noise = 0;
    Wireframe wireframe = Wireframe::None;
    double strokeWidth = 1.0;
    bool solidStroke = false;
    bool grayscale = false;
};

struct Result {
    QImage image;
    int triangles = 0;
    int points = 0;
};

Result render(const QImage &source, const Params &p);

} // namespace triangleart
