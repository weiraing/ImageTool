#include "features/idphoto/IdMatting.h"

#include "features/superres/Onnx.h"
#include "features/superres/Pipelines.h"
#include "features/superres/SuperRes.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <queue>
#include <vector>

namespace algo {

namespace {

inline int colorDist2(QRgb a, QRgb b)
{
    const int dr = qRed(a) - qRed(b);
    const int dg = qGreen(a) - qGreen(b);
    const int db = qBlue(a) - qBlue(b);
    return dr * dr + dg * dg + db * db;
}

void morphMask(std::vector<uchar> &mask, int w, int h, int radius, bool erode)
{
    if (radius <= 0 || mask.empty())
        return;
    std::vector<uchar> tmp(size_t(w) * h);
    const uchar keep = erode ? 255 : 0;
    const uchar flip = erode ? 0 : 255;
    for (int y = 0; y < h; ++y) {
        uchar *out = tmp.data() + size_t(y) * w;
        const uchar *in = mask.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(0, x - radius);
            const int x1 = std::min(w - 1, x + radius);
            uchar v = keep;
            for (int i = x0; i <= x1; ++i) {
                if (in[i] == flip) {
                    v = flip;
                    break;
                }
            }
            out[x] = v;
        }
    }
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            const int y0 = std::max(0, y - radius);
            const int y1 = std::min(h - 1, y + radius);
            uchar v = keep;
            for (int i = y0; i <= y1; ++i) {
                if (tmp[size_t(i) * w + x] == flip) {
                    v = flip;
                    break;
                }
            }
            mask[size_t(y) * w + x] = v;
        }
    }
}

// 盒式模糊 alpha 边缘（可分离）：fg 内部邻域全是 255 不受影响，只有边界被抹开。
void blurAlpha(std::vector<uchar> &alpha, int w, int h, int radius)
{
    if (radius <= 0 || alpha.empty())
        return;
    std::vector<int> sum(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        int run = 0;
        const uchar *in = alpha.data() + size_t(y) * w;
        int *out = sum.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            run += in[x];
            out[x] = run;
        }
    }
    std::vector<uchar> tmp(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        const int *row = sum.data() + size_t(y) * w;
        uchar *out = tmp.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(0, x - radius);
            const int x1 = std::min(w - 1, x + radius);
            const int cnt = x1 - x0 + 1;
            const int total = row[x1] - (x0 > 0 ? row[x0 - 1] : 0);
            out[x] = uchar((total + cnt / 2) / cnt);
        }
    }
    for (int x = 0; x < w; ++x) {
        int run = 0;
        std::vector<int> col(h);
        for (int y = 0; y < h; ++y) {
            run += tmp[size_t(y) * w + x];
            col[y] = run;
        }
        for (int y = 0; y < h; ++y) {
            const int y0 = std::max(0, y - radius);
            const int y1 = std::min(h - 1, y + radius);
            const int cnt = y1 - y0 + 1;
            const int total = col[y1] - (y0 > 0 ? col[y0 - 1] : 0);
            alpha[size_t(y) * w + x] = uchar((total + cnt / 2) / cnt);
        }
    }
}

} // namespace

QImage cutoutColorKey(const QImage &src, const MattingParams &p)
{
    if (src.isNull())
        return {};
    QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = img.height();
    if (w < 3 || h < 3)
        return img;

    // 参考色：四边像素的**中位数**。证件照大多背景占满四边，中位数对「主体顶到边界」
    // 证件照边界均值 (203,205,203)、泛洪只吃到 2 个像素即兜底；中位数 (255,255,255) 正常铺开）。
    std::vector<uchar> rs, gs, bs;
    rs.reserve(size_t(2) * (w + h));
    gs.reserve(rs.size());
    bs.reserve(rs.size());
    const auto acc = [&](QRgb c) {
        rs.push_back(uchar(qRed(c)));
        gs.push_back(uchar(qGreen(c)));
        bs.push_back(uchar(qBlue(c)));
    };
    const QRgb *l0 = reinterpret_cast<const QRgb *>(img.constScanLine(0));
    const QRgb *l1 = reinterpret_cast<const QRgb *>(img.constScanLine(h - 1));
    for (int x = 0; x < w; ++x) {
        acc(l0[x]);
        acc(l1[x]);
    }
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        acc(row[0]);
        acc(row[w - 1]);
    }
    const auto median = [](std::vector<uchar> &v) {
        const size_t n = v.size() / 2;
        std::nth_element(v.begin(), v.begin() + long(n), v.end());
        return int(v[n]);
    };
    const QRgb ref = qRgb(median(rs), median(gs), median(bs));

    const int tol2 = p.tolerance * p.tolerance * 3;
    const int local2 = tol2 / 4;
    const int drift2 = int(tol2 * 2.56);
    std::vector<uchar> bg(size_t(w) * h, 0);
    std::queue<int> queue;
    const auto push = [&](int x, int y) {
        uchar &flag = bg[size_t(y) * w + x];
        if (flag)
            return;
        flag = 1;
        queue.push(y * w + x);
    };
    for (int x = 0; x < w; ++x) {
        if (colorDist2(l0[x], ref) < tol2)
            push(x, 0);
        if (colorDist2(l1[x], ref) < tol2)
            push(x, h - 1);
    }
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        if (colorDist2(row[0], ref) < tol2)
            push(0, y);
        if (colorDist2(row[w - 1], ref) < tol2)
            push(w - 1, y);
    }
    while (!queue.empty()) {
        const int idx = queue.front();
        queue.pop();
        const int x = idx % w;
        const int y = idx / w;
        const QRgb c = reinterpret_cast<const QRgb *>(img.constScanLine(y))[x];
        const QRgb *up = y > 0 ? reinterpret_cast<const QRgb *>(img.constScanLine(y - 1)) : nullptr;
        const QRgb *down = y < h - 1 ? reinterpret_cast<const QRgb *>(img.constScanLine(y + 1)) : nullptr;
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        // 经局部判据入队的候选必须离参考色仍在漂移上限内（见 drift2 注释）
        const auto joinable = [&](QRgb n) {
            return colorDist2(n, c) < local2 && colorDist2(n, ref) < drift2;
        };
        if (x > 0 && !bg[size_t(y) * w + x - 1] && joinable(row[x - 1]))
            push(x - 1, y);
        if (x < w - 1 && !bg[size_t(y) * w + x + 1] && joinable(row[x + 1]))
            push(x + 1, y);
        if (up && !bg[size_t(y - 1) * w + x] && joinable(up[x]))
            push(x, y - 1);
        if (down && !bg[size_t(y + 1) * w + x] && joinable(down[x]))
            push(x, y + 1);
    }

    // 兜底：几乎全部被标成背景（容差过大吃掉人像）时放弃抠图，原样返回
    qint64 fgCount = 0;
    for (uchar v : bg)
        if (!v)
            ++fgCount;
    if (fgCount < qint64(w) * h / 20 || fgCount > qint64(w) * h * 19 / 20)
        return img;

    std::vector<uchar> alpha(size_t(w) * h);
    for (size_t i = 0; i < alpha.size(); ++i)
        alpha[i] = bg[i] ? 0 : 255;
    morphMask(alpha, w, h, std::abs(p.maskShift), p.maskShift > 0);
    blurAlpha(alpha, w, h, p.edgeFeather);

    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        const uchar *arow = alpha.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            const int a = arow[x];
            if (a == 0 || a == 255)
                continue;
            int br = 0, bgc = 0, bbc = 0, n = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= h)
                    continue;
                const uchar *nrow = alpha.data() + size_t(ny) * w;
                const QRgb *nsrc = reinterpret_cast<const QRgb *>(img.constScanLine(ny));
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    if ((dx == 0 && dy == 0) || nx < 0 || nx >= w || nrow[nx] != 0)
                        continue;
                    br += qRed(nsrc[nx]);
                    bgc += qGreen(nsrc[nx]);
                    bbc += qBlue(nsrc[nx]);
                    ++n;
                }
            }
            const QRgb bgEstimate = n > 0
                ? qRgb(br / n, bgc / n, bbc / n) : ref;
            const double al = a / 255.0;
            const int r = qRound((qRed(row[x]) - (1 - al) * qRed(bgEstimate)) / al);
            const int g = qRound((qGreen(row[x]) - (1 - al) * qGreen(bgEstimate)) / al);
            const int b = qRound((qBlue(row[x]) - (1 - al) * qBlue(bgEstimate)) / al);
            row[x] = qRgba(std::clamp(r, 0, 255), std::clamp(g, 0, 255),
                           std::clamp(b, 0, 255), a);
        }
    }

    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        const uchar *a = alpha.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x)
            row[x] = qRgba(qRed(row[x]), qGreen(row[x]), qBlue(row[x]), a[x]);
    }
    return img;
}

QImage compositeOnColor(const QImage &cutout, QRgb color)
{
    QImage out(cutout.size(), QImage::Format_ARGB32);
    out.fill(color);
    QPainter painter(&out);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.drawImage(0, 0, cutout);
    painter.end();
    return out;
}

QImage compositeOnImage(const QImage &cutout, const QImage &background)
{
    if (background.isNull())
        return cutout;
    QImage bg = background.convertToFormat(QImage::Format_ARGB32);
    if (bg.size() != cutout.size()) {
        const QSize scaled = bg.size().scaled(cutout.size(), Qt::KeepAspectRatioByExpanding);
        bg = bg.scaled(scaled, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        const QPoint off((bg.width() - cutout.width()) / 2, (bg.height() - cutout.height()) / 2);
        bg = bg.copy(QRect(off, cutout.size()));
    }
    QPainter painter(&bg);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.drawImage(0, 0, cutout);
    painter.end();
    return bg;
}

QImage gradientBackground(const QSize &size, QRgb top, QRgb bottom, bool horizontal)
{
    QImage out(size, QImage::Format_ARGB32);
    QLinearGradient grad(QPointF(0, 0),
                         horizontal ? QPointF(size.width(), 0) : QPointF(0, size.height()));
    grad.setColorAt(0, top);
    grad.setColorAt(1, bottom);
    QPainter painter(&out);
    painter.fillRect(QRect(QPoint(0, 0), size), grad);
    painter.end();
    return out;
}

QRectF estimateHeadCrop(const QImage &src, const QSize &outPx, int facePx, int headPx)
{
    if (src.isNull() || outPx.isEmpty() || facePx <= 0 || headPx < 0)
        return {};
    QImage small = src.width() > 240
        ? src.scaledToWidth(240, Qt::SmoothTransformation) : src;
    const int w = small.width();
    const int h = small.height();
    if (w < 8 || h < 8)
        return {};
    const double upScale = double(src.width()) / w;

    std::vector<uchar> skin(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(small.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb c = row[x];
            const int cb = int(128 - 0.168736 * qRed(c) - 0.331264 * qGreen(c) + 0.5 * qBlue(c));
            const int cr = int(128 + 0.5 * qRed(c) - 0.418688 * qGreen(c) - 0.081312 * qBlue(c));
            if (cb >= 77 && cb <= 135 && cr >= 133 && cr <= 180)
                skin[size_t(y) * w + x] = 1;
        }
    }

    std::vector<int> label(size_t(w) * h, 0);
    qint64 bestArea = 0;
    QRect bestBox;
    int bestId = 0;
    int nextLabel = 0;
    std::queue<int> queue;
    for (int start = 0; start < w * h; ++start) {
        if (!skin[size_t(start)] || label[size_t(start)])
            continue;
        const int id = ++nextLabel;
        label[size_t(start)] = id;
        queue.push(start);
        qint64 area = 0;
        int minX = w, maxX = 0, minY = h, maxY = 0;
        while (!queue.empty()) {
            const int idx = queue.front();
            queue.pop();
            const int x = idx % w;
            const int y = idx / w;
            ++area;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
            const int nb[4] = {x > 0 ? idx - 1 : -1, x < w - 1 ? idx + 1 : -1,
                               y > 0 ? idx - w : -1, y < h - 1 ? idx + w : -1};
            for (int n : nb) {
                if (n >= 0 && skin[size_t(n)] && !label[size_t(n)]) {
                    label[size_t(n)] = id;
                    queue.push(n);
                }
            }
        }
        if (area > bestArea) {
            bestArea = area;
            bestBox = QRect(minX, minY, maxX - minX + 1, maxY - minY + 1);
            bestId = id;
        }
    }
    // 人脸块必须存在且占比合理：太小是背景误报，太大是全图肤色（海滩/木纹之类）
    if (bestArea < w * h / 200 || bestArea > w * h * 2 / 5)
        return {};

    const int faceH = std::min(bestBox.height(), qRound(bestBox.width() * 1.35));
    if (faceH < h / 20)
        return {};

    // 头顶锚点：肤色框顶是发际线，不是发顶 —— 往上扫成片深色（头发）行，
    // 有就把头顶锚点上移到发顶，头顶留白才够（金发/光头探测不到，回退发际线）。
    int headTopY = bestBox.top();
    const int maxHair = std::min(bestBox.top(), qRound(faceH * 0.6));
    int lastHair = -1;
    for (int y = bestBox.top() - 1; y >= 0 && bestBox.top() - y <= maxHair; --y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(small.constScanLine(y));
        int dark = 0;
        for (int x = bestBox.left(); x <= bestBox.right(); ++x)
            if (qGray(row[x]) < 90)
                ++dark;
        if (dark >= bestBox.width() * 15 / 100)
            lastHair = y;
        else if (lastHair >= 0)
            break;
    }
    if (lastHair >= 0)
        headTopY = lastHair;

    // ⚠️ 不能用连通域包围盒宽度（裸露的肩/肤色上衣会把盒子撑到肩宽，coretest 合成人像就这么构造，会算出「脸=340px」）。
    // ⚠️ 不能取「第一个由增转减」：眼睛/鼻孔行（非肤色）会把游程劈断，第一次衰减落在五官行上
    double faceW = 0.0;
    {
        double env = 0.0;
        int stableRows = 0;
        const int settle = std::max(4, faceH / 8);
        const int yEnd = std::min(h - 1, bestBox.bottom());
        for (int y = headTopY; y <= yEnd; ++y) {
            const int *lrow = label.data() + size_t(y) * w;
            int run = 0, best = 0;
            for (int x = bestBox.left(); x <= bestBox.right(); ++x) {
                if (lrow[x] == bestId) {
                    ++run;
                    if (run > best)
                        best = run;
                } else {
                    run = 0;
                }
            }
            if (best <= 0)
                continue;
            if (best > env) {
                if (stableRows >= settle && best >= env * 23 / 20)
                    break;
                env = best;
                stableRows = 0;
            } else if (best < env) {
                ++stableRows;
            }
        }
        faceW = env;
    }
    if (faceW < 8.0)
        return {};

    const double mag = facePx / faceW;
    double cropW = outPx.width() / mag;
    double cropH = outPx.height() / mag;
    double headGap = headPx / mag;              // 头顶留白（源图口径）
    double cropLeft = bestBox.center().x() - cropW / 2.0;
    double cropTop = headTopY - headGap;

    const double k = std::min(1.0, std::min(w / cropW, h / cropH));
    if (k < 1.0) {
        cropW *= k;
        cropH *= k;
        headGap *= k;
        cropLeft = bestBox.center().x() - cropW / 2.0;
        cropTop = headTopY - headGap;
    }
    cropLeft = std::clamp(cropLeft, 0.0, std::max(0.0, w - cropW));
    cropTop = std::clamp(cropTop, 0.0, std::max(0.0, h - cropH));
    return QRectF(cropLeft * upScale, cropTop * upScale, cropW * upScale, cropH * upScale);
}


QStringList aiMatteMissing()
{
    // 词条用 QT_TRANSLATE_NOOP（本文件无 Q_OBJECT 类，tr 语境固定 "IdMatting"）
    static const char *kMissingRuntime =
        QT_TRANSLATE_NOOP("IdMatting", "缺少 AI 抠图运行时（onnxruntime.dll / DirectML.dll，应在程序目录内）");
    static const char *kMissingModel =
        QT_TRANSLATE_NOOP("IdMatting", "缺少 AI 抠图模型（models/matting/u2net_human_seg.onnx）");
    QStringList missing;
    const QString exeDir = QCoreApplication::applicationDirPath();
    if (!QFileInfo::exists(exeDir + QStringLiteral("/onnxruntime.dll"))
        || !QFileInfo::exists(exeDir + QStringLiteral("/DirectML.dll")))
        missing << QCoreApplication::translate("IdMatting", kMissingRuntime);
    bool haveModel = false;
    for (const QString &root : superres::defaultModelRoots()) {
        if (QFileInfo::exists(root + QStringLiteral("/matting/u2net_human_seg.onnx"))) {
            haveModel = true;
            break;
        }
    }
    if (!haveModel)
        missing << QCoreApplication::translate("IdMatting", kMissingModel);
    return missing;
}

QImage aiMatteFor(const QImage &src, QString *err)
{
    const QStringList missing = aiMatteMissing();
    if (!missing.isEmpty()) {
        if (err)
            *err = missing.join(QLatin1Char('\n'));
        return {};
    }
    if (!superres::OnnxSession::loadRuntime(QCoreApplication::applicationDirPath())) {
        if (err)
            *err = superres::OnnxSession::lastError();
        return {};
    }
    QString model;
    for (const QString &root : superres::defaultModelRoots()) {
        const QString cand = root + QStringLiteral("/matting/u2net_human_seg.onnx");
        if (QFileInfo::exists(cand)) {
            model = cand;
            break;
        }
    }
    QImage out;
    QString e;
    // threshold=0 保留软 alpha（原版输出 RGBA png 同语义）；设备 "dml"，会话内建失败自动回退 CPU
    if (!superres::removeBackground(model, src, out, 0, QStringLiteral("dml"), e)) {
        if (err)
            *err = e;
        return {};
    }
    return out;
}

} // namespace algo
