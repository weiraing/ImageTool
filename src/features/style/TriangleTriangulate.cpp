#include "features/style/TriangleTriangulate.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include <delaunator-header-only.hpp>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace triangleart {
namespace {

struct Edge {
    int a = 0;
    int b = 0;
};

struct CircleTriangle {
    int n[3] = {0, 0, 0};
    Edge e[3];
    double cx = 0.0;
    double cy = 0.0;
    double radius = -1.0;
};

bool near(double a, double b)
{
    return std::abs(a - b) < 0.0001;
}

bool edgeEq(const Edge &e, const Edge &o, const std::vector<TriPoint> &pts)
{
    const TriPoint &a0 = pts[size_t(e.a)];
    const TriPoint &a1 = pts[size_t(e.b)];
    const TriPoint &b0 = pts[size_t(o.a)];
    const TriPoint &b1 = pts[size_t(o.b)];
    return (near(a0.x, b0.x) && near(a0.y, b0.y)
            && near(a1.x, b1.x) && near(a1.y, b1.y))
        || (near(a0.x, b1.x) && near(a0.y, b1.y)
            && near(a1.x, b0.x) && near(a1.y, b0.y));
}

CircleTriangle makeTriangle(int a, int b, int c, const std::vector<TriPoint> &pts)
{
    CircleTriangle t;
    t.n[0] = a; t.n[1] = b; t.n[2] = c;
    t.e[0] = {a, b}; t.e[1] = {b, c}; t.e[2] = {c, a};
    const TriPoint &p0 = pts[size_t(a)];
    const TriPoint &p1 = pts[size_t(b)];
    const TriPoint &p2 = pts[size_t(c)];
    const double ax = p1.x - p0.x, ay = p1.y - p0.y;
    const double bx = p2.x - p0.x, by = p2.y - p0.y;
    const double den = 2.0 * (ax * by - ay * bx);
    if (std::abs(den) < 1e-12)
        return t;
    const double s = 1.0 / den;
    const double m = p1.x * p1.x - p0.x * p0.x + p1.y * p1.y - p0.y * p0.y;
    const double u = p2.x * p2.x - p0.x * p0.x + p2.y * p2.y - p0.y * p0.y;
    t.cx = ((p2.y - p0.y) * m + (p0.y - p1.y) * u) * s;
    t.cy = ((p0.x - p2.x) * m + (p1.x - p0.x) * u) * s;
    const double dx = p0.x - t.cx, dy = p0.y - t.cy;
    t.radius = dx * dx + dy * dy;
    return t;
}

std::vector<TriPoint> withCorners(const std::vector<TriPoint> &points,
                                  int width, int height)
{
    std::vector<TriPoint> all;
    all.reserve(points.size() + 4);
    all.push_back({0.0, 0.0});
    all.push_back({double(width), 0.0});
    all.push_back({double(width), double(height)});
    all.push_back({0.0, double(height)});
    all.insert(all.end(), points.begin(), points.end());
    return all;
}

} // namespace

std::vector<TriIndex> triangulateBowyer(const std::vector<TriPoint> &points,
                                        int width, int height)
{
    if (width < 1 || height < 1)
        return {};
    const std::vector<TriPoint> all = withCorners(points, width, height);
    std::vector<CircleTriangle> tris;
    tris.push_back(makeTriangle(0, 1, 2, all));
    tris.push_back(makeTriangle(0, 2, 3, all));

    for (size_t pi = 4; pi < all.size(); ++pi) {
        const TriPoint &p = all[pi];
        std::vector<Edge> edges;
        std::vector<CircleTriangle> keep;
        for (const CircleTriangle &t : tris) {
            const double dx = t.cx - p.x, dy = t.cy - p.y;
            if (t.radius >= 0.0 && dx * dx + dy * dy < t.radius) {
                edges.push_back(t.e[0]);
                edges.push_back(t.e[1]);
                edges.push_back(t.e[2]);
            } else {
                keep.push_back(t);
            }
        }
        std::vector<Edge> polygon;
        for (const Edge &e : edges) {
            bool duplicate = false;
            for (size_t j = 0; j < polygon.size(); ++j) {
                if (edgeEq(e, polygon[j], all)) {
                    polygon.erase(polygon.begin() + long(j));
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate)
                polygon.push_back(e);
        }
        for (const Edge &e : polygon)
            keep.push_back(makeTriangle(e.a, e.b, int(pi), all));
        tris.swap(keep);
    }

    std::vector<TriIndex> out;
    out.reserve(tris.size());
    for (const CircleTriangle &t : tris)
        out.push_back({t.n[0], t.n[1], t.n[2]});
    return out;
}

std::vector<TriIndex> triangulateDelaunator(const std::vector<TriPoint> &points,
                                            int width, int height)
{
    if (width < 1 || height < 1)
        return {};
    const std::vector<TriPoint> all = withCorners(points, width, height);
    std::vector<double> coords;
    coords.reserve(all.size() * 2);
    for (const TriPoint &p : all) {
        coords.push_back(p.x);
        coords.push_back(p.y);
    }
    const delaunator::Delaunator d(coords);
    std::vector<TriIndex> out;
    out.reserve(d.triangles.size() / 3);
    for (size_t i = 0; i + 2 < d.triangles.size(); i += 3) {
        out.push_back({int(d.triangles[i]), int(d.triangles[i + 1]),
                       int(d.triangles[i + 2])});
    }
    return out;
}

} // namespace triangleart
