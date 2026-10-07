"""比对两张同尺寸 PNG，报告差异像素数与差异区域的包围盒。
用途：UI 回归验证 —— 「改完这页应该跟改前一模一样」时，别靠肉眼，跑这个。

用法:
  python _diff.py <a.png> <b.png> [--rows] [--quiet]

输出:
  差异像素数 / 占比 / 包围盒 (x0,y0)-(x1,y1) / 有差异的行区间
  --rows  逐行打印有差异的行号（长输出，重定向到文件再看）
退出码: 0 = 完全相同, 1 = 有差异, 2 = 尺寸不同
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png


def main():
    a, b = sys.argv[1], sys.argv[2]
    show_rows = '--rows' in sys.argv
    quiet = '--quiet' in sys.argv
    wa, ha, na, ra = _png.readpng(a)
    wb, hb, nb, rb = _png.readpng(b)
    if (wa, ha) != (wb, hb):
        print('SIZE DIFF %dx%d vs %dx%d' % (wa, ha, wb, hb))
        return 2
    total = 0
    x0 = y0 = 1 << 30
    x1 = y1 = -1
    rows = []
    for y in range(ha):
        la, lb = ra[y], rb[y]
        if la == lb:
            continue
        rows.append(y)
        diff_here = 0
        for x in range(wa):
            o = x * na
            if la[o:o + 3] != lb[o:o + 3]:
                diff_here += 1
                if x < x0:
                    x0 = x
                if x > x1:
                    x1 = x
        total += diff_here
        if y < y0:
            y0 = y
        if y > y1:
            y1 = y
    if total == 0:
        print('IDENTICAL %dx%d' % (wa, ha))
        return 0
    print('diff px = %d / %d (%.4f%%)' % (total, wa * ha, 100.0 * total / (wa * ha)))
    print('bbox = (%d,%d)-(%d,%d)  size %dx%d' % (x0, y0, x1, y1, x1 - x0 + 1, y1 - y0 + 1))
    print('rows with diff: %d  (first %d, last %d)' % (len(rows), rows[0], rows[-1]))
    if show_rows and not quiet:
        print('row list:', ','.join(str(r) for r in rows))
    return 1


if __name__ == '__main__':
    sys.exit(main())
