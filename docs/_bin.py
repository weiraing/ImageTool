"""把截图区域二值化并放大，用来肉眼判读格线拓扑（照片内容会干扰判断）。
用法: python _bin.py <png> <x> <y> <w> <h> <out> [scale] [thr]
"""
import sys
from _png import readpng
import struct, zlib


def main():
    p = sys.argv[1]
    x, y, cw, ch = (int(v) for v in sys.argv[2:6])
    out = sys.argv[6]
    scale = int(sys.argv[7]) if len(sys.argv) > 7 else 3
    thr = float(sys.argv[8]) if len(sys.argv) > 8 else 60.0
    w, h, nch, rows = readpng(p)
    x0, y0 = max(0, x), max(0, y)
    cw = min(cw, w - x0); ch = min(ch, h - y0)
    o = bytearray()
    for yy in range(y0, y0 + ch):
        row = rows[yy]
        line = bytearray()
        for xx in range(x0, x0 + cw):
            oo = xx * nch
            lum = 0.299 * row[oo] + 0.587 * row[oo + 1] + 0.114 * row[oo + 2]
            px = b'\x00\x00\x00' if lum < thr else b'\xff\xff\xff'
            line += px * scale
        for _ in range(scale):
            o += b'\x00' + bytes(line)

    def chunk(t, data):
        return struct.pack('>I', len(data)) + t + data + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)

    ow, oh = cw * scale, ch * scale
    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', ow, oh, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(bytes(o), 6))
    png += chunk(b'IEND', b'')
    open(out, 'wb').write(png)
    print('bin %dx%d x%d thr=%.0f -> %s (%dx%d)' % (cw, ch, scale, thr, out, ow, oh))


main()
