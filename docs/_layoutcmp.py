import io, sys, collections, os
from PIL import Image
import numpy as np
from scipy import ndimage

# 对照「我们的 planCells」和「原版成品量出来的镶元矩形」。
#   两边都归一到「横版镶元 = 1 x 1 单位」（u = 横版宽、v = 横版高），
#   然后只看结构：横竖块数比、竖版块的格点位置、以及竖版串的推进向量。
BORDER = 3


def ref_rects(path):
    a = np.asarray(Image.open(path).convert("L"), dtype=np.int32)
    lab, n = ndimage.label(a >= 150)
    sizes = ndimage.sum(np.ones_like(lab), lab, index=np.arange(1, n + 1))
    out = []
    for i, sl in enumerate(ndimage.find_objects(lab)):
        if sizes[i] < 5000:
            continue
        y0, y1, x0, x1 = sl[0].start, sl[0].stop, sl[1].start, sl[1].stop
        out.append((x0 - BORDER, y0 - BORDER, (x1 - x0) + 2 * BORDER, (y1 - y0) + 2 * BORDER))
    return out


def our_rects(path):
    out = []
    for line in io.open(path, encoding="utf-8", errors="replace"):
        f = line.split()
        if len(f) == 6 and f[0].isdigit():
            out.append((int(f[1]), int(f[2]), int(f[3]), int(f[4])))
    return out


def analyze(tag, rects, rep):
    if not rects:
        rep.write("=== %s 没有矩形\n" % tag); return
    hs = collections.Counter((r[2], r[3]) for r in rects)
    # 横版基准 = 面积最大的那一档里「宽>高」的主尺寸；竖版 = 转 90°
    land = [k for k in hs if k[0] > k[1]]
    port = [k for k in hs if k[1] > k[0]]
    if not land:
        rep.write("=== %s 没有横版镶元\n" % tag); return
    L = max(land, key=lambda k: hs[k] * k[0] * k[1])
    P = max(port, key=lambda k: hs[k]) if port else (L[1], L[0])
    u, v = float(L[0]), float(L[1])
    kinds = []
    for x, y, w, h in rects:
        dL = abs(w - L[0]) + abs(h - L[1])
        dP = abs(w - P[0]) + abs(h - P[1])
        kinds.append(('H' if dL <= dP else 'V', x, y, w, h, min(dL, dP)))
    nH = sum(1 for k in kinds if k[0] == 'H')
    nV = sum(1 for k in kinds if k[0] == 'V')
    off = sum(1 for k in kinds if k[5] > 0.06 * (L[0] + L[1]))
    rep.write("=== %s 镶元 %d 块：横 %d / 竖 %d  H:V=%.3f   基准横版 %dx%d  竖版 %dx%d  尺寸不合 %d\n"
              % (tag, len(kinds), nH, nV, nH / nV if nV else -1, L[0], L[1], P[0], P[1], off))
    # 竖版块的格点位置（归一到横版单位），按 y 排序看推进节奏
    vs = sorted([(round(k[2] / v, 2), round(k[1] / u, 2)) for k in kinds if k[0] == 'V'])
    rep.write("    竖版块位置 (行, 列) 共 %d：\n      " % len(vs))
    rep.write("  ".join("(%g,%g)" % t for t in vs[:60]) + "\n")
    # 同一「行带」里的横/竖序列：把 y 吸附到 v/2 的整数倍
    bands = collections.defaultdict(list)
    for t, x, y, w, h, _ in kinds:
        bands[int(round(y / (v / 2.0)))].append((x / u, t))
    rep.write("    行带序列（y/v/2 -> 从左到右的 H/V，列号保留 1 位小数）：\n")
    for b in sorted(bands)[:26]:
        seq = sorted(bands[b])
        rep.write("      %3d | %s\n" % (b, " ".join("%s%.1f" % (t, c) for c, t in seq[:22])))


rep = io.open("_layoutcmp.txt", "w", encoding="utf-8")
args = sys.argv[1:]
i = 0
while i < len(args):
    # 用法: _layoutcmp.py <idx> [<idx> ...]   —— 两边都取同一下标
    idx = int(args[i]); i += 1
    rimg = "ref_full_%d.jpg" % idx
    ourown = "our_%d.txt" % idx
    if os.path.exists(rimg):
        analyze("ref[%d]" % idx, ref_rects(rimg), rep)
    else:
        rep.write("=== ref[%d] 缺 %s\n" % (idx, rimg))
    if os.path.exists(ourown):
        analyze("our[%d]" % idx, our_rects(ourown), rep)
    else:
        rep.write("=== our[%d] 缺 %s\n" % (idx, ourown))
    rep.write("\n")
rep.close()
print("written")
