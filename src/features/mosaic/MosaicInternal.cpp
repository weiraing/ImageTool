// 马赛克拼图模块的内部实现细节（见 MosaicInternal.h）：匿名 ns 小工具 + 跨文件共用的
// mosaicMetrics / tilePixelSizeAbsolute（提升为外部链接，避免在切分文件里重复）。
#include "features/mosaic/MosaicInternal.h"

namespace algo {

const PatternDef kPatterns[] = {
    {MosaicPattern::Landscape,   QT_TRANSLATE_NOOP("Mosaic", "横版"),             4.0 / 3.0, 1, 0},
    {MosaicPattern::Landscape2,  QT_TRANSLATE_NOOP("Mosaic", "横版（2行）"),      4.0 / 3.0, 2, 0},
    {MosaicPattern::Portrait,    QT_TRANSLATE_NOOP("Mosaic", "竖版"),             3.0 / 4.0, 1, 1},
    {MosaicPattern::Portrait2,   QT_TRANSLATE_NOOP("Mosaic", "竖版（2行）"),      3.0 / 4.0, 2, 1},
    {MosaicPattern::Parquet11,   QT_TRANSLATE_NOOP("Mosaic", "花式 （1横 1竖）"), 1.0,       1, 3},
    {MosaicPattern::Parquet21,   QT_TRANSLATE_NOOP("Mosaic", "花式 （2横 1竖）"), 2.0,       1, 3},
    {MosaicPattern::Parquet31,   QT_TRANSLATE_NOOP("Mosaic", "花式 （3横 1竖）"), 3.0,       1, 3},
    {MosaicPattern::Parquet12,   QT_TRANSLATE_NOOP("Mosaic", "花式 （1横 2竖）"), 0.5,       1, 3},
    {MosaicPattern::Parquet13,   QT_TRANSLATE_NOOP("Mosaic", "花式 （1横 3竖）"), 1.0 / 3.0, 1, 3},
    {MosaicPattern::Mixed12,     QT_TRANSLATE_NOOP("Mosaic", "混合 （1.5横 1竖）"), 0.5,     1, 4},
    {MosaicPattern::Mixed13,     QT_TRANSLATE_NOOP("Mosaic", "混合 （2.3横 1竖）"), 1.0 / 3.0, 1, 4},
    {MosaicPattern::Mixed15,     QT_TRANSLATE_NOOP("Mosaic", "混合 （3.8横 1竖）"), 0.2,     1, 4},
    {MosaicPattern::Mixed11,     QT_TRANSLATE_NOOP("Mosaic", "混合 （1横 1.3竖）"), 1.0,     1, 4},
    {MosaicPattern::Mixed21,     QT_TRANSLATE_NOOP("Mosaic", "混合 （1横 2.7竖）"), 2.0,     1, 4},
    {MosaicPattern::Mixed31,     QT_TRANSLATE_NOOP("Mosaic", "混合 （1横 4.0竖）"), 3.0,     1, 4},
    {MosaicPattern::Mixed2_12,   QT_TRANSLATE_NOOP("Mosaic", "混合2 （1.5横 1竖）"), 0.5,    1, 5},
    {MosaicPattern::Mixed2_13,   QT_TRANSLATE_NOOP("Mosaic", "混合2 （2.3横 1竖）"), 1.0 / 3.0, 1, 5},
    {MosaicPattern::Mixed2_15,   QT_TRANSLATE_NOOP("Mosaic", "混合2 （3.8横 1竖）"), 0.2,    1, 5},
    {MosaicPattern::Mixed2_11,   QT_TRANSLATE_NOOP("Mosaic", "混合2 （1横 1.3竖）"), 1.0,    1, 5},
    {MosaicPattern::Mixed2_21,   QT_TRANSLATE_NOOP("Mosaic", "混合2 （1横 2.7竖）"), 2.0,    1, 5},
    {MosaicPattern::Mixed2_31,   QT_TRANSLATE_NOOP("Mosaic", "混合2 （1横 4.0竖）"), 3.0,    1, 5},
    {MosaicPattern::Landscape3,  QT_TRANSLATE_NOOP("Mosaic", "横版（3行）"),      4.0 / 3.0, 3, 0},
    {MosaicPattern::Landscape5,  QT_TRANSLATE_NOOP("Mosaic", "横版（5行）"),      4.0 / 3.0, 5, 0},
    {MosaicPattern::Portrait3,   QT_TRANSLATE_NOOP("Mosaic", "竖版（3行）"),      3.0 / 4.0, 3, 1},
    {MosaicPattern::Portrait5,   QT_TRANSLATE_NOOP("Mosaic", "竖版（5行）"),      3.0 / 4.0, 5, 1},
    {MosaicPattern::Parquet51,   QT_TRANSLATE_NOOP("Mosaic", "花式 （5横 1竖）"), 5.0,       1, 3},
    {MosaicPattern::Parquet15,   QT_TRANSLATE_NOOP("Mosaic", "花式 （1横 5竖）"), 0.2,       1, 3},
    {MosaicPattern::Mixed18,     QT_TRANSLATE_NOOP("Mosaic", "混合 （6.0横 1竖）"), 0.125,   1, 4},
    {MosaicPattern::Mixed51,     QT_TRANSLATE_NOOP("Mosaic", "混合 （1横 6.7竖）"), 5.0,     1, 4},
    {MosaicPattern::Mixed2_18,   QT_TRANSLATE_NOOP("Mosaic", "混合2 （6.0横 1竖）"), 0.125,  1, 5},
    {MosaicPattern::Mixed2_51,   QT_TRANSLATE_NOOP("Mosaic", "混合2 （1横 6.7竖）"), 5.0,    1, 5},
};

const PatternDef &patternDef(MosaicPattern p)
{
    for (const PatternDef &d : kPatterns) {
        if (d.p == p)
            return d;
    }
    return kPatterns[0];
}

// 花式样式的「N横 M竖」到底是几块。⚠️ 别拿 PatternDef::aspect 反推：那是原版编的**几何比例**，
// 与块数比例不是一回事，浮点 1/3 取整还会错 —— 枚举名带着这两个数，直接列出来。
QPair<int, int> parquetCounts(MosaicPattern p)
{
    switch (p) {
    case MosaicPattern::Parquet11: return {1, 1};
    case MosaicPattern::Parquet21: return {2, 1};
    case MosaicPattern::Parquet31: return {3, 1};
    case MosaicPattern::Parquet51: return {5, 1};
    case MosaicPattern::Parquet12: return {1, 2};
    case MosaicPattern::Parquet13: return {1, 3};
    case MosaicPattern::Parquet15: return {1, 5};
    default: break;
    }
    return {3, 1};
}

// 混合 / 混合2 的「带循环」= （横版带数 k，竖版带数 m）。⚠️ 同样别拿 aspect 反推（那是块数
// 几何比，跟带数比隔着镶元宽高比，浮点取整还会错）—— 枚举名 + 白图实测，直接列出来。
QPair<int, int> mixedBandCycle(MosaicPattern p)
{
    switch (p) {
    case MosaicPattern::Mixed12:   case MosaicPattern::Mixed2_12:   return {2, 1};
    case MosaicPattern::Mixed13:   case MosaicPattern::Mixed2_13:   return {3, 1};
    case MosaicPattern::Mixed15:   case MosaicPattern::Mixed2_15:   return {5, 1};
    case MosaicPattern::Mixed18:   case MosaicPattern::Mixed2_18:   return {8, 1};
    case MosaicPattern::Mixed11:   case MosaicPattern::Mixed2_11:   return {1, 1};
    case MosaicPattern::Mixed21:   case MosaicPattern::Mixed2_21:   return {1, 2};
    case MosaicPattern::Mixed31:   case MosaicPattern::Mixed2_31:   return {1, 3};
    case MosaicPattern::Mixed51:   case MosaicPattern::Mixed2_51:   return {1, 5};
    default: break;
    }
    return {2, 1};
}

// 基准网格的朝向：原版把「N横 M竖」里**竖方更大**的那一族整幅转 90°（槽位本身竖过来），
bool patternUsesPortraitGrid(MosaicPattern p)
{
    switch (patternDef(p).kind) {
    case 1:  return true;
    case 3: { const QPair<int, int> c = parquetCounts(p); return c.second > c.first; }
    case 4:
    case 5: { const QPair<int, int> c = mixedBandCycle(p); return c.second >= c.first; }
    default: return false;
    }
}

void tileAspectUnits(TileAspect v, int &pu, int &qu)
{
    switch (v) {
    case TileAspect::Ar3_2:  pu = 3;  qu = 2; break;
    case TileAspect::Ar16_9: pu = 16; qu = 9; break;
    case TileAspect::Ar1_1:  pu = 1;  qu = 1; break;
    case TileAspect::Ar4_3:  pu = 4;  qu = 3; break;
    }
}

// 读一张**已经是 kFeature×kFeature** 的图（不再缩放，省掉重复的 scaled 开销）
QVector<float> featureFromScaled(const QImage &img)
{
    QVector<float> f(kFeatureDims, 0.f);
    if (img.isNull())
        return f;
    const QImage s = img.convertToFormat(QImage::Format_RGB888);
    for (int y = 0; y < qMin(kFeature, s.height()); ++y) {
        const uchar *line = s.constScanLine(y);
        for (int x = 0; x < qMin(kFeature, s.width()); ++x) {
            const int i = (y * kFeature + x) * 3;
            f[i + 0] = line[x * 3 + 0];
            f[i + 1] = line[x * 3 + 1];
            f[i + 2] = line[x * 3 + 2];
        }
    }
    return f;
}

QVector<float> readFeature(const QImage &img)
{
    if (img.isNull())
        return QVector<float>(kFeatureDims, 0.f);
    return featureFromScaled(img.scaled(kFeature, kFeature, Qt::IgnoreAspectRatio,
                                        Qt::SmoothTransformation));
}

void avgOf(const QVector<float> &f, float *avg)
{
    double a[3] = {0.0, 0.0, 0.0};
    const int n = f.size() / 3;
    if (n <= 0) {
        avg[0] = avg[1] = avg[2] = 0.f;
        return;
    }
    for (int i = 0; i < n; ++i) {
        a[0] += f[i * 3 + 0];
        a[1] += f[i * 3 + 1];
        a[2] += f[i * 3 + 2];
    }
    for (int c = 0; c < 3; ++c)
        avg[c] = float(a[c] / n);
}

// 平均色距离：返回**每通道平均平方差**（0..65025），与 featureDist2 同量纲，才能用同一系数加权求和。
float colorDist2(const float *a, const float *b, const float *w)
{
    const float d0 = a[0] - b[0], d1 = a[1] - b[1], d2 = a[2] - b[2];
    return (w[0] * d0 * d0 + w[1] * d1 * d1 + w[2] * d2 * d2) / 3.f;
}

// 特征距离。w 为 RGB 通道权值（等权时退化成普通的平均平方差）。
float featureDist2(const QVector<float> &a, const QVector<float> &b, const float *w)
{
    if (a.size() != b.size() || a.isEmpty())
        return std::numeric_limits<float>::max();
    float sum = 0.f;
    const int n = a.size();
    for (int i = 0; i + 2 < n; i += 3) {
        const float d0 = a[i] - b[i], d1 = a[i + 1] - b[i + 1], d2 = a[i + 2] - b[i + 2];
        sum += w[0] * d0 * d0 + w[1] * d1 * d1 + w[2] * d2 * d2;
    }
    return sum / (n / 3);
}

QRect mapRect(const QRect &r, const QSize &out, const QSize &work)
{
    const double sx = double(work.width()) / out.width();
    const double sy = double(work.height()) / out.height();
    const int x = qBound(0, int(std::floor(r.x() * sx)), qMax(0, work.width() - 1));
    const int y = qBound(0, int(std::floor(r.y() * sy)), qMax(0, work.height() - 1));
    const int w = qBound(1, int(std::ceil(r.width() * sx)), work.width() - x);
    const int h = qBound(1, int(std::ceil(r.height() * sy)), work.height() - y);
    return QRect(x, y, w, h);
}

void applyShift(QImage &img, const int shift[3])
{
    if (shift[0] == 0 && shift[1] == 0 && shift[2] == 0)
        return;
    if (img.format() != QImage::Format_RGB32)
        img = img.convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < img.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb p = line[x];
            line[x] = qRgb(qBound(0, qRed(p) + shift[0], 255),
                           qBound(0, qGreen(p) + shift[1], 255),
                           qBound(0, qBlue(p) + shift[2], 255));
        }
    }
}

bool variantSwapsOrientation(int v)
{
    const int r = v & 3;
    return r == 1 || r == 3;
}

// 单块镶元的像素尺寸，**只由「镶元尺寸」参数决定**（与画布尺寸无关）。
// 「块镶元 / 块镶元 x 行」这类相对口径在画布未知时无解 → 取 2 厘米的名义值。
QSize tilePixelSizeAbsolute(const MosaicParams &p)
{
    const double aspect = patternBaseAspect(p);
    double cm = 2.0;
    switch (p.tileUnit) {
    case TileUnit::Cm: cm = p.tileSize; break;
    case TileUnit::Inch: cm = p.tileSize * 2.54; break;
    case TileUnit::Pixel: {
        const int tw = qMax(4, int(std::lround(p.tileSize)));
        return QSize(tw, qMax(4, int(std::lround(tw / aspect))));
    }
    default: break;
    }
    const int tw = qMax(4, int(std::lround(cm / 2.54 * qMax(1, p.resolution))));
    return QSize(tw, qMax(4, int(std::lround(tw / aspect))));
}

MosaicMetrics mosaicMetrics(const MosaicParams &p)
{
    MosaicMetrics m;
    const QSize limit = p.limitSize();
    if (limit.isEmpty())
        return m;

    if (p.sizeUnit == LenUnit::MaskFile) {
        // 蒙板模式：成品尺寸完全由蒙板决定（原版手册），不参与整块对齐。
        m.canvas = limit;
        m.output = limit;
        m.tile = p.maskMaxRegion.isEmpty() ? QSize(64, 64) : p.maskMaxRegion;
        return m;
    }

    const int S = qMax(limit.width(), limit.height());
    double ar = p.sourceAspect;
    if (!(ar > 0.0))
        ar = double(limit.width()) / qMax(1, limit.height());
    const int cw = (ar >= 1.0) ? S : qMax(1, int(std::lround(S * ar)));
    const int ch = (ar >= 1.0) ? qMax(1, int(std::lround(S / ar))) : S;
    m.canvas = QSize(cw, ch);

    const double a = patternBaseAspect(p);
    int tw = 0;
    if (p.sizeUnit == LenUnit::Tiles) {
        // 「马赛克图尺寸 = N 块镶元」：列数由纸张口径直接给定，镶元宽 = 画布宽 / N
        tw = int(std::floor(double(cw) / qMax(1.0, p.sizeWidth)));
    } else if (p.tileUnit == TileUnit::Tiles) {
        const double ci = std::sqrt(qMax(1.0, p.tileSize) * (double(cw) / qMax(1, ch)) / a);
        tw = int(std::floor(cw / qMax(1e-6, ci)));
    } else if (p.tileUnit == TileUnit::TilesPerRow) {
        tw = int(std::floor(double(cw) / qMax(1.0, p.tileSize)));
    } else {
        tw = tilePixelSizeAbsolute(p).width();
    }
    tw = qMax(4, tw);
    const int th = qMax(4, int(std::floor(double(tw) / a)));
    m.tile = QSize(tw, th);

    const bool portrait = patternUsesPortraitGrid(p.pattern);
    const int colPitch = portrait ? th : tw;
    const int rowPitch = portrait ? tw : th;
    m.cols = qMax(1, cw / colPitch);
    m.rows = qMax(1, ch / rowPitch);
    m.output = QSize(m.cols * colPitch, m.rows * rowPitch);
    return m;
}

QVector<MosaicPattern> allPatterns()
{
    QVector<MosaicPattern> v;
    v.reserve(int(sizeof(kPatterns) / sizeof(kPatterns[0])));
    for (const PatternDef &d : kPatterns)
        v << d.p;
    return v;
}

} // namespace algo
