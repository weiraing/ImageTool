"""投影法找「竖格线」的 x 位置（连通域法太丢块，改用整列暗度）。

原理：竖格线在竖直方向连续存在（一条线跨 2 行 = 24px 左右），
而图像内容很少在某一个 x 上连续 20+ 行都暗 —— 所以按「该列有多少行 lum<thr」
排序，峰值就是格线。比连通域稳。

用法:
  python _vlines.py <png> <x0> <y0> <w> <h> [thr] [minrun]
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _png import readpng


def main():
    p = sys.argv[1]
    x0, y0, w, h = (int(v) for v in sys.argv[2:6])
    thr = float(sys.argv[6]) if len(sys.argv) > 6 else 95.0
    minrun = int(sys.argv[7]) if len(sys.argv) > 7 else 16

    w0, h0, nch, rows = readpng(p)
    W = min(w, w0 - x0)
    H = min(h, h0 - y0)

    # col[x] = 该列「连续暗段 >= minrun」的最大长度
    best = [0] * W
    for xx in range(W):
        col = x0 + xx
        run = 0
        mx = 0
        for yy in range(H):
            r = rows[y0 + yy]
            o = col * nch
            lum = 0.299 * r[o] + 0.587 * r[o + 1] + 0.114 * r[o + 2]
            if lum < thr:
                run += 1
                if run > mx:
                    mx = run
            else:
                run = 0
        best[xx] = mx

    # 峰值：best[x] >= minrun 且是局部最大
    peaks = []
    xx = 0
    while xx < W:
        if best[xx] >= minrun:
            x1 = xx
            while x1 + 1 < W and best[x1 + 1] >= minrun:
                x1 += 1
            # 组内取暗度最大（best 最大）的列当中心
            cx = max(range(xx, x1 + 1), key=lambda i: best[i])
            peaks.append(cx + x0)
            xx = x1 + 1
        else:
            xx += 1

    print('region %dx%d thr=%.0f minrun=%d  竖线 %d 条' % (W, H, thr, minrun, len(peaks)))
    print('x:', ' '.join(str(v) for v in peaks))
    d = [peaks[i] - peaks[i - 1] for i in range(1, len(peaks))]
    if d:
        print('pitch:', ' '.join(str(v) for v in d))
        sd = sorted(d)
        print('pitch 排序 中位=%d  min=%d max=%d' % (sd[len(sd) // 2], sd[0], sd[-1]))
        from collections import Counter
        c = Counter(d)
        print('pitch 频次 top:', c.most_common(10))


main()
