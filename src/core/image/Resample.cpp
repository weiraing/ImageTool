#include "core/image/Resample.h"

#include <QImage>
#include <QRgb>

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

// 通用重采样（缩放）实现：可分离的两趟滤波 + 按缩放比例放大核。
//
// 为什么不用 QImage::scaled：它只有「最近邻」和「平滑」两种模式，平滑在缩小时虽然也是
// 面积平均，但放大的核固定是双线性 —— 既不能选 Lanczos 那种更锐的核，也没法在
// 「缩小要抗混叠」和「放大要保细节」之间分开取舍。压缩功能需要「观感损失最小的缩放」，
// 所以这里自己实现：核函数可换、缩小时把核按 1/scale 展宽（= 对源区间做面积平均，
// 从根上消除混叠）、每个输出位置独立归一化（平场不变暗、边界不塌）。
namespace algo {
namespace {

struct Tap {
    int index = 0;
    double weight = 0.0;
};

// ---- 各种重采样核。x 已归一化到「核半径」单位（|x| > support 时恒为 0）----

// 面积平均：输出像素覆盖的源区间内等权平均 —— 缩小时的理想核（无锯齿、无振铃）
double kernelBox(double x)
{
    return (x > -0.5 && x <= 0.5) ? 1.0 : 0.0;
}

// 双三次 Catmull-Rom（a = -0.5）：放大细节清楚，振铃比 Lanczos 轻，是通用首选
double kernelCubic(double x)
{
    constexpr double a = -0.5;
    x = std::fabs(x);
    if (x < 1.0)
        return ((a + 2.0) * x - (a + 3.0)) * x * x + 1.0;
    if (x < 2.0)
        return (((x - 5.0) * x + 8.0) * x - 4.0) * a;
    return 0.0;
}

// Lanczos-3：最锐，代价是强边缘（黑字白底那种）会有轻微振铃
double kernelLanczos(double x)
{
    constexpr double kPi = 3.14159265358979323846;
    x = std::fabs(x);
    if (x < 1e-9)
        return 1.0;
    if (x >= 3.0)
        return 0.0;
    const double px = kPi * x;
    return 3.0 * std::sin(px) * std::sin(px / 3.0) / (px * px);
}

struct FilterSpec {
    double (*fn)(double) = kernelCubic;
    double support = 2.0;   // 核半径（**未**按缩放比例放大之前，单位 = 源像素）
};

FilterSpec specOf(ScaleAlgo a)
{
    switch (a) {
    case ScaleAlgo::Area:
        return {kernelBox, 0.5};
    case ScaleAlgo::Lanczos:
        return {kernelLanczos, 3.0};
    case ScaleAlgo::Bicubic:
        return {kernelCubic, 2.0};
    default:
        return {kernelCubic, 2.0};
    }
}

// 「自动」按缩放方向挑核：缩小要抗混叠（面积平均），放大要清楚（双三次）。
// 调用方（压缩的「输出尺寸」）恒等比缩放，两个方向同向，所以只判一个方向就够。
ScaleAlgo resolve(ScaleAlgo a, int sw, int sh, int dw, int dh)
{
    if (a != ScaleAlgo::Auto)
        return a;
    return ((dw < sw) || (dh < sh)) ? ScaleAlgo::Area : ScaleAlgo::Bicubic;
}

// 一维贡献表：每个输出位置对应哪几个源位置、各占多少权重（权重已归一化，和恒为 1）
using TapRow = std::vector<Tap>;

std::vector<TapRow> buildTaps(int srcLen, int dstLen, const FilterSpec &spec)
{
    // ⚠️ 必须用 static_cast 而不是 size_t(dstLen)：后者会被当成函数参数声明，
    //    整行解析成「函数声明」而不是「变量定义」（most vexing parse），编译期直接报只读赋值。
    std::vector<TapRow> taps(static_cast<size_t>(dstLen));
    const double scale = double(dstLen) / double(srcLen);
    // 缩小 → 把核按 1/scale 展宽，等效于「按源区间做面积平均」，从根上避免混叠
    const double filterScale = scale < 1.0 ? 1.0 / scale : 1.0;
    const double support = spec.support * filterScale;

    for (int i = 0; i < dstLen; ++i) {
        const double center = (i + 0.5) / scale;   // 输出像素中心落在源上的位置
        const int lo = std::max(0, int(std::floor(center - support + 0.5)));
        const int hi = std::min(srcLen, int(std::ceil(center + support + 0.5)));
        TapRow row;
        row.reserve(size_t(std::max(0, hi - lo)));
        double sum = 0.0;
        for (int j = lo; j < hi; ++j) {
            const double w = spec.fn((j + 0.5 - center) / filterScale);
            if (w == 0.0)
                continue;
            row.push_back({j, w});
            sum += w;
        }
        if (row.empty() || std::fabs(sum) < 1e-12) {
            // 理论上到不了（展宽后的核宽恒 > 1 个源像素）；真到了就退最近邻，别产出空行
            row.clear();
            row.push_back({std::min(srcLen - 1, std::max(0, int(center))), 1.0});
        } else {
            for (Tap &t : row)
                t.weight /= sum;   // 逐行归一化 → 平场不会变暗、边缘不会塌
        }
        taps[size_t(i)] = std::move(row);
    }
    return taps;
}

inline int clamp8(double v)
{
    const int i = int(std::lround(v));
    return i < 0 ? 0 : (i > 255 ? 255 : i);
}

}   // namespace

QImage resampleImage(const QImage &src, const QSize &target, ScaleAlgo algo)
{
    if (src.isNull() || target.isEmpty())
        return QImage();
    if (target == src.size())
        return src;

    const ScaleAlgo eff = resolve(algo, src.width(), src.height(), target.width(), target.height());
    if (eff == ScaleAlgo::Nearest)
        return src.scaled(target, Qt::IgnoreAspectRatio, Qt::FastTransformation);

    const QImage src32 = src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (src32.isNull())
        return src;

    const int sw = src32.width();
    const int sh = src32.height();
    const int dw = target.width();
    const int dh = target.height();

    const FilterSpec spec = specOf(eff);
    const std::vector<TapRow> xtaps = buildTaps(sw, dw, spec);
    const std::vector<TapRow> ytaps = buildTaps(sh, dh, spec);

    QImage dst(dw, dh, QImage::Format_ARGB32_Premultiplied);
    if (dst.isNull())
        return src;
    dst.fill(Qt::transparent);

    // 先横后纵。横向结果按行缓存：纵向每个输出行只用到核跨度内的少数源行，
    // 丢掉窗口左边的行之后，峰值内存 ≈ 核跨度 × 目标宽度（Lanczos 缩到 1/10 也才几十行），
    // 不必为整幅图开一张 float 大图 —— 批量压缩是 4 路并发的，内存要省着用。
    std::map<int, std::vector<float>> rows;

    const auto filterRow = [&](int y) {
        std::vector<float> out(size_t(dw) * 4);
        const QRgb *line = reinterpret_cast<const QRgb *>(src32.constScanLine(y));
        for (int x = 0; x < dw; ++x) {
            const TapRow &tx = xtaps[size_t(x)];
            double a = 0.0, r = 0.0, g = 0.0, b = 0.0;
            for (const Tap &t : tx) {
                const QRgb c = line[t.index];
                a += t.weight * qAlpha(c);
                r += t.weight * qRed(c);
                g += t.weight * qGreen(c);
                b += t.weight * qBlue(c);
            }
            float *px = &out[size_t(x) * 4];
            px[0] = float(r);
            px[1] = float(g);
            px[2] = float(b);
            px[3] = float(a);
        }
        return out;
    };

    std::vector<const float *> rowPtr;
    for (int y = 0; y < dh; ++y) {
        const TapRow &ty = ytaps[size_t(y)];
        const int lo = ty.front().index;
        const int hi = ty.back().index;
        while (!rows.empty() && rows.begin()->first < lo)
            rows.erase(rows.begin());
        for (int sy = lo; sy <= hi; ++sy) {
            if (rows.find(sy) == rows.end())
                rows.emplace(sy, filterRow(sy));
        }
        rowPtr.clear();
        rowPtr.reserve(ty.size());
        for (const Tap &t : ty)
            rowPtr.push_back(rows[t.index].data());

        QRgb *line = reinterpret_cast<QRgb *>(dst.scanLine(y));
        for (int x = 0; x < dw; ++x) {
            double a = 0.0, r = 0.0, g = 0.0, b = 0.0;
            for (size_t k = 0; k < ty.size(); ++k) {
                const float *px = rowPtr[k] + size_t(x) * 4;
                const double w = ty[k].weight;
                r += w * px[0];
                g += w * px[1];
                b += w * px[2];
                a += w * px[3];
            }
            // 累加值本来就是预乘的（源是预乘、线性组合仍是预乘），直接写回
            line[x] = qRgba(clamp8(r), clamp8(g), clamp8(b), clamp8(a));
        }
    }
    return dst.convertToFormat(QImage::Format_ARGB32);
}

}   // namespace algo
