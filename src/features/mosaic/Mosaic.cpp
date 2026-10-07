#include <QCoreApplication>

#include "features/mosaic/Mosaic.h"

#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFuture>
#include <QMap>
#include <QPainter>
#include <QPair>
#include <QRandomGenerator>
#include <QSemaphore>
#include <QSet>
#include <QSharedPointer>
#include <QThread>
#include <QTransform>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>
#include <limits>

namespace algo {

namespace {

// 特征网格：8×8×3 = 192 维。比「只比平均色」能看出明暗分布，又足够便宜。
constexpr int kFeature = 8;
constexpr int kFeatureDims = kFeature * kFeature * 3;

// 粗筛阶段默认保留的候选素材数（「图像细节 = 自动」）。
constexpr int kShortlist = 32;

// 源图缩到的工作分辨率上限。采样每个格子只要 8×8，没必要拿 4960×3425 的全尺寸图。
constexpr int kMaxWorkEdge = 2400;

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

// 把任意图缩到 kFeature×kFeature 再读特征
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

// 平均色距离：返回**每通道平均平方差**（0..65025），与 featureDist2 同一量纲，
// 这样两者才能用同一个系数加权求和。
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

// 把「输出图上的矩形」映射回「工作图上的矩形」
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

// 颜色修改：把整块镶元按 shift 平移，模拟参考软件的「颜色修改 %」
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

// 旋 90 / 270 会交换宽高 → 用于「竖版格子优先选旋转过的变形」
bool variantSwapsOrientation(int v)
{
    const int r = v & 3;
    return r == 1 || r == 3;
}

// ---- 样式表 ------------------------------------------------------------

struct PatternDef {
    MosaicPattern p;
    const char *name;     // 中文原文（原版 UI 文案），显示前一律过 patternName() 翻译
    double aspect;        // 基准宽高比（宽 / 高）
    int rowSpan;          // 「（N行）」的错缝循环长度（1 = 不错缝）
    int kind;             // 0 横版 1 竖版 3 花式 4 混合 5 混合2（2 = 原「正方形」，已废弃）
};

// ⚠️ 顺序、措辞、条目集合全部照抄原版「样式」下拉（实测 32 项 = 31 个样式 + 1 条分隔线）：
//    前 21 项免费版就有，分隔线（由界面插 `insertSeparator`）之后 10 项属于原版「大礼包」。
//    原版**没有「正方形」样式**（正方形由 `AndreaMosaicSquare.exe` 变体提供，我们归到「镶元宽高比 1:1」）。
//
// QT_TRANSLATE_NOOP 只做两件事：编译期等于原字符串、让 tools/strings.py 把这些词条收进
// 「Mosaic」上下文（清单在 resources/strings/imtool_<语言>.ts）。真正翻译发生在 patternName()。
// 样式是按下标存进设置的，所以改名/换语言都不影响已存的参数。
const PatternDef kPatterns[] = {
    // ---- 免费版 21 项 ----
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
    // ---- 大礼包 10 项 ----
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

// 花式样式的「N横 M竖」到底是几块 —— 带内循环就按这两个数生成。
// ⚠️ 别拿 PatternDef::aspect 去反推：那个字段是**原版给样式编的几何比例**（1:2 写 0.5），
//    与块数比例不是一回事，而且浮点 1/3 取整会错。枚举名本身就带着这两个数，直接列出来。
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

// 混合 / 混合2 的「带循环」= （横版带数 k，竖版带数 m）。
// ⚠️ 同样别拿 PatternDef::aspect 反推：那个字段存的是原版给样式编的**块数几何比**
//    （1.5 / 2.3 / 3.8 / 6.0 / 1.3 / 2.7 / 4.0 / 6.7），跟带数比隔着一层镶元宽高比，
//    浮点 1/3、0.2 取整还会错。枚举名 + 白图实测一次对上，直接列出来。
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

// 镶元宽高比 → 「单位格」尺寸 pu × qu（4:3 → 4×3、3:2 → 3×2、16:9 → 16×9、1:1 → 1×1）。
// 花式的斜排格点就建在这个整数网格上：U = tw/pu、V = th/qu 恰好整除。
void tileAspectUnits(TileAspect v, int &pu, int &qu)
{
    switch (v) {
    case TileAspect::Ar3_2:  pu = 3;  qu = 2; break;
    case TileAspect::Ar16_9: pu = 16; qu = 9; break;
    case TileAspect::Ar1_1:  pu = 1;  qu = 1; break;
    case TileAspect::Ar4_3:  pu = 4;  qu = 3; break;
    }
}

} // namespace

// 「大礼包」分隔线在原版下拉里的位置（第 22 项之前，0 基下标 21）
int patternBonusPackIndex()
{
    return 21;
}

// ---------------------------------------------------------------- 单位

QString lenUnitName(LenUnit u)
{
    switch (u) {
    case LenUnit::Cm: return QCoreApplication::translate("Mosaic", "厘米");
    case LenUnit::Inch: return QCoreApplication::translate("Mosaic", "英寸");
    case LenUnit::Feet: return QCoreApplication::translate("Mosaic", "英尺");
    case LenUnit::M: return QCoreApplication::translate("Mosaic", "米");
    case LenUnit::Pixel: return QCoreApplication::translate("Mosaic", "像素");
    case LenUnit::MegaPixel: return QCoreApplication::translate("Mosaic", "兆像素");
    case LenUnit::Tiles: return QCoreApplication::translate("Mosaic", "块镶元");
    case LenUnit::MaskFile: return QCoreApplication::translate("Mosaic", "蒙板文件");
    }
    return QCoreApplication::translate("Mosaic", "厘米");
}

QString lenUnitSuffix(LenUnit u)
{
    switch (u) {
    case LenUnit::Cm: return QStringLiteral("cm");
    case LenUnit::Inch: return QStringLiteral("in");
    case LenUnit::Feet: return QStringLiteral("ft");
    case LenUnit::M: return QStringLiteral("m");
    case LenUnit::Pixel: return QStringLiteral("px");
    case LenUnit::MegaPixel: return QStringLiteral("MP");
    case LenUnit::Tiles: return QStringLiteral("tile");
    case LenUnit::MaskFile: return QStringLiteral("mask");
    }
    return QStringLiteral("cm");
}

double lenToCm(double v, LenUnit u)
{
    switch (u) {
    case LenUnit::Cm: return v;
    case LenUnit::Inch: return v * 2.54;
    case LenUnit::Feet: return v * 30.48;
    case LenUnit::M: return v * 100.0;
    case LenUnit::Pixel:
    case LenUnit::MegaPixel:
    case LenUnit::Tiles:
    case LenUnit::MaskFile: return 0.0;   // 这四个不是长度单位
    }
    return v;
}

double pixelToLen(double px, LenUnit u, int dpi)
{
    if (dpi <= 0)
        return px;
    switch (u) {
    case LenUnit::Pixel: return px;
    case LenUnit::Cm: return px / dpi * 2.54;
    case LenUnit::Inch: return px / dpi;
    case LenUnit::Feet: return px / dpi / 12.0;
    case LenUnit::M: return px / dpi * 0.0254;
    case LenUnit::MegaPixel: return double(px) / 1e6;
    case LenUnit::Tiles:
    case LenUnit::MaskFile: return 0.0;   // 蒙板模式下尺寸由蒙板图决定
    }
    return px;
}

QString resUnitName(ResUnit u)
{
    return u == ResUnit::Ppi ? QStringLiteral("PPI") : QStringLiteral("DPI");
}

QString tileUnitName(TileUnit u)
{
    switch (u) {
    case TileUnit::Cm: return QCoreApplication::translate("Mosaic", "厘米");
    case TileUnit::Inch: return QCoreApplication::translate("Mosaic", "英寸");
    case TileUnit::Pixel: return QCoreApplication::translate("Mosaic", "像素");
    case TileUnit::Tiles: return QCoreApplication::translate("Mosaic", "块镶元");
    case TileUnit::TilesPerRow: return QCoreApplication::translate("Mosaic", "块镶元 x 行");
    }
    return QCoreApplication::translate("Mosaic", "厘米");
}

// ---------------------------------------------------------------- 纸张 / 样式

// 每个预设的「单位 + 宽 + 高」，逐项实测自原版（见 docs/_refsizes2_size.txt）：
//   信笺/A4 = 厘米 29×21      A3 = 厘米 42×29        20 英寸 = 英寸 20×20
//   3 英尺 = 英尺 3×3         6 英尺 = 英尺 6×6        50 厘米 = 厘米 50×50
//   1 米 = 米 1×1             2 米 = 米 2×2            5000 像素 = 像素 5000×5000
//   10000 像素 = 像素 1e4     50/100/200/500/10000 兆像素 = 兆像素 同值
//   30/50 块镶元 = 块镶元 同值
//   www × hhh 英寸 = 英寸 1980×1080（原版的遗留占位项，等效于「自定义 + 英寸」）
//   蒙板文件 = 单位切到「蒙板文件」，画布尺寸由蒙板图决定
PaperPreset paperPreset(MosaicPaper paper)
{
    switch (paper) {
    case MosaicPaper::LetterA4: return {LenUnit::Cm, 29.0, 21.0, false};
    case MosaicPaper::A3: return {LenUnit::Cm, 42.0, 29.0, false};
    case MosaicPaper::Inch20: return {LenUnit::Inch, 20.0, 20.0, false};
    case MosaicPaper::Feet3: return {LenUnit::Feet, 3.0, 3.0, false};
    case MosaicPaper::Feet6: return {LenUnit::Feet, 6.0, 6.0, false};
    case MosaicPaper::Cm50: return {LenUnit::Cm, 50.0, 50.0, false};
    case MosaicPaper::M1: return {LenUnit::M, 1.0, 1.0, false};
    case MosaicPaper::M2: return {LenUnit::M, 2.0, 2.0, false};
    case MosaicPaper::Px5000: return {LenUnit::Pixel, 5000.0, 5000.0, false};
    case MosaicPaper::Px10000: return {LenUnit::Pixel, 10000.0, 10000.0, false};
    case MosaicPaper::Mp50: return {LenUnit::MegaPixel, 50.0, 50.0, false};
    case MosaicPaper::Mp100: return {LenUnit::MegaPixel, 100.0, 100.0, false};
    case MosaicPaper::Mp200: return {LenUnit::MegaPixel, 200.0, 200.0, false};
    case MosaicPaper::Mp500: return {LenUnit::MegaPixel, 500.0, 500.0, false};
    case MosaicPaper::Mp10000: return {LenUnit::MegaPixel, 10000.0, 10000.0, false};
    case MosaicPaper::Tiles30: return {LenUnit::Tiles, 30.0, 30.0, false};
    case MosaicPaper::Tiles50: return {LenUnit::Tiles, 50.0, 50.0, false};
    case MosaicPaper::WwwHhhInch: return {LenUnit::Inch, 1980.0, 1080.0, false};
    case MosaicPaper::MaskFile: return {LenUnit::MaskFile, 1.0, 1.0, false};
    case MosaicPaper::Custom: break;
    }
    return {LenUnit::Cm, 42.0, 29.0, true};
}

QString paperName(MosaicPaper paper)
{
    switch (paper) {
    case MosaicPaper::LetterA4: return QCoreApplication::translate("Mosaic", "信笺/A4");
    case MosaicPaper::A3: return QStringLiteral("A3");
    case MosaicPaper::Inch20: return QCoreApplication::translate("Mosaic", "20 英寸");
    case MosaicPaper::Feet3: return QCoreApplication::translate("Mosaic", "3 英尺");
    case MosaicPaper::Feet6: return QCoreApplication::translate("Mosaic", "6 英尺");
    case MosaicPaper::Cm50: return QCoreApplication::translate("Mosaic", "50 厘米");
    case MosaicPaper::M1: return QCoreApplication::translate("Mosaic", "1 米");
    case MosaicPaper::M2: return QCoreApplication::translate("Mosaic", "2 米");
    case MosaicPaper::Px5000: return QCoreApplication::translate("Mosaic", "5000 像素");
    case MosaicPaper::Px10000: return QCoreApplication::translate("Mosaic", "10000 像素");
    case MosaicPaper::Mp50: return QCoreApplication::translate("Mosaic", "50 兆像素");
    case MosaicPaper::Mp100: return QCoreApplication::translate("Mosaic", "100 兆像素");
    case MosaicPaper::Mp200: return QCoreApplication::translate("Mosaic", "200 兆像素");
    case MosaicPaper::Mp500: return QCoreApplication::translate("Mosaic", "500 兆像素");
    case MosaicPaper::Mp10000: return QCoreApplication::translate("Mosaic", "10000 兆像素");
    case MosaicPaper::Tiles30: return QCoreApplication::translate("Mosaic", "30 块镶元");
    case MosaicPaper::Tiles50: return QCoreApplication::translate("Mosaic", "50 块镶元");
    case MosaicPaper::WwwHhhInch: return QCoreApplication::translate("Mosaic", "www × hhh 英寸");
    case MosaicPaper::MaskFile: return QCoreApplication::translate("Mosaic", "蒙板文件");
    case MosaicPaper::Custom: break;
    }
    return QCoreApplication::translate("Mosaic", "自定义");
}

QVector<MosaicPattern> allPatterns()
{
    QVector<MosaicPattern> v;
    v.reserve(int(sizeof(kPatterns) / sizeof(kPatterns[0])));
    for (const PatternDef &d : kPatterns)
        v << d.p;
    return v;
}

MosaicPattern patternAt(int index)
{
    const QVector<MosaicPattern> all = allPatterns();
    return all.at(qBound(0, index, all.size() - 1));
}

QString patternName(MosaicPattern p)
{
    // 表里存的是中文原文；没装翻译器时 translate() 原样返回，所以中文界面零成本。
    return QCoreApplication::translate("Mosaic", patternDef(p).name);
}

double patternAspect(MosaicPattern p)
{
    return patternDef(p).aspect;
}

int patternKind(MosaicPattern p)
{
    return patternDef(p).kind;
}

bool patternIsParquet(MosaicPattern p)
{
    return patternDef(p).kind == 3;
}

QPair<int, int> parquetGroupCounts(MosaicPattern p)
{
    return parquetCounts(p);
}

QPair<int, int> mixedBandCounts(MosaicPattern p)
{
    return mixedBandCycle(p);
}

// 花式能否走参考软件同款的 45° 斜排 —— 推导见 planCellList 里 kind == 3 那段：
// 镶元按「单位格」切成 pu × qu（4:3 → 4×3、3:2 → 3×2、16:9 → 16×9），斜排格点
// march = N·pu + qu、Py = pu·(N+1)、Px = qu·Py 对**任意 N:M** 都闭合（1:1/2:1/3:1/1:2/1:3
// 的竖版格点都跟参考软件成品逐格量过），但镶元宽高比得满足 pu == qu + 1 —— 也就是
// 4:3、3:2 这类「相邻整数比」；16:9 那种跨距大的比例竖版找不到可用的路链，
// 1:1 则横竖同形、斜排没有意义，两者都退回竖版条带 + 横版铺砖的兜底排布。
bool parquetUsesDiagonal(MosaicPattern p, TileAspect aspect)
{
    if (patternDef(p).kind != 3)
        return false;
    int pu = 4, qu = 3;
    tileAspectUnits(aspect, pu, qu);
    return pu == qu + 1;
}

QString tileAspectName(TileAspect v)
{
    switch (v) {
    case TileAspect::Ar4_3: return QStringLiteral("4:3");
    case TileAspect::Ar3_2: return QStringLiteral("3:2");
    case TileAspect::Ar16_9: return QStringLiteral("16:9");
    case TileAspect::Ar1_1: return QStringLiteral("1:1");
    }
    return QStringLiteral("4:3");
}

double tileAspectValue(TileAspect v)
{
    switch (v) {
    case TileAspect::Ar4_3: return 4.0 / 3.0;
    case TileAspect::Ar3_2: return 3.0 / 2.0;
    case TileAspect::Ar16_9: return 16.0 / 9.0;
    case TileAspect::Ar1_1: return 1.0;
    }
    return 4.0 / 3.0;
}

// 横版/竖版由「镶元宽高比」定形；花式/混合系列的 N:M 自己就是几何比例。
//
// ⚠️ 花式/混合的「N横 1竖」说的是**块数比例**，不是镶元形状 —— 镶元本身仍然是
//    「镶元宽高比」那一档（默认 4:3）。参考软件实测：花式（3横1竖）+ 4:3 的镶元
//    是 96×72 与 72×96 两种朝向，横竖列宽 96 / 72；它的「51 × 38」也是按 4:3 算出来的。
//    以前这里对 kind 3/4/5 返回 patternAspect（3.0），于是镶元被算成 145×48 的 3:1 长条，
//    列数只剩 34、带高 437 —— 预览上的格子又稀又怪，跟参考软件完全对不上。
double patternBaseAspect(const MosaicParams &p)
{
    return qMax(0.05, tileAspectValue(p.tileAspect));
}

// ---------------------------------------------------------------- 输出枚举名

QString imageCompareName(ImageCompare v)
{
    switch (v) {
    case ImageCompare::Best: return QCoreApplication::translate("Mosaic", "最佳品质");
    case ImageCompare::Stronger: return QCoreApplication::translate("Mosaic", "较强");
    case ImageCompare::Weaker: return QCoreApplication::translate("Mosaic", "较弱");
    }
    return QCoreApplication::translate("Mosaic", "最佳品质");
}

QString imageDetailName(ImageDetail v)
{
    switch (v) {
    case ImageDetail::Automatic: return QCoreApplication::translate("Mosaic", "自动");
    case ImageDetail::None: return QCoreApplication::translate("Mosaic", "无细节");
    case ImageDetail::VeryLow: return QCoreApplication::translate("Mosaic", "极低细节");
    case ImageDetail::Low: return QCoreApplication::translate("Mosaic", "低细节");
    case ImageDetail::Medium: return QCoreApplication::translate("Mosaic", "中等细节");
    case ImageDetail::High: return QCoreApplication::translate("Mosaic", "高细节");
    case ImageDetail::VeryHigh: return QCoreApplication::translate("Mosaic", "超高细节");
    case ImageDetail::Maximum: return QCoreApplication::translate("Mosaic", "最高细节");
    }
    return QCoreApplication::translate("Mosaic", "自动");
}

int imageDetailShortlist(ImageDetail v)
{
    switch (v) {
    case ImageDetail::None: return 1;
    case ImageDetail::VeryLow: return 8;
    case ImageDetail::Low: return 16;
    case ImageDetail::Medium: return 32;
    case ImageDetail::High: return 64;
    case ImageDetail::VeryHigh: return 128;
    case ImageDetail::Maximum: return 1 << 30;   // 全部素材
    case ImageDetail::Automatic: break;
    }
    return kShortlist;
}

QString colorPriorityName(ColorChangePriority v)
{
    switch (v) {
    case ColorChangePriority::HighTile: return QCoreApplication::translate("Mosaic", "高镶元品质");
    case ColorChangePriority::GoodTile: return QCoreApplication::translate("Mosaic", "较好的镶元品质");
    case ColorChangePriority::Balanced: return QCoreApplication::translate("Mosaic", "均衡的");
    case ColorChangePriority::GoodDetail: return QCoreApplication::translate("Mosaic", "较好细节的");
    case ColorChangePriority::HighDetail: return QCoreApplication::translate("Mosaic", "高细节的");
    }
    return QCoreApplication::translate("Mosaic", "均衡的");
}

double colorPriorityScale(ColorChangePriority v)
{
    switch (v) {
    case ColorChangePriority::HighTile: return 0.55;   // 尽量保住镶元原色
    case ColorChangePriority::GoodTile: return 0.80;
    case ColorChangePriority::Balanced: return 1.00;
    case ColorChangePriority::GoodDetail: return 1.25; // 更贴合马赛克图
    case ColorChangePriority::HighDetail: return 1.50; // 色阶/饱和度/局部一起改
    }
    return 1.0;
}

QString tileOrderName(TileOrder v)
{
    switch (v) {
    case TileOrder::Folder: return QCoreApplication::translate("Mosaic", "文件夹");
    case TileOrder::Sequential: return QCoreApplication::translate("Mosaic", "序列");
    case TileOrder::SequentialDate: return QCoreApplication::translate("Mosaic", "按日期");
    case TileOrder::Random: return QCoreApplication::translate("Mosaic", "随机");
    }
    return QCoreApplication::translate("Mosaic", "文件夹");
}

QString borderColorName(BorderColor v)
{
    switch (v) {
    case BorderColor::Black: return QCoreApplication::translate("Mosaic", "黑色");
    case BorderColor::White: return QCoreApplication::translate("Mosaic", "白色");
    case BorderColor::Red: return QCoreApplication::translate("Mosaic", "红色");
    case BorderColor::Blue: return QCoreApplication::translate("Mosaic", "蓝色");
    case BorderColor::Green: return QCoreApplication::translate("Mosaic", "绿色");
    case BorderColor::Yellow: return QCoreApplication::translate("Mosaic", "黄色");
    case BorderColor::Orange: return QCoreApplication::translate("Mosaic", "橙色");
    case BorderColor::Cyan: return QCoreApplication::translate("Mosaic", "青色");
    case BorderColor::Purple: return QCoreApplication::translate("Mosaic", "紫色");
    case BorderColor::Gray: return QCoreApplication::translate("Mosaic", "灰色");
    case BorderColor::Custom: return QCoreApplication::translate("Mosaic", "nnn,nnn,nnn RGB值");
    }
    return QCoreApplication::translate("Mosaic", "黑色");
}

QColor borderColorValue(BorderColor v)
{
    switch (v) {
    case BorderColor::Black: return QColor(0, 0, 0);
    case BorderColor::White: return QColor(255, 255, 255);
    case BorderColor::Red: return QColor(220, 40, 40);
    case BorderColor::Blue: return QColor(40, 90, 220);
    case BorderColor::Green: return QColor(30, 160, 60);
    case BorderColor::Yellow: return QColor(240, 210, 40);
    case BorderColor::Orange: return QColor(240, 140, 30);
    case BorderColor::Cyan: return QColor(40, 190, 200);
    case BorderColor::Purple: return QColor(140, 60, 190);
    case BorderColor::Gray: return QColor(140, 140, 140);
    case BorderColor::Custom: break;
    }
    return QColor(Qt::black);
}

QColor borderColorResolved(const MosaicParams &p)
{
    if (p.borderColor == BorderColor::Custom)
        return p.borderCustom;
    return borderColorValue(p.borderColor);
}

// 下拉的展示顺序：无损在前、有损按品质降序。列不列得出去由 ImageIO::canSaveSuffix 决定。
const OutFileFormat *outFormatOrder(int *count)
{
    // 展示顺序和枚举值是两回事：后者存进 config 动不得，前者只是给人看的先后。
    static constexpr OutFileFormat kOrder[] = {
        OutFileFormat::Png, OutFileFormat::Webp, OutFileFormat::Tiff, OutFileFormat::Psd,
        OutFileFormat::Bmp, OutFileFormat::Ppm,
        OutFileFormat::Jpg100, OutFileFormat::Jpg95, OutFileFormat::Jpg80,
        OutFileFormat::Jpg60, OutFileFormat::Jpg40,
    };
    if (count != nullptr)
        *count = int(sizeof(kOrder) / sizeof(kOrder[0]));
    return kOrder;
}

// 档位名称：JPG 那几档的措辞照抄原版下拉；PNG / WebP 是原版没有、按同一句式补的
// 出口。为什么只列这些项见 Mosaic.h。
QString outFormatName(OutFileFormat v)
{
    switch (v) {
    case OutFileFormat::Png: return QCoreApplication::translate("Mosaic", "无损 (.PNG)");
    case OutFileFormat::Webp: return QCoreApplication::translate("Mosaic", "网页 (.WebP  80%)");
    case OutFileFormat::Tiff: return QCoreApplication::translate("Mosaic", "无损 (.TIFF)");
    case OutFileFormat::Psd: return QCoreApplication::translate("Mosaic", "Photoshop (.PSD)");
    case OutFileFormat::Bmp: return QCoreApplication::translate("Mosaic", "最佳品质 (.BMP)");
    case OutFileFormat::Ppm: return QCoreApplication::translate("Mosaic", "最佳品质 (.PPM)");
    case OutFileFormat::Jpg100: return QCoreApplication::translate("Mosaic", "超高品质 (.JPG  100%)");
    case OutFileFormat::Jpg95: return QCoreApplication::translate("Mosaic", "高品质 (.JPG  95%)");
    case OutFileFormat::Jpg80: return QCoreApplication::translate("Mosaic", "较高品质 (.JPG  80%)");
    case OutFileFormat::Jpg60: return QCoreApplication::translate("Mosaic", "一般品质 (.JPG  60%)");
    case OutFileFormat::Jpg40: return QCoreApplication::translate("Mosaic", "低品质 (.JPG  40%)");
    }
    return QCoreApplication::translate("Mosaic", "高品质 (.JPG  95%)");
}

QString outFormatSuffix(OutFileFormat v)
{
    switch (v) {
    case OutFileFormat::Png: return QStringLiteral("png");
    case OutFileFormat::Webp: return QStringLiteral("webp");
    case OutFileFormat::Tiff: return QStringLiteral("tiff");
    case OutFileFormat::Psd: return QStringLiteral("psd");
    case OutFileFormat::Bmp: return QStringLiteral("bmp");
    case OutFileFormat::Ppm: return QStringLiteral("ppm");
    case OutFileFormat::Jpg100:
    case OutFileFormat::Jpg95:
    case OutFileFormat::Jpg80:
    case OutFileFormat::Jpg60:
    case OutFileFormat::Jpg40: return QStringLiteral("jpg");
    }
    return QStringLiteral("jpg");
}

int outFormatQuality(OutFileFormat v)
{
    switch (v) {
    case OutFileFormat::Jpg100: return 100;
    case OutFileFormat::Jpg95: return 95;
    case OutFileFormat::Jpg80: return 80;
    case OutFileFormat::Jpg60: return 60;
    case OutFileFormat::Jpg40: return 40;
    case OutFileFormat::Webp: return 80;
    case OutFileFormat::Png:
    case OutFileFormat::Tiff:
    case OutFileFormat::Psd:
    case OutFileFormat::Bmp:
    case OutFileFormat::Ppm: break;   // 无损格式没有「质量」可给
    }
    return -1;
}

QString subdirModeName(SubdirMode v)
{
    switch (v) {
    case SubdirMode::None: return QCoreApplication::translate("Mosaic", "不建立子目录");
    case SubdirMode::Create: return QCoreApplication::translate("Mosaic", "建立一个子目录");
    case SubdirMode::New: return QCoreApplication::translate("Mosaic", "新建一个子目录");
    }
    return QCoreApplication::translate("Mosaic", "不建立子目录");
}

QString fileNameModeName(FileNameMode v)
{
    return v == FileNameMode::New ? QCoreApplication::translate("Mosaic", "保存一个新的马赛克图")
                                  : QCoreApplication::translate("Mosaic", "覆盖当前的马赛克图");
}

QString splitUnitName(SplitUnit v)
{
    switch (v) {
    case SplitUnit::Pixel: return QCoreApplication::translate("Mosaic", "像素");
    case SplitUnit::Tiles: return QCoreApplication::translate("Mosaic", "镶元数");
    case SplitUnit::ColumnsRows: return QCoreApplication::translate("Mosaic", "行列数");
    }
    return QCoreApplication::translate("Mosaic", "像素");
}

QString tileDirModeName(TileDirMode v)
{
    switch (v) {
    case TileDirMode::Include: return QCoreApplication::translate("Mosaic", "含子目录");
    case TileDirMode::OnlyRoot: return QCoreApplication::translate("Mosaic", "仅本目录");
    case TileDirMode::Exclude: return QCoreApplication::translate("Mosaic", "排除指定");
    }
    return QCoreApplication::translate("Mosaic", "含子目录");
}

QString finalActionName(FinalAction v)
{
    switch (v) {
    case FinalAction::Ask: return QCoreApplication::translate("Mosaic", "询问");
    case FinalAction::OpenFolder: return QCoreApplication::translate("Mosaic", "打开文件夹");
    case FinalAction::Nothing: return QCoreApplication::translate("Mosaic", "无动作");
    }
    return QCoreApplication::translate("Mosaic", "询问");
}

QString procPriorityName(ProcPriority v)
{
    switch (v) {
    case ProcPriority::Lowest: return QCoreApplication::translate("Mosaic", "最低");
    case ProcPriority::VeryLow: return QCoreApplication::translate("Mosaic", "很低");
    case ProcPriority::Low: return QCoreApplication::translate("Mosaic", "低");
    case ProcPriority::Lower: return QCoreApplication::translate("Mosaic", "较低");
    case ProcPriority::Normal: return QCoreApplication::translate("Mosaic", "普通");
    case ProcPriority::High: return QCoreApplication::translate("Mosaic", "高");
    case ProcPriority::Higher: return QCoreApplication::translate("Mosaic", "较高");
    case ProcPriority::Highest: return QCoreApplication::translate("Mosaic", "最高");
    }
    return QCoreApplication::translate("Mosaic", "最低");
}

QString tileAreaName(TilePriorityArea v)
{
    switch (v) {
    case TilePriorityArea::CenterWide: return QCoreApplication::translate("Mosaic", "中央 宽");
    case TilePriorityArea::CenterStrong: return QCoreApplication::translate("Mosaic", "中央 强");
    case TilePriorityArea::CenterSmall: return QCoreApplication::translate("Mosaic", "中央 小");
    case TilePriorityArea::Edge: return QCoreApplication::translate("Mosaic", "边缘");
    case TilePriorityArea::All: return QCoreApplication::translate("Mosaic", "全部");
    case TilePriorityArea::None: return QCoreApplication::translate("Mosaic", "无");
    }
    return QCoreApplication::translate("Mosaic", "中央 宽");
}

// ---------------------------------------------------------------- 尺寸换算

QSize mosaicOutputSize(double wCm, double hCm, int dpi)
{
    // 截断而不是四舍五入：参考软件的 A3（42 × 29 cm）@300PPI 正好显示 4960 × 3425，
    // 42/2.54*300 = 4960.63 截断后就是 4960；四舍五入会多出 1 像素。
    const int w = qMax(16, int(wCm / 2.54 * dpi));
    const int h = qMax(16, int(hCm / 2.54 * dpi));
    return QSize(w, h);
}

QSize mosaicTileSize(const QSize &output, int tilesPerRow, double aspect)
{
    const int cols = qMax(1, tilesPerRow);
    const int tw = qMax(4, output.width() / cols);
    const double a = qMax(0.05, aspect);
    const int th = qMax(4, qRound(tw / a));
    return QSize(tw, th);
}

int mosaicRows(const QSize &output, const QSize &tile)
{
    if (tile.height() <= 0)
        return 1;
    return qMax(1, qRound(double(output.height()) / tile.height()));
}

// 单块镶元的像素尺寸，**只由「镶元尺寸」参数决定**（与画布尺寸无关）。
// 「块镶元 / 块镶元 x 行」这类相对口径在画布未知时无解 → 取 2 厘米的名义值。
static QSize tilePixelSizeAbsolute(const MosaicParams &p)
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

// 每行块数：TileUnit = TilesPerRow 时直接用 TileSize；否则由镶元实际尺寸反推。
static int effectiveTilesPerRow(const MosaicParams &p, const QSize &out)
{
    // 「马赛克图尺寸 = N 块镶元」时行/列数由画布尺寸直接给出，镶元尺寸参数不参与
    if (p.sizeUnit == LenUnit::Tiles)
        return qMax(1, int(std::lround(p.sizeWidth)));

    if (p.tileUnit == TileUnit::TilesPerRow)
        return qMax(1, int(std::lround(p.tileSize)));

    if (p.tileUnit == TileUnit::Tiles) {
        // 「共 N 块镶元」→ 按画布宽高比与样式宽高比分摊到每行
        const double a = patternBaseAspect(p);
        const double n = qMax(1.0, p.tileSize);
        const double aspect = double(out.width()) / qMax(1, out.height());
        // n = cols * rows, cols/rows = aspect / a  →  cols = sqrt(n*aspect/a)
        const double cols = std::sqrt(n * aspect / a);
        return qMax(1, int(std::lround(cols)));
    }

    // 其余单位都是「镶元的实际长度」→ 先换成厘米再换算成像素
    double cm = 0.0;
    switch (p.tileUnit) {
    case TileUnit::Cm: cm = p.tileSize; break;
    case TileUnit::Inch: cm = p.tileSize * 2.54; break;
    case TileUnit::Pixel: {
        const int tw = qMax(4, int(std::lround(p.tileSize)));
        return qMax(1, out.width() / tw);
    }
    default: break;
    }
    if (cm <= 0.0)
        return 40;
    const int px = qMax(4, int(std::lround(cm / 2.54 * p.resolution)));
    return qMax(1, out.width() / px);
}

QSize MosaicParams::limitSize() const
{
    // 蒙板模式：原版手册「The size of the maskfile determines the size of the final
    // mosaic」—— 画布尺寸完全由蒙板图决定，宽/高/分辨率/规格都不参与。
    if (sizeUnit == LenUnit::MaskFile)
        return maskSize;

    if (sizeUnit == LenUnit::Pixel)
        return QSize(qMax(16, int(std::lround(sizeWidth))),
                     qMax(16, int(std::lround(sizeHeight))));

    if (sizeUnit == LenUnit::MegaPixel) {
        // 原版手册：写 50 MP 时「总尺寸 宽 × 高 = 50 百万像素」，与 PX（最长边上限）不同。
        // 比例取当前规格预设的宽高比（自定义时退回 42:29）。
        const double total = qMax(0.01, sizeWidth) * 1e6;
        const PaperPreset pre = paperPreset(paper);
        const double ar = (pre.keepUser || pre.width <= 0.0 || pre.height <= 0.0)
                              ? (42.0 / 29.0)
                              : (pre.width / pre.height);
        const double h = std::sqrt(total / ar);
        const double w = h * ar;
        return QSize(qMax(16, int(std::lround(w))), qMax(16, int(std::lround(h))));
    }

    if (sizeUnit == LenUnit::Tiles) {
        // 「宽 × 高 块镶元」→ 画布像素 = 块数 × 单块像素尺寸
        const QSize t = tilePixelSizeAbsolute(*this);
        return QSize(qMax(16, int(std::lround(sizeWidth)) * t.width()),
                     qMax(16, int(std::lround(sizeHeight)) * t.height()));
    }

    return mosaicOutputSize(lenToCm(sizeWidth, sizeUnit),
                            lenToCm(sizeHeight, sizeUnit), resolution);
}

QSize MosaicParams::outputSize() const
{
    const QSize limit = limitSize();
    if (limit.isEmpty())
        return limit;

    // 蒙板模式：按源图宽高比**裁剪**蒙板尺寸（原版手册：cropped to match the aspect
    // ratio of the input image）。注意是裁剪不是留白 —— 蒙板的构图不该被改变比例。
    if (sizeUnit == LenUnit::MaskFile) {
        if (sourceAspect <= 0.0)
            return limit;
        const double maskAspect = double(limit.width()) / qMax(1, limit.height());
        QSize out = limit;
        if (maskAspect > sourceAspect)
            out.setWidth(qMax(16, int(std::lround(limit.height() * sourceAspect))));
        else
            out.setHeight(qMax(16, int(std::lround(limit.width() / sourceAspect))));
        return out;
    }

    if (sourceAspect <= 0.0)
        return limit;

    // 把源图的宽高比等比装进纸张上限里（宁可留白也不拉伸）。
    // 参考软件把这个上限叫「上限尺寸」而不是「画布尺寸」，就是这个原因。
    const double limitAspect = double(limit.width()) / double(limit.height());
    QSize out = limit;
    if (sourceAspect > limitAspect)
        out.setHeight(qMax(16, int(std::lround(limit.width() / sourceAspect))));
    else
        out.setWidth(qMax(16, int(std::lround(limit.height() * sourceAspect))));
    return out;
}

QSize MosaicParams::tilePixelSize() const
{
    const QSize out = outputSize();
    // 蒙板模式下镶元尺寸由每块区域自己决定（见 analyzeMask），这里给一个
    // 名义尺寸仅供界面显示，取最大区域的实际尺寸。
    if (sizeUnit == LenUnit::MaskFile)
        return maskMaxRegion.isEmpty() ? QSize(64, 64) : maskMaxRegion;
    return mosaicTileSize(out, effectiveTilesPerRow(*this, out), patternBaseAspect(*this));
}

QSize MosaicParams::tilePixelSizeLimit() const
{
    // 蒙板模式：素材库按「最大区域」的长边载入（上限 512，再大没意义）。
    // 区域尺寸千差万别，用小尺寸载库会让大区域糊掉。
    if (sizeUnit == LenUnit::MaskFile) {
        const QSize r = maskMaxRegion.isEmpty() ? QSize(64, 64) : maskMaxRegion;
        const int edge = qBound(32, qMax(r.width(), r.height()), 512);
        return QSize(edge, edge);
    }
    const QSize lim = limitSize();
    return mosaicTileSize(lim, effectiveTilesPerRow(*this, lim), patternBaseAspect(*this));
}

// ---------------------------------------------------------------- 变形

QTransform mosaicVariantTransform(int variant)
{
    // D4 群：先镜像（v >= 4），再按 v&3 旋转。
    // 顺序不重要 —— 只要「特征提取」和「绘制」用同一个函数，两者必然一致。
    QTransform t;
    if (variant >= 4)
        t.scale(-1.0, 1.0);
    switch (variant & 3) {
    case 1: t.rotate(90); break;
    case 2: t.rotate(180); break;
    case 3: t.rotate(270); break;
    default: break;
    }
    return t;
}

QVector<int> mosaicEnabledVariants(const MosaicParams &p)
{
    QVector<int> ids;
    auto add = [&ids](int v) {
        if (!ids.contains(v))
            ids << v;
    };

    // 0..3 = 原图 / 旋90 / 旋180 / 旋270，4..7 = 各再叠一次水平镜像
    // 每个勾选只放出自己那一个朝向（以前 90 度顺带把 270 也放了出来，
    // 于是「旋转 270 度」只在没勾 90 时才起作用，两个开关看着像重复选项）。
    if (p.vOriginal)
        add(0);
    if (p.vRotate90)
        add(1);
    if (p.vRotate180)
        add(2);
    if (p.vRotate270)
        add(3);
    if (p.vMirror) {
        if (p.vOriginal)
            add(4);
        if (p.vRotate90)
            add(5);
        if (p.vRotate180)
            add(6);
        if (p.vRotate270)
            add(7);
    }
    // 垂直翻转 == 水平镜像 + 旋转 180（编号 6）
    if (p.vFlipVertically)
        add(6);

    if (ids.isEmpty())
        ids << 0;   // 全不勾时退回原图，否则一块都放不上去
    return ids;
}

// ---------------------------------------------------------------- 素材库

void MosaicLibrary::clear()
{
    tiles_.clear();
    skipped_.clear();
    folder_.clear();
    tileSize_ = QSize();
}

void MosaicLibrary::filterByPaths(const QStringList &paths)
{
    if (paths.isEmpty() || tiles_.isEmpty())
        return;

    QSet<QString> keep;
    keep.reserve(paths.size());
    for (const QString &p : paths) {
        const QString abs = QFileInfo(p).absoluteFilePath();
        keep.insert(abs);
        keep.insert(QDir::toNativeSeparators(abs));
    }

    QVector<MosaicTileSource> filtered;
    filtered.reserve(tiles_.size());
    for (const MosaicTileSource &t : tiles_) {
        if (keep.contains(t.path) || keep.contains(QDir::toNativeSeparators(t.path)))
            filtered << t;
    }
    // 一个都没匹配上（比如列表是别的目录生成的）→ 保持原样，别把库清空
    if (!filtered.isEmpty())
        tiles_ = filtered;
}

bool MosaicLibrary::loadFromFolder(const QString &dir, const QSize &tileSize, int maxTiles,
                                   const std::function<bool(int, int)> &progress,
                                   const std::function<bool()> &cancel,
                                   TileDirMode mode, const QStringList &excludeDirs)
{
    clear();
    if (dir.isEmpty() || tileSize.isEmpty())
        return false;

    QDir root(dir);
    if (!root.exists())
        return false;

    folder_ = root.absolutePath();
    tileSize_ = tileSize;

    // 扫描（后缀过滤 / 排除目录 / 按路径排序）与批量压缩、文件列表共用 core/io/FileScan。
    // 只有「排除指定」档才应用 excludeDirs —— 另两档下原版不看这个列表。
    QVector<ImageScanEntry> files = algo::scanImages(
        dir, mode != TileDirMode::OnlyRoot,
        mode == TileDirMode::Exclude ? excludeDirs : QStringList {});

    if (files.size() > maxTiles)
        files = files.mid(0, maxTiles);

    // 并行解码 + 预处理。素材目录动辄上千张图，串行解码纯粹是在等磁盘和 libjpeg，
    // 并行之后（核数倍）才谈得上「可用」。每个任务只碰自己的那张图，天然线程安全。
    //
    // 但并发数要夹一道闸门：JPEG 能让解码器边解边缩（几乎不吃内存），PNG / WebP 没有
    // 这条路子，一张 4000×3000 的原图解出来就是 45 MB，十几条线程一起上峰值就是几 GB。
    const int decoders = qBound(2, QThread::idealThreadCount() / 3, 6);
    auto gate = QSharedPointer<QSemaphore>::create(decoders);
    auto loader = [&tileSize, gate](const ImageScanEntry &e) {
        QSemaphoreReleaser slot(gate.data());
        MosaicTileSource t;
        // 先记下路径：解码失败时也要靠它告诉用户「哪张被跳过了」
        t.path = e.path;
        t.scanSeq = e.scanSeq;
        t.mtimeMs = e.mtimeMs;
        // 直接让解码器缩到镶元尺寸附近 —— 不要先把 4000px 原图整个解出来再缩。
        // 结果是「长边贴合镶元框、保持原始宽高比、不裁剪」的图，绘制时再决定拉伸还是裁切。
        // 载入后立刻丢弃原图：几百张原图全留着会把内存吃光。
        const QImage fit = loadImageScaled(e.path, tileSize);
        if (fit.isNull() || fit.width() < 4 || fit.height() < 4)
            return t;   // image 为空 → 记为跳过

        t.image = fit.convertToFormat(QImage::Format_RGB32);

        // 先缩到 8×8 再取各变形特征：对 8×8 做旋转/镜像就是纯置换，几乎不花时间，
        // 且与绘制时对整块镶元用同一个 QTransform，朝向严格一致。
        const QImage f8 = t.image.scaled(kFeature, kFeature, Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation)
                              .convertToFormat(QImage::Format_RGB32);
        t.feature = featureFromScaled(f8);
        avgOf(t.feature, t.avg);
        t.variantFeature.resize(8);
        for (int v = 0; v < 8; ++v)
            t.variantFeature[v] = featureFromScaled(
                f8.transformed(mosaicVariantTransform(v), Qt::FastTransformation));
        return t;
    };

    QFuture<MosaicTileSource> fut = QtConcurrent::mapped(files, loader);
    while (!fut.isFinished()) {
        QThread::msleep(100);
        if ((progress && !progress(fut.progressValue(), files.size()))
            || (cancel && cancel())) {
            fut.cancel();
            break;
        }
    }
    fut.waitForFinished();

    const QList<MosaicTileSource> loaded = fut.results();
    for (const MosaicTileSource &t : loaded) {
        if (t.image.isNull())
            skipped_ << t.path;
        else
            tiles_ << t;
    }
    // 取消 / 中断时把没跑到的那部分也记进 skipped，界面上好提示
    if (loaded.size() < files.size()) {
        for (int i = loaded.size(); i < files.size(); ++i)
            skipped_ << files[i].path;
    }

    return !tiles_.empty();
}

// ---------------------------------------------------------------- 蒙板分割

// 原版手册 pp.33-39「Irregular Mosaics」：
//   · 每块**连通同色区域**变成一块镶元；
//   · **白色 = 背景**，不铺镶元（成品里用边框色填上）；
//   · **黑色 = 并入最近的镶元**（用来画勾勒形状的细线/曲线）；
//   · 太小的同色区域同样并入最近邻；
//   · 蒙板尺寸决定成品尺寸。
// 实现要点：先在**工作分辨率**（长边 ≤ 2400）上做分割，再把区域缩放回输出尺寸 ——
// 分割只关心形状，拿 8000px 的蒙板全分辨率跑会白吃几百 MB 内存。
QVector<MaskRegion> analyzeMask(const QImage &mask, const QSize &output, int minArea)
{
    QVector<MaskRegion> regions;
    if (mask.isNull() || output.isEmpty())
        return regions;

    QSize work = output;
    if (work.width() > kMaxWorkEdge) {
        work.setHeight(qMax(1, qRound(double(work.height()) * kMaxWorkEdge / work.width())));
        work.setWidth(kMaxWorkEdge);
    }
    if (work.isEmpty())
        return regions;

    // 缩到工作分辨率并拍平成一块连续内存（比反复 constScanLine 快得多）。
    // 用 KeepAspectRatioByExpanding + 居中裁剪，与 outputSize() 在蒙板模式下的
    // 「裁到源图宽高比」口径保持一致 —— 否则区域形状会被拉伸变形。
    QImage small = mask.scaled(work, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (small.width() > work.width() || small.height() > work.height()) {
        small = small.copy(QRect((small.width() - work.width()) / 2,
                                 (small.height() - work.height()) / 2,
                                 work.width(), work.height()));
    }
    small = small.convertToFormat(QImage::Format_RGB32);
    const int W = small.width(), H = small.height();
    if (W < 2 || H < 2)
        return regions;
    const int N = W * H;
    QVector<QRgb> pix(N);
    for (int y = 0; y < H; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(small.constScanLine(y));
        std::copy(line, line + W, pix.begin() + y * W);
    }

    // 量化键：每通道 16 级。蒙板要求纯色，但 JPEG 压缩会带轻微噪点，
    // 量化后同一块区域才落在同一个键上（否则一块区域会被切成几十个碎片）。
    constexpr int kQ = 16;
    QVector<int> key(N);
    for (int i = 0; i < N; ++i) {
        const QRgb p = pix[i];
        key[i] = (qRed(p) / kQ) * 256 + (qGreen(p) / kQ) * 16 + (qBlue(p) / kQ);
    }

    // ---- 1. 连通分量（4 邻域 + 显式栈，避免递归爆栈）----
    struct Comp {
        QRect bounds;
        qint64 rs = 0, gs = 0, bs = 0, n = 0;
        bool white = false;   // 背景
        bool black = false;   // 轮廓线，并入最近邻
        bool valid = false;   // 单独成块
        int ar = 0, ag = 0, ab = 0;
    };
    QVector<int> label(N, -1);
    QVector<Comp> comps;
    QVector<int> stack;
    stack.reserve(4096);

    for (int seed = 0; seed < N; ++seed) {
        if (label[seed] >= 0)
            continue;
        const int id = comps.size();
        const int k = key[seed];
        Comp c;
        int minx = W, maxx = -1, miny = H, maxy = -1;
        stack.clear();
        stack << seed;
        label[seed] = id;
        while (!stack.isEmpty()) {
            const int p = stack.takeLast();
            const int x = p % W, y = p / W;
            const QRgb px = pix[p];
            c.rs += qRed(px);
            c.gs += qGreen(px);
            c.bs += qBlue(px);
            ++c.n;
            if (x < minx) minx = x;
            if (x > maxx) maxx = x;
            if (y < miny) miny = y;
            if (y > maxy) maxy = y;
            if (x > 0 && label[p - 1] < 0 && key[p - 1] == k) {
                label[p - 1] = id;
                stack << (p - 1);
            }
            if (x + 1 < W && label[p + 1] < 0 && key[p + 1] == k) {
                label[p + 1] = id;
                stack << (p + 1);
            }
            if (y > 0 && label[p - W] < 0 && key[p - W] == k) {
                label[p - W] = id;
                stack << (p - W);
            }
            if (y + 1 < H && label[p + W] < 0 && key[p + W] == k) {
                label[p + W] = id;
                stack << (p + W);
            }
        }
        if (maxx < 0)
            continue;
        c.bounds = QRect(minx, miny, maxx - minx + 1, maxy - miny + 1);
        c.ar = int(c.rs / qMax<qint64>(1, c.n));
        c.ag = int(c.gs / qMax<qint64>(1, c.n));
        c.ab = int(c.bs / qMax<qint64>(1, c.n));
        // 白 = 背景；黑 = 用户画的轮廓线（并入最近邻，不单独成块）；
        // 其余且够大的才单独成块。
        c.white = (c.ar > 224 && c.ag > 224 && c.ab > 224);
        c.black = (c.ar < 40 && c.ag < 40 && c.ab < 40);
        c.valid = !c.white && !c.black && (c.n >= qMax(1, minArea));
        comps << c;
    }
    if (comps.isEmpty())
        return regions;

    // ---- 2. 黑色 / 过小区域并入最近的镶元 ----
    // 多源 BFS：以所有有效区域的像素为种子向外扩散；白色像素是「墙」，不被吞掉。
    QVector<int> queue;
    queue.reserve(qMin(N, N / 4 + 16));
    for (int i = 0; i < N; ++i) {
        const int id = label[i];
        if (id >= 0 && comps[id].valid)
            queue << i;
    }
    for (int qi = 0; qi < queue.size(); ++qi) {
        const int p = queue[qi];
        const int id = label[p];
        const int x = p % W, y = p / W;
        const auto adopt = [&](int q) {
            const int qid = label[q];
            if (qid < 0)
                return;
            if (comps[qid].valid || comps[qid].white)
                return;             // 已是有效块 / 是背景 → 不动
            label[q] = id;          // 黑像素或碎块 → 并入
            queue << q;
        };
        if (x > 0)
            adopt(p - 1);
        if (x + 1 < W)
            adopt(p + 1);
        if (y > 0)
            adopt(p - W);
        if (y + 1 < H)
            adopt(p + W);
    }

    // ---- 3. 重建合并后的包围盒与形状（按扫描线游程，避免逐像素 QRegion 运算）----
    QVector<QRect> bounds(comps.size(), QRect());
    QVector<QVector<QRect>> runs(comps.size());
    for (int y = 0; y < H; ++y) {
        int x = 0;
        const int row = y * W;
        while (x < W) {
            const int id = label[row + x];
            if (id < 0 || !comps[id].valid) {
                ++x;
                continue;
            }
            int x1 = x;
            while (x1 + 1 < W && label[row + x1 + 1] == id)
                ++x1;
            const QRect r(x, y, x1 - x + 1, 1);
            runs[id] << r;
            bounds[id] = bounds[id].isNull() ? r : bounds[id].united(r);
            x = x1 + 1;
        }
    }

    // ---- 4. 缩放回输出尺寸 ----
    QTransform t;
    t.scale(double(output.width()) / W, double(output.height()) / H);
    for (int id = 0; id < comps.size(); ++id) {
        if (!comps[id].valid || bounds[id].isNull() || runs[id].isEmpty())
            continue;
        MaskRegion reg;
        reg.bounds = t.mapRect(bounds[id]);
        reg.shape.setRects(runs[id].constData(), runs[id].size());
        reg.shape = t.map(reg.shape);   // Qt6 去掉了 QRegion::transformed，改用 QTransform::map
        reg.color = QColor(comps[id].ar, comps[id].ag, comps[id].ab);
        regions << reg;
    }
    return regions;
}

// ---------------------------------------------------------------- 生成

namespace {

// 一块格子的规划结果
struct Cell {
    QRect r;
    bool portrait = false;
    QRegion shape;      // 蒙板模式：这一块的真实形状（空 = 整块矩形）

    // 显式构造函数：两处调用点只给 r/portrait，走聚合初始化会触发
    // -Wmissing-field-initializers（虽然 shape 有默认构造、行为正确，但警告会淹掉真正的信号）
    Cell(const QRect &rect, bool isPortrait, const QRegion &sh = {})
        : r(rect), portrait(isPortrait), shape(sh) {}
};

// 位置优先级：0..1，越大表示这一区域越该拿到好镶元
double areaPriority(TilePriorityArea area, double nx, double ny)
{
    // nx/ny ∈ [0,1]，(0.5,0.5) 是画布中心；d ∈ [0,1] 是到中心的归一化距离
    const double dx = (nx - 0.5) * 2.0;
    const double dy = (ny - 0.5) * 2.0;
    const double d = qBound(0.0, std::sqrt(dx * dx + dy * dy) / 1.4142, 1.0);
    switch (area) {
    case TilePriorityArea::CenterWide: return 1.0 - d;            // 中心高，边缘低（较宽的中心区）
    case TilePriorityArea::CenterStrong: return std::pow(1.0 - d, 2.0);   // 中心极强
    case TilePriorityArea::CenterSmall: return d < 0.35 ? 1.0 : 1.0 - d;  // 只有很小的中心区
    case TilePriorityArea::Edge: return d;                        // 边缘高
    case TilePriorityArea::All: return 1.0;
    case TilePriorityArea::None: return 0.5;
    }
    return 0.5;
}

// 规划画布上的镶元格子（**画布坐标**）。
//
// buildMosaic 与 planGridLines（预览图上叠加的「布局框架」）共用这一份实现：
// 两处各写一套的话，预览画出来的格子与真正生成出来的排布迟早会对不上。
QVector<Cell> planCellList(const MosaicParams &params, const QSize &out, const QImage &mask)
{
    QVector<Cell> cells;

    // 蒙板模式：一块同色区域 = 一块镶元。Tile Size / Pattern / ½·¼ 细分全部忽略
    // （原版手册：「The parameters Tile Size, Pattern and More Options Tile Borders
    //   are ignored」）。区域形状不规则，用 QRegion 裁剪绘制。
    if (params.sizeUnit == LenUnit::MaskFile) {
        QImage maskImg = mask;
        if (maskImg.isNull() && !params.maskPath.isEmpty())
            maskImg = algo::loadImage(params.maskPath);
        if (maskImg.isNull())
            return cells;
        const QVector<MaskRegion> regs = analyzeMask(maskImg, out, 24);
        cells.reserve(regs.size());
        for (const MaskRegion &reg : regs)
            cells << Cell{reg.bounds, reg.bounds.height() > reg.bounds.width(), reg.shape};
        return cells;
    }

    const QSize tile = params.tilePixelSize();
    if (out.isEmpty() || tile.isEmpty())
        return cells;

    const int tw = qMax(2, tile.width());
    const int th = qMax(2, tile.height());
    const PatternDef &pd = patternDef(params.pattern);
    const int rowSpan = qMax(1, pd.rowSpan);   // 「（N行）」的错缝循环长度

    // 花式中心起排用的两条中心线（「以中心方框为开始，一次铺开整个图片」）
    const double cx = double(out.width()) / 2.0;
    const double cy = double(out.height()) / 2.0;

    if (pd.kind == 3) {
        // 花式（N横 M竖）：照抄参考软件的 **45° 斜排** —— 竖版沿对角线成串走位，
        // 横版挤在竖版串剩下的空隙里，整幅严丝合缝。
        //
        // 用户口径：
        //   ① 水平方向每 N 个横向矩形框后跟 M 个竖向矩形框，以中心方框为起点向四周铺开；
        //   ② 非边缘区域的矩形框**只有基准矩形和它转 90° 那一种**，不留缝、不留缺口、
        //      不留任何其他形状的碎块；
        //   ③ 横竖**块数**比就是 N:M（参考软件实测 3.06~3.13:1 ≈ 3:1）。
        //
        // 「单位格」写法：镶元 = pu × qu 个单位（4:3 → 4×3、3:2 → 3×2、16:9 → 16×9），
        //   单位边长 U = tw/pu、V = th/qu；竖版格 = qu × pu，横版块（N 块并排）= N·pu × qu。
        //   两层格点（α 横向、β 纵向，单位=一个单位格）：
        //     横版块  α = −march·r + Px·m         β = r
        //     竖版    α = (Px − qu) − march·k + Px·m  β = k        march = N·pu + qu
        //   周期 Py = pu·(N+1)、Px = qu·Py ⇒ 每条行线的 Px 宽里正好是 N 块横版 + 1 块竖版，
        //   面积 (N+1)·pu·qu == Px ⇒ 块数比就是 N:M ③，面积也刚好补满 ②。
        //
        // ⚠️ 这套格点只对 **pu == qu + 1** 的宽高比闭合（4:3、3:2）。看某一 β 行：横版块
        //   留出的「槽位集合」R = {march·j − qu | j=1..qu} ∪ {qu·march − qu + qu·t | t=0..pu−qu}，
        //   |R| 恰等于 pu（面积恒等）；而一块竖版跨 pu 行、每下一行槽位左移 march 格，
        //   所以它必须走 R 里一条**公差为 march 的等差路链**。这样的路链只在 pu == qu+1
        //   （R 的末段退化成一个 qu 宽槽）时存在；16:9（pu=16、qu=9）穷举 R 无路链 ⇒
        //   硬走斜排必然同时漏铺 + 交叠。所以 16:9 和正方形 1:1 都落到下面的兜底条带。
        //   参考软件成品逐格量过（4:3）：竖版格点 = (21,0)+Z(−7,1)+Z(24,0)（1:1）、
        //   (33,0)+Z(−11,1)+Z(36,0)（2:1）、(45,0)+Z(−15,1)+Z(48,0)（3:1），与上面完全对上。
        // ⚠️ 「1横M竖」= 把这套格点沿对角线**镜像**（α↔β，U 仍配 x、V 仍配 y）：
        //   镜像不破坏严丝合缝，横版块变成单块、竖版变成 M 块一列。
        const QPair<int, int> pc = parquetCounts(params.pattern);
        const int nLand = pc.first;                              // 样式说明的「N 横」
        const int nPort = pc.second;                             // 样式说明的「M 竖」
        // 格线一律 lround：相邻格取的是同一个「偏移 + 整数格点」，夹到画布后边界完全
        // 重合，不会因取整差 1 px 而露缝或交叠。
        auto clampX = [&](double x) { return qBound(0, int(std::lround(x)), out.width()); };
        auto clampY = [&](double y) { return qBound(0, int(std::lround(y)), out.height()); };

        int pu = 4, qu = 3;
        tileAspectUnits(params.tileAspect, pu, qu);
        const bool transposed = (nLand == 1 && nPort > 1);
        const int nGroup = transposed ? nPort : nLand;            // 并成一「块」的那一侧的块数
        // 斜排对任意 N:M 都闭合，但对镶元宽高比挑：只有 pu == qu + 1（4:3、3:2）竖版
        // 才有可用的路链，16:9 / 1:1 走下面的兜底条带（判据与 UI 提示共用一个函数）。
        const bool diagonal = parquetUsesDiagonal(params.pattern, params.tileAspect);

        if (diagonal) {
            const double U = double(tw) / pu;
            const double V = double(th) / qu;
            const qint64 Py = qint64(pu) * (nGroup + 1);          // 纵向周期（格）
            const qint64 Px = qint64(qu) * Py;                     // 横向周期（格）
            const qint64 march = qint64(nGroup) * pu + qu;        // 每下一行左移这么多格
            // 中心起排：r=0、m=0 那一块横版块的中心压在画布中心上。
            // α/β 谁是 x 看 transposed；两条中心线用同一个换算，保证整体位移一致。
            const double xUnits = double(out.width()) / 2.0 / U;   // 画布中心所在 x（单位格）
            const double yUnits = double(out.height()) / 2.0 / V;  // 画布中心所在 y（单位格）
            const double ta = transposed ? yUnits : xUnits;
            const double tb = transposed ? xUnits : yUnits;
            const double aExt = transposed ? double(out.height()) / V : double(out.width()) / U;
            const double bExt = transposed ? double(out.width()) / U : double(out.height()) / V;
            // 中心块左/上边界所在的格点原点；镜像时「横版块」在画布上其实是竖着的一列，
            // 所以朝向标记跟着换 —— 形状由 putCell 的轴映射保证（宽=pu·U、高=qu·V 才是横版）。
            const bool blockPortrait = transposed;
            const double aOrg = ta - double(nGroup * pu) / 2.0;    // 中心块左边界（α）
            const double bOrg = tb - double(qu) / 2.0;             // 中心块上边界（β）
            // 整数格点（α、β，相对中心块）→ 像素：正放时 α 走 x/U、β 走 y/V；
            // 镜像时 α 走 y/V、β 走 x/U —— 两种都是「横版块长边沿 α」的同一套格点。
            auto putCell = [&](qint64 ia, qint64 ib, int da, int db, bool portrait) {
                const double xa0 = transposed ? bOrg + double(ib) : aOrg + double(ia);
                const double xa1 = transposed ? bOrg + double(ib + db) : aOrg + double(ia + da);
                const double ya0 = transposed ? aOrg + double(ia) : bOrg + double(ib);
                const double ya1 = transposed ? aOrg + double(ia + da) : bOrg + double(ib + db);
                const int x0 = clampX(xa0 * U);
                const int x1 = clampX(xa1 * U);
                const int y0 = clampY(ya0 * V);
                const int y1 = clampY(ya1 * V);
                if (x1 - x0 < 2 || y1 - y0 < 2)
                    return;                                        // 被画布裁掉的残块
                cells << Cell{QRect(x0, y0, x1 - x0, y1 - y0), portrait};
            };
            // 横版块：β = r 一行一块，α = −march·r + Px·m（每下一行左移 march 格，满一周复原）
            const qint64 rMin = qint64(std::floor(-bOrg)) - qu - 1;
            const qint64 rMax = qint64(std::ceil(bExt - bOrg)) + 1;
            for (qint64 r = rMin; r <= rMax; ++r) {
                const qint64 aRef = -march * r;
                const qint64 mMin = qint64(std::floor((0.0 - aOrg - double(aRef) - nGroup * pu) / Px)) - 1;
                const qint64 mMax = qint64(std::ceil((aExt - aOrg - double(aRef)) / Px)) + 1;
                for (qint64 m = mMin; m <= mMax; ++m) {
                    const qint64 ia = aRef + qint64(std::llround(double(m) * Px));
                    for (int k = 0; k < nGroup; ++k)
                        putCell(ia + qint64(k) * pu, r, pu, qu, blockPortrait);
                }
            }
            // 竖版：**与横版块同步**沿对角线推进 —— 每条「行线」β=k 出一块，
            //   α = (Px−qu) − march·k + Px·m。也就是横版块每下一行左移 march 格，
            //   竖版也每下一行左移 march 格，两套格点锁死在同一组斜行上。
            // ⚠️ 别按「45° 对角线 (qu,qu) + 纵向周期 Py」出竖版：那条格点与这里的等差格点
            //   只在 N == qu 时重合，N=1/2/5 会同时出交叠和漏铺。（参考软件 4:3 成品逐格
            //   量到的竖版格点正是 (Px−qu) − march·k：1:1→21、2:1→33、3:1→45。）
            const qint64 kMin = qint64(std::floor(-bOrg)) - pu - 1;   // 竖版块高 pu，最上面那块
            const qint64 kMax = qint64(std::ceil(bExt - bOrg)) + pu;  // 的顶边要在画布外
            for (qint64 k = kMin; k <= kMax; ++k) {
                const qint64 aRef = (Px - qu) - march * k;
                const qint64 mMin = qint64(std::floor((0.0 - aOrg - double(aRef)) / Px)) - 1;
                const qint64 mMax = qint64(std::ceil((aExt - aOrg - double(aRef)) / Px)) + 1;
                for (qint64 m = mMin; m <= mMax; ++m)
                    putCell(aRef + qint64(std::llround(double(m) * Px)), k, qu, pu, !blockPortrait);
            }
        } else {
            // 兜底（斜排无解的样式/宽高比）：**竖版排成竖直条带，横版在剩下的宽度里铺砖**。
            // 竖版一块比横版那一行高出 tw−th，多出来的部分下面必须还是竖版（同一条 th 宽的
            // 列里上下相接），否则就得塞残条或碎块 —— 那是 ② 禁掉的。两类区段的边界贯通上下，
            // 画布被完整分割，而且对**任意镶元宽高比**都成立。
            const double groupW = nLand * double(tw) + nPort * double(th);
            const double xOrg = cx - tw / 2.0;                       // 中心方框的左边界
            const double yLand = cy - th / 2.0;                      // 横版行的基准顶边
            // 竖版行的基准顶边：让竖版块的**底边**落在横版行的下边界上（用户要求的
            // 「竖起来、与三个横版底部持平」）。取离画布中心最近的那条横版行下边界 B，
            // 竖版块从 B 往上按 tw 一格一格排。
            // ⚠️ 只有 tw 是 th 的整数倍时**每一块**都能持平；4:3（tw=95, th=71 互质）时
            //    两条格线格点每 tw·th px 才重逢一次，实际上约每 3 块持平 1 块 ——
            //    「底部持平 + 严丝合缝 + 只用基准矩形及其转置」三条要同时成立，
            //    必须镶元宽高比是整数比（2:1 / 3:1），现有 4 种档位里没有。
            const double rowBottom = yLand + th * std::round((cy - yLand) / th);
            const double yPort = rowBottom - tw;                     // 中心那一块竖版的顶边

            const int gMin = int(std::floor((0.0 - xOrg) / groupW)) - 1;
            const int gMax = int(std::ceil((out.width() - xOrg) / groupW)) + 1;
            for (int g = gMin; g <= gMax; ++g) {
                const double gx = xOrg + g * groupW;
                // 横版列：tw × th，在 N 列宽的区段里按 th 一行向下/向上铺开
                for (int i = 0; i < nLand; ++i) {
                    const int xa = clampX(gx + i * double(tw));
                    const int xb = clampX(gx + (i + 1) * double(tw));
                    if (xb - xa < 2)
                        continue;                            // 整列在画布外
                    const int kMin = int(std::floor((0.0 - yLand) / th)) - 1;
                    const int kMax = int(std::ceil((out.height() - yLand) / th)) + 1;
                    for (int k = kMin; k <= kMax; ++k) {
                        const int ya = clampY(yLand + k * double(th));
                        const int yb = clampY(yLand + (k + 1) * double(th));
                        if (yb - ya < 2)
                            continue;                        // 顶/底被画布裁掉的那一行
                        cells << Cell{QRect(xa, ya, xb - xa, yb - ya), false};
                    }
                }
                // 竖版列：th × tw，同一条 th 宽的列里上下相接
                for (int j = 0; j < nPort; ++j) {
                    const int xa = clampX(gx + nLand * double(tw) + j * double(th));
                    const int xb = clampX(gx + nLand * double(tw) + (j + 1) * double(th));
                    if (xb - xa < 2)
                        continue;
                    const int mMin = int(std::floor((0.0 - yPort) / tw)) - 1;
                    const int mMax = int(std::ceil((out.height() - yPort) / tw)) + 1;
                    for (int m = mMin; m <= mMax; ++m) {
                        const int ya = clampY(yPort + m * double(tw));
                        const int yb = clampY(yPort + (m + 1) * double(tw));
                        if (yb - ya < 2)
                            continue;
                        cells << Cell{QRect(xa, ya, xb - xa, yb - ya), true};
                    }
                }
            }
        }
    } else {
        // 规则条带族（横版 / 横版(N行) / 竖版 / 竖版(N行) / 混合 / 混合2）：画布切成横向
        // **条带**，每条带一行镶元，从画布**顶部**起（不做中心起排）。
        // 参考软件（AndreaMosaic 3.35.7）白图逐缝实测（docs/prev_0..3、prev_22..25、
        // prev_9..20、prev_28..31），四条结论：
        //   · 横版带：格 = 基准矩形 tw × th，cols_L = round(W / tw) 格铺满整个宽度；
        //   · 竖版带：格 = 基准矩形**转 90°**，格宽 = 实数 th = tw/A、带高 = 格宽 × A ≈ tw，
        //     cols_P = round(W / th) = cols_L × A 格铺满整个宽度。
        //     ⚠️ 不是「把横版格拉高」—— 改之前竖版/混合的竖版带仍是 cols_L 格、格宽 tw、
        //     格高 tw·A（4:3 时 17 → 22.7 px），列数差 A 倍、块形也不是基准矩形，
        //     这就是用户说的「其他样式还是与原本不符合，混合样式的问题最为突出」；
        //   · 混合 / 混合2 的带序 = k 条横版带 + m 条竖版带循环（见 mixedBandCycle 实测表），
        //     一条横版带打头；横竖**块数**比因此是 k·cols_L : m·cols_P = k : m·A，
        //     跟样式标签上那个「N横M竖」的几何比是两回事；
        //   · 「（N行）」= **错缝循环长度**，不是「一格竖着叠 N 块镶元」：0 号带与画布左边缘
        //     对齐，往后每条带的格线**右挪 cw/N**，走满 N 条回到对齐 —— 第 r 条带的首缝在
        //     d = (r mod N)·cw/N。实测首缝位置（cw≈16.8，检测原点比画布左边偏 2 px）：
        //     横版（2行）15 / 6、3行 15 / 3 / 9、5行 15 / – / 4 / 7 / 10，
        //     即 17 / 8.4、17 / 5.6 / 11.2、17 / 3.4 / 6.7 / 10.1 / 13.4 —— 全对上；
        //     （5行 的 3.4 那条缝太窄，脚本把它报成了下一条 20.2）
        //   · 混合2 的错缝另有一套：**奇数号带**左移半格（shift = (r mod 2)·cw/2），
        //     跟「N行」族差一个带号。两条都是量出来的，别互相「统一」。
        const QPair<int, int> cyc = pd.kind >= 4 ? mixedBandCycle(params.pattern)
                                                 : qMakePair(1, 0);   // (横版带, 竖版带)
        const int clen = qMax(1, cyc.first + cyc.second);
        auto bandPortrait = [&](int i) {
            if (pd.kind == 1) return true;                      // 竖版族：整幅转置
            if (pd.kind >= 4) return (i % clen) >= cyc.first;   // 混合族：k 横 m 竖
            return false;                                       // 横版族
        };
        auto bandShift = [&](int i, double bw) {
            if (pd.kind == 5) return (i & 1) != 0 ? bw / 2.0 : 0.0;
            if (pd.kind >= 4) return 0.0;                       // 混合：两种带各自贴边
            // 第 r 条带的格线相对基准格线**右移** d = (r mod N)·cw/N（0 号带与画布左边缘对齐）。
            // bandCells 用的是「左移 shift」，所以 shift = cw − d；d == 0 时取 0（取整等价）。
            const double d = double(i % rowSpan) * bw / rowSpan;
            return d > 0.5 ? bw - d : 0.0;
        };
        // 带内格线一律从 0 按实数格宽推到 W：只裁不缩，铺满且每块都是基准矩形或其转置。
        auto bandCells = [&](int y0, int y1, int ncols, double cw, bool portrait,
                             double shift) {
            QVector<int> bx;
            for (int j = 0; j <= ncols; ++j) {
                const int x = qBound(0, int(std::lround(j * cw - shift)), out.width());
                if (bx.isEmpty() || bx.last() != x)
                    bx << x;
            }
            if (bx.first() > 0)
                bx.prepend(0);
            if (bx.last() < out.width())
                bx << out.width();
            for (int k = 0; k + 1 < bx.size(); ++k)
                cells << Cell{QRect(bx[k], y0, bx[k + 1] - bx[k], y1 - y0), portrait};
        };
        const double baseAspect = patternBaseAspect(params);
        // 竖版带的格宽 = **实数** th = tw/A，不是取整后的 tile.height()：
        // 参考软件 699 宽、镶元 17×12.75 时竖版排 **55** 列（699/12.75 = 54.8），
        // 用整型 13 只剩 54 列，肉眼就能看出格点比原版稀。
        const double thR = double(tw) / baseAspect;
        const int colsL = qMax(1, int(std::lround(out.width() / double(tw))));
        const int colsP = qMax(1, int(std::lround(out.width() / thR)));
        const double cwL = out.width() / double(colsL);
        const double cwP = out.width() / double(colsP);
        const double hL = cwL / baseAspect;      // ≈ th
        const double hP = cwP * baseAspect;      // ≈ tw —— 竖版带的带高是横版带的**格宽**
        struct Band { int y0; int y1; double cw; bool portrait; };
        QVector<Band> bands;
        if (pd.kind <= 1) {
            // 横版 / 竖版族：整幅只有一种带高，**均匀分行**（余数摊给每一行）。
            // 按固定带高往下走会在底部剩一条几 px 的残带（竖版实测 2790 高剩 4 px），
            // 原版没有这种刀片行 —— 它把行高均摊，每行都是 tw/A（或转置后的 cw·A）。
            const bool portrait = bandPortrait(0);
            const double bh = portrait ? hP : hL;
            const int rows = qMax(1, int(std::lround(out.height() / bh)));
            for (int r = 0; r < rows; ++r) {
                const int y0 = int(std::lround(r * double(out.height()) / rows));
                const int y1 = int(std::lround((r + 1) * double(out.height()) / rows));
                bands << Band{y0, y1, portrait ? cwP : cwL, portrait};
            }
        } else {
            double y = 0.0;
            for (int i = 0; y < out.height() - 1.0; ++i) {
                const bool portrait = bandPortrait(i);
                const double bh = portrait ? hP : hL;
                const int y0 = int(std::lround(y));
                const int y1 = int(std::lround(y + bh));
                y += bh;
                if (y0 > 0 && y1 - y0 < 2)
                    break;             // 底部放不下的一条残带 —— 丢掉，由前一条补到底
                bands << Band{y0, y1, portrait ? cwP : cwL, portrait};
                // 剩下的连半条带都不到就别再起新带：那样会在画布底部留一行几 px 的
                // 「刀片镶元」（混合 2:1 实测尾部剩 3 px）。余量摊给末带，原版底部
                // 也是整带收尾，没有这种残行。
                if (out.height() - y1 < bh * 0.5)
                    break;
            }
            // ⚠️ 混合族按固定带高走是对的（带高本来就有 th / tw 两种，末带只能裁），
            //    末带一律补到画布下边缘：残带丢掉以后不许留 1 px 的缝（漏铺必须是 0）
            if (!bands.isEmpty())
                bands.last().y1 = out.height();
        }
        if (!bands.isEmpty()) {
            for (int i = 0; i < bands.size(); ++i) {
                const Band &b = bands[i];
                bandCells(b.y0, b.y1, b.portrait ? colsP : colsL, b.cw, b.portrait,
                          bandShift(i, b.cw));
            }
        }
    }

    // ½ 镶元：横向对半切 2 块；¼ 镶元：2×2 切 4 块。按百分比随机挑格子。
    {
        QRandomGenerator rng(params.seed);
        const int qp = qBound(0, params.quarterTilePercent, 100);
        const int hp = qBound(0, params.halfTilePercent, 100);
        QVector<Cell> split;
        split.reserve(cells.size() * 2);
        for (const Cell &cell : cells) {
            const int roll = int(rng.bounded(100));
            const QRect &f = cell.r;
            if (qp > 0 && roll < qp) {
                const int mx = f.x() + f.width() / 2;
                const int my = f.y() + f.height() / 2;
                split << Cell{QRect(f.x(), f.y(), mx - f.x(), my - f.y()), cell.portrait};
                split << Cell{QRect(mx, f.y(), f.right() + 1 - mx, my - f.y()), cell.portrait};
                split << Cell{QRect(f.x(), my, mx - f.x(), f.bottom() + 1 - my), cell.portrait};
                split << Cell{QRect(mx, my, f.right() + 1 - mx, f.bottom() + 1 - my),
                              cell.portrait};
            } else if (hp > 0 && roll < qp + hp) {
                const int mx = f.x() + f.width() / 2;
                split << Cell{QRect(f.x(), f.y(), mx - f.x(), f.height()), cell.portrait};
                split << Cell{QRect(mx, f.y(), f.right() + 1 - mx, f.height()), cell.portrait};
            } else {
                split << cell;
            }
        }
        cells = split;
    }

    return cells;
}

} // namespace

// 叠加层肯枚举的格子数上限。40 万块 ≈ 枚举 40 ms + 去重 190 ms，是「点一下开关
// 能接受的停顿」的上界；再密下去每块镶元在预览图里已经不到 1 px，画了也看不出来。
constexpr qint64 kMaxOverlayCells = 400000;

// 布局框架：把当前参数规划出的格子转成「去重后的格线」（画布坐标）。
// 去重 = 相邻格子共用的那条边只出现一次 —— 15×6 的网格是 6×16 + 7×15 条线，
// 而不是 90 个矩形的 360 条边。预览叠加层直接照着这个列表画线即可。
//
// ⚠️ 去重要**按区间求并集**，不能只丢掉「整段完全相等」的边：花式/混合里竖版块的一条
//   长边，正好压在若干横版块在同一条 x 上、一段一段接起来的边上面（严丝合缝的必然
//   结果）。整段相等判不出来 ⇒ 同一条线画两遍，叠加层用的是半透明笔（alpha 165），
//   叠两处就明显比别的线深一截 —— 用户量到的「线条粗细不一」就是这么来的。
QVector<QLineF> planGridLines(const MosaicParams &params, const QSize &out,
                              const QImage &mask, int maxLines)
{
    QVector<QLineF> lines;
    if (out.isEmpty() || maxLines <= 0)
        return lines;

    // 先按「画布 ÷ 镶元」估一块数，超上限就不枚举 —— 9999 块镶元会把画布切成
    // 每块不到 1 px，真去枚举会先造出上千万个格子（几百 MB、几秒）再判「太密」。
    // 蒙板模式没有行列网格（一块同色区一个格子），量不出来，直接跳过这层预判。
    const QSize tile = params.tilePixelSize();
    if (params.sizeUnit != LenUnit::MaskFile && !tile.isEmpty()) {
        const qint64 cols = std::ceil(out.width() / double(tile.width()));
        const qint64 rows = std::ceil(out.height() / double(tile.height()));
        if (cols * rows > kMaxOverlayCells)
            return lines;
    }

    const QVector<Cell> cells = planCellList(params, out, mask);
    // 格子密到画布上根本分辨不出（预览图最长边也才 2400 像素）时就别画了 ——
    // 画出来只是一片黑，还白白拖慢每一帧的重绘。
    if (cells.isEmpty() || cells.size() > kMaxOverlayCells)
        return lines;

    // 一条边由「方向 + 固定坐标」定组（横边 = (1, y)、竖边 = (0, x)），组内是若干
    // [起, 止) 区间；坐标都在 13 位以内（画布最长边 4960）。
    QMap<QPair<int, int>, QVector<QPair<int, int>>> segs;
    for (const Cell &c : cells) {
        const QRect &r = c.r;
        if (r.isEmpty())
            continue;
        const int x0 = r.left();
        const int x1 = r.right() + 1;   // 右/下边界用「排他」坐标，相邻格子才共边
        const int y0 = r.top();
        const int y1 = r.bottom() + 1;
        segs[qMakePair(1, y0)] << qMakePair(x0, x1);
        segs[qMakePair(1, y1)] << qMakePair(x0, x1);
        segs[qMakePair(0, x0)] << qMakePair(y0, y1);
        segs[qMakePair(0, x1)] << qMakePair(y0, y1);
    }

    // 每组先把区间并起来（去重），再交给抽稀：并集后的段数才是真正要画的数量。
    struct Group {
        bool horiz = false;
        int coord = 0;
        QVector<QPair<int, int>> iv;    // 并集后的 [起, 止) 区间
    };
    QVector<Group> groups;
    groups.reserve(segs.size());
    qint64 total = 0;
    for (auto it = segs.cbegin(); it != segs.cend(); ++it) {
        Group g;
        g.horiz = it.key().first == 1;
        g.coord = it.key().second;
        QVector<QPair<int, int>> v = it.value();
        std::sort(v.begin(), v.end());
        const auto flush = [&](int a, int b) {
            if (b > a)
                g.iv << qMakePair(a, b);
        };
        int a = v.first().first, b = v.first().second;
        for (const QPair<int, int> &s : std::as_const(v)) {
            // 相接（s.first == b）也并成一条：交界处留两条线照样叠出深色接缝
            if (s.first > b) {
                flush(a, b);
                a = s.first;
                b = s.second;
            } else if (s.second > b) {
                b = s.second;
            }
        }
        flush(a, b);
        total += g.iv.size();
        groups << g;
    }

    // 抽稀档：同方向每 step 条坐标画 1 条（QMap 按坐标序，所以取到的正是均匀采样）。
    // 横竖共用同一个 step，抽稀后的框架比例仍和真排布一致。
    const qint64 step = total > maxLines ? (total + maxLines - 1) / maxLines : 1;
    lines.reserve(int(std::min<qint64>(total, qint64(maxLines) + 1)));
    qint64 seen[2] = {0, 0};
    for (const Group &g : groups) {
        const int dir = g.horiz ? 1 : 0;
        if (seen[dir]++ % step != 0)
            continue;
        for (const QPair<int, int> &s : g.iv)
            lines << (g.horiz ? QLineF(s.first, g.coord, s.second, g.coord)
                              : QLineF(g.coord, s.first, g.coord, s.second));
    }
    return lines;
}

// 诊断用：把格子本身交出去（griddump 靠它验「不交叠」与「横竖块数比例」）。
QVector<MosaicCell> planCells(const MosaicParams &params, const QSize &out, const QImage &mask)
{
    const QVector<Cell> cs = planCellList(params, out, mask);
    QVector<MosaicCell> res;
    res.reserve(cs.size());
    for (const Cell &c : cs)
        res << MosaicCell{c.r, c.portrait};
    return res;
}

MosaicResult buildMosaic(const QImage &source, const MosaicLibrary &lib,
                         const MosaicParams &params,
                         const std::function<bool(int, int)> &progress,
                         const std::function<bool()> &cancel,
                         const QImage &mask)
{
    MosaicResult res;
    if (source.isNull()) {
        res.error = QCoreApplication::translate("Mosaic", "源图为空");
        return res;
    }
    if (lib.count() <= 0) {
        res.error = QCoreApplication::translate("Mosaic", "素材库为空");
        return res;
    }

    const bool maskMode = (params.sizeUnit == LenUnit::MaskFile);
    // 蒙板模式：先拿到蒙板图。调用方没传就按路径自己载入（单次生成里读一次 JPEG 可忽略）。
    QImage maskImg = mask;
    if (maskMode && maskImg.isNull() && !params.maskPath.isEmpty())
        maskImg = algo::loadImage(params.maskPath);
    if (maskMode && maskImg.isNull()) {
        res.error = QCoreApplication::translate("Mosaic", "蒙板图为空，请先在「画布尺寸」里选择蒙板图");
        return res;
    }

    const QSize out = params.outputSize();
    // 几何一律由**当前参数**推导，不用 lib.tileSize()：素材库的镶元尺寸只是「载入时
    // 预先缩到多大」这一实现细节，界面在生成缩略预览时会把画布等比缩小（但不重新载库），
    // 此时若拿库里的尺寸算行数，格子宽高比会整个错掉（画出来是压扁的）。
    const QSize tile = params.tilePixelSize();
    if (out.isEmpty() || tile.isEmpty()) {
        res.error = QCoreApplication::translate("Mosaic", "尺寸参数无效");
        return res;
    }

    // 「基础网格」的列数 —— 后面算复用间距（DuplicateSpacing）要用
    const int cols = qMax(1, out.width() / qMax(1, tile.width()));

    // ---- 1. 规划格子（含 ½ / ¼ 细分与样式排布）----
    // 规划逻辑与「预览图上的布局框架」共用 planCellList()，两边不会走偏。
    QVector<Cell> cells = planCellList(params, out, maskImg);
    if (maskMode && cells.isEmpty()) {
        res.error = QCoreApplication::translate("Mosaic", "蒙板里没有可用的色块（全白或全黑？）");
        return res;
    }
    res.cells = cells.size();

    // ---- 2. 源图缩到工作分辨率 ----
    QSize work = out;
    if (work.width() > kMaxWorkEdge) {
        work.setHeight(qMax(1, qRound(double(work.height()) * kMaxWorkEdge / work.width())));
        work.setWidth(kMaxWorkEdge);
    }
    const QImage src = source.scaled(work, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_RGB32);

    const QVector<int> variants = mosaicEnabledVariants(params);
    const int tileCount = lib.count();
    const QVector<MosaicTileSource> &tiles = lib.tiles();

    // RGB 通道权值：把权值开方后乘进两侧特征 → 平方距离自然带上权值。
    // 只在非等权时才算，避免白白多一次 192 维乘法。等权时用单位权数组，
    // 保证所有距离函数拿到的 w 永远非空。
    const float unitW[3] = {1.f, 1.f, 1.f};
    float w[3] = {1.f, 1.f, 1.f};
    const bool weighted = (params.weightRed != params.weightGreen)
                          || (params.weightGreen != params.weightBlue);
    if (weighted) {
        w[0] = std::sqrt(qMax(0, params.weightRed) / 100.0f + 0.01f);
        w[1] = std::sqrt(qMax(0, params.weightGreen) / 100.0f + 0.01f);
        w[2] = std::sqrt(qMax(0, params.weightBlue) / 100.0f + 0.01f);
    }
    const float *wp = weighted ? w : unitW;

    auto scaleFeature = [&](QVector<float> f) {
        if (!weighted)
            return f;
        for (int i = 0; i + 2 < f.size(); i += 3) {
            f[i] *= wp[0];
            f[i + 1] *= wp[1];
            f[i + 2] *= wp[2];
        }
        return f;
    };

    // 图像细节 → 粗筛候选数；「中等细节」非 -1 时强制覆盖
    int shortlist = imageDetailShortlist(params.imageDetail);
    if (params.mediumDetail >= 0 && params.mediumDetail <= 100) {
        shortlist = qMax(1, int(std::lround(tileCount * params.mediumDetail / 100.0)));
    }
    shortlist = qMin(shortlist, tileCount);

    // 图像反差 → 最终打分里「颜色项 / 特征项」的配比
    double colorWeight = 1.0;
    switch (params.imageCompare) {
    case ImageCompare::Stronger: colorWeight = 2.0; break;
    case ImageCompare::Best: colorWeight = 1.0; break;
    case ImageCompare::Weaker: colorWeight = 0.4; break;
    }

    // ---- 3. 逐块匹配 + 绘制 ----
    QImage canvas(out, QImage::Format_RGB32);
    // 蒙板模式下白色区域 = 背景，不铺镶元，成品里由「边框颜色」填上
    // （原版手册：「the white will be replaced with the Border color」）。
    // 原版这里没有「无边框」这一项，默认边框色就是黑色，所以直接取当前边框色。
    QColor bg = Qt::white;
    if (maskMode)
        bg = borderColorResolved(params);
    canvas.fill(bg);
    QPainter painter(&canvas);
    // 镶元边框：BorderSize 按 BorderSizeUnit 换算成像素。
    // 「无边框」= BorderSizeWidth = 0（原版「边框尺寸」下拉的第一项），所以只看尺寸。
    int borderPx = 0;
    if (params.borderSize > 0.0) {
        double px = params.borderSize;
        if (params.borderUnit != LenUnit::Pixel) {
            const double cm = lenToCm(params.borderSize, params.borderUnit);
            px = cm / 2.54 * params.resolution;
        }
        borderPx = qMax(1, int(std::lround(px)));
        painter.setPen(QPen(borderColorResolved(params), borderPx));
        painter.setBrush(Qt::NoBrush);
    }

    QVector<int> useCount(tileCount, 0);
    QVector<QVector<QPoint>> usedAt(tileCount);
    QVector<QPair<float, int>> scored(tileCount);
    QVector<bool> usedOnce(tileCount, false);
    int unusedLeft = params.useAllImages ? tileCount : 0;
    const double shiftFactor = qBound(0, params.colorChange, 100) / 100.0
                               * colorPriorityScale(params.colorPriority);

    // 「使用全部图片」+「放置顺序」：素材的消耗次序。四个档位各自对应一个真排序键
    //（以前只有 Random 会洗牌，文件夹/序列/按日期三档完全等价）。
    QVector<int> order(tileCount);
    for (int i = 0; i < tileCount; ++i)
        order[i] = i;
    switch (params.tileOrder) {
    case TileOrder::Folder:
        // 目录遍历的原始返回次序。库里是按文件名排的，所以要靠载入时记下的 scanSeq 还原。
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            return tiles[a].scanSeq < tiles[b].scanSeq;
        });
        break;
    case TileOrder::Sequential:
        break;   // 文件名次序，就是载入次序
    case TileOrder::SequentialDate:
        // 按修改时间，新的在前；同一时间戳的保持文件名次序（stable_sort 保证）
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            return tiles[a].mtimeMs > tiles[b].mtimeMs;
        });
        break;
    case TileOrder::Random: {
        QRandomGenerator rng(params.seed);
        for (int i = tileCount - 1; i > 0; --i)
            std::swap(order[i], order[int(rng.bounded(i + 1))]);
        break;
    }
    }

    // 素材数 ≤ 格子数时，「每张都用上」才是可以兑现的承诺：这时按 order 依次占用均匀
    // 分布的格子，被安排到的格子不再和颜色最近的素材竞争（原版就是这个取舍，顺序档位
    // 因此看得见）。素材比格子多时不可能全用上，退化成「把颜色最接近的未用素材塞进候选」，
    // 优先保住配色。
    const bool coverAll = params.useAllImages && tileCount > 0 && tileCount <= cells.size();
    const int coverStride = coverAll ? qMax(1, int(cells.size() / tileCount)) : 0;
    int coverNext = 0;

    for (int ci = 0; ci < cells.size(); ++ci) {
        if (cancel && cancel()) {
            res.error = QCoreApplication::translate("Mosaic", "已取消");
            break;
        }
        const QRect cell = cells[ci].r;
        const bool portraitCell = cells[ci].portrait;

        // 目标格子的特征 + 平均色
        const QVector<float> cf = scaleFeature(readFeature(src.copy(mapRect(cell, out, work))));
        float cavg[3];
        avgOf(cf, cavg);

        // 粗筛：按平均色挑前 shortlist 张素材
        for (int t = 0; t < tileCount; ++t)
            scored[t] = {colorDist2(cavg, tiles[t].avg, wp), t};
        const int keep = qMin(shortlist, tileCount);
        std::partial_sort(scored.begin(), scored.begin() + keep, scored.end());

        // 「每张都用上」的强制位：按放置顺序依次取一张，直接铺进这个格子
        int placed = -1;
        if (coverAll && coverNext < tileCount && ci % coverStride == 0)
            placed = order[coverNext++];

        // 退化的那条路：把还没用过、且颜色最接近的那张塞进候选，让它去竞争
        int forced = -1;
        if (!coverAll && params.useAllImages && unusedLeft > 0) {
            float best = std::numeric_limits<float>::max();
            for (int k = 0; k < tileCount; ++k) {
                const int t = order[k];
                if (usedOnce[t])
                    continue;
                const float d = colorDist2(cavg, tiles[t].avg, wp);
                if (d < best) {
                    best = d;
                    forced = t;
                }
            }
        }

        // 当前格子在「基础网格」里的坐标，用于复用间距判断
        const int gc = cell.center().x() * cols / qMax(1, out.width());
        const int gr = cell.center().y() * cols / qMax(1, out.width());

        // 位置优先级 → 中心/边缘区域放宽或收紧候选数
        const double pr = areaPriority(params.tileArea,
                                       double(cell.center().x()) / qMax(1, out.width()),
                                       double(cell.center().y()) / qMax(1, out.height()));
        const int localKeep = qBound(1, int(std::lround(keep * (0.6 + 0.8 * pr))), tileCount);

        int bestTile = -1, bestVar = variants.first();
        float bestD = std::numeric_limits<float>::max();
        int anyTile = -1, anyVar = variants.first();
        float anyD = std::numeric_limits<float>::max();

        auto consider = [&](int t) {
            if (params.duplicateLimit > 0 && useCount[t] >= params.duplicateLimit)
                return;
            bool tooClose = false;
            if (params.duplicateSpacing > 0) {
                for (const QPoint &p : usedAt[t]) {
                    if (qMax(qAbs(p.x() - gc), qAbs(p.y() - gr)) <= params.duplicateSpacing) {
                        tooClose = true;
                        break;
                    }
                }
            }
            for (int v : variants) {
                // 竖版格子优先用旋转 90/270 的变形（否则镶元会被压扁）
                double pen = 1.0;
                if (variantSwapsOrientation(v) != portraitCell)
                    pen = 1.6;
                // 特征项是主判据，颜色项做细化（两者同量纲，系数 0.15 只起微调作用）
                const float d = float((featureDist2(cf, tiles[t].variantFeature[v], wp)
                                       + colorDist2(cavg, tiles[t].avg, wp) * 0.15 * colorWeight)
                                      * pen);
                if (d < anyD) {
                    anyD = d;
                    anyTile = t;
                    anyVar = v;
                }
                if (!tooClose && d < bestD) {
                    bestD = d;
                    bestTile = t;
                    bestVar = v;
                }
            }
        };

        if (placed >= 0) {
            // 素材已经定死，只在这张自己的变形里挑朝向合适的那个（竖格子优先竖放）
            consider(placed);
        } else {
            for (int k = 0; k < localKeep; ++k)
                consider(scored[k].second);
            if (forced >= 0)
                consider(forced);
        }

        // 约束太紧时逐级放宽：先放弃间距约束，再放弃复用次数约束
        if (bestTile < 0) {
            bestTile = anyTile;
            bestVar = anyVar;
        }
        if (bestTile < 0) {
            bestTile = scored[0].second;
            bestVar = variants.first();
        }

        ++useCount[bestTile];
        usedAt[bestTile] << QPoint(gc, gr);
        if (!usedOnce[bestTile]) {
            usedOnce[bestTile] = true;
            if (unusedLeft > 0)
                --unusedLeft;
        }

        // ---- 绘制这一块 ----
        QImage piece = tiles[bestTile].image.transformed(mosaicVariantTransform(bestVar),
                                                         Qt::FastTransformation);
        if (params.integralTiles) {
            // 整块铺满：保留完整画面，允许轻微拉伸
            piece = piece.scaled(cell.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        } else {
            // 铺满后居中裁剪：不变形，但会切掉边缘
            piece = piece.scaled(cell.size(), Qt::KeepAspectRatioByExpanding,
                                 Qt::SmoothTransformation);
            if (piece.width() > cell.width() || piece.height() > cell.height()) {
                piece = piece.copy(QRect((piece.width() - cell.width()) / 2,
                                         (piece.height() - cell.height()) / 2,
                                         qMin(cell.width(), piece.width()),
                                         qMin(cell.height(), piece.height())));
            }
        }

        int shift[3] = {0, 0, 0};
        if (shiftFactor > 0.0) {
            const float *ta = tiles[bestTile].avg;
            for (int c = 0; c < 3; ++c)
                shift[c] = qRound((cavg[c] - ta[c]) * shiftFactor);
            applyShift(piece, shift);
        }

        // 蒙板模式：把镶元裁进区域真实形状（不规则区域用包围盒画会互相盖住）。
        // 边框同理 —— 只描区域自己的轮廓。
        if (!cells[ci].shape.isEmpty()) {
            painter.save();
            painter.setClipRegion(cells[ci].shape);
            painter.drawImage(cell.topLeft(), piece);
            if (borderPx > 0)
                painter.drawRect(cell.adjusted(0, 0, -1, -1));
            painter.restore();
        } else {
            painter.drawImage(cell.topLeft(), piece);
            if (borderPx > 0)
                painter.drawRect(cell.adjusted(0, 0, -1, -1));
        }

        res.placements << MosaicPlacement{bestTile, bestVar, cell,
                                          {shift[0], shift[1], shift[2]}, cells[ci].shape};

        // 进度回调（每 32 块一次，避免跨线程信号过密）
        if (progress && (ci % 32 == 0 || ci == cells.size() - 1)) {
            if (!progress(ci + 1, cells.size())) {
                res.error = QCoreApplication::translate("Mosaic", "已取消");
                break;
            }
        }
    }
    painter.end();

    // 花式不再有「缺口补平」这一步：斜排的横版块与竖版串是同一套整数格点的两层格点，
    // 拼起来把画布**完整分割**（coretest 对 7 个花式 × 4 个镶元宽高比断言漏铺 == 0、
    // 交叠 == 0），不需要抄相邻像素糊缝。

    int used = 0;
    for (int c : useCount)
        if (c > 0)
            ++used;
    res.usedTiles = used;
    res.image = canvas;
    return res;
}

// ---------------------------------------------------------------- 蒙板

QImage buildMaskImage(const MosaicResult &result, const MosaicParams &params)
{
    if (result.image.isNull())
        return QImage();

    // 蒙板 = 按格子的平均亮度画出来的一张灰度图（每格一个色块，与原图同尺寸）。
    // 原版生成的蒙板是「可以用图像软件手工涂抹、再当模板用」的图，
    // 这里保持同样的定位：结构对应、灰度可读。
    const QSize out = result.image.size();
    QImage mask(out, QImage::Format_Grayscale8);
    mask.fill(255);
    const QRect full(QPoint(0, 0), out);

    for (const MosaicPlacement &pl : result.placements) {
        if (pl.rect.isEmpty())
            continue;
        const QImage one = result.image.copy(pl.rect)
                               .scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                               .convertToFormat(QImage::Format_Grayscale8);
        const int v = one.isNull() ? 255 : qGray(one.pixel(0, 0));
        // 蒙板模式下格子是不规则形状 —— 蒙板也照形状填，否则和实际分块对不上
        const QRegion area = pl.shape.isEmpty() ? QRegion(pl.rect) : pl.shape;
        for (const QRect &sr : area) {
            const QRect r = sr.intersected(full);
            for (int y = r.top(); y <= r.bottom(); ++y) {
                uchar *line = mask.scanLine(y);
                for (int x = r.left(); x <= r.right(); ++x)
                    line[x] = uchar(v);
            }
        }
    }
    Q_UNUSED(params);
    return mask;
}

// ---------------------------------------------------------------- 信息

MosaicInfo mosaicInfo(const MosaicParams &params, int libraryCount)
{
    MosaicInfo info;
    info.limitSize = params.limitSize();
    info.outputSize = params.outputSize();
    info.tileSize = params.tilePixelSize();
    info.tileCount = libraryCount;
    info.patternName = patternName(params.pattern);

    const QSize out = info.outputSize;

    // 蒙板模式：没有行列网格，一块同色区域就是一块镶元
    // （原版手册：「The Mosaic Information will show only some of the usual information」）。
    if (params.sizeUnit == LenUnit::MaskFile) {
        info.patternName = QCoreApplication::translate("Mosaic", "蒙板");
        info.cols = 0;
        info.rows = 0;
        info.baseCells = params.maskRegions;
        info.totalCells = params.maskRegions;
        info.fileSizeMB = double(out.width()) * out.height() * 3.0 / (1024.0 * 1024.0);
        return info;
    }

    const QSize baseTile = info.tileSize;      // 基准矩形（镶元横放时的尺寸）
    const int tw = qMax(4, baseTile.width());
    const double baseAspect = patternBaseAspect(params);
    const int kind = patternDef(params.pattern).kind;
    // 行列数必须跟 planCellList 的**条带模型**一致，否则信息面板和画布对不上：
    //   · 横版族：格 = tw × (cw/A)，cols = round(W/tw)；
    //   · 竖版族：整幅转 90°，格宽 = **实数** tw/A（取整后的 tile.height() 差 1 px 就能
    //     少排一整列），cols = round(W / (tw/A)) = 横版的 × A；
    //   · 「（N行）」只是**错缝循环**，不改变行列数（改之前误按「一格叠 N 块」折算，
    //     行数被除以 N，块数也就少报了 N 倍）。
    const bool portrait = kind == 1;
    const double cellW = portrait ? double(tw) / baseAspect : double(tw);
    info.cols = qMax(1, int(std::lround(out.width() / cellW)));
    const double cw = out.width() / double(info.cols);
    const double ch = portrait ? cw * baseAspect : cw / baseAspect;
    info.tileSize = QSize(qMax(4, int(std::lround(cw))), qMax(4, int(std::lround(ch))));
    info.rows = qMax(1, int(std::lround(double(out.height()) / ch)));

    // ⚠️ 块数**不是** cols × rows：花式竖版排成 th 宽的竖直条带、横版区段是 N 列宽；
    //    混合的竖版带比横版带多 A 倍格子，带高还不同（th / tw）；横版/竖版（N行）里
    //    错缝的那几条带各自多出一块裁边镶元。一律直接数规划结果 —— 否则面板写一个数、
    //    画布上排出来另一个数（改之前：面板写「34 × 58 = 1972 块」，实际只排出 204 块）。
    //    参考软件也是这个口径：它写「51 × 38 = 1996 块」，51×38 只有 1938。
    int base = info.cols * info.rows;
    // 每行上千块时规划能排出上百万格，逐个建出来只为报个数会把界面线程卡住 ——
    // 那种密度下解析式的 cols×rows 已经够准（误差在错缝带的裁边块上）。
    if (base <= 300000) {
        if (const int n = planCellList(params, out, QImage()).size(); n > 0)
            base = n;
    }
    // ½ 切 2 份、¼ 切 4 份：按百分比折算成实际块数
    const double q = qBound(0, params.quarterTilePercent, 100) / 100.0;
    const double h = qBound(0, params.halfTilePercent, 100) / 100.0;
    info.baseCells = base;
    info.halfCells = int(std::lround(base * h));          // 每块切 2 → 多 1 块
    info.quarterCells = int(std::lround(base * q)) * 3;   // 每块切 4 → 多 3 块
    info.totalCells = base + info.halfCells + info.quarterCells;
    info.fileSizeMB = double(out.width()) * out.height() * 3.0 / (1024.0 * 1024.0);
    return info;
}

} // namespace algo
