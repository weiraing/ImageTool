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
    # 用 bbox 中心归到 u 格点，尺寸按 4x3 / 3x4 取整
    tiles.append((sl[1].start, sl[0].start, w, h))
land = [t for t in tiles if t[2] >= t[3]]
TW = np.median([t[2] for t in land]) + 1.6
TH = np.median([t[3] for t in land]) + 1.6
U = (TW / 4.0 + TH / 3.0) / 2.0
print('TW=%.1f TH=%.1f U=%.2f  ratio=%.3f' % (TW, TH, U, TW / TH))
ox, oy = -1.6, -1.6   # bbox 内缩补偿：真实左上角
NX = int(a.shape[1] / U) + 2
NY = int(a.shape[0] / U) + 2
grid = [['.'] * NX for _ in range(NY)]
info = []
for x, y, w, h in tiles:
    portrait = h > w
    ww = round(w / U) if not portrait else round(w / U)
    X = round((x - ox) / U)
    Y = round((y - oy) / U)
    W = round((w + 1.6) / U)
    H = round((h + 1.6) / U)
    info.append((X, Y, W, H, 'V' if portrait else 'H'))
    for r in range(Y, min(Y + H, NY)):
        for c in range(X, min(X + W, NX)):
            if r >= 0 and c >= 0:
                grid[r][c] = 'V' if portrait else 'H'
print('--- tiles in u coords (X Y W H o) ---')
for t in sorted(info, key=lambda t: (t[1], t[0])):
    print('%s %3d %3d %2d %2d' % (t[4], t[0], t[1], t[2], t[3]))
print('--- map ---')
for r, row in enumerate(grid):
    # 压缩成 run-length
    s = ''.join(row)
    runs = []
    i = 0
    while i < len(s):
        j = i
        while j < len(s) and s[j] == s[i]:
            j += 1
        runs.append('%s%d' % (s[i], j - i))
        i = j
    print('%2d %s' % (r, ' '.join(runs)))
