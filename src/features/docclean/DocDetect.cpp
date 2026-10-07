#include "features/docclean/DocDetect.h"

#include "core/image/GrayUtils.h"

#include <QPainter>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace algo {

namespace {

struct Pt { double x, y; };

double cross(const Pt &o, const Pt &a, const Pt &b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

std::vector<Pt> convexHull(std::vector<Pt> pts)
{
    std::sort(pts.begin(), pts.end(), [](const Pt &a, const Pt &b) {
        return a.x < b.x || (a.x == b.x && a.y < b.y);
    });
    pts.erase(std::unique(pts.begin(), pts.end(), [](const Pt &a, const Pt &b) {
        return a.x == b.x && a.y == b.y;
    }), pts.end());
    if (pts.size() < 3)
        return pts;
    std::vector<Pt> hull(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(hull[k - 2], hull[k - 1], pts[i]) <= 0)
            --k;
        hull[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, lower = k + 1; i-- > 0;) {
        while (k >= lower && cross(hull[k - 2], hull[k - 1], pts[i]) <= 0)
            --k;
        hull[k++] = pts[i];
    }
    hull.resize(k - 1);
    return hull;
}

// 求凸包面积最大的内接四边形（即文档四角）
std::vector<Pt> maxAreaQuad(const std::vector<Pt> &hull)
{
    const int n = int(hull.size());
    // 采样降点数，控制 O(n^3) 规模
    const int step = std::max(1, n / 110);
    std::vector<Pt> pts;
    for (int i = 0; i < n; i += step)
        pts.push_back(hull[i]);
    const int m = int(pts.size());
    if (m < 4)
        return pts;

    double best = -1;
    std::vector<Pt> quad;
    for (int i = 0; i < m; ++i) {
        for (int j = i + 1; j < m; ++j) {
            double maxPos = 0, maxNeg = 0;
            int a = -1, b = -1;
            for (int k = 0; k < m; ++k) {
                if (k == i || k == j)
                    continue;
                const double c = cross(pts[i], pts[j], pts[k]);
                if (c > maxPos) { maxPos = c; a = k; }
                if (-c > maxNeg) { maxNeg = -c; b = k; }
            }
            if (a < 0 || b < 0)
                continue;
            const double area = maxPos + maxNeg;
            if (area > best) {
                best = area;
                quad = {pts[i], pts[a], pts[j], pts[b]};
            }
        }
    }
    return quad;
}

// 按 左上/右上/右下/左下 排序
QPolygonF orderCorners(std::vector<Pt> q)
{
    QVector<QPointF> pts;
    for (const Pt &p : q)
        pts << QPointF(p.x, p.y);
    QPointF c(0, 0);
    for (const QPointF &p : pts)
        c += p;
    c /= 4.0;
    std::sort(pts.begin(), pts.end(), [&](const QPointF &a, const QPointF &b) {
        return std::atan2(a.y() - c.y(), a.x() - c.x())
             < std::atan2(b.y() - c.y(), b.x() - c.x());
    });
    int tlIdx = int(std::min_element(pts.begin(), pts.end(), [](const QPointF &a, const QPointF &b) {
        return a.x() + a.y() < b.x() + b.y();
    }) - pts.begin());
    std::rotate(pts.begin(), pts.begin() + tlIdx, pts.begin() + 4);
    if (pts[1].x() < pts[3].x())
        std::swap(pts[1], pts[3]);
    QPolygonF out;
    for (const QPointF &p : pts)
        out << p;
    return out;
}

} // namespace

QPolygonF detectCorners(const QImage &src, const DetectOptions &opt)
{
    if (src.isNull())
        return {};

    // 缩放加速：快速模式缩得更小、用最近邻；精确模式保留更多细节、平滑采样
    const double maxDim = opt.fast ? 480.0 : 960.0;
    const Qt::TransformationMode mode =
        opt.fast ? Qt::FastTransformation : Qt::SmoothTransformation;
    const double scale = std::min(1.0, maxDim / std::max(src.width(), src.height()));
    QImage small = scale < 1.0
        ? src.scaled(QSize(int(src.width() * scale), int(src.height() * scale)),
                     Qt::KeepAspectRatio, mode)
        : src;

    GrayBuf g = toGray(small);
    // sigma -> 平滑半径：1.8 对应半径 5，范围 1..9
    const int blurRadius = std::clamp(int(opt.sigma * 2.5 + 0.5), 1, 9);
    boxBlur(g, blurRadius);
    const float thr = otsuThreshold(g);

    // 纸面掩码（亮于阈值为纸）
    std::vector<uint8_t> mask(size_t(g.w) * g.h);
    int bright = 0;
    for (size_t i = 0; i < g.d.size(); ++i) {
        mask[i] = g.d[i] > thr ? 1 : 0;
        bright += mask[i];
    }
    const double ratio = double(bright) / g.d.size();
    if (ratio < 0.08 || ratio > 0.97)
        return {}; // 对比过低或整幅过亮，检测不可信

    // 最大连通域（BFS）
    std::vector<int32_t> label(mask.size(), -1);
    int bestComp = -1, bestSize = 0;
    std::vector<int32_t> stack;
    int compCount = 0;
    std::vector<std::pair<int, int>> compBox; // minX*? 记录每域外接框与点数
    std::vector<int> compSize;
    for (size_t start = 0; start < mask.size(); ++start) {
        if (!mask[start] || label[start] >= 0)
            continue;
        const int id = compCount++;
        stack.clear();
        stack.push_back(int(start));
        label[start] = id;
        int size = 0;
        int minX = g.w, minY = g.h, maxX = 0, maxY = 0;
        while (!stack.empty()) {
            const int idx = stack.back();
            stack.pop_back();
            const int x = idx % g.w, y = idx / g.w;
            minX = std::min(minX, x); maxX = std::max(maxX, x);
            minY = std::min(minY, y); maxY = std::max(maxY, y);
            ++size;
            const int nb[4] = {x > 0 ? idx - 1 : -1, x < g.w - 1 ? idx + 1 : -1,
                               y > 0 ? idx - g.w : -1, y < g.h - 1 ? idx + g.w : -1};
            for (int n = 0; n < 4; ++n) {
                const int j = nb[n];
                if (j >= 0 && mask[j] && label[j] < 0) {
                    label[j] = id;
                    stack.push_back(j);
                }
            }
        }
        compSize.push_back(size);
        compBox.push_back({minX, minY}); // 占位，实际用 size 判断
        if (size > bestSize) { bestSize = size; bestComp = id; }
        if (compSize.size() > 64)
            break; // 只需前几个大域
    }
    if (bestComp < 0 || bestSize < g.w * g.h / 40)
        return {};

    // 收集边界点（域内且 4 邻域有非域像素），隔点采样
    std::vector<Pt> boundary;
    for (int y = 0; y < g.h; ++y) {
        for (int x = 0; x < g.w; ++x) {
            const size_t idx = size_t(y) * g.w + x;
            if (label[idx] != bestComp)
                continue;
            bool edge = (x == 0 || y == 0 || x == g.w - 1 || y == g.h - 1)
                || label[idx - 1] != bestComp || label[idx + 1] != bestComp
                || label[idx - g.w] != bestComp || label[idx + g.w] != bestComp;
            if (edge && ((x ^ y) & 1) == 0)
                boundary.push_back({double(x), double(y)});
        }
    }
    if (boundary.size() < 16)
        return {};

    std::vector<Pt> hull = convexHull(std::move(boundary));
    if (hull.size() < 4)
        return {};
    std::vector<Pt> quad = maxAreaQuad(hull);
    if (quad.size() != 4)
        return {};

    QPolygonF result = orderCorners(std::move(quad));
    // 面积合理性检查（鞋带公式）
    double quadArea = 0;
    for (int i = 0; i < 4; ++i) {
        const QPointF &a = result[i], &b = result[(i + 1) % 4];
        quadArea += a.x() * b.y() - b.x() * a.y();
    }
    quadArea = std::abs(quadArea) / 2.0;
    if (quadArea < g.w * g.h / 50.0)
        return {};

    QPolygonF full;
    for (const QPointF &p : result)
        full << QPointF(p.x() / scale, p.y() / scale);
    return full;
}

namespace {

// 求 4 点单应矩阵 src(4)->dst(4)，返回 3x3 行主序
bool homography4(const QPointF s[4], const QPointF d[4], double H[9])
{
    // 解 8x8 线性方程组 A h = b
    double A[8][8], b[8];
    std::memset(A, 0, sizeof(A));
    std::memset(b, 0, sizeof(b));
    for (int i = 0; i < 4; ++i) {
        const double x = s[i].x(), y = s[i].y(), u = d[i].x(), v = d[i].y();
        const int r1 = 2 * i, r2 = 2 * i + 1;
        A[r1][0] = x; A[r1][1] = y; A[r1][2] = 1;
        A[r1][6] = -u * x; A[r1][7] = -u * y;
        b[r1] = u;
        A[r2][3] = x; A[r2][4] = y; A[r2][5] = 1;
        A[r2][6] = -v * x; A[r2][7] = -v * y;
        b[r2] = v;
    }
    // 高斯消元
    for (int col = 0; col < 8; ++col) {
        int piv = col;
        for (int r = col + 1; r < 8; ++r)
            if (std::abs(A[r][col]) > std::abs(A[piv][col]))
                piv = r;
        if (std::abs(A[piv][col]) < 1e-12)
            return false;
        if (piv != col) {
            for (int c2 = 0; c2 < 8; ++c2)
                std::swap(A[col][c2], A[piv][c2]);
            std::swap(b[col], b[piv]);
        }
        for (int r = col + 1; r < 8; ++r) {
            const double f = A[r][col] / A[col][col];
            for (int c2 = col; c2 < 8; ++c2)
                A[r][c2] -= f * A[col][c2];
            b[r] -= f * b[col];
        }
    }
    double x[8];
    for (int r = 7; r >= 0; --r) {
        double s2 = b[r];
        for (int c2 = r + 1; c2 < 8; ++c2)
            s2 -= A[r][c2] * x[c2];
        x[r] = s2 / A[r][r];
    }
    H[0] = x[0]; H[1] = x[1]; H[2] = x[2];
    H[3] = x[3]; H[4] = x[4]; H[5] = x[5];
    H[6] = x[6]; H[7] = x[7]; H[8] = 1.0;
    return true;
}

} // namespace

QImage perspectiveCorrect(const QImage &src, const QPolygonF &quad)
{
    if (quad.size() != 4)
        return src;
    const QPointF q0 = quad[0], q1 = quad[1], q2 = quad[2], q3 = quad[3];
    const double w = std::max({QLineF(q0, q1).length(), QLineF(q3, q2).length()});
    const double h = std::max({QLineF(q0, q3).length(), QLineF(q1, q2).length()});
    if (w < 8 || h < 8)
        return src;

    QImage rgb = src.convertToFormat(QImage::Format_RGB32);
    QPointF dst[4] = {QPointF(0, 0), QPointF(w - 1, 0), QPointF(w - 1, h - 1), QPointF(0, h - 1)};
    QPointF srcPts[4] = {q0, q1, q2, q3};
    double H[9];
    // 目标矩形 -> 原图四边形
    if (!homography4(dst, srcPts, H))
        return src;

    const int W = int(w), Hh = int(h);
    QImage out(W, Hh, QImage::Format_RGB32);
    for (int y = 0; y < Hh; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < W; ++x) {
            const double X = x, Y = y;
            const double den = H[6] * X + H[7] * Y + H[8];
            if (std::abs(den) < 1e-12) {
                line[x] = qRgb(255, 255, 255);
                continue;
            }
            const double sx = (H[0] * X + H[1] * Y + H[2]) / den;
            const double sy = (H[3] * X + H[4] * Y + H[5]) / den;
            if (sx < 0 || sy < 0 || sx > rgb.width() - 1 || sy > rgb.height() - 1) {
                line[x] = qRgb(255, 255, 255);
                continue;
            }
            const int x0 = int(sx), y0 = int(sy);
            const int x1 = std::min(x0 + 1, rgb.width() - 1);
            const int y1 = std::min(y0 + 1, rgb.height() - 1);
            const double fx = sx - x0, fy = sy - y0;
            const QRgb *row0 = reinterpret_cast<const QRgb *>(rgb.constScanLine(y0));
            const QRgb *row1 = reinterpret_cast<const QRgb *>(rgb.constScanLine(y1));
            const QRgb p00 = row0[x0], p10 = row0[x1], p01 = row1[x0], p11 = row1[x1];
            const auto mix = [](int a, int b, double t) { return a + (b - a) * t; };
            line[x] = qRgb(
                int(mix(mix(qRed(p00), qRed(p10), fx), mix(qRed(p01), qRed(p11), fx), fy)),
                int(mix(mix(qGreen(p00), qGreen(p10), fx), mix(qGreen(p01), qGreen(p11), fx), fy)),
                int(mix(mix(qBlue(p00), qBlue(p10), fx), mix(qBlue(p01), qBlue(p11), fx), fy)));
        }
    }
    return out;
}

QImage cropRect(const QImage &src, const QRectF &rect)
{
    QRect r = rect.toAlignedRect().normalized().intersected(src.rect());
    if (r.isEmpty())
        return src;
    return src.copy(r);
}

QImage cropRectLeaveBlank(const QImage &src, const QRectF &rect, QRgb bg)
{
    QRect r = rect.toAlignedRect().normalized().intersected(src.rect());
    if (r.isEmpty())
        return src;
    QImage out(src.size(), QImage::Format_ARGB32);
    out.fill(bg);
    QPainter p(&out);
    p.drawImage(r, src, r);
    p.end();
    return out;
}

}
