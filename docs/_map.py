"""把一块区域画成 ASCII 图：'#'=格线（比局部均值暗），'.'=镶元内部，'?'=亮异常。

用来肉眼读参考软件的铺贴拓扑（1 char = 2 px）。
用法:
  python _map.py <png> <x0> <y0> <w> <h> [delta] [win] [cell]
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _png import readpng


def box_blur(g, W, H, r):
    tmp = [[0.0] * W for _ in range(H)]
    for y in range(H):
        row = g[y]
        s = 0.0
        for x in range(min(r + 1, W)):
            s += row[x]
        for x in range(W):
            hi = x + r
            lo = x - r - 1
            if hi < W:
                s += row[hi]
            if lo >= 0:
                s -= row[lo]
            n = min(x + r, W - 1) - max(x - r, 0) + 1
            tmp[y][x] = s / n
    out = [[0.0] * W for _ in range(H)]
    for x in range(W):
        s = 0.0
        for y in range(min(r + 1, H)):
            s += tmp[y][x]
        for y in range(H):
            hi = y + r
            lo = y - r - 1
            if hi < H:
                s += tmp[hi][x]
            if lo >= 0:
                s -= tmp[lo][x]
            n = min(y + r, H - 1) - max(y - r, 0) + 1
            out[y][x] = s / n
    return out


def main():
    p = sys.argv[1]
    x0, y0, w, h = (int(v) for v in sys.argv[2:6])
    delta = float(sys.argv[6]) if len(sys.argv) > 6 else 18.0
    win = int(sys.argv[7]) if len(sys.argv) > 7 else 9
    cell = int(sys.argv[8]) if len(sys.argv) > 8 else 2

    w0, h0, nch, rows = readpng(p)
    W = min(w, w0 - x0)
    H = min(h, h0 - y0)
    g = [[0.0] * W for _ in range(H)]
    for yy in range(H):
        r = rows[y0 + yy]
        for xx in range(W):
            o = (x0 + xx) * nch
            g[yy][xx] = 0.299 * r[o] + 0.587 * r[o + 1] + 0.114 * r[o + 2]
    bg = box_blur(g, W, H, win // 2)

    print('region x=%d y=%d %dx%d  delta=%.0f cell=%d  (1 char = %d px)' % (x0, y0, W, H, delta, cell, cell))
    for by in range(0, H, cell):
        line = []
        for bx in range(0, W, cell):
            dark = 0
            light = 0
            n = 0
            for dy in range(cell):
                for dx in range(cell):
                    yy, xx = by + dy, bx + dx
                    if yy >= H or xx >= W:
                        continue
                    n += 1
                    d = bg[yy][xx] - g[yy][xx]
                    if d > delta:
                        dark += 1
                    elif d < -delta:
                        light += 1
            if n == 0:
                line.append(' ')
            elif dark * 2 > n:
                line.append('#')
            elif light * 2 > n:
                line.append('+')
            else:
                line.append('.')
        print('%3d %s' % (y0 + by, ''.join(line)))


main()
