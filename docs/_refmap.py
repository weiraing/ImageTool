import io, sys, collections
from PIL import Image
import numpy as np
from scipy import ndimage

# 把原版预览区还原成「单位格 ASCII 图」，和我们的 tools/griddump --map 同格式，便于逐格对照。
#   横版镶元 = 4u x 3u、竖版 = 3u x 4u（u 由镶元像素尺寸反推）。
#   白色连通域 = 一块镶元；尺寸吸附到规范值，合并块按 4/3 的整数倍拆开。
BOX = (455, 165, 1330, 750)


def rects(idx, verbose=False):
    a = np.asarray(Image.open("ref_v%d.png" % idx).convert("L").crop(BOX), dtype=np.int32)
    lab, n = ndimage.label(a >= 170)
    sizes = ndimage.sum(np.ones_like(lab), lab, index=np.arange(1, n + 1))
    objs = ndimage.find_objects(lab)
    cand = []
    h, w = a.shape
    for i, sl in enumerate(objs):
        if sizes[i] < 100:
            continue
        y0, y1, x0, x1 = sl[0].start, sl[0].stop, sl[1].start, sl[1].stop
        if x0 <= 1 or y0 <= 1 or x1 >= w - 1 or y1 >= h - 1:
            continue
        cand.append([x0, y0, x1 - x0, y1 - y0])
    if not cand:
        return [], 0, 0
    # 规范尺寸：横版取「宽>高」里最常见的 (w,h)，竖版反之
    cw = collections.Counter((r[2], r[3]) for r in cand)
    L = max([k for k in cw if k[0] > k[1]] or [(0, 0)], key=lambda k: cw[k])
    P = max([k for k in cw if k[1] > k[0]] or [(0, 0)], key=lambda k: cw[k])
    ux = L[0] / 4.0
    uy = L[1] / 3.0
    out = []
    for x, y, bw, bh in cand:
        # 判定这块是横版还是竖版（按与规范尺寸的接近度）
        dL = abs(bw - L[0]) + abs(bh - L[1])
        dP = abs(bw - P[0]) + abs(bh - P[1])
        if dL <= dP:
            out.append((x, y, 4, 3, False))
        else:
            out.append((x, y, 3, 4, False))
    return out, ux, uy


def draw_map(idx, nx=46, ny=26, ox=0, oy=0):
    rs, ux, uy = rects(idx)
    if not rs:
        return "=== [%d] 无数据\n" % idx
    grid = {}
    conflict = 0
    for x, y, wu, hu, _ in rs:
        c0 = int(round(x / ux)); r0 = int(round(y / uy))
        for r in range(r0, r0 + hu):
            for c in range(c0, c0 + wu):
                ch = 'V' if wu == 3 else 'H'
                if (r, c) in grid and grid[(r, c)] != ch:
                    conflict += 1
                grid[(r, c)] = ch
    lines = ["=== [%d] 镶元 %d 块  u=%.2f x %.2f px  冲突格 %d" % (idx, len(rs), ux, uy, conflict)]
    for r in range(oy, oy + ny):
        row = "".join(grid.get((r, c), '.') for c in range(ox, ox + nx))
        lines.append("  %3d |%s" % (r, row))
    nH = sum(1 for v in grid.values() if v == 'H')
    nV = sum(1 for v in grid.values() if v == 'V')
    lines.append("  格计数 H=%d V=%d  (每 H 格=12u²、每 V 格=12u²，块数比 = %s)" %
                 (nH, nV, ("%.3f" % (nH / nV)) if nV else "inf"))
    return "\n".join(lines) + "\n"


rep = io.open("_refmap.txt", "w", encoding="utf-8")
for idx in [int(a) for a in sys.argv[1:]] or [6]:
    rep.write(draw_map(idx) + "\n")
rep.close()
print("written")
