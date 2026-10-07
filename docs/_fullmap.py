import io, sys, collections
from PIL import Image
import numpy as np
from scipy import ndimage

# 量原版**全分辨率成品**的排布（ref_full_<idx>.jpg，描边 6px）。
#   横版镶元 = 4u x 3u、竖版 = 3u x 4u，u = 429/4 = 321/3 = 107.25px。
#   输出和 tools/griddump --map 同格式的 ASCII 单位图，直接逐格对照。
BORDER = 3          # 描边一半的宽度（连通域是白心，要外扩回去）
U = 429.0 / 4.0
V = 321.0 / 3.0


def tiles_of(path):
    a = np.asarray(Image.open(path).convert("L"), dtype=np.int32)
    lab, n = ndimage.label(a >= 150)
    sizes = ndimage.sum(np.ones_like(lab), lab, index=np.arange(1, n + 1))
    out = []
    for i, sl in enumerate(ndimage.find_objects(lab)):
        if sizes[i] < 5000:
            continue
        y0, y1, x0, x1 = sl[0].start, sl[0].stop, sl[1].start, sl[1].stop
        out.append((x0 - BORDER, y0 - BORDER, (x1 - x0) + 2 * BORDER, (y1 - y0) + 2 * BORDER))
    return out, a.shape[1], a.shape[0]


def classify(ts):
    res = []
    for x, y, w, h in ts:
        # 吸附到 4x3 / 3x4 两种单位组合
        cu, cv = w / U, h / V
        opts = [(4, 3), (3, 4)]
        best = min(opts, key=lambda o: abs(cu - o[0]) + abs(cv - o[1]))
        err = abs(cu - best[0]) + abs(cv - best[1])
        res.append((x, y, best[0], best[1], cu, cv, err))
    return res


def report(idx, nx=60, ny=30, ox=0, oy=0):
    path = "ref_full_%d.jpg" % idx
    try:
        ts, W, H = tiles_of(path)
    except FileNotFoundError:
        return "=== [%d] 缺 %s\n" % (idx, path)
    cs = classify(ts)
    grid = {}
    conflict = hole = 0
    bad = [c for c in cs if c[6] > 0.45]
    for x, y, wu, hu, cu, cv, err in cs:
        c0 = int(round(x / U)); r0 = int(round(y / V))
        for r in range(r0, r0 + hu):
            for c in range(c0, c0 + wu):
                ch = 'V' if wu == 3 else 'H'
                if (r, c) in grid:
                    conflict += 1
                grid[(r, c)] = ch
    nH = sum(1 for k, v in grid.items() if v == 'H') // 12 * 12
    cntH = sum(1 for c in cs if c[2] == 4)
    cntV = sum(1 for c in cs if c[2] == 3)
    lines = ["=== [%d] 镶元 %d 块（横 %d / 竖 %d，H:V=%.3f）  画布 %dx%d  尺寸不合 %d 块  重叠格 %d"
             % (idx, len(cs), cntH, cntV, cntH / cntV if cntV else -1, W, H, len(bad), conflict)]
    if bad:
        for b in bad[:6]:
            lines.append("      不合: x=%.0f y=%.0f 实测 %.2f x %.2f 单位" % (b[0], b[1], b[4], b[5]))
    for r in range(oy, oy + ny):
        lines.append("  %3d |%s" % (r, "".join(grid.get((r, c), '.') for c in range(ox, ox + nx))))
    return "\n".join(lines) + "\n"


rep = io.open("_fullmap.txt", "w", encoding="utf-8")
for idx in [int(a) for a in sys.argv[1:]] or [6]:
    rep.write(report(idx) + "\n")
rep.close()
print("written")
