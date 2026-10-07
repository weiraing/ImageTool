# -*- coding: utf-8 -*-
"""稳健统计参考软件预览区的横/竖镶元比例：只数「完全落在区域内、面积像完整一块」的连通域。
用法: python _ratio.py <png> <x> <y> <w> <h> [thr]
"""
import sys
from _png import readpng


def analyze(path, x0, y0, w, h, thr):
    W, H, nch, rows = readpng(path)
    W = min(w, W - x0)
    H = min(h, H - y0)
    line = [[0] * W for _ in range(H)]
    for yy in range(H):
        r = rows[y0 + yy]
        for xx in range(W):
            o = (x0 + xx) * nch
            if 0.299 * r[o] + 0.587 * r[o + 1] + 0.114 * r[o + 2] < thr:
                line[yy][xx] = 1
    dil = [[0] * W for _ in range(H)]
    for yy in range(H):
        for xx in range(W):
            if line[yy][xx]:
                for dy in (-1, 0, 1):
                    ny = yy + dy
                    if not (0 <= ny < H):
                        continue
                    for dx in (-1, 0, 1):
                        nx = xx + dx
                        if 0 <= nx < W:
                            dil[ny][nx] = 1
    lab = [[-1] * W for _ in range(H)]
    out = []
    for sy in range(H):
        for sx in range(W):
            if dil[sy][sx] or lab[sy][sx] != -1:
                continue
            idx = len(out)
            st = [(sy, sx)]
            lab[sy][sx] = idx
            minx = maxx = sx
            miny = maxy = sy
            n = 0
            while st:
                cy, cx = st.pop()
                n += 1
                if cx < minx: minx = cx
                if cx > maxx: maxx = cx
                if cy < miny: miny = cy
                if cy > maxy: maxy = cy
                for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    ny, nx = cy + dy, cx + dx
                    if 0 <= ny < H and 0 <= nx < W and not dil[ny][nx] and lab[ny][nx] == -1:
                        lab[ny][nx] = idx
                        st.append((ny, nx))
            out.append((n, minx, miny, maxx, maxy))
    Hc = Vc = 0
    kept = []
    for n, ax, ay, bx, by in out:
        ww = bx - ax + 1
        hh = by - ay + 1
        if ax <= 0 or ay <= 0 or bx >= W - 1 or by >= H - 1:
            continue                      # 贴边的（被区域切过）不算
        if n < 55 or n > 190:
            continue                      # 完整一块的内部面积大概 100~130
        if abs(ww - hh) < 2:
            continue
        kept.append((ax, ay, ww, hh))
        if ww > hh:
            Hc += 1
        else:
            Vc += 1
    print("region %dx%d thr=%d -> 完整块 %d 个: 横 %d / 竖 %d = %.3f"
          % (W, H, thr, len(kept), Hc, Vc, (Hc / float(Vc)) if Vc else 0))
    return Hc, Vc


if __name__ == '__main__':
    p = sys.argv[1]
    x0, y0, w, h = (int(v) for v in sys.argv[2:6])
    thr = float(sys.argv[6]) if len(sys.argv) > 6 else 115.0
    analyze(p, x0, y0, w, h, thr)
