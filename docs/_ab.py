"""等宽 A/B 对照：把两张截图里各自裁出的预览区，缩放到同一宽度后上下拼接。
临时工具（对齐参考软件用）。
用法:
  python _ab.py <ref.png> <rx> <ry> <rw> <rh> <our.png> <ox> <oy> <ow> <oh> <out.png> [W] [gap]
     W   目标宽度（默认 858）
     gap 分隔条高度（默认 6）
上=参考软件，下=本项目。
"""
import sys
from _png import readpng
import struct, zlib


def crop_scaled(path, x, y, cw, ch, W):
    w, h, nch, rows = readpng(path)
    x0, y0 = max(0, x), max(0, y)
    cw = min(cw, w - x0)
    ch = min(ch, h - y0)
    H = max(1, int(round(ch * W / cw)))
    out = []
    for yy in range(H):
        sy = y0 + min(ch - 1, yy * ch // H)
        row = rows[sy]
        line = bytearray()
        for xx in range(W):
            sx = x0 + min(cw - 1, xx * cw // W)
            line += row[sx * nch:sx * nch + 3]
        out.append(bytes(line))
    return W, H, out


def chunk(t, data):
    return struct.pack('>I', len(data)) + t + data + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)


def main():
    a = sys.argv[1:6]
    b = sys.argv[6:11]
    out = sys.argv[11]
    W = int(sys.argv[12]) if len(sys.argv) > 12 else 858
    gap = int(sys.argv[13]) if len(sys.argv) > 13 else 6

    wa, ha, ra = crop_scaled(a[0], int(a[1]), int(a[2]), int(a[3]), int(a[4]), W)
    wb, hb, rb = crop_scaled(b[0], int(b[1]), int(b[2]), int(b[3]), int(b[4]), W)
    assert wa == wb == W
    oh = ha + gap + hb

    o = bytearray()
    for r in ra:
        o += b'\x00' + r
    sep = bytes(b'\x2F\x6F\xEB' * W)   # Theme::kAccent
    for _ in range(gap):
        o += b'\x00' + sep
    for r in rb:
        o += b'\x00' + r

    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', W, oh, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(bytes(o), 6))
    png += chunk(b'IEND', b'')
    open(out, 'wb').write(png)
    print('ref %dx%d  our %dx%d  -> %s (%dx%d)' % (W, ha, W, hb, out, W, oh))


main()
