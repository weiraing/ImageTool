#include "features/idphoto/IdCloth.h"

#include <QByteArray>
#include <QFile>

#include <algorithm>

namespace algo {

namespace {

QByteArray inflateZlib(const QByteArray &raw)
{
    if (raw.isEmpty())
        return QByteArray();
    qint64 cap = qint64(raw.size()) * 2 + 65536;
    const qint64 capMax = 256LL << 20;
    while (cap <= capMax) {
        QByteArray in;
        in.reserve(raw.size() + 4);
        in.append(char((cap >> 24) & 0xff));
        in.append(char((cap >> 16) & 0xff));
        in.append(char((cap >> 8) & 0xff));
        in.append(char(cap & 0xff));
        in.append(raw);
        const QByteArray out = qUncompress(in);
        if (!out.isEmpty())
            return out;
        cap *= 2;
    }
    return QByteArray();
}

// ARGB32（alpha 已按需清过）→ RGB 图 + 灰度掩膜图（两条装载路径共用的产物结构）。
void splitArgb(const QImage &argb, ClothImage &out)
{
    const int w = argb.width();
    const int h = argb.height();
    out.rgb = QImage(w, h, QImage::Format_RGB32);
    out.mask = QImage(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        const QRgb *srow = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        QRgb *drow = reinterpret_cast<QRgb *>(out.rgb.scanLine(y));
        uchar *mrow = out.mask.scanLine(y);
        for (int x = 0; x < w; ++x) {
            drow[x] = qRgb(qRed(srow[x]), qGreen(srow[x]), qBlue(srow[x]));
            mrow[x] = uchar(qAlpha(srow[x]));
        }
    }
}

constexpr int kClothScanRow = 40;
constexpr int kClothMinTail = 40;
constexpr int kClothNormWidth = 600;
constexpr int kMaxRatio = 4000;

} // namespace

ClothImage loadClothFile(const QString &path)
{
    ClothImage out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    const QByteArray raw = f.readAll();
    f.close();
    const QByteArray png = inflateZlib(raw);
    if (png.isEmpty())
        return out;
    QImage img;
    if (!img.loadFromData(png, "PNG"))
        return out;
    img = img.convertToFormat(QImage::Format_ARGB32);
    if (img.width() < 6 || img.height() < 1)
        return out;

    const int a0 = qAlpha(img.pixel(0, 0));
    const int a1 = qAlpha(img.pixel(1, 0));
    const int a2 = qAlpha(img.pixel(2, 0));
    const int a3 = qAlpha(img.pixel(3, 0));
    const int a4 = qAlpha(img.pixel(4, 0));
    const int a5 = qAlpha(img.pixel(5, 0));
    out.w1 = (a0 << 8) | a1;
    out.w2 = (a2 << 8) | a3;
    out.w3 = (a4 << 8) | a5;

    for (int x = 0; x < 6; ++x) {
        const QRgb c = img.pixel(x, 0);
        img.setPixel(x, 0, qRgba(qRed(c), qGreen(c), qBlue(c), 0));
    }
    splitArgb(img, out);
    return out;
}

ClothImage loadClothPng(const QString &path)
{
    ClothImage out;
    QImage src(path);
    if (src.isNull())
        return out;
    src = src.convertToFormat(QImage::Format_ARGB32);
    const int w = src.width();
    const int h = src.height();
    if (w <= 0 || h <= 0)
        return out;

    QImage overWhite(w, h, QImage::Format_RGB32);
    QImage alphaGray(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        const QRgb *srow = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *drow = reinterpret_cast<QRgb *>(overWhite.scanLine(y));
        uchar *arow = alphaGray.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const int a = qAlpha(srow[x]);
            arow[x] = uchar(a);
            drow[x] = qRgb((qRed(srow[x]) * a + 255 * (255 - a)) / 255,
                           (qGreen(srow[x]) * a + 255 * (255 - a)) / 255,
                           (qBlue(srow[x]) * a + 255 * (255 - a)) / 255);
        }
    }

    int notchTop = h;
    for (int y = 0; y < h; ++y) {
        const uchar *arow = alphaGray.constScanLine(y);
        bool any = false;
        for (int x = 0; x < w; ++x) {
            if (arow[x] != 0) {
                any = true;
                break;
            }
        }
        if (any) {
            notchTop = y;
            break;
        }
    }

    if (h - 1 < notchTop + kClothMinTail)
        return out;

    const int ht = h - notchTop;
    const int sh = ht * kClothNormWidth / w;
    if (sh <= 0)
        return out;
    const QImage rgbS = overWhite.copy(0, notchTop, w, ht)
                            .scaled(kClothNormWidth, sh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_RGB32);
    const QImage maskS = alphaGray.copy(0, notchTop, w, ht)
                             .scaled(kClothNormWidth, sh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_Grayscale8);

    QImage mask(kClothNormWidth, sh, QImage::Format_Grayscale8);
    for (int y = 0; y < sh; ++y) {
        const uchar *srow = maskS.constScanLine(y);
        uchar *drow = mask.scanLine(y);
        for (int x = 0; x < kClothNormWidth; ++x)
            drow[x] = srow[x] != 0 ? 1 : 0;
    }

    if (sh <= kClothScanRow)
        return out;
    const uchar *scan = mask.constScanLine(kClothScanRow);
    bool inRun = false;
    bool gapSeen = false;
    int runEnd = 0;
    int nextStart = kClothNormWidth - 1;
    for (int x = 0; x < kClothNormWidth; ++x) {
        if (!inRun && scan[x] != 0)
            inRun = true;
        if (inRun && !gapSeen && scan[x] == 0) {
            gapSeen = true;
            runEnd = x - 1;
        }
        if (gapSeen && scan[x] != 0) {
            nextStart = x;
            break;
        }
    }
    const int center = (runEnd + nextStart) / 2;

    int w1 = -1;
    int w3 = 0;
    for (int y = 0; y < sh && w1 < 0; ++y) {
        const uchar *row = mask.constScanLine(y);
        int x = center;
        while (x >= 0 && row[x] == 0)
            --x;
        if (x >= 0) {
            w1 = x;
            w3 = y;
        }
    }
    int w2 = -1;
    int yRight = 0;
    for (int y = 0; y < sh && w2 < 0; ++y) {
        const uchar *row = mask.constScanLine(y);
        int x = center;
        while (x < kClothNormWidth && row[x] == 0)
            ++x;
        if (x < kClothNormWidth) {
            w2 = x;
            yRight = y;
        }
    }
    if (w1 < 0 || w2 < 0)
        return out;
    if (w3 < yRight)
        w3 = yRight;

    out.rgb = rgbS;
    out.mask = mask;
    out.w1 = w1;
    out.w2 = w2;
    out.w3 = w3;
    return out;
}

QString clothTabDir(int tab)
{
    switch (tab) {
    case 0: return QStringLiteral("man");
    case 1: return QStringLiteral("woman");
    case 2: return QStringLiteral("boy");
    case 3: return QStringLiteral("girl");
    default: return QString();
    }
}

QString clothStyleDir(int style)
{
    switch (style) {
    case 0: return QStringLiteral("ZY");
    case 1: return QStringLiteral("ZF");
    case 2: return QStringLiteral("XY");
    case 3: return QStringLiteral("XX");
    default: return QString();
    }
}

namespace {

QString slotStem(int slot)
{
    if (slot < 1 || slot > 99)
        return QString();
    return QStringLiteral("%1").arg(slot, 2, 10, QLatin1Char('0'));
}

QString assetPath(const QString &rootDir, const QString &kind, int tab, int style, int slot,
                  const QString &ext)
{
    const QString t = clothTabDir(tab);
    const QString s = clothStyleDir(style);
    const QString n = slotStem(slot);
    if (rootDir.isEmpty() || t.isEmpty() || s.isEmpty() || n.isEmpty())
        return QString();
    QString p = rootDir;
    p += QLatin1Char('/');
    p += kind;
    p += QLatin1Char('/');
    p += t;
    p += QLatin1Char('/');
    p += s;
    p += QLatin1Char('/');
    p += n;
    p += ext;
    return p;
}

} // namespace

QString clothFilePath(const QString &rootDir, int tab, int style, int slot)
{
    return assetPath(rootDir, QStringLiteral("cloth"), tab, style, slot, QStringLiteral(".cloth"));
}

QString clothThumbPath(const QString &rootDir, int tab, int style, int slot)
{
    return assetPath(rootDir, QStringLiteral("thumb"), tab, style, slot, QStringLiteral(".bmp"));
}

ClothPlacement clothPlacement(const ClothImage &cloth, int neckX, int neckY, int mouthW)
{
    ClothPlacement pl;
    if (!cloth.valid())
        return pl;
    const int notchW = cloth.w2 - cloth.w1 + 1;
    if (notchW <= 0)
        return pl;
    const int notchCx = (cloth.w1 + cloth.w2) / 2;
    int ratio = (mouthW * 100) / notchW;
    ratio = std::clamp(ratio, 0, kMaxRatio);
    pl.destW = cloth.rgb.width() * ratio / 100;
    pl.destH = cloth.rgb.height() * ratio / 100;
    pl.destX = neckX - (notchCx * ratio) / 100;
    pl.destY = neckY - (cloth.w3 * ratio) / 100;
    return pl;
}

QImage compositeCloth(const QImage &base, const ClothImage &cloth, const ClothPlacement &pl)
{
    if (base.isNull() || !cloth.valid() || pl.destW <= 0 || pl.destH <= 0)
        return base;
    QImage dst = base.convertToFormat(QImage::Format_ARGB32);
    const QImage rgb = cloth.rgb
                           .scaled(pl.destW, pl.destH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_RGB32);
    const QImage mask = cloth.mask
                            .scaled(pl.destW, pl.destH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_Grayscale8);
    if (rgb.isNull() || mask.isNull())
        return base;

    const int srcXOff = std::max(0, -pl.destX);
    const int srcYOff = std::max(0, -pl.destY);
    const int dstX = std::max(0, pl.destX);
    const int dstY = std::max(0, pl.destY);
    const int clipW = std::min(dst.width() - dstX, pl.destW - srcXOff);
    const int clipH = std::min(dst.height() - dstY, pl.destH - srcYOff);

    for (int y = 0; y < clipH; ++y) {
        QRgb *drow = reinterpret_cast<QRgb *>(dst.scanLine(dstY + y));
        const QRgb *crow = reinterpret_cast<const QRgb *>(rgb.constScanLine(srcYOff + y));
        const uchar *mrow = mask.constScanLine(srcYOff + y);
        for (int x = 0; x < clipW; ++x) {
            const int a = mrow[srcXOff + x];
            if (a == 0)
                continue;   // (255*b)/255 == b，等价于原式且省一次乘
            const QRgb b = drow[dstX + x];
            const QRgb c = crow[srcXOff + x];
            drow[dstX + x] = qRgba((qRed(b) * (255 - a) + qRed(c) * a) / 255,
                                   (qGreen(b) * (255 - a) + qGreen(c) * a) / 255,
                                   (qBlue(b) * (255 - a) + qBlue(c) * a) / 255,
                                   qAlpha(b));
        }
    }
    return dst;
}

QImage applyCloth(const QImage &base, const ClothImage &cloth, int neckX, int neckY, int mouthW)
{
    return compositeCloth(base, cloth, clothPlacement(cloth, neckX, neckY, mouthW));
}

void nudgeCloth(ClothFit &fit, ClothNudge which)
{
    switch (which) {
    case ClothNudge::ZoomIn:  fit.mouthW += 2; break;
    case ClothNudge::ZoomOut: fit.mouthW = std::max(10, fit.mouthW - 2); break;
    case ClothNudge::Up:      fit.neckY = std::max(10, fit.neckY - 2); break;
    case ClothNudge::Down:    fit.neckY += 2; break;
    case ClothNudge::Left:    fit.neckX = std::max(10, fit.neckX - 1); break;
    case ClothNudge::Right:   fit.neckX += 1; break;
    }
}

} // namespace algo
