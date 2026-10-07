import sys, io, collections
from PIL import Image, ImageDraw
import numpy as np
from scipy import ndimage

# 把原版成品量出来的镶元矩形重画成「线框图」：横版留白、竖版填灰。
# 照片内容会干扰肉眼读格点，线框图不会。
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


def draw(tag, rects, scale, path):
    W = max(r[0] + r[2] for r in rects)
    H = max(r[1] + r[3] for r in rects)
    hs = collections.Counter((r[2], r[3]) for r in rects)
    land = max([k for k in hs if k[0] > k[1]], key=lambda k: hs[k])
    img = Image.new("RGB", (int(W * scale), int(H * scale)), "white")
    d = ImageDraw.Draw(img)
    for x, y, w, h in rects:
        port = h > w
        d.rectangle([x * scale, y * scale, (x + w) * scale, (y + h) * scale],
                    fill=(200, 210, 235) if port else "white",
                    outline=(180, 30, 30) if port else (0, 0, 0), width=2)
    img.save(path)
    print(tag, W, H, "land", land, "n", len(rects))


for i in (4, 5, 6, 7, 8):
    draw("ref%d" % i, ref_rects("ref_full_%d.jpg" % i), 0.28, "RW_%d.png" % i)
