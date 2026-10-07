"""打印某一行的亮度剖面 + 暗谷（格线）位置。

用法:
  python _row.py <png> <y> <x0> <x1> [thr] [avg]
    avg>1 时按 avg 行纵向平均（压内容噪声）。
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _png import readpng


def main():
    p = sys.argv[1]
    y = int(sys.argv[2])
    x0 = int(sys.argv[3])
    x1 = int(sys.argv[4])
    thr = float(sys.argv[5]) if len(sys.argv) > 5 else 100.0
    avg = int(sys.argv[6]) if len(sys.argv) > 6 else 1

    w0, h0, nch, rows = readpng(p)
    lum = []
    for x in range(x0, min(x1, w0)):
        s = 0.0
        n = 0
        for dy in range(avg):
            yy = y + dy
            if 0 <= yy < h0:
                o = x * nch
                r = rows[yy]
                s += 0.299 * r[o] + 0.587 * r[o + 1] + 0.114 * r[o + 2]
                n += 1
        lum.append(s / max(1, n))

    # 暗谷：局部极小且 < thr
    valleys = []
    for i in range(len(lum)):
        v = lum[i]
        if v >= thr:
            continue
        lo = lum[i - 1] if i > 0 else 999
        hi = lum[i + 1] if i + 1 < len(lum) else 999
        if v <= lo and v <= hi:
            valleys.append(x0 + i)

    print('y=%d x=%d..%d thr=%.0f avg=%d' % (y, x0, x1, thr, avg))
    print('谷:', ' '.join(str(v) for v in valleys))
    d = [valleys[i] - valleys[i - 1] for i in range(1, len(valleys))]
    print('间距:', ' '.join(str(v) for v in d))


main()
