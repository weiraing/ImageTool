"""从截图里量「格线间距」（暗线检测）。

用来比对「本项目预览叠加的布局框架」与「参考软件预览里的镶元边界」是否一致，
也可以量任何「等距网格」的列宽 / 行高。

用法:
  python _grid.py <png> <x0> <y0> <x1> <y1> <axis x|y> [thr] [minrun]
      axis=x: 逐列求 (y0..y1) 的平均亮度 → 暗列 = 竖线，输出竖线位置与间距
      axis=y: 逐行求 (x0..x1) 的平均亮度 → 暗行 = 横线
      thr    暗线阈值（0-255），默认 100
      minrun 连续暗像素少于这个宽度就不算线，默认 1

输出:
  line1: 区域大小
  line2: 检出线数
  之后每行: index pos diff   （diff = 与上一条线的间距）
  末行: pitch 中位数 + min/max
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _png import readpng


def lum(row, x, nch):
    o = x * nch
    return 0.299 * row[o] + 0.587 * row[o + 1] + 0.114 * row[o + 2]


def profile(path, x0, y0, x1, y1, axis):
    w, h, nch, rows = readpng(path)
    x0 = max(0, x0); y0 = max(0, y0)
    x1 = min(w, x1); y1 = min(h, y1)
    vals = []
    if axis == 'x':
        for x in range(x0, x1):
            s = 0.0
            for y in range(y0, y1):
                s += lum(rows[y], x, nch)
            vals.append(s / max(1, y1 - y0))
    else:
        for y in range(y0, y1):
            row = rows[y]
            s = 0.0
            for x in range(x0, x1):
                s += lum(row, x, nch)
            vals.append(s / max(1, x1 - x0))
    return x0, y0, x1, y1, vals


def main():
    p = sys.argv[1]
    x0, y0, x1, y1 = (int(v) for v in sys.argv[2:6])
    axis = sys.argv[6]
    thr = float(sys.argv[7]) if len(sys.argv) > 7 else 100.0
    minrun = int(sys.argv[8]) if len(sys.argv) > 8 else 1

    x0, y0, x1, y1, vals = profile(p, x0, y0, x1, y1, axis)
    base = x0 if axis == 'x' else y0
    print('rect (%d,%d)-(%d,%d) axis=%s len=%d thr=%.0f' % (x0, y0, x1, y1, axis, len(vals), thr))

    runs = []
    i = 0
    while i < len(vals):
        if vals[i] < thr:
            j = i
            while j < len(vals) and vals[j] < thr:
                j += 1
            if j - i >= minrun:
                runs.append((i + j - 1) / 2.0)
            i = j
        else:
            i += 1

    print('lines=%d' % len(runs))
    diffs = []
    for k, c in enumerate(runs):
        pos = base + c
        d = '' if k == 0 else '%8.1f' % (pos - prev)
        if k:
            diffs.append(pos - prev)
        print('%4d %8.1f %s' % (k, pos, d))
        prev = pos
    if diffs:
        s = sorted(diffs)
        med = s[len(s) // 2]
        print('pitch median=%.2f min=%.2f max=%.2f n=%d' % (med, s[0], s[-1], len(s)))


if __name__ == '__main__':
    main()
