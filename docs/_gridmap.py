"""把「预览图里的格子拓扑」提取成 ASCII 图（暗线检测，按整条边统计占比）。

用途：逆向参考软件（AndreaMosaic）的「花式 / 混合」镶元排布 —— 肉眼看不清
4:3 与 3:4 小块怎么交错，用这个直接把格线画成字符画。

关键点：照片本身有暗部（头发），单点判暗会误判。所以对**整条边**采样，
暗像素占比 >= frac 才算这条边存在。

用法:
  python _gridmap.py <png> <ox> <oy> <sx> <unit> <cols> <rows> [thr] [frac]
      ox,oy  = 预览图左上角在截图里的坐标（像素）
      sx     = 截图像素 / 原图像素（例：预览按 1/6 缩放 → 0.16667）
      unit   = 一个「单位格」= 多少原图像素（例：24，即 96=4单位、72=3单位）
      cols   = 横向单位数，rows = 纵向单位数
      thr    = 单点判暗阈值，默认 95
      frac   = 一条边上暗点占比达到多少算「有边」，默认 0.55

输出:
  交错打印横边行 / 内容行：'+' 交点  '-' 横边  '|' 竖边  ' ' 无
  末尾按「左上角 + 向右向下扩展」还原矩形并统计尺寸分布。
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _png import readpng


def lum(row, x, nch):
    o = x * nch
    return 0.299 * row[o] + 0.587 * row[o + 1] + 0.114 * row[o + 2]


def main():
    p = sys.argv[1]
    ox, oy = float(sys.argv[2]), float(sys.argv[3])
    sx = float(sys.argv[4])
    unit = float(sys.argv[5])
    cols, rows = int(sys.argv[6]), int(sys.argv[7])
    thr = float(sys.argv[8]) if len(sys.argv) > 8 else 95.0
    frac = float(sys.argv[9]) if len(sys.argv) > 9 else 0.55

    w, h, nch, img = readpng(p)

    def edge(p0, p1):
        """沿原图线段 (p0,p1) 采样，返回暗像素占比。"""
        n = max(3, int((((p1[0] - p0[0]) ** 2 + (p1[1] - p0[1]) ** 2) ** 0.5) / 2.0))
        dark = 0
        for i in range(n + 1):
            t = i / n
            px = p0[0] + (p1[0] - p0[0]) * t
            py = p0[1] + (p1[1] - p0[1]) * t
            cx = int(round(ox + px * sx))
            cy = int(round(oy + py * sx))
            best = 999.0
            for dy in (-1, 0, 1):
                yy = cy + dy
                if yy < 0 or yy >= h:
                    continue
                for dx in (-1, 0, 1):
                    xx = cx + dx
                    if 0 <= xx < w:
                        v = lum(img[yy], xx, nch)
                        if v < best:
                            best = v
            if best < thr:
                dark += 1
        return dark / (n + 1)

    V = [[edge((k * unit, m * unit + 2), (k * unit, (m + 1) * unit - 2)) >= frac
          for m in range(rows + 1)] for k in range(cols + 1)]
    H = [[edge((k * unit + 2, m * unit), ((k + 1) * unit - 2, m * unit)) >= frac
          for k in range(cols)] for m in range(rows + 1)]

    print('origin=(%.1f,%.1f) sx=%.5f unit=%.0f grid=%dx%d units thr=%.0f frac=%.2f'
          % (ox, oy, sx, unit, cols, rows, thr, frac))
    for m in range(rows + 1):
        line = ''
        for k in range(cols):
            line += '+' if (V[k][m] and H[m][k]) else ('-' if H[m][k] else ' ')
            line += ' '
        print('|' + line)
        if m == rows:
            break
        line = ''
        for k in range(cols + 1):
            line += '|' if V[k][m] else ' '
            if k < cols:
                line += ' '
        print(line)

    used = [[False] * cols for _ in range(rows)]
    rects = []
    for m in range(rows):
        for k in range(cols):
            if used[m][k] or not H[m][k] or not V[k][m]:
                continue
            ww = 1
            while k + ww < cols and H[m][k + ww] and not V[k + ww][m]:
                ww += 1
            hh = 1
            while m + hh < rows and V[k][m + hh] and not H[m + hh][k]:
                hh += 1
            if any(used[mm][kk] for mm in range(m, m + hh) for kk in range(k, k + ww)):
                continue
            for mm in range(m, m + hh):
                for kk in range(k, k + ww):
                    used[mm][kk] = True
            rects.append((k, m, ww, hh))
    print('rects=%d' % len(rects))
    from collections import Counter
    c = Counter((r[2], r[3]) for r in rects)
    print('sizes:', ', '.join('%dx%d:%d' % (a, b, n) for (a, b), n in sorted(c.items())))


if __name__ == '__main__':
    main()
