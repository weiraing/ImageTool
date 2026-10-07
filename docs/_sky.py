# -*- coding: utf-8 -*-
"""离线复刻 Mosaic.cpp 的 kind==3（花式）skyline 规划，用来快速试规则。
输出：块数 / 横竖比 / 交叠对数 / 一张示意 PNG。
用法: python _sky.py [mode A|B] [out.png] [W] [H] [tw] [th]
"""
import math
import random
import struct
import sys
import zlib


def plan_band(tw, th, W, H, shift=3):
    """C：按「行带」铺 —— 每带 3u 高，带内严格 L,L,L,P 循环（所以比例恒为 3:1），
    下一带整体右移 shift 个 u。放块时取该 x 区间已有高度的**最大值**当顶 -> 绝不交叠。"""
    u = tw / 4.0
    nc = int(math.ceil(W / u)) + 40
    sky = [0] * nc
    cells = []
    off = (0, 4, 8, 12)
    wu_of = (4, 4, 4, 3)
    vert_of = (False, False, False, True)
    r = 0
    s = 0
    y_nom = 0.0
    while y_nom < H:
        # 从「起点 <= 0 的那个循环」开始往右铺（左半块被画布裁掉，和参考软件一样）
        j = 4 * int(math.floor((0 - s) / 15.0))
        while True:
            wu = wu_of[j % 4]
            v = vert_of[j % 4]
            a = s + 15 * (j // 4) + off[j % 4]
            if a * u >= W:
                break
            if (a + wu) * u <= 0:
                j += 1
                continue
            c0 = max(0, a)
            c1 = min(nc, a + wu)
            top = max(sky[c] for c in range(c0, c1))
            hgt = tw if v else th
            x0 = max(0, int(round(a * u)))
            x1 = min(W, int(round((a + wu) * u)))
            y0 = top
            y1 = min(H, top + hgt)
            if x1 - x0 >= 2 and y1 - y0 >= 2:
                cells.append((x0, y0, x1 - x0, y1 - y0, v))
                for c in range(c0, c1):
                    sky[c] = y1
            j += 1
        r += 1
        s += shift
        y_nom += 3 * u
    return cells, {'forcedP': 0, 'narrow': 0, 'flat': {}}


def plan_deficit(tw, th, W, H, aspect=3.0, seed=20261004):
    """E：skyline + 赤字计数器（#横 - 3*#竖 保持在 [0,3]）。
    想要横版但最左最低列只有 3u 宽时，**去找同一最低高度上更宽的一段**，而不是硬塞竖版。"""
    u = tw / 4.0
    nc = max(1, int(math.ceil(W / u)) + 4)
    sky = [0] * nc
    cells = []
    score = 0
    guard = 400000
    while guard > 0:
        guard -= 1
        minY = min(sky)
        if minY >= H - 1:
            break
        want_land = score < 3
        c = -1
        if want_land:
            for i in range(nc):
                if sky[i] != minY:
                    continue
                f = 1
                while i + f < nc and sky[i + f] == minY:
                    f += 1
                if f >= 4:
                    c = i
                    break
        vertical = c < 0
        if vertical:
            c = sky.index(minY)
        flat = 1
        while c + flat < nc and sky[c + flat] == minY:
            flat += 1
        wu = 3 if vertical else 4
        if flat < wu:
            sky[c] = H
            continue
        x0 = int(round(c * u))
        x1 = min(W, int(round((c + wu) * u)))
        y0 = minY
        y1 = min(H, minY + (tw if vertical else th))
        if x1 - x0 < 2 or y1 - y0 < 2:
            sky[c] = H
            continue
        cells.append((x0, y0, x1 - x0, y1 - y0, vertical))
        score += -3 if vertical else 1
        for i in range(c, min(c + wu, nc)):
            sky[i] = y1
    return cells, {'forcedP': 0, 'narrow': 0, 'flat': {}}


def plan_block(tw, th, W, H, variant='checker'):
    """D：用 12u x 16u 的周期块铺满。块内 = 4 行横版（每行 3 块）+ 1 行竖版（4 块）
    -> 12 横 + 4 竖，比例恒 3:1，且**无缝无洞**。
    variant='checker' 时相邻块交替「竖版行在底部 / 在中间」，打散规律感。"""
    u = tw / 4.0
    cells = []
    bw, bh = 12, 16
    nx = int(math.ceil(W / (bw * u))) + 1
    ny = int(math.ceil(H / (bh * u))) + 1
    for j in range(ny):
        for i in range(nx):
            bx = i * bw * u
            by = j * bh * u
            # 竖版行位置（单位 u）：0 = 底部；9 = 中下部
            py = 12 if (variant != 'checker' or (i + j) % 2 == 0) else 9
            # 横版行：被竖版行切开的上下两段
            spans = [(0, py), (py + 4, 16)]
            for (a, b) in spans:
                for rr in range(a, b, 3):
                    for cc in range(3):
                        x0 = int(round(bx + cc * 4 * u))
                        x1 = int(round(bx + (cc + 1) * 4 * u))
                        y0 = int(round(by + rr * u))
                        y1 = int(round(by + min(rr + 3, b) * u))
                        if x1 > 0 and x0 < W and y1 > 0 and y0 < H:
                            cells.append((max(0, x0), max(0, y0),
                                          min(W, x1) - max(0, x0),
                                          min(H, y1) - max(0, y0), False))
            for cc in range(4):
                x0 = int(round(bx + cc * 3 * u))
                x1 = int(round(bx + (cc + 1) * 3 * u))
                y0 = int(round(by + py * u))
                y1 = int(round(by + (py + 4) * u))
                if x1 > 0 and x0 < W and y1 > 0 and y0 < H:
                    cells.append((max(0, x0), max(0, y0),
                                  min(W, x1) - max(0, x0),
                                  min(H, y1) - max(0, y0), True))
    cells = [c for c in cells if c[2] >= 2 and c[3] >= 2]
    return cells, {'forcedP': 0, 'narrow': 0, 'flat': {}}


def plan(tw, th, W, H, mode, aspect=3.0, seed=20261004):
    u = tw / 4.0
    nc = max(1, int(math.ceil(W / u)) + 4)
    sky = [0] * nc
    cells = []
    rng = random.Random(seed)
    step = 1.0 / (1.0 + max(0.02, aspect))
    acc = 0.0
    score = 0
    stat = {'forcedP': 0, 'narrow': 0, 'flat': {}}
    guard = 400000
    while guard > 0:
        guard -= 1
        minY = min(sky)
        if minY >= H - 1:
            break
        c = sky.index(minY)
        flat = 1
        while c + flat < nc and sky[c + flat] == minY:
            flat += 1

        if mode == 'A':                      # 现在的 C++：随机累加器
            acc += step * (0.5 + rng.random())
            vertical = acc >= 1.0
            if vertical:
                acc -= 1.0
            if not vertical and flat < 4:
                vertical = True
                acc -= 1.0
        else:                                # B：赤字计数器（#横 - 3*#竖 保持在 [0,3]）
            want_land = score < 3
            can_land = flat >= 4
            vertical = not (want_land and can_land)
            if want_land and not can_land:
                stat['forcedP'] += 1

        stat['flat'][flat] = stat['flat'].get(flat, 0) + 1

        wu = 3 if vertical else 4
        if flat < wu:                        # 台面比最窄的块还窄 -> 封顶
            stat['narrow'] += 1
            sky[c] = H
            continue
        x0 = int(round(c * u))
        x1 = min(W, int(round((c + wu) * u)))
        y0 = minY
        y1 = min(H, minY + (tw if vertical else th))
        if x1 - x0 < 2 or y1 - y0 < 2:
            sky[c] = H
            continue
        cells.append((x0, y0, x1 - x0, y1 - y0, vertical))
        if mode != 'A':
            score += -3 if vertical else 1
        for i in range(c, min(c + wu, nc)):
            sky[i] = y1
    return cells, stat


def report(cells):
    land = sum(1 for c in cells if not c[4])
    port = len(cells) - land
    ov = 0
    for i in range(len(cells)):
        ax, ay, aw, ah, _ = cells[i]
        for j in range(i + 1, len(cells)):
            bx, by, bw, bh, _ = cells[j]
            if ax < bx + bw and bx < ax + aw and ay < by + bh and by < ay + ah:
                ov += 1
    print("cells=%d  横=%d 竖=%d  横/竖=%.3f  overlap=%d"
          % (len(cells), land, port, land / float(port) if port else 0, ov))
    return land, port, ov


def render(cells, W, H, out, scale):
    ow, oh = int(W * scale), int(H * scale)
    buf = bytearray()
    for y in range(oh):
        buf.append(0)
        for x in range(ow):
            buf += b'\xEF\xEF\xEF'
    for (x, y, w, h, v) in cells:
        px0, py0 = int(x * scale), int(y * scale)
        px1, py1 = int((x + w) * scale), int((y + h) * scale)
        col = b'\x8F\xB4\xE8' if v else b'\xE8\xD4\xA0'
        for yy in range(py0, min(py1, oh)):
            row = buf[yy * (ow * 3 + 1) + 1:]
            for xx in range(px0, min(px1, ow)):
                buf[yy * (ow * 3 + 1) + 1 + xx * 3] = col[0]
                buf[yy * (ow * 3 + 1) + 2 + xx * 3] = col[1]
                buf[yy * (ow * 3 + 1) + 3 + xx * 3] = col[2]
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', ow, oh, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(bytes(buf), 6))
    png += chunk(b'IEND', b'')
    open(out, 'wb').write(png)
    print("render -> %s  %dx%d" % (out, ow, oh))


if __name__ == '__main__':
    mode = sys.argv[1] if len(sys.argv) > 1 else 'B'
    out = sys.argv[2] if len(sys.argv) > 2 else '_sky.png'
    W = int(sys.argv[3]) if len(sys.argv) > 3 else 4960
    H = int(sys.argv[4]) if len(sys.argv) > 4 else 2790
    tw = int(sys.argv[5]) if len(sys.argv) > 5 else 95
    th = int(sys.argv[6]) if len(sys.argv) > 6 else 71
    print("mode=%s  canvas %dx%d  tile %dx%d" % (mode, W, H, tw, th))
    if mode == 'C':
        cs, stat = plan_band(tw, th, W, H)
    elif mode == 'D':
        cs, stat = plan_block(tw, th, W, H)
    else:
        cs, stat = plan(tw, th, W, H, mode)
    report(cs)
    print("forcedP=%d  narrow=%d  flat hist(top8)=%s"
          % (stat['forcedP'], stat['narrow'],
             sorted(stat['flat'].items(), key=lambda kv: -kv[1])[:8]))
    render(cs, W, H, out, 0.1753)
