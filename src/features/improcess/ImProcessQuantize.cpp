#include "features/improcess/ImProcess.h"

#include <QImage>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace algo {

// ---------------------------------------------------------------- PNG 量化

// 5 位/通道直方图直方切分：bin 下标 = (r>>3)<<10 | (g>>3)<<5 | (b>>3)。
// 调色板均值用 8 位累积和算（不退化到 5 位精度），映射时按非空 bin 找最近调色板项。
QImage quantizeImage(const QImage &src, int maxColors, bool dither)
{
    if (src.isNull() || maxColors < 2)
        return src;
    const QImage rgb = src.convertToFormat(QImage::Format_ARGB32);   // 保留 alpha 供透明项判
    const int w = rgb.width(), h = rgb.height();

    constexpr int kBins = 32 * 32 * 32;
    std::vector<uint32_t> hist(kBins, 0);
    std::vector<uint64_t> sumR(kBins, 0), sumG(kBins, 0), sumB(kBins, 0);
    uint32_t transparent = 0;
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb c = line[x];
            if (qAlpha(c) < 128) {
                ++transparent;
                continue;
            }
            const int r = qRed(c), g = qGreen(c), b = qBlue(c);
            const int bin = (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3);
            ++hist[bin];
            sumR[bin] += uint64_t(r);
            sumG[bin] += uint64_t(g);
            sumB[bin] += uint64_t(b);
        }
    }
    std::vector<int> bins;   // 非空 bin
    for (int i = 0; i < kBins; ++i)
        if (hist[i])
            bins.push_back(i);
    if (bins.empty())   // 全透明：量化没有意义，原样写
        return src;

    // 中位切分：box = bins 的连续区间；反复挑「轴跨度最大」的 box 按该轴中位像素数切两半。
    struct Box {
        int begin, end;
    };
    std::vector<Box> boxes{{0, int(bins.size())}};
    const int paletteMax = qMin(qBound(2, maxColors, 256) - (transparent > 0 ? 1 : 0),
                                int(bins.size()));
    const auto axis5 = [](int bin, int axis) -> int {
        return axis == 0 ? (bin >> 10) & 31 : axis == 1 ? (bin >> 5) & 31 : bin & 31;
    };
    while (int(boxes.size()) < paletteMax) {
        int best = -1, bestAxis = 0, bestRange = 0;
        for (int i = 0; i < int(boxes.size()); ++i) {
            const Box &bx = boxes[size_t(i)];
            int lo[3] = {31, 31, 31}, hi[3] = {0, 0, 0};
            for (int k = bx.begin; k < bx.end; ++k)
                for (int axis = 0; axis < 3; ++axis) {
                    const int v = axis5(bins[size_t(k)], axis);
                    lo[axis] = qMin(lo[axis], v);
                    hi[axis] = qMax(hi[axis], v);
                }
            for (int axis = 0; axis < 3; ++axis) {
                const int range = hi[axis] - lo[axis];
                if (range > bestRange) {
                    bestRange = range;
                    best = i;
                    bestAxis = axis;
                }
            }
        }
        if (best < 0 || bestRange == 0)
            break;   // 全部 box 都只剩单色 bin，切不动了
        const Box &bx = boxes[size_t(best)];
        const int begin = bx.begin, end = bx.end;
        std::sort(bins.begin() + begin, bins.begin() + end,
                  [&](int a, int b) { return axis5(a, bestAxis) < axis5(b, bestAxis); });
        long long total = 0;
        for (int k = begin; k < end; ++k)
            total += hist[size_t(bins[size_t(k)])];
        // 按中位像素数找切点（两侧都非空）
        long long acc = 0;
        int mid = begin;
        for (int k = begin; k < end - 1; ++k) {
            acc += hist[size_t(bins[size_t(k)])];
            mid = k + 1;
            if (acc * 2 >= total)
                break;
        }
        boxes.erase(boxes.begin() + best);
        boxes.insert(boxes.begin() + best, {mid, end});
        boxes.insert(boxes.begin() + best, {begin, mid});
    }

    // 每个 box 出调色板色（8 位加权均值：sumX 已是该 bin 的 8 位值总和，直接累加）
    std::vector<int> pr(size_t(boxes.size())), pg(size_t(boxes.size())), pb(size_t(boxes.size()));
    for (size_t i = 0; i < boxes.size(); ++i) {
        long long sr = 0, sg = 0, sb = 0, cnt = 0;
        for (int k = boxes[i].begin; k < boxes[i].end; ++k) {
            const size_t bin = size_t(bins[size_t(k)]);
            sr += int64_t(sumR[bin]);
            sg += int64_t(sumG[bin]);
            sb += int64_t(sumB[bin]);
            cnt += hist[bin];
        }
        if (cnt <= 0)
            continue;
        pr[i] = qBound(0, int(std::llround(double(sr) / double(cnt))), 255);
        pg[i] = qBound(0, int(std::llround(double(sg) / double(cnt))), 255);
        pb[i] = qBound(0, int(std::llround(double(sb) / double(cnt))), 255);
    }

    const auto buildLut = [&] {
        std::vector<uint8_t> table(kBins, 0);
        for (int bin : bins) {
            const double r = double(sumR[size_t(bin)]) / double(hist[size_t(bin)]);
            const double g = double(sumG[size_t(bin)]) / double(hist[size_t(bin)]);
            const double b = double(sumB[size_t(bin)]) / double(hist[size_t(bin)]);
            int nearest = 0;
            double bestDist = 1e18;
            for (size_t i = 0; i < boxes.size(); ++i) {
                const double dr = r - double(pr[i]), dg = g - double(pg[i]), db = b - double(pb[i]);
                const double dist = dr * dr + dg * dg + db * db;
                if (dist < bestDist) {
                    bestDist = dist;
                    nearest = int(i);
                }
            }
            table[size_t(bin)] = uint8_t(nearest);
        }
        return table;
    };
    std::vector<uint8_t> lut = buildLut();

    // 调色板精修（pngquant 的 Voronoi 迭代）：按当前中心重新归 bin，再用加权均值回写中心。
    for (int iter = 0; iter < 2 && boxes.size() > 1; ++iter) {
        std::vector<long long> sr(boxes.size(), 0), sg(boxes.size(), 0), sb(boxes.size(), 0);
        std::vector<long long> cnt(boxes.size(), 0);
        for (int bin : bins) {
            const size_t p = size_t(lut[size_t(bin)]);
            sr[p] += int64_t(sumR[size_t(bin)]);
            sg[p] += int64_t(sumG[size_t(bin)]);
            sb[p] += int64_t(sumB[size_t(bin)]);
            cnt[p] += hist[size_t(bin)];
        }
        bool changed = false;
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (cnt[i] <= 0)
                continue;
            const int nr = qBound(0, int(std::llround(double(sr[i]) / double(cnt[i]))), 255);
            const int ng = qBound(0, int(std::llround(double(sg[i]) / double(cnt[i]))), 255);
            const int nb = qBound(0, int(std::llround(double(sb[i]) / double(cnt[i]))), 255);
            changed = changed || nr != pr[i] || ng != pg[i] || nb != pb[i];
            pr[i] = nr;
            pg[i] = ng;
            pb[i] = nb;
        }
        if (!changed)
            break;
        lut = buildLut();
    }

    QImage out(w, h, QImage::Format_Indexed8);
    QVector<QRgb> table;
    const int offset = transparent > 0 ? 1 : 0;   // 0 号位留给透明色
    if (transparent > 0)
        table << QRgb(0x00000000);
    for (size_t i = 0; i < boxes.size(); ++i)
        table << qRgb(pr[i], pg[i], pb[i]);
    out.setColorTable(table);

    if (!dither) {
        for (int y = 0; y < h; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
            uint8_t *outLine = reinterpret_cast<uint8_t *>(out.scanLine(y));
            for (int x = 0; x < w; ++x) {
                const QRgb c = line[x];
                if (qAlpha(c) < 128) {
                    outLine[x] = 0;
                    continue;
                }
                const int bin = (qRed(c) >> 3) << 10 | (qGreen(c) >> 3) << 5 | (qBlue(c) >> 3);
                outLine[x] = uint8_t(lut[size_t(bin)] + offset);
            }
        }
        return out;
    }

    // Floyd–Steinberg：误差以 1/16 色阶的整数存，右/左下/下/右下按 7:3:5:1 扩散。
    const auto div16 = [](int v) { return v >= 0 ? (v + 8) / 16 : -((-v + 8) / 16); };
    std::vector<std::array<int, 3>> cur(size_t(w), std::array<int, 3>{});
    std::vector<std::array<int, 3>> next(size_t(w), std::array<int, 3>{});
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        uint8_t *outLine = reinterpret_cast<uint8_t *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb c = line[x];
            if (qAlpha(c) < 128) {
                outLine[x] = 0;
                cur[size_t(x)] = {0, 0, 0};
                continue;
            }
            const int r = qBound(0, qRed(c) + div16(cur[size_t(x)][0]), 255);
            const int g = qBound(0, qGreen(c) + div16(cur[size_t(x)][1]), 255);
            const int b = qBound(0, qBlue(c) + div16(cur[size_t(x)][2]), 255);
            const int bin = (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3);
            const size_t p = size_t(lut[size_t(bin)]);
            outLine[x] = uint8_t(p + size_t(offset));
            const int er = 16 * (r - pr[p]), eg = 16 * (g - pg[p]), eb = 16 * (b - pb[p]);
            const auto spread = [&](std::array<int, 3> &dst, int wr) {
                dst[0] += er * wr;
                dst[1] += eg * wr;
                dst[2] += eb * wr;
            };
            if (x + 1 < w)
                spread(cur[size_t(x + 1)], 7);
            if (x > 0)
                spread(next[size_t(x - 1)], 3);
            spread(next[size_t(x)], 5);
            if (x + 1 < w)
                spread(next[size_t(x + 1)], 1);
        }
        cur.swap(next);
        std::fill(next.begin(), next.end(), std::array<int, 3>{0, 0, 0});
    }
    return out;
}

} // namespace algo
