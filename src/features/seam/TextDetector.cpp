#include "features/seam/TextDetector.h"

#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <limits>

namespace seam {
namespace {

constexpr double kUnsetStroke = std::numeric_limits<double>::max();

struct Point {
    int x = 0;
    int y = 0;
};

struct Gradient {
    double x = 0.0;
    double y = 0.0;
};

struct Ray {
    QVector<Point> pixels;
    double width = 0.0;
};

struct StrokeComponent {
    QRect bounds;
    double medianStroke = 0.0;
    int strokeWidth = 0;
    int strokeHeight = 0;
    double centerX = 0.0;
    double centerY = 0.0;
};

QVector<uchar> grayscale(const QImage &src)
{
    const QImage img = src.convertToFormat(QImage::Format_ARGB32);
    QVector<uchar> out(img.width() * img.height(), 0);
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = row[x];
            out[size_t(y) * img.width() + x] =
                uchar((299 * uint(qRed(px)) + 587 * uint(qGreen(px)) +
                       114 * uint(qBlue(px))) / 1000);
        }
    }
    return out;
}

struct Canny {
    int w = 0;
    int h = 0;
    double sigma = 1.5;
    double low = 50.0;
    double high = 120.0;

    QVector<double> gaussianKernel() const
    {
        if (sigma <= 0)
            return {1.0};
        const int radius = int(std::ceil(3 * sigma));
        QVector<double> kernel(2 * radius + 1, 0.0);
        double sum = 0.0;
        for (int i = -radius; i <= radius; ++i) {
            const double v = std::exp(-double(i * i) / (2 * sigma * sigma));
            kernel[i + radius] = v;
            sum += v;
        }
        for (double &v : kernel)
            v /= sum;
        return kernel;
    }

    QVector<uchar> blur(const QVector<uchar> &input) const
    {
        const QVector<double> kernel = gaussianKernel();
        const int radius = kernel.size() / 2;
        QVector<double> horizontal(w * h, 0.0);
        QVector<uchar> result(w * h, 0);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                double sum = 0.0;
                for (int k = -radius; k <= radius; ++k)
                    sum += input[y * w + qBound(0, x + k, w - 1)] * kernel[k + radius];
                horizontal[y * w + x] = sum;
            }
        }
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                double sum = 0.0;
                for (int k = -radius; k <= radius; ++k)
                    sum += horizontal[qBound(0, y + k, h - 1) * w + x] * kernel[k + radius];
                result[y * w + x] = uchar(std::lround(qBound(0.0, sum, 255.0)));
            }
        }
        return result;
    }

    double bilinear(const QVector<double> &input, double x, double y) const
    {
        if (x < 0 || y < 0 || x > w - 1 || y > h - 1)
            return 0.0;
        const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
        const double dx = x - x0, dy = y - y0;
        const double top = input[y0 * w + x0] * (1 - dx) + input[y0 * w + x1] * dx;
        const double bottom = input[y1 * w + x0] * (1 - dx) + input[y1 * w + x1] * dx;
        return top * (1 - dy) + bottom * dy;
    }

    QVector<bool> detect(const QVector<uchar> &gray, QVector<Gradient> &gradients) const
    {
        const QVector<uchar> blurred = blur(gray);
        gradients.fill(Gradient{}, w * h);
        QVector<double> magnitudes(w * h, 0.0);
        for (int y = 1; y < h - 1; ++y) {
            const int prev = (y - 1) * w, cur = y * w, next = (y + 1) * w;
            for (int x = 1; x < w - 1; ++x) {
                const double gx = -double(blurred[prev + x - 1]) + blurred[prev + x + 1] -
                                  2.0 * blurred[cur + x - 1] + 2.0 * blurred[cur + x + 1] -
                                  blurred[next + x - 1] + blurred[next + x + 1];
                const double gy = -double(blurred[prev + x - 1]) -
                                  2.0 * blurred[prev + x] - blurred[prev + x + 1] +
                                  blurred[next + x - 1] + 2.0 * blurred[next + x] +
                                  blurred[next + x + 1];
                const double mag = std::sqrt(gx * gx + gy * gy);
                const int idx = cur + x;
                magnitudes[idx] = mag;
                if (mag > 0) {
                    gradients[idx] = {gx / mag, gy / mag};
                }
            }
        }

        QVector<double> suppressed(w * h, 0.0);
        for (int y = 1; y < h - 1; ++y) {
            for (int x = 1; x < w - 1; ++x) {
                const int idx = y * w + x;
                const double current = magnitudes[idx];
                if (current <= 0)
                    continue;
                const Gradient g = gradients[idx];
                const double forward = bilinear(magnitudes, x + g.x, y + g.y);
                const double backward = bilinear(magnitudes, x - g.x, y - g.y);
                if (current >= forward && current >= backward)
                    suppressed[idx] = current;
            }
        }

        double maximum = 0.0;
        for (double v : suppressed)
            maximum = std::max(maximum, v);
        QVector<uchar> pixels(w * h, 0);
        if (maximum <= 0)
            return QVector<bool>(w * h, false);
        const double scale = 255.0 / maximum;
        for (int i = 0; i < suppressed.size(); ++i) {
            const double v = suppressed[i] * scale;
            pixels[i] = v >= high ? 2 : (v >= low ? 1 : 0);
        }

        QVector<bool> edges(w * h, false);
        QVector<Point> queue;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const int idx = y * w + x;
                if (pixels[idx] != 2)
                    continue;
                edges[idx] = true;
                queue.append({x, y});
            }
        }
        static const int kNeighbors[8][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0},
                                             {1, 0},   {-1, 1},  {0, 1},  {1, 1}};
        for (int head = 0; head < queue.size(); ++head) {
            const Point cur = queue[head];
            for (const auto &d : kNeighbors) {
                const int nx = cur.x + d[0], ny = cur.y + d[1];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h)
                    continue;
                const int idx = ny * w + nx;
                if (edges[idx] || pixels[idx] != 1)
                    continue;
                edges[idx] = true;
                queue.append({nx, ny});
            }
        }
        return edges;
    }
};

double partitionValues(QVector<double> &values, int left, int right)
{
    const double pivot = values[right];
    int i = left;
    for (int j = left; j < right; ++j) {
        if (values[j] < pivot) {
            std::swap(values[i], values[j]);
            ++i;
        }
    }
    std::swap(values[i], values[right]);
    return i;
}

double quickSelect(QVector<double> values, int k)
{
    int left = 0, right = values.size() - 1;
    while (left <= right) {
        const int pivot = int(partitionValues(values, left, right));
        if (pivot == k)
            return values[pivot];
        if (pivot > k)
            right = pivot - 1;
        else
            left = pivot + 1;
    }
    return 0.0;
}

double calculateMedian(QVector<double> values)
{
    const int n = values.size();
    if (n == 0)
        return 0.0;
    const int middle = n / 2;
    if (n % 2 != 0)
        return quickSelect(values, middle);
    const double upper = quickSelect(values, middle);
    const QVector<double> lowerValues = values.mid(0, middle);
    const double lower = quickSelect(lowerValues, middle - 1);
    return (lower + upper) / 2.0;
}

QVector<Point> traceRay(int w, int h, int sx, int sy, double dx, double dy)
{
    QVector<Point> result{{sx, sy}};
    const int maxLen = std::min(std::max(w, h) / 3, 200);
    int lastX = sx, lastY = sy;
    for (int step = 1; step <= maxLen; ++step) {
        const int x = int(std::lround(sx + dx * step));
        const int y = int(std::lround(sy + dy * step));
        if (x < 0 || x >= w || y < 0 || y >= h)
            break;
        if (x == lastX && y == lastY)
            continue;
        result.append({x, y});
        lastX = x;
        lastY = y;
    }
    return result;
}

bool opposing(const Gradient &start, const Gradient &end, double direction)
{
    const double ax = start.x * direction, ay = start.y * direction;
    const double bx = end.x * direction, by = end.y * direction;
    return ax * bx + ay * by <= -0.866;
}

QVector<double> transform(int w, int h, const QVector<bool> &edges,
                          const QVector<Gradient> &gradients, double direction)
{
    QVector<double> strokes(w * h, kUnsetStroke);
    QVector<Ray> rays;
    for (int y = 1; y < h - 1; ++y) {
        for (int x = 1; x < w - 1; ++x) {
            const int start = y * w + x;
            if (!edges[start])
                continue;
            const Gradient g = gradients[start];
            if (g.x == 0 && g.y == 0)
                continue;
            const QVector<Point> path = traceRay(w, h, x, y, g.x * direction, g.y * direction);
            if (path.size() < 2)
                continue;
            for (int i = 1; i < path.size(); ++i) {
                const Point end = path[i];
                const int endIdx = end.y * w + end.x;
                if (!edges[endIdx])
                    continue;
                if (opposing(g, gradients[endIdx], direction)) {
                    const double width = std::hypot(double(end.x - x), double(end.y - y));
                    if (width <= 0)
                        break;
                    Ray ray;
                    ray.pixels = QVector<Point>(path.begin(), path.begin() + i + 1);
                    ray.width = width;
                    rays.append(ray);
                    for (const Point &p : ray.pixels) {
                        const int idx = p.y * w + p.x;
                        if (width < strokes[idx])
                            strokes[idx] = width;
                    }
                }
                break;
            }
        }
    }
    for (const Ray &ray : rays) {
        QVector<double> values;
        for (const Point &p : ray.pixels) {
            const double v = strokes[p.y * w + p.x];
            if (v != kUnsetStroke)
                values.append(v);
        }
        if (values.isEmpty())
            continue;
        const double median = calculateMedian(values);
        for (const Point &p : ray.pixels) {
            const int idx = p.y * w + p.x;
            if (median < strokes[idx])
                strokes[idx] = median;
        }
    }
    return strokes;
}

QVector<QVector<Point>> findConnected(int w, int h, const QVector<double> &strokes,
                                      double maxStrokeRatio)
{
    QVector<bool> visited(w * h, false);
    QVector<QVector<Point>> components;
    static const int kNeighbors[8][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0},
                                         {1, 0},   {-1, 1},  {0, 1},  {1, 1}};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int start = y * w + x;
            if (visited[start] || strokes[start] == kUnsetStroke)
                continue;
            visited[start] = true;
            QVector<Point> queue{{x, y}};
            QVector<Point> pixels;
            for (int head = 0; head < queue.size(); ++head) {
                const Point cur = queue[head];
                pixels.append(cur);
                const double curStroke = strokes[cur.y * w + cur.x];
                for (const auto &d : kNeighbors) {
                    const int nx = cur.x + d[0], ny = cur.y + d[1];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h)
                        continue;
                    const int idx = ny * w + nx;
                    if (visited[idx] || strokes[idx] == kUnsetStroke)
                        continue;
                    const double minStroke = std::min(curStroke, strokes[idx]);
                    if (minStroke <= 0 || std::max(curStroke, strokes[idx]) / minStroke >
                                              maxStrokeRatio)
                        continue;
                    visited[idx] = true;
                    queue.append({nx, ny});
                }
            }
            components.append(pixels);
        }
    }
    return components;
}

bool filterComponent(int w, const QVector<Point> &pixels, const QVector<double> &strokes,
                     StrokeComponent &out)
{
    if (pixels.size() < 2)
        return false;
    int minX = std::numeric_limits<int>::max(), minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min(), maxY = std::numeric_limits<int>::min();
    QVector<double> values;
    double sum = 0.0;
    for (const Point &p : pixels) {
        minX = std::min(minX, p.x);
        minY = std::min(minY, p.y);
        maxX = std::max(maxX, p.x);
        maxY = std::max(maxY, p.y);
        const double v = strokes[p.y * w + p.x];
        if (v == kUnsetStroke || !std::isfinite(v))
            continue;
        values.append(v);
        sum += v;
    }
    if (values.isEmpty())
        return false;
    const int cw = maxX - minX + 1, ch = maxY - minY + 1;
    if (ch < 10 || ch > 200 || cw < 2)
        return false;
    const double aspect = std::max(double(cw) / ch, double(ch) / cw);
    if (aspect > 10.0)
        return false;
    const double mean = sum / values.size();
    const double median = calculateMedian(values);
    double variance = 0.0;
    for (double v : values)
        variance += (v - mean) * (v - mean);
    variance /= values.size();
    const double stdDev = std::sqrt(variance);
    if (mean <= 0 || stdDev / mean > 0.5)
        return false;
    const double density = double(pixels.size()) / (cw * ch);
    if (density < 0.05 || density > 0.95)
        return false;
    out = {QRect(minX, minY, cw, ch), median, cw, ch,
           double(minX + maxX) / 2.0, double(minY + maxY) / 2.0};
    return true;
}

int hGap(const QRect &a, const QRect &b)
{
    if (a.right() < b.left())
        return b.left() - a.right();
    if (b.right() < a.left())
        return a.left() - b.right();
    return 0;
}

int vGap(const QRect &a, const QRect &b)
{
    if (a.bottom() < b.top())
        return b.top() - a.bottom();
    if (b.bottom() < a.top())
        return a.top() - b.bottom();
    return 0;
}

bool compatible(const StrokeComponent &a, const StrokeComponent &b, TextDirection direction)
{
    const double heightRatio = double(std::max(a.strokeHeight, b.strokeHeight)) /
                               std::max(1, std::min(a.strokeHeight, b.strokeHeight));
    if (heightRatio > 2.0 || a.medianStroke <= 0 || b.medianStroke <= 0)
        return false;
    if (std::max(a.medianStroke, b.medianStroke) /
            std::min(a.medianStroke, b.medianStroke) > 2.0)
        return false;
    if (direction == TextDirection::Horizontal) {
        if (std::abs(a.centerY - b.centerY) >
            std::min(a.strokeHeight, b.strokeHeight) * 0.5)
            return false;
        return hGap(a.bounds, b.bounds) <=
               std::max(a.strokeHeight, b.strokeHeight) * 2.5;
    }
    if (std::abs(a.centerX - b.centerX) >
        std::min(a.strokeWidth, b.strokeWidth) * 0.5)
        return false;
    return vGap(a.bounds, b.bounds) <= std::max(a.strokeWidth, b.strokeWidth) * 2.5;
}

QVector<QRect> filterDuplicates(const QVector<QRect> &regions)
{
    QVector<QRect> result;
    for (QRect candidate : regions) {
        bool merged = false;
        for (QRect &existing : result) {
            const QRect overlap = candidate.intersected(existing);
            if (overlap.isEmpty())
                continue;
            const int smaller = std::min(candidate.width() * candidate.height(),
                                         existing.width() * existing.height());
            if (smaller > 0 && double(overlap.width() * overlap.height()) / smaller >= 0.6) {
                existing = existing.united(candidate);
                merged = true;
                break;
            }
        }
        if (!merged)
            result.append(candidate);
    }
    return result;
}

QVector<QRect> group(const QVector<StrokeComponent> &components, TextDirection direction)
{
    QVector<QRect> regions;
    if (components.isEmpty())
        return regions;
    QVector<QVector<int>> neighbors(components.size());
    for (int i = 0; i < components.size(); ++i) {
        for (int j = i + 1; j < components.size(); ++j) {
            if (!compatible(components[i], components[j], direction))
                continue;
            neighbors[i].append(j);
            neighbors[j].append(i);
        }
    }
    QVector<bool> visited(components.size(), false);
    for (int i = 0; i < components.size(); ++i) {
        if (visited[i])
            continue;
        visited[i] = true;
        QVector<int> queue{i};
        QVector<int> cluster;
        for (int head = 0; head < queue.size(); ++head) {
            const int cur = queue[head];
            cluster.append(cur);
            for (int n : neighbors[cur]) {
                if (visited[n])
                    continue;
                visited[n] = true;
                queue.append(n);
            }
        }
        if (cluster.size() < 3)
            continue;
        QRect region = components[cluster[0]].bounds;
        for (int j = 1; j < cluster.size(); ++j)
            region = region.united(components[cluster[j]].bounds);
        if (!region.isEmpty())
            regions.append(region);
    }
    regions = filterDuplicates(regions);
    std::sort(regions.begin(), regions.end(), [](const QRect &a, const QRect &b) {
        return a.y() == b.y() ? a.x() < b.x() : a.y() < b.y();
    });
    return regions;
}

} // namespace

QVector<QRect> detectTextRegions(const QImage &src, const TextDetectOptions &options,
                                 TextDirection direction)
{
    const QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width(), h = img.height();
    if (w < 3 || h < 3)
        return {};
    Canny canny;
    canny.w = w;
    canny.h = h;
    canny.sigma = options.gaussianSigma;
    canny.low = options.cannyLow >= options.cannyHigh
                    ? options.cannyHigh * 0.5 : options.cannyLow;
    canny.high = options.cannyHigh;
    const QVector<uchar> gray = grayscale(img);
    QVector<Gradient> gradients;
    const QVector<bool> edges = canny.detect(gray, gradients);
    bool hasEdge = false;
    for (bool e : edges) {
        if (e) {
            hasEdge = true;
            break;
        }
    }
    if (!hasEdge)
        return {};

    QVector<StrokeComponent> components;
    for (double dir : {1.0, -1.0}) {
        const QVector<double> strokes = transform(w, h, edges, gradients, dir);
        for (const QVector<Point> &pixels : findConnected(w, h, strokes, 2.0)) {
            StrokeComponent component;
            if (filterComponent(w, pixels, strokes, component))
                components.append(component);
        }
    }
    return group(components, direction);
}

} // namespace seam
