"""自适应阈值的镶元分割（参考软件预览的「缝」很淡，绝对阈值分不开）。

做法：局部均值（box blur）当背景，像素比局部均值暗 delta 以上就算「缝」。
再把缝膨胀 1 圈闭合成网，剩下的连通域就是镶元。

用法:
  python _tiles2.py <png> <x0> <y0> <w> <h> [delta] [win] [minarea]
"""
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _png import readpng


def box_blur(g, W, H, r):
    # 分离式 box blur（半径 r）
    tmp = [[0.0] * W for _ in range(H)]
    for y in range(H):
        row = g[y]
        s = 0.0
        for x in range(min(r + 1, W)):
            s += row[x]
        for x in range(W):
            lo = x - r - 1
            hi = x + r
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
            lo = y - r - 1
            hi = y + r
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
    delta = float(sys.argv[6]) if len(sys.argv) > 6 else 12.0
    win = int(sys.argv[7]) if len(sys.argv) > 7 else 7
    minarea = int(sys.argv[8]) if len(sys.argv) > 8 else 30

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

    line = [[0] * W for _ in range(H)]
    for yy in range(H):
        for xx in range(W):
            if g[yy][xx] < bg[yy][xx] - delta:
                line[yy][xx] = 1

    # 膨胀 1 圈闭合
    dil = [[0] * W for _ in range(H)]
    for yy in range(H):
        for xx in range(W):
            if line[yy][xx]:
                for dy in (-1, 0, 1):
                    ny = yy + dy
                    if 0 <= ny < H:
                        for dx in (-1, 0, 1):
                            nx = xx + dx
                            if 0 <= nx < W:
                                dil[ny][nx] = 1

    lab = [[-1] * W for _ in range(H)]
    comps = []
    for sy in range(H):
        for sx in range(W):
            if dil[sy][sx] or lab[sy][sx] != -1:
                continue
            idx = len(comps)
            stack = [(sy, sx)]
            lab[sy][sx] = idx
            minx = maxx = sx
            miny = maxy = sy
            n = 0
            while stack:
                cy, cx = stack.pop()
                n += 1
                if cx < minx: minx = cx
                if cx > maxx: maxx = cx
                if cy < miny: miny = cy
                if cy > maxy: maxy = cy
                for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    ny, nx = cy + dy, cx + dx
                    if 0 <= ny < H and 0 <= nx < W and not dil[ny][nx] and lab[ny][nx] == -1:
                        lab[ny][nx] = idx
                        stack.append((ny, nx))
            comps.append((n, minx, miny, maxx, maxy))

    big = [c for c in comps if c[0] >= minarea]
    print('region %dx%d delta=%.0f win=%d  comps=%d big=%d' % (W, H, delta, win, len(comps), len(big)))

    hist = collections.Counter((c[3] - c[1] + 1, c[4] - c[2] + 1) for c in big)
    print('-- size histogram --')
    for (ww, hh), k in sorted(hist.items(), key=lambda kv: -kv[1])[:16]:
        print('   %3dx%-3d : %d' % (ww, hh, k))

    tiles = []
    for n, ax, ay, bx, by in sorted(big, key=lambda c: (c[2], c[1])):
        ww = bx - ax + 1
        hh = by - ay + 1
        ori = 'H' if ww > hh else ('V' if hh > ww else 'S')
        tiles.append((ax + x0, ay + y0, ww, hh, ori))

    nh = sum(1 for t in tiles if t[4] == 'H')
    nv = sum(1 for t in tiles if t[4] == 'V')
    print('H=%d V=%d  H/V=%.3f' % (nh, nv, (nh / nv) if nv else 0))

    print('-- V tiles (x y w h) --')
    for ax, ay, ww, hh, ori in tiles:
        if ori == 'V':
            print('   x=%-4d y=%-4d %2dx%-2d' % (ax, ay, ww, hh))


main()
