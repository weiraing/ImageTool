#include "features/style/EdgeDetect.h"

#include <QVector>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace stylize {
namespace {

constexpr double kXdogRatio = 1.6;
constexpr double kCannyPercentile = 0.8;
constexpr double kCannyLowRatio = 0.4;
constexpr double kToThreshold = 2.55;
constexpr double kAngleScale = 256.0 / (2.0 * M_PI);

using Floats = std::vector<float>;

int jsRound(double v)
{
    return static_cast<int>(std::floor(v + 0.5));
}

void extractChannel(const uchar *bits, int count, int channel, Floats &out)
{
    out.resize(count);
    const bool alphaChannel = channel == 3;
    for (int i = 0; i < count; ++i) {
        const int b = i * 4;
        if (alphaChannel) {
            out[i] = static_cast<float>(bits[b + 3]);
            continue;
        }
        const double a = bits[b + 3] / 255.0;
        double v;
        if (channel == 4) {
            v = 0.299 * bits[b + 2] + 0.587 * bits[b + 1] + 0.114 * bits[b];
        } else {
            v = bits[b + (channel == 0 ? 2 : channel == 2 ? 0 : channel)];
        }
        out[i] = static_cast<float>(v * a + 255.0 * (1.0 - a));
    }
}

bool hasTransparency(const uchar *bits, int count)
{
    for (int i = 0; i < count; ++i) {
        if (bits[i * 4 + 3] < 255)
            return true;
    }
    return false;
}

void gaussianBlur(const Floats &src, int w, int h, double sigma, Floats &tmp, Floats &dst)
{
    if (sigma < 0.2) {
        dst = src;
        return;
    }
    const int radius = std::max(1, static_cast<int>(std::ceil(3.0 * sigma)));
    const int taps = 2 * radius + 1;
    Floats weights(static_cast<size_t>(taps));
    double sum = 0.0;
    for (int i = 0; i < taps; ++i) {
        const double d = i - radius;
        const double v = std::exp(-(d * d) / (2.0 * sigma * sigma));
        weights[static_cast<size_t>(i)] = static_cast<float>(v);
        sum += v;
    }
    for (int i = 0; i < taps; ++i)
        weights[static_cast<size_t>(i)] = static_cast<float>(weights[static_cast<size_t>(i)] / sum);

    std::vector<int> xmap(static_cast<size_t>(w + taps - 1));
    for (int i = 0; i < w + taps - 1; ++i)
        xmap[static_cast<size_t>(i)] = std::clamp(i - radius, 0, w - 1);

    tmp.resize(src.size());
    dst.resize(src.size());
    for (int y = 0; y < h; ++y) {
        const int row = y * w;
        for (int x = 0; x < w; ++x) {
            double acc = 0.0;
            for (int k = 0; k < taps; ++k)
                acc += static_cast<double>(weights[static_cast<size_t>(k)])
                       * src[static_cast<size_t>(row + xmap[static_cast<size_t>(x + k)])];
            tmp[static_cast<size_t>(row + x)] = static_cast<float>(acc);
        }
    }
    const int limitH = h + taps - 1;
    std::vector<int> ymap(static_cast<size_t>(limitH));
    for (int i = 0; i < limitH; ++i)
        ymap[static_cast<size_t>(i)] = std::clamp(i - radius, 0, h - 1);
    for (int y = 0; y < h; ++y) {
        const int row = y * w;
        std::fill(dst.begin() + row, dst.begin() + row + w, 0.0f);
        for (int k = 0; k < taps; ++k) {
            const int srcRow = ymap[static_cast<size_t>(y + k)] * w;
            const double weight = weights[static_cast<size_t>(k)];
            for (int x = 0; x < w; ++x)
                dst[static_cast<size_t>(row + x)] += static_cast<float>(weight * tmp[static_cast<size_t>(srcRow + x)]);
        }
    }
}

struct Field {
    int w = 0;
    int h = 0;
    Floats magnitude;
    Floats smallBlur;
    Floats largeBlur;
    Floats laplacian;
    std::vector<unsigned char> angle;
    std::vector<unsigned char> thinned;
};

void accumulateGradient(const Floats &blur, Field &f, Operator op, bool first, bool wantLaplacian)
{
    const int w = f.w, h = f.h;
    double side = 1.0, center = 2.0, divisor = 4.0;
    switch (op) {
    case Operator::Scharr: side = 3.0; center = 10.0; divisor = 16.0; break;
    case Operator::Prewitt: side = 1.0; center = 1.0; divisor = 3.0; break;
    case Operator::Roberts: break;
    default: break;
    }
    const double inv = 1.0 / divisor;
    for (int y = 0; y < h; ++y) {
        const int prev = std::max(0, y - 1) * w;
        const int row = y * w;
        const int next = std::min(h - 1, y + 1) * w;
        for (int x = 0; x < w; ++x) {
            const int left = std::max(0, x - 1);
            const int right = std::min(w - 1, x + 1);
            double gx, gy;
            if (op == Operator::Roberts) {
                const double a = blur[static_cast<size_t>(next + right)] - blur[static_cast<size_t>(row + x)];
                const double b = blur[static_cast<size_t>(next + x)] - blur[static_cast<size_t>(row + right)];
                gx = (a - b) / 2.0;
                gy = (a + b) / 2.0;
            } else {
                gx = (side * (blur[static_cast<size_t>(prev + right)] + blur[static_cast<size_t>(next + right)])
                      + center * blur[static_cast<size_t>(row + right)]
                      - side * (blur[static_cast<size_t>(prev + left)] + blur[static_cast<size_t>(next + left)])
                      - center * blur[static_cast<size_t>(row + left)]) * inv;
                gy = (side * (blur[static_cast<size_t>(next + left)] + blur[static_cast<size_t>(next + right)])
                      + center * blur[static_cast<size_t>(next + x)]
                      - side * (blur[static_cast<size_t>(prev + left)] + blur[static_cast<size_t>(prev + right)])
                      - center * blur[static_cast<size_t>(prev + x)]) * inv;
            }
            const double mag = std::sqrt(gx * gx + gy * gy);
            const size_t idx = static_cast<size_t>(row + x);
            if (!first && mag <= f.magnitude[idx])
                continue;
            f.magnitude[idx] = static_cast<float>(mag);
            const int angle = jsRound(std::atan2(gy, gx) * kAngleScale) & 255;
            f.angle[idx] = static_cast<unsigned char>(angle);
            if (wantLaplacian) {
                f.laplacian[idx] = static_cast<float>(blur[static_cast<size_t>(prev + x)]
                                                     + blur[static_cast<size_t>(next + x)]
                                                     + blur[static_cast<size_t>(row + left)]
                                                     + blur[static_cast<size_t>(row + right)]
                                                     - 4.0 * blur[idx]);
            }
        }
    }
}

double percentile(const Floats &mag, const std::vector<unsigned char> *mask, double q)
{
    double peak = 0.0;
    for (size_t i = 0; i < mag.size(); ++i) {
        if ((!mask || (*mask)[i] == 1) && mag[i] > peak)
            peak = mag[i];
    }
    if (peak <= 0.0)
        return 0.0;
    std::array<unsigned int, 4096> hist{};
    int count = 0;
    const double scale = 4095.0 / peak;
    for (size_t i = 0; i < mag.size(); ++i) {
        if (mask && (*mask)[i] != 1)
            continue;
        const int bin = static_cast<int>(mag[i] * scale);
        ++hist[static_cast<size_t>(std::clamp(bin, 0, 4095))];
        ++count;
    }
    if (count <= 0)
        return 0.0;
    const double target = q * count;
    double acc = 0.0;
    for (int i = 0; i < 4096; ++i) {
        acc += static_cast<double>(hist[static_cast<size_t>(i)]);
        if (acc >= target)
            return i / scale;
    }
    return peak;
}

double asPercent(double magnitude)
{
    int tenths = static_cast<int>(std::floor(magnitude / kToThreshold * 10.0));
    while (tenths > 0 && (tenths / 10.0) * kToThreshold > magnitude)
        --tenths;
    return tenths / 10.0;
}

void thinEdges(Field &f)
{
    f.thinned.assign(static_cast<size_t>(f.w * f.h), 0);
    for (int y = 1; y < f.h - 1; ++y) {
        for (int x = 1; x < f.w - 1; ++x) {
            const int idx = y * f.w + x;
            const double mag = f.magnitude[static_cast<size_t>(idx)];
            if (mag <= 0.0)
                continue;
            const int a = f.angle[static_cast<size_t>(idx)] & 127;
            int off = 1;
            if (a >= 16 && a < 48) off = f.w + 1;
            else if (a >= 48 && a < 80) off = f.w;
            else if (a >= 80 && a < 112) off = f.w - 1;
            if (mag > f.magnitude[static_cast<size_t>(idx + off)]
                && mag >= f.magnitude[static_cast<size_t>(idx - off)])
                f.thinned[static_cast<size_t>(idx)] = 1;
        }
    }
}

void hysteresis(const Field &f, double low, double high, std::vector<unsigned char> &out)
{
    high = std::max(low, high);
    std::vector<int> queue;
    queue.reserve(static_cast<size_t>(f.w * f.h));
    for (size_t i = 0; i < out.size(); ++i) {
        if (f.thinned[i] == 0 || out[i] != 0 || f.magnitude[i] < high || f.magnitude[i] <= 0)
            continue;
        out[i] = 255;
        queue.clear();
        queue.push_back(static_cast<int>(i));
        for (size_t qi = 0; qi < queue.size(); ++qi) {
            const int cur = queue[qi];
            const int cx = cur % f.w;
            const int cy = cur / f.w;
            for (int dy = -1; dy <= 1; ++dy) {
                const int ny = cy + dy;
                if (ny < 0 || ny >= f.h)
                    continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx;
                    if (nx < 0 || nx >= f.w)
                        continue;
                    const int n = ny * f.w + nx;
                    if (out[static_cast<size_t>(n)] == 0 && f.thinned[static_cast<size_t>(n)] == 1
                        && f.magnitude[static_cast<size_t>(n)] >= low) {
                        out[static_cast<size_t>(n)] = 255;
                        queue.push_back(n);
                    }
                }
            }
        }
    }
}

void zeroCrossings(const Field &f, double threshold, std::vector<unsigned char> &out)
{
    threshold = std::max(threshold, 1e-4);
    for (int y = 0; y < f.h; ++y) {
        for (int x = 0; x < f.w; ++x) {
            const int idx = y * f.w + x;
            const double h = f.laplacian[static_cast<size_t>(idx)];
            for (int dir = 0; dir < 4; ++dir) {
                int n = -1;
                if (dir == 0 && x < f.w - 1) n = idx + 1;
                else if (dir == 1 && y < f.h - 1) n = idx + f.w;
                else if (dir == 2 && x < f.w - 1 && y < f.h - 1) n = idx + f.w + 1;
                else if (dir == 3 && x > 0 && y < f.h - 1) n = idx + f.w - 1;
                if (n < 0)
                    continue;
                const double o = f.laplacian[static_cast<size_t>(n)];
                if ((h < 0.0) == (o < 0.0))
                    continue;
                if (std::max(f.magnitude[static_cast<size_t>(idx)], f.magnitude[static_cast<size_t>(n)]) < threshold)
                    continue;
                const int pick = std::abs(h) <= std::abs(o) ? idx : n;
                out[static_cast<size_t>(pick)] = 255;
            }
        }
    }
}

void xdogEdges(const Field &f, const Params &p, std::vector<unsigned char> &out)
{
    const double strength = std::max(0.0, p.xdogStrength);
    const double shading = std::clamp(p.xdogShading / 100.0, 0.0, 1.0);
    const double sharpness = std::max(0.1, p.xdogSharpness);
    for (size_t i = 0; i < out.size(); ++i) {
        const double v = ((1.0 + strength) * f.smallBlur[i] - strength * f.largeBlur[i]) / 255.0;
        if (v >= shading) {
            out[i] = 0;
        } else {
            const double a = -std::tanh(sharpness * (v - shading)) * 255.0;
            out[i] = static_cast<unsigned char>(std::clamp(jsRound(a), 0, 255));
        }
    }
}

void gradientEdges(const Field &f, double low, double high, std::vector<unsigned char> &out)
{
    const double span = high - low;
    for (size_t i = 0; i < out.size(); ++i) {
        const double mag = f.magnitude[i];
        if (span <= 0.0) {
            out[i] = (mag >= low && mag > 0.0) ? 255 : 0;
        } else {
            const double v = std::clamp((mag - low) / span, 0.0, 1.0) * 255.0;
            out[i] = static_cast<unsigned char>(std::round(v));
        }
    }
}

void removeShortEdges(std::vector<unsigned char> &edges, int w, int h, int minLength)
{
    if (minLength <= 1)
        return;
    const int n = w * h;
    std::vector<unsigned char> visited(static_cast<size_t>(n), 0);
    std::vector<int> queue;
    queue.reserve(static_cast<size_t>(n));
    for (int seed = 0; seed < n; ++seed) {
        if (edges[static_cast<size_t>(seed)] == 0 || visited[static_cast<size_t>(seed)] != 0)
            continue;
        visited[static_cast<size_t>(seed)] = 1;
        queue.clear();
        queue.push_back(seed);
        for (size_t qi = 0; qi < queue.size(); ++qi) {
            const int cur = queue[qi];
            const int cx = cur % w;
            const int cy = cur / w;
            for (int dy = -1; dy <= 1; ++dy) {
                const int ny = cy + dy;
                if (ny < 0 || ny >= h)
                    continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx;
                    if (nx < 0 || nx >= w)
                        continue;
                    const int idx = ny * w + nx;
                    if (edges[static_cast<size_t>(idx)] != 0 && visited[static_cast<size_t>(idx)] == 0) {
                        visited[static_cast<size_t>(idx)] = 1;
                        queue.push_back(idx);
                    }
                }
            }
        }
        if (static_cast<int>(queue.size()) < minLength) {
            for (int idx : queue)
                edges[static_cast<size_t>(idx)] = 0;
        }
    }
}

void dilate(std::vector<unsigned char> &strength, std::vector<unsigned char> &angle,
            int w, int h, int thickness)
{
    const int r = std::clamp(thickness - 1, 0, 50);
    if (r == 0)
        return;
    const int half = r / 2;
    const int iterations = half + r % 2;
    static constexpr int kCross[8] = {-1, 0, 1, 0, 0, -1, 0, 1};
    static constexpr int kDiamond[16] = {-1, 0, 1, 0, 0, -1, 0, 1, -1, -1, 1, -1, -1, 1, 1, 1};
    static constexpr int kFinal[6] = {1, 0, 0, 1, 1, 1};
    std::vector<unsigned char> nextStrength(strength.size());
    std::vector<unsigned char> nextAngle(angle.size());
    for (int pass = 0; pass < iterations; ++pass) {
        const int *offsets = (pass % 2 == 0) ? kDiamond : kCross;
        int pairs = (pass % 2 == 0) ? 8 : 4;
        if (pass == half) {
            offsets = kFinal;
            pairs = 3;
        }
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const int idx = y * w + x;
                unsigned char best = strength[static_cast<size_t>(idx)];
                unsigned char bestAngle = angle[static_cast<size_t>(idx)];
                for (int k = 0; k < pairs; ++k) {
                    const int tx = std::clamp(x + offsets[k * 2], 0, w - 1);
                    const int ty = std::clamp(y + offsets[k * 2 + 1], 0, h - 1);
                    const int ni = ty * w + tx;
                    if (strength[static_cast<size_t>(ni)] > best) {
                        best = strength[static_cast<size_t>(ni)];
                        bestAngle = angle[static_cast<size_t>(ni)];
                    }
                }
                nextStrength[static_cast<size_t>(idx)] = best;
                nextAngle[static_cast<size_t>(idx)] = bestAngle;
            }
        }
        strength.swap(nextStrength);
        angle.swap(nextAngle);
    }
}

QVector<unsigned char> rainbowTable()
{
    QVector<unsigned char> table(768);
    for (int i = 0; i < 256; ++i) {
        const double u = i / 256.0 * 6.0;
        const int seg = static_cast<int>(u);
        const double t = u - seg;
        double r = 0.0, g = 0.0, b = 0.0;
        switch (seg) {
        case 0: r = 1.0; g = t; break;
        case 1: r = 1.0 - t; g = 1.0; break;
        case 2: g = 1.0; b = t; break;
        case 3: g = 1.0 - t; b = 1.0; break;
        case 4: r = t; b = 1.0; break;
        default: r = 1.0; b = 1.0 - t; break;
        }
        table[i * 3] = static_cast<unsigned char>(std::round(r * 255));
        table[i * 3 + 1] = static_cast<unsigned char>(std::round(g * 255));
        table[i * 3 + 2] = static_cast<unsigned char>(std::round(b * 255));
    }
    return table;
}

void render(const QImage &src, const Field &f, const std::vector<unsigned char> &strength,
            const Params &p, QImage &out)
{
    const int n = f.w * f.h;
    const uchar *bits = src.constBits();
    uchar *dst = out.bits();
    const QColor edge = p.edgeColor.toRgb();
    const QColor bg = p.bgColor.toRgb();
    const int er = edge.red(), eg = edge.green(), eb = edge.blue();
    const int br = bg.red(), bgG = bg.green(), bb = bg.blue();
    const QVector<unsigned char> rainbow = p.edgeMode == EdgeColorMode::Direction ? rainbowTable() : QVector<unsigned char>();

    for (int i = 0; i < n; ++i) {
        const int b = i * 4;
        const double alpha = strength[static_cast<size_t>(i)] / 255.0;
        int cr = er, cg = eg, cb = eb;
        if (p.edgeMode == EdgeColorMode::Image) {
            cr = bits[b + 2]; cg = bits[b + 1]; cb = bits[b];
        } else if (p.edgeMode == EdgeColorMode::Direction) {
            const int a = static_cast<int>(f.angle[static_cast<size_t>(i)]) * 3;
            cr = rainbow[a]; cg = rainbow[a + 1]; cb = rainbow[a + 2];
        }
        if (p.bgMode == BackgroundMode::Transparent) {
            dst[b] = static_cast<uchar>(cb);
            dst[b + 1] = static_cast<uchar>(cg);
            dst[b + 2] = static_cast<uchar>(cr);
            dst[b + 3] = static_cast<uchar>(std::round(alpha * 255.0));
        } else if (p.bgMode == BackgroundMode::Image) {
            const double srcAlpha = bits[b + 3] / 255.0;
            const double total = alpha + srcAlpha * (1.0 - alpha);
            if (total <= 0.0)
                continue;
            const double srcWeight = srcAlpha * (1.0 - alpha);
            dst[b] = static_cast<uchar>(std::round((cb * alpha + bits[b] * srcWeight) / total));
            dst[b + 1] = static_cast<uchar>(std::round((cg * alpha + bits[b + 1] * srcWeight) / total));
            dst[b + 2] = static_cast<uchar>(std::round((cr * alpha + bits[b + 2] * srcWeight) / total));
            dst[b + 3] = static_cast<uchar>(std::round(total * 255.0));
        } else {
            dst[b] = static_cast<uchar>(std::round(bb + (cb - bb) * alpha));
            dst[b + 1] = static_cast<uchar>(std::round(bgG + (cg - bgG) * alpha));
            dst[b + 2] = static_cast<uchar>(std::round(br + (cr - br) * alpha));
            dst[b + 3] = 255;
        }
    }
}

} // namespace

Result detect(const QImage &source, const Params &p)
{
    Result result;
    if (source.isNull())
        return result;
    const QImage src = source.convertToFormat(QImage::Format_ARGB32);
    const int w = src.width(), h = src.height();
    const int count = w * h;
    const uchar *bits = src.constBits();

    Field f;
    f.w = w;
    f.h = h;
    f.magnitude.assign(static_cast<size_t>(count), 0.0f);
    f.angle.assign(static_cast<size_t>(count), 0);
    f.laplacian.assign(static_cast<size_t>(count), 0.0f);

    double blur = std::max(0.0, p.blur);
    if (p.method == Method::XDog)
        blur = std::max(0.3, blur);
    Floats raw, blurred, tmp;
    QVector<int> channels{4};
    if (p.method != Method::XDog)
        channels = p.colorEdges ? QVector<int>{0, 1, 2} : QVector<int>{4};
    if (hasTransparency(bits, count) && p.method != Method::XDog)
        channels.append(3);

    for (int ci = 0; ci < channels.size(); ++ci) {
        extractChannel(bits, count, channels[ci], raw);
        gaussianBlur(raw, w, h, blur, tmp, blurred);
        accumulateGradient(blurred, f, p.op, ci == 0, p.method == Method::Log);
        if (p.method == Method::XDog && ci == 0) {
            f.smallBlur = blurred;
            gaussianBlur(raw, w, h, blur * kXdogRatio, tmp, f.largeBlur);
        }
    }

    if (p.method == Method::Canny) {
        thinEdges(f);
        const double peak = percentile(f.magnitude, &f.thinned, kCannyPercentile);
        result.autoHigh = asPercent(peak);
        result.autoLow = asPercent(peak * kCannyLowRatio);
    } else if (p.method == Method::Gradient) {
        result.autoLow = asPercent(percentile(f.magnitude, nullptr, 0.5));
        result.autoHigh = asPercent(percentile(f.magnitude, nullptr, 0.995));
    } else if (p.method == Method::Log) {
        result.autoHigh = asPercent(percentile(f.magnitude, nullptr, 0.85));
    }

    const double low = (p.autoThresholds ? result.autoLow : p.low) * kToThreshold;
    const double high = (p.autoThresholds ? result.autoHigh : p.high) * kToThreshold;
    std::vector<unsigned char> edges(static_cast<size_t>(count), 0);
    switch (p.method) {
    case Method::Canny: hysteresis(f, low, high, edges); break;
    case Method::Log: zeroCrossings(f, high, edges); break;
    case Method::XDog: xdogEdges(f, p, edges); break;
    case Method::Gradient: gradientEdges(f, low, high, edges); break;
    }

    if (p.method == Method::Canny || p.method == Method::Log)
        removeShortEdges(edges, w, h, p.minLength);
    dilate(edges, f.angle, w, h, p.thickness);

    result.image = QImage(w, h, QImage::Format_ARGB32);
    result.image.fill(0);
    render(src, f, edges, p, result.image);
    return result;
}

} // namespace stylize
