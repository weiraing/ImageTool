#pragma once

#include <QColor>
#include <QImage>

namespace stylize {

enum class Method { Canny, Gradient, Log, XDog };
enum class Operator { Sobel, Scharr, Prewitt, Roberts };
enum class EdgeColorMode { Color, Image, Direction };
enum class BackgroundMode { Color, Transparent, Image };

struct Params {
    Method method = Method::Canny;
    Operator op = Operator::Sobel;
    double blur = 1.4;
    bool colorEdges = false;
    bool autoThresholds = true;
    double low = 5.0;
    double high = 12.0;
    double xdogStrength = 20.0;
    double xdogShading = 0.0;
    double xdogSharpness = 50.0;
    int minLength = 0;
    int thickness = 1;
    EdgeColorMode edgeMode = EdgeColorMode::Color;
    QColor edgeColor = QColor(Qt::white);
    BackgroundMode bgMode = BackgroundMode::Color;
    QColor bgColor = QColor(Qt::black);
};

struct Result {
    QImage image;
    double autoLow = 0.0;
    double autoHigh = 0.0;
};

// 按 imageonlinetools.com/edge-detection 的口径实现：高斯预模糊 → 梯度场 →
// Canny / 梯度幅值 / LoG / XDoG → 清除短边 → 线宽膨胀 → 颜色与背景合成。
Result detect(const QImage &source, const Params &p);

} // namespace stylize
