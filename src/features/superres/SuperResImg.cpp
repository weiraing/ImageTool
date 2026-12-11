#include "features/superres/SuperResImg.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace superres {

Plane resizeBilinear(const Plane &src, QSize from, QSize to)
{
    Plane dst(size_t(to.width()) * to.height());
    if (from.isEmpty() || to.isEmpty())
        return dst;
    // 与 cv2.resize INTER_LINEAR 一致：像素中心对齐，源坐标 = (dst + 0.5) * scale - 0.5
    const double sx = double(from.width()) / to.width();
    const double sy = double(from.height()) / to.height();
    const int fw = from.width(), fh = from.height();
    // 列坐标/权重预计算：每列的 fx/x0/x1/wx 与行无关，逐像素重算 double 坐标
    //（floor/clamp）是全尺寸放大（上色 ab 两平面 × 2）的热点，提出来算一遍。
    // 表达式与逐像素版一字不差，结果逐位一致。
    std::vector<int> x0v(size_t(to.width())), x1v(size_t(to.width()));
    std::vector<double> wxv(size_t(to.width()));
    for (int x = 0; x < to.width(); ++x) {
        const double fx = (x + 0.5) * sx - 0.5;
        const int x0 = int(std::floor(fx));
        wxv[size_t(x)] = fx - x0;
        x0v[size_t(x)] = std::clamp(x0, 0, fw - 1);
        x1v[size_t(x)] = std::clamp(x0 + 1, 0, fw - 1);
    }
    for (int y = 0; y < to.height(); ++y) {
        const double fy = (y + 0.5) * sy - 0.5;
        const int y0 = int(std::floor(fy));
        const double wy = fy - y0;
        const int y0c = std::clamp(y0, 0, fh - 1);
        const int y1c = std::clamp(y0 + 1, 0, fh - 1);
        const float *r0 = &src[size_t(y0c) * fw];
        const float *r1 = &src[size_t(y1c) * fw];
        float *d = &dst[size_t(y) * to.width()];
        for (int x = 0; x < to.width(); ++x) {
            const double wx = wxv[size_t(x)];
            const int x0c = x0v[size_t(x)], x1c = x1v[size_t(x)];
            d[x] = float((1 - wy) * ((1 - wx) * r0[x0c] + wx * r0[x1c])
                         + wy * ((1 - wx) * r1[x0c] + wx * r1[x1c]));
        }
    }
    return dst;
}

namespace {

std::vector<double> gaussianKernel(int ksize, double sigma)
{
    std::vector<double> kernel{std::vector<double>(size_t(ksize))};
    const double center = (ksize - 1) / 2.0;
    double sum = 0;
    for (int i = 0; i < ksize; ++i) {
        const double v = std::exp(-0.5 * std::pow((i - center) / sigma, 2));
        kernel[size_t(i)] = v;
        sum += v;
    }
    for (auto &v : kernel)
        v /= sum;
    return kernel;
}

Plane convolveReflect101(const Plane &src, int width, int height,
                         const std::vector<double> &kx, const std::vector<double> &ky)
{
    // 两次一维卷积（先水平后垂直），边界 BORDER_REFLECT_101（端点像素对称复制）
    const int kw = int(kx.size());
    const int kh = int(ky.size());
    Plane tmp(size_t(width) * height);
    auto refIndex = [](int i, int n) {
        if (n == 1) return 0;
        while (i < 0 || i >= n) {
            if (i < 0) i = -i;
            if (i >= n) i = 2 * (n - 1) - i;
        }
        return i;
    };
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            double acc = 0;
            for (int k = 0; k < kw; ++k)
                acc += kx[k] * src[size_t(y) * width + refIndex(x + k - kw / 2, width)];
            tmp[size_t(y) * width + x] = float(acc);
        }
    }
    Plane dst(size_t(width) * height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            double acc = 0;
            for (int k = 0; k < kh; ++k)
                acc += ky[k] * tmp[size_t(refIndex(y + k - kh / 2, height)) * width + x];
            dst[size_t(y) * width + x] = float(acc);
        }
    }
    return dst;
}

} // namespace

Plane gaussianBlur(const Plane &src, int width, int height, int ksize, double sigma)
{
    if (ksize <= 1 || sigma <= 0)
        return src;
    if (ksize % 2 == 0)
        ++ksize;
    return convolveReflect101(src, width, height, gaussianKernel(ksize, sigma),
                              gaussianKernel(ksize, sigma));
}

bool estimateAffinePartial2D(const std::vector<std::array<double, 2>> &src,
                             const std::vector<std::array<double, 2>> &dst, Affine &out)
{
    const size_t n = std::min(src.size(), dst.size());
    if (n < 2)
        return false;
    double mxs = 0, mys = 0, mxd = 0, myd = 0;
    for (size_t i = 0; i < n; ++i) {
        mxs += src[i][0]; mys += src[i][1];
        mxd += dst[i][0]; myd += dst[i][1];
    }
    mxs /= n; mys /= n; mxd /= n; myd /= n;

    double sxx = 0, sxy = 0, syx = 0, syy = 0, normSrc = 0;
    for (size_t i = 0; i < n; ++i) {
        const double sx = src[i][0] - mxs, sy = src[i][1] - mys;
        const double dx = dst[i][0] - mxd, dy = dst[i][1] - myd;
        sxx += dx * sx; sxy += dx * sy;
        syx += dy * sx; syy += dy * sy;
        normSrc += sx * sx + sy * sy;
    }
    if (normSrc < 1e-12)
        return false;
    const double theta = std::atan2(syx - sxy, sxx + syy);
    const double c = std::cos(theta), s = std::sin(theta);
    const double dot = sxx * c - sxy * s + syx * s + syy * c;
    const double scale = dot / normSrc;
    if (std::fabs(scale) < 1e-12)
        return false;
    out.a() = scale * c;  out.b() = scale * -s;  out.tx() = mxd - scale * (c * mxs - s * mys);
    out.c() = scale * s;  out.d() = scale * c;   out.ty() = myd - scale * (s * mxs + c * mys);
    return true;
}

Affine invertAffine(const Affine &m)
{
    const double det = m.m[0] * m.m[4] - m.m[1] * m.m[3];
    Affine inv;
    if (std::fabs(det) < 1e-12)
        return inv;
    inv.m[0] = m.m[4] / det;
    inv.m[1] = -m.m[1] / det;
    inv.m[3] = -m.m[3] / det;
    inv.m[4] = m.m[0] / det;
    inv.m[2] = -(inv.m[0] * m.m[2] + inv.m[1] * m.m[5]);
    inv.m[5] = -(inv.m[3] * m.m[2] + inv.m[4] * m.m[5]);
    return inv;
}

// 限矩形版：采样坐标按全图坐标（gx/gy）计算，与全图版逐像素一致；只写 rect 内。
Plane warpAffineRect(const Plane &src, int srcW, int srcH, const Affine &m,
                     int dstW, int dstH, bool inverse, float borderValue, const QRect &rect)
{
    Q_UNUSED(dstW);
    Q_UNUSED(dstH);
    Plane dst(size_t(rect.width()) * rect.height(), borderValue);
    const Affine mm = inverse ? invertAffine(m) : m;
    for (int y = 0; y < rect.height(); ++y) {
        const int gy = rect.y() + y;
        for (int x = 0; x < rect.width(); ++x) {
            const int gx = rect.x() + x;
            const double sx = mm.a() * gx + mm.b() * gy + mm.tx();
            const double sy = mm.c() * gx + mm.d() * gy + mm.ty();
            const int x0 = int(std::floor(sx));
            const int y0 = int(std::floor(sy));
            if (x0 < -1 || x0 >= srcW || y0 < -1 || y0 >= srcH)
                continue;
            const double wx = sx - x0, wy = sy - y0;
            auto at = [&](int xi, int yi) -> float {
                if (xi < 0 || xi >= srcW || yi < 0 || yi >= srcH)
                    return borderValue;
                return src[size_t(yi) * srcW + xi];
            };
            const float p00 = at(x0, y0), p01 = at(x0 + 1, y0);
            const float p10 = at(x0, y0 + 1), p11 = at(x0 + 1, y0 + 1);
            dst[size_t(y) * rect.width() + x] =
                float((1 - wy) * ((1 - wx) * p00 + wx * p01) + wy * ((1 - wx) * p10 + wx * p11));
        }
    }
    return dst;
}

std::vector<Plane> warpAffine3(const std::vector<Plane> &src, int srcW, int srcH,
                               const Affine &m, int dstW, int dstH, bool inverse,
                               const std::array<float, 3> &borderValue)
{
    std::vector<Plane> dst(3, Plane(size_t(dstW) * dstH, 0.f));
    const Affine mm = inverse ? invertAffine(m) : m;
    for (int y = 0; y < dstH; ++y) {
        for (int x = 0; x < dstW; ++x) {
            const double sx = mm.a() * x + mm.b() * y + mm.tx();
            const double sy = mm.c() * x + mm.d() * y + mm.ty();
            const int x0 = int(std::floor(sx));
            const int y0 = int(std::floor(sy));
            const double wx = sx - x0, wy = sy - y0;
            for (int c = 0; c < 3; ++c) {
                auto at = [&](int xi, int yi) -> float {
                    if (xi < 0 || xi >= srcW || yi < 0 || yi >= srcH)
                        return borderValue[c];
                    return src[c][size_t(yi) * srcW + xi];
                };
                const float p00 = at(x0, y0), p01 = at(x0 + 1, y0);
                const float p10 = at(x0, y0 + 1), p11 = at(x0 + 1, y0 + 1);
                dst[c][size_t(y) * dstW + x] =
                    float((1 - wy) * ((1 - wx) * p00 + wx * p01) + wy * ((1 - wx) * p10 + wx * p11));
            }
        }
    }
    return dst;
}

std::vector<Plane> warpAffine3Rect(const std::vector<Plane> &src, int srcW, int srcH,
                                   const Affine &m, int dstW, int dstH, bool inverse,
                                   const std::array<float, 3> &borderValue, const QRect &rect)
{
    Q_UNUSED(dstW);
    Q_UNUSED(dstH);
    std::vector<Plane> dst(3, Plane(size_t(rect.width()) * rect.height(), 0.f));
    const Affine mm = inverse ? invertAffine(m) : m;
    for (int y = 0; y < rect.height(); ++y) {
        const int gy = rect.y() + y;
        for (int x = 0; x < rect.width(); ++x) {
            const int gx = rect.x() + x;
            const double sx = mm.a() * gx + mm.b() * gy + mm.tx();
            const double sy = mm.c() * gx + mm.d() * gy + mm.ty();
            const int x0 = int(std::floor(sx));
            const int y0 = int(std::floor(sy));
            const double wx = sx - x0, wy = sy - y0;
            for (int c = 0; c < 3; ++c) {
                auto at = [&](int xi, int yi) -> float {
                    if (xi < 0 || xi >= srcW || yi < 0 || yi >= srcH)
                        return borderValue[c];
                    return src[c][size_t(yi) * srcW + xi];
                };
                const float p00 = at(x0, y0), p01 = at(x0 + 1, y0);
                const float p10 = at(x0, y0 + 1), p11 = at(x0 + 1, y0 + 1);
                dst[c][size_t(y) * rect.width() + x] =
                    float((1 - wy) * ((1 - wx) * p00 + wx * p01) + wy * ((1 - wx) * p10 + wx * p11));
            }
        }
    }
    return dst;
}

std::vector<int> nms(const std::vector<std::array<float, 5>> &dets, float iouThreshold)
{
    std::vector<int> order(dets.size());
    for (int i = 0; i < int(dets.size()); ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return dets[a][4] > dets[b][4]; });
    std::vector<bool> suppressed(dets.size(), false);
    std::vector<int> keep;
    for (size_t i = 0; i < order.size(); ++i) {
        const int idx = order[i];
        if (suppressed[idx])
            continue;
        keep.push_back(idx);
        for (size_t j = i + 1; j < order.size(); ++j) {
            const int other = order[j];
            if (suppressed[other])
                continue;
            const float x1 = std::max(dets[idx][0], dets[other][0]);
            const float y1 = std::max(dets[idx][1], dets[other][1]);
            const float x2 = std::min(dets[idx][2], dets[other][2]);
            const float y2 = std::min(dets[idx][3], dets[other][3]);
            const float inter = std::max(0.f, x2 - x1) * std::max(0.f, y2 - y1);
            const float areaA = (dets[idx][2] - dets[idx][0]) * (dets[idx][3] - dets[idx][1]);
            const float areaB = (dets[other][2] - dets[other][0]) * (dets[other][3] - dets[other][1]);
            if (areaA + areaB - inter > 0 && inter / (areaA + areaB - inter) > iouThreshold)
                suppressed[other] = true;
        }
    }
    return keep;
}

namespace {

inline double srgbToLinear(double c)
{
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}
inline double linearToSrgb(double c)
{
    return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}
inline double fxyz(double t)
{
    return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16.0 / 116.0;
}
inline double finv(double t)
{
    const double t3 = t * t * t;
    return t3 > 0.008856 ? t3 : (t - 16.0 / 116.0) / 7.787;
}

} // namespace

void rgbToLab(const float *rgb, float *lab)
{
    const double r = srgbToLinear(std::clamp(rgb[0], 0.f, 1.f));
    const double g = srgbToLinear(std::clamp(rgb[1], 0.f, 1.f));
    const double b = srgbToLinear(std::clamp(rgb[2], 0.f, 1.f));
    const double X = (0.412453 * r + 0.357580 * g + 0.180423 * b) / 0.95047;
    const double Y = (0.212671 * r + 0.715160 * g + 0.072169 * b);
    const double Z = (0.019334 * r + 0.119193 * g + 0.950227 * b) / 1.08883;
    const double fx = fxyz(X), fy = fxyz(Y), fz = fxyz(Z);
    lab[0] = float(116.0 * fy - 16.0);
    lab[1] = float(500.0 * (fx - fy));
    lab[2] = float(200.0 * (fy - fz));
}

void rgbToLabU8(const uchar *rgb, float *lab)
{
    // 建表中间值与 rgbToLab 的调用链逐位同源：生产方喂的都是 `float(byte)/255.0f`
    // 再提升 double 进 srgbToLinear，查表版必须复刻同一条转换链才逐位一致。
    static const std::array<double, 256> lut = [] {
        std::array<double, 256> t;
        for (int k = 0; k < 256; ++k)
            t[size_t(k)] = srgbToLinear(double(float(k) / 255.0f));
        return t;
    }();
    const double r = lut[rgb[0]];
    const double g = lut[rgb[1]];
    const double b = lut[rgb[2]];
    const double X = (0.412453 * r + 0.357580 * g + 0.180423 * b) / 0.95047;
    const double Y = (0.212671 * r + 0.715160 * g + 0.072169 * b);
    const double Z = (0.019334 * r + 0.119193 * g + 0.950227 * b) / 1.08883;
    const double fx = fxyz(X), fy = fxyz(Y), fz = fxyz(Z);
    lab[0] = float(116.0 * fy - 16.0);
    lab[1] = float(500.0 * (fx - fy));
    lab[2] = float(200.0 * (fy - fz));
}

void labToRgb(const float *lab, float *rgb)
{
    const double L = lab[0], a = lab[1], b = lab[2];
    const double fy = (L + 16.0) / 116.0;
    const double fx = fy + a / 500.0;
    const double fz = fy - b / 200.0;
    const double X = finv(fx) * 0.95047;
    const double Y = finv(fy);
    const double Z = finv(fz) * 1.08883;
    const double rl = 3.2404542 * X - 1.5371385 * Y - 0.4985314 * Z;
    const double gl = -0.9692660 * X + 1.8760108 * Y + 0.0415560 * Z;
    const double bl = 0.0556434 * X - 0.2040259 * Y + 1.0572252 * Z;
    rgb[0] = float(std::clamp(linearToSrgb(rl), 0.0, 1.0));
    rgb[1] = float(std::clamp(linearToSrgb(gl), 0.0, 1.0));
    rgb[2] = float(std::clamp(linearToSrgb(bl), 0.0, 1.0));
}

} // namespace superres
