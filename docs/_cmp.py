"""把两张等宽 PNG 纵向拼接，中间加一条分隔线。临时工具。
用法: python _cmp.py <上.png> <下.png> <out.png> [gap]
"""
import sys, zlib, struct
from _png import readpng


def main():
    a, b, out = sys.argv[1], sys.argv[2], sys.argv[3]
    gap = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    wa, ha, na, ra = readpng(a)
    wb, hb, nb, rb = readpng(b)
    w = max(wa, wb)
    oh = ha + gap + hb

    def row_pixels(row, w, nch):
        line = bytearray()
        for x in range(w):
            o = x * nch
            if o + 3 <= len(row):
                line += row[o:o + 3]
            else:
                line += b'\xff\xff\xff'
        return line

    o = bytearray()
    for y in range(ha):
        o += b'\x00' + bytes(row_pixels(ra[y], w, na))
    sep = bytes(b'\x2F\x6F\xEB' * w)
    for _ in range(gap):
        o += b'\x00' + sep
    for y in range(hb):
        o += b'\x00' + bytes(row_pixels(rb[y], w, nb))

    def chunk(t, data):
        return struct.pack('>I', len(data)) + t + data + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)

    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', w, oh, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(bytes(o), 6))
    png += chunk(b'IEND', b'')
    open(out, 'wb').write(png)
    print('stacked %dx%d + %d + %dx%d -> %s (%dx%d)' % (wa, ha, gap, wb, hb, out, w, oh))


main()
