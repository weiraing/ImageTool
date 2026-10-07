"""沿单行/单列扫描暗线（逐像素，不做区域平均）。

比 _grid.py 更直接：只在**一个像素行/列**上找暗段，因此不会把
「横线穿过的列」也算成竖线。缺点是要挑一条**落在瓷砖内部**的扫描线
（落在横线上的那行整行都暗，全是假线）。

用法:
  python _scanline.py <png> x <y> <x0> <x1> [thr]   # 扫一行 y，找竖线
  python _scanline.py <png> y <x> <y0> <y1> [thr]   # 扫一列 x，找横线
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _png import readpng


def main():
    p = sys.argv[1]
    axis = sys.argv[2]
    at = int(sys.argv[3])
    a0, a1 = int(sys.argv[4]), int(sys.argv[5])
    thr = float(sys.argv[6]) if len(sys.argv) > 6 else 90.0
    w, h, nch, rows = readpng(p)
    vals = []
    if axis == 'x':
        row = rows[at]
        for x in range(max(0, a0), min(w, a1)):
            o = x * nch
            vals.append(0.299 * row[o] + 0.587 * row[o + 1] + 0.114 * row[o + 2])
    else:
        for y in range(max(0, a0), min(h, a1)):
            row = rows[y]
            o = at * nch
            vals.append(0.299 * row[o] + 0.587 * row[o + 1] + 0.114 * row[o + 2])
    base = max(0, a0)
    runs = []
    i = 0
    while i < len(vals):
        if vals[i] < thr:
            j = i
            while j < len(vals) and vals[j] < thr:
                j += 1
            runs.append(base + (i + j - 1) / 2.0)
            i = j
        else:
            i += 1
    print('scan %s at=%d range=%d..%d thr=%.0f lines=%d' % (axis, at, a0, a1, thr, len(runs)))
    prev = None
    diffs = []
    for k, c in enumerate(runs):
        d = '' if prev is None else '%8.1f' % (c - prev)
        if prev is not None:
            diffs.append(c - prev)
        print('%4d %8.1f %s' % (k, c, d))
        prev = c
    if diffs:
        s = sorted(diffs)
        print('pitch median=%.2f min=%.2f max=%.2f n=%d' % (s[len(s) // 2], s[0], s[-1], len(s)))


main()
