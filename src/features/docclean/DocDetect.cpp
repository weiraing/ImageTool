#include "features/docclean/DocDetect.h"

#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace algo {

namespace {

bool homography4(const QPointF s[4], const QPointF d[4], double H[9])
{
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

// 输出尺寸仍然等于原图。矩形选区时外接矩形即选区，等价于「框外全白」。
// ⚠️ 两条模式共用同一套透视拉直，四角拖动在留白态一样有效，只是画布不同。
QImage perspectiveCorrectLeaveBlank(const QImage &src, const QPolygonF &quad, QRgb bg)
{
    if (src.isNull() || quad.size() != 4)
        return src;
    const QPointF q0 = quad[0], q1 = quad[1], q2 = quad[2], q3 = quad[3];
    const double w = std::max({QLineF(q0, q1).length(), QLineF(q3, q2).length()});
    const double h = std::max({QLineF(q0, q3).length(), QLineF(q1, q2).length()});
    if (w < 8 || h < 8)
        return src;
    QImage straight = perspectiveCorrect(src, quad);
    // perspectiveCorrect 在单应矩阵解不出来时原样返回 src —— 别把整张原图缩到选区里。
    if (straight.width() != int(w) || straight.height() != int(h))
        return src;
    const QRectF target = quad.boundingRect().intersected(QRectF(src.rect()));
    if (target.width() < 8 || target.height() < 8)
        return src;
    QImage out(src.size(), QImage::Format_ARGB32);
    out.fill(bg);
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::Antialiasing, true);
    // 选区外严格留白：倾斜四边形的外接矩形四角三角区也在选区外，必须保持底色。
    QPainterPath clip;
    clip.addPolygon(quad);
    p.setClipPath(clip);
    p.drawImage(target, straight, QRectF(straight.rect()));
    p.end();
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
