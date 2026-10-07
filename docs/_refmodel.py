import sys
X0 = int(sys.argv[1]) if len(sys.argv) > 1 else 2
Y0 = int(sys.argv[2]) if len(sys.argv) > 2 else 6
PX, PY = 48, 16          # 水平周期 48u，竖直周期 16u
occ = [[0] * PX for _ in range(PY)]
cnt = 0
for a in range(-40, 120):
    for b in range(-40, 40):
        X = X0 + 3 * a
        Y = Y0 + 3 * a + 16 * b
        cnt += 1
        for r in range(4):
            for c in range(3):
                occ[(Y + r) % PY][(X + c) % PX] += 1
print('portraits placed (overdetermined loops):', cnt)
print('overlaps:', sum(1 for row in occ for v in row if v > 1),
      'free:', sum(1 for row in occ for v in row if v == 0), 'of', PX * PY)
for y in range(PY):
    s = ''.join('V' if occ[y][x] else '.' for x in range(PX))
    runs = []
    i = 0
    while i < PX:
        j = i
        while j < PX and s[j] == s[i]:
            j += 1
        runs.append('%s%d' % (s[i], j - i))
        i = j
    print('y=%2d %s' % (y, ' '.join(runs)))
