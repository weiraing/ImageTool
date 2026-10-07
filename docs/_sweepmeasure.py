import io, sys, collections
from PIL import Image
import numpy as np
from scipy import ndimage

# 量原版预览区的排布结构。
#   白图源图 => 每块镶元内部是一整片白、镶元之间是深色描边，
#   所以「一块镶元」= 一个白色连通域（实测 th=170 能覆盖 95% 面积）。
#   输出按「行带」组织：同一顶边的镶元排成一行，打印各自的宽 x 高，
#   这样能直接看出横/竖镶元的节奏（原版到底怎么排）。
IDX = [int(a) for a in sys.argv[1:]] or list(range(0, 21))
BOX = (455, 165, 1330, 750)
MINAREA = 120
Q = 9          # 顶边量化步长（像素）


def tiles_of(idx):
    a = np.asarray(Image.open("ref_v%d.png" % idx).convert("L").crop(BOX), dtype=np.int32)
    lab, n = ndimage.label(a >= 170)
    sizes = ndimage.sum(np.ones_like(lab), lab, index=np.arange(1, n + 1))
    out = []
    h, w = a.shape
    for i, sl in enumerate(ndimage.find_objects(lab)):
        if sizes[i] < MINAREA:
            continue
        y0, y1, x0, x1 = sl[0].start, sl[0].stop, sl[1].start, sl[1].stop
        if x0 <= 1 or y0 <= 1 or x1 >= w - 1 or y1 >= h - 1:
            continue                      # 被裁剪边切开的丢掉
        if sizes[i] < 0.85 * (x1 - x0) * (y1 - y0):
            continue                      # 填满不了包围盒的是描边碎片
        out.append((x0, y0, x1 - x0, y1 - y0))
    return out, w, h


rep = io.open("_sweep_measure.txt", "w", encoding="utf-8")
def P(s): rep.write(s + "\n")

for idx in IDX:
    ts, cw, ch = tiles_of(idx)
    if not ts:
        P("=== [%d] 没量到镶元" % idx); continue
    hs = collections.Counter((t[2], t[3]) for t in ts)
    nL = sum(c for k, c in hs.items() if k[0] > k[1])
    nP = sum(c for k, c in hs.items() if k[1] > k[0])
    P("=== [%d] 镶元 %d 块（横 %d / 竖 %d，H:V=%s）  尺寸档 %d 种" %
      (idx, len(ts), nL, nP, ("%.3f" % (nL / nP)) if nP else "inf", len(hs)))
    for k, c in sorted(hs.items(), key=lambda kv: -kv[1])[:6]:
        P("      %3d x %-3d  x%-4d  %.3f" % (k[0], k[1], c, k[0] / k[1]))
    # 行带：顶边量化后分组
    bands = collections.defaultdict(list)
    for x, y, w, h in ts:
        bands[round(y / Q) * Q].append((x, w, h))
    P("      行带 %d 条（顶边 -> 宽x高 序列）：" % len(bands))
    for b in sorted(bands):
        row = sorted(bands[b])
        seq = " ".join("%dx%d@%d" % (w, h, x) for x, w, h in row)
        P("        y=%-4d h=%-3d | %s" % (b, row[0][2], seq))
rep.close()
print("written")
