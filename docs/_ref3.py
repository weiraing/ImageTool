import sys, numpy as np
from PIL import Image
from scipy import ndimage

a = np.asarray(Image.open(sys.argv[1]).convert('L'))
lab, n = ndimage.label(a >= 128)
objs = ndimage.find_objects(lab)
tiles = []
for i, sl in enumerate(objs, start=1):
    h = sl[0].stop - sl[0].start
    w = sl[1].stop - sl[1].start
    if w * h < 400 or int((lab[sl] == i).sum()) < 0.85 * w * h:
        continue
    tiles.append((sl[1].start, sl[0].start, w, h))
# 真实镶元尺寸：把 2px 网格线补回去
land = [t for t in tiles if t[2] >= t[3]]
TW = np.median([t[2] for t in land]) + 2.0
TH = np.median([t[3] for t in land]) + 2.0
print('TW=%.1f TH=%.1f  ratio=%.3f' % (TW, TH, TW / TH))
V = sorted([t for t in tiles if t[3] > t[2] and t[2] > TH * 0.8 and t[3] > TW * 0.8],
           key=lambda t: (t[1], t[0]))
print('--- portrait tiles (px, and in units of TH/4?) ---')
U = TH / 3.0   # 20 px
for x, y, w, h in V:
    print('x=%4d y=%4d  x/TH=%6.3f y/TH=%6.3f  x/U=%6.2f y/U=%6.2f' % (x, y, x / TH, y / TH, x / U, y / U))
print('--- landscape rows: y -> sorted x list ---')
H = sorted([t for t in land if t[3] > TH * 0.8], key=lambda t: (t[1], t[0]))
rows = {}
for x, y, w, h in H:
    rows.setdefault(y, []).append(x)
for y in sorted(rows):
    print('y=%4d  xs=%s' % (y, rows[y]))
