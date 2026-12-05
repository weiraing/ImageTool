#include "features/seam/FaceDetector.h"

#include <QByteArray>
#include <QFile>
#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <cstring>

static void initSeamResources()
{
    Q_INIT_RESOURCE(seamdata);
}

namespace seam {
namespace {

struct Cascade {
    QVector<qint8> codes;
    QVector<float> pred;
    QVector<float> threshold;
    int depth = 0;
    int depthPow = 0;
    int treeNum = 0;
};

quint32 le32(const uchar *p)
{
    return quint32(p[0]) | (quint32(p[1]) << 8) | (quint32(p[2]) << 16) |
           (quint32(p[3]) << 24);
}

float asFloat(quint32 v)
{
    float f = 0.0f;
    std::memcpy(&f, &v, sizeof(f));
    return f;
}

Cascade unpackCascade()
{
    Cascade c;
    QFile file(QStringLiteral(":/seam/facefinder"));
    if (!file.open(QIODevice::ReadOnly))
        return c;
    const QByteArray bytes = file.readAll();
    if (bytes.size() < 16)
        return c;
    const uchar *p = reinterpret_cast<const uchar *>(bytes.constData());
    const int depth = int(le32(p + 8));
    c.treeNum = int(le32(p + 12));
    if (depth <= 0 || depth > 16 || c.treeNum <= 0)
        return c;
    c.depth = depth;
    c.depthPow = 1 << depth;
    const int stride = 4 * c.depthPow;
    if (bytes.size() < 16 + stride * c.treeNum + 4 * c.treeNum)
        return c;
    c.codes.reserve(stride * c.treeNum);
    c.pred.reserve(c.depthPow * c.treeNum);
    c.threshold.reserve(c.treeNum);
    int pos = 16;
    for (int t = 0; t < c.treeNum; ++t) {
        for (int i = 0; i < 4; ++i)
            c.codes.append(0);
        for (int i = 4; i < stride; ++i)
            c.codes.append(qint8(bytes.at(pos++)));
        for (int i = 0; i < c.depthPow; ++i) {
            c.pred.append(asFloat(le32(p + pos)));
            pos += 4;
        }
        c.threshold.append(asFloat(le32(p + pos)));
        pos += 4;
    }
    return c;
}

const Cascade &cascade()
{
    static const Cascade c = unpackCascade();
    return c;
}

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

float classifyRegion(int r, int c, int s, int depthPow,
                     const QVector<uchar> &pixels, int dim)
{
    const Cascade &cas = cascade();
    if (cas.treeNum <= 0)
        return 0.0f;
    r *= 256;
    c *= 256;
    const int size = pixels.size();
    int root = 0;
    float out = 0.0f;
    for (int i = 0; i < cas.treeNum; ++i) {
        int idx = 1;
        for (int j = 0; j < cas.depth; ++j) {
            const int base = root + 4 * idx;
            const int x1 = qBound(0, ((r + int(cas.codes[base]) * s) >> 8) * dim +
                                         ((c + int(cas.codes[base + 1]) * s) >> 8),
                                  size - 1);
            const int x2 = qBound(0, ((r + int(cas.codes[base + 2]) * s) >> 8) * dim +
                                         ((c + int(cas.codes[base + 3]) * s) >> 8),
                                  size - 1);
            idx = 2 * idx + (pixels[x1] <= pixels[x2] ? 1 : 0);
        }
        out += cas.pred[depthPow * i + idx - depthPow];
        if (out <= cas.threshold[i])
            return -1.0f;
        root += 4 * depthPow;
    }
    return out - cas.threshold[cas.treeNum - 1];
}

float classifyRotatedRegion(int r, int c, int s, int depthPow, double angle,
                            int rows, int cols, const QVector<uchar> &pixels, int dim)
{
    static const int kCos[] = {256, 251, 236, 212, 181, 142, 97, 49, 0, -49, -97, -142,
                               -181, -212, -236, -251, -256, -251, -236, -212, -181, -142,
                               -97, -49, 0, 49, 97, 142, 181, 212, 236, 251, 256};
    static const int kSin[] = {0, 49, 97, 142, 181, 212, 236, 251, 256, 251, 236, 212,
                               181, 142, 97, 49, 0, -49, -97, -142, -181, -212, -236, -251,
                               -256, -251, -236, -212, -181, -142, -97, -49, 0};
    const Cascade &cas = cascade();
    if (cas.treeNum <= 0)
        return 0.0f;
    const int ai = qBound(0, int(32.0 * angle), 32);
    const int qsin = s * kSin[ai];
    const int qcos = s * kCos[ai];
    const int size = pixels.size();
    int root = 0;
    float out = 0.0f;
    for (int i = 0; i < cas.treeNum; ++i) {
        int idx = 1;
        for (int j = 0; j < cas.depth; ++j) {
            const int base = root + 4 * idx;
            const int rr = (65536 * r + qcos * cas.codes[base] -
                            qsin * cas.codes[base + 1]) >> 16;
            const int cc = (65536 * c + qsin * cas.codes[base] +
                            qcos * cas.codes[base + 1]) >> 16;
            const int r1 = std::abs(qBound(0, rr, rows - 1));
            const int c1 = std::abs(qBound(0, cc, rows - 1));
            const int rr2 = (65536 * r + qcos * cas.codes[base + 2] -
                             qsin * cas.codes[base + 3]) >> 16;
            const int cc2 = (65536 * c + qsin * cas.codes[base + 2] +
                             qcos * cas.codes[base + 3]) >> 16;
            const int r2 = std::abs(qBound(0, rr2, rows - 1));
            const int c2 = std::abs(qBound(0, cc2, rows - 1));
            idx = 2 * idx + (pixels[qBound(0, r1 * dim + c1, size - 1)] <=
                                     pixels[qBound(0, r2 * dim + c2, size - 1)]
                                 ? 1 : 0);
        }
        out += cas.pred[depthPow * i + idx - depthPow];
        if (out <= cas.threshold[i])
            return -1.0f;
        root += 4 * depthPow;
    }
    (void)cols;
    return out - cas.threshold[cas.treeNum - 1];
}

double iou(const FaceDetection &a, const FaceDetection &b)
{
    const double sa = a.scale, sb = b.scale;
    const double overRow = std::max(0.0, std::min(a.row + sa / 2, b.row + sb / 2) -
                                           std::max(a.row - sa / 2, b.row - sb / 2));
    const double overCol = std::max(0.0, std::min(a.col + sa / 2, b.col + sb / 2) -
                                           std::max(a.col - sa / 2, b.col - sb / 2));
    const double over = overRow * overCol;
    return over / (sa * sa + sb * sb - over);
}

} // namespace

QVector<FaceDetection> detectFacesPigo(const QImage &src, int minSize, int maxSize,
                                       double shiftFactor, double scaleFactor,
                                       double angle, bool *ok)
{
    if (ok)
        *ok = false;
    initSeamResources();
    const Cascade &cas = cascade();
    if (cas.treeNum <= 0 || src.isNull() || minSize <= 0 || maxSize < minSize)
        return {};
    const QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const QVector<uchar> grayPixels = grayscale(img);
    const int rows = img.height(), cols = img.width();
    const int depthPow = cas.depthPow;
    QVector<FaceDetection> dets;
    double faceAngle = angle;
    for (int scale = minSize; scale <= maxSize;) {
        const int step = std::max(int(shiftFactor * scale), 1);
        const int offset = scale / 2 + 1;
        for (int r = offset; r <= rows - offset; r += step) {
            for (int c = offset; c <= cols - offset; c += step) {
                const float q = faceAngle > 0.0
                                    ? classifyRotatedRegion(r, c, scale, depthPow, faceAngle,
                                                            rows, cols, grayPixels, cols)
                                    : classifyRegion(r, c, scale, depthPow, grayPixels, cols);
                if (q > 0.0f)
                    dets.append({r, c, scale, q});
            }
        }
        scale = int(double(scale) + std::max(2.0, double(scale) * (scaleFactor - 1.0)));
    }
    if (ok)
        *ok = true;
    std::sort(dets.begin(), dets.end(),
              [](const FaceDetection &a, const FaceDetection &b) { return a.q < b.q; });

    QVector<FaceDetection> clusters;
    QVector<bool> assigned(dets.size(), false);
    for (int i = 0; i < dets.size(); ++i) {
        if (assigned[i])
            continue;
        int r = 0, c = 0, s = 0, n = 0;
        float q = 0.0f;
        for (int j = 0; j < dets.size(); ++j) {
            if (iou(dets[i], dets[j]) <= 0.1)
                continue;
            assigned[j] = true;
            r += dets[j].row;
            c += dets[j].col;
            s += dets[j].scale;
            q += dets[j].q;
            ++n;
        }
        if (n > 0)
            clusters.append({r / n, c / n, s / n, q});
    }
    return clusters;
}

} // namespace seam
