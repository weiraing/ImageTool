"""极简 PNG 读取/扫描工具（无第三方依赖）。
用法:
  python _png.py scan  <png> <axis x|y> <at> <from> <to>      # 只输出颜色变化点
  python _png.py size  <png>
  python _png.py crop  <png> <x> <y> <w> <h> <out> [scale]    # 仅支持 8bit RGBA/RGB
  python _png.py find  <png> <x0> <y0> <x1> <y1> <#RRGGBB> [tol]
        # 在矩形里找某个颜色的包围盒（找强调色控件最省事）——
        # 连拍一批帧时逐帧 find 强调色，就能看出「哪个瞬间控件是显示的、有多宽」。
        # 坐标上限同样取宽-1 / 高-1（用宽/高会 IndexError）。
"""
import sys, zlib, struct


def readpng(p):
    d = open(p, 'rb').read()
    pos = 8
    idat = b''
    w = h = bd = ct = 0
    while pos < len(d):
        ln = struct.unpack('>I', d[pos:pos + 4])[0]
        typ = d[pos + 4:pos + 8]
        data = d[pos + 8:pos + 8 + ln]
        if typ == b'IHDR':
            w, h, bd, ct = struct.unpack('>IIBB', data[:10])
        elif typ == b'IDAT':
            idat += data
        pos += 12 + ln
    assert bd == 8, bd
    nch = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    raw = zlib.decompress(idat)
    stride = w * nch
    rows = []
    prev = bytearray(stride)
    i = 0
    for y in range(h):
        f = raw[i]; i += 1
        line = bytearray(raw[i:i + stride]); i += stride
        if f == 1:
            for x in range(nch, stride):
                line[x] = (line[x] + line[x - nch]) & 255
        elif f == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride):
                a = line[x - nch] if x >= nch else 0
                line[x] = (line[x] + ((a + prev[x]) >> 1)) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - nch] if x >= nch else 0
                b = prev[x]
                c = prev[x - nch] if x >= nch else 0
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        rows.append(bytes(line))
        prev = line
    return w, h, nch, rows


def hexof(row, x, nch):
    o = x * nch
    return '#%02X%02X%02X' % (row[o], row[o + 1], row[o + 2])


def scan(path, axis, at, frm, to):
    w, h, nch, rows = readpng(path)
    print('size %dx%d nch=%d' % (w, h, nch))
    prev = None
    for i in range(frm, to + 1):
        c = hexof(rows[i], at, nch) if axis == 'y' else hexof(rows[at], i, nch)
        if c != prev:
            print('%s=%d %s' % (axis, i, c))
            prev = c


def crop(path, x, y, cw, ch, out, scale=1):
    w, h, nch, rows = readpng(path)
    x0, y0 = max(0, x), max(0, y)
    cw = min(cw, w - x0); ch = min(ch, h - y0)
    o = bytearray()
    for yy in range(y0, y0 + ch):
        row = rows[yy]
        line = bytearray()
        for xx in range(x0, x0 + cw):
            px = row[xx * nch:xx * nch + 3]
            line += px * scale
        for _ in range(scale):
            o += b'\x00' + bytes(line)
    ow, oh = cw * scale, ch * scale
    def chunk(t, data):
        return struct.pack('>I', len(data)) + t + data + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)
    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', ow, oh, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(bytes(o), 6))
    png += chunk(b'IEND', b'')
    open(out, 'wb').write(png)
    print('cropped %dx%d x%d -> %s (%dx%d)' % (cw, ch, scale, out, ow, oh))


def find(path, x0, y0, x1, y1, hexcol, tol=16):
    """在 (x0,y0)-(x1,y1) 矩形内找 hexcol 的包围盒（坐标含左/上，不含右/下）。"""
    w, h, nch, rows = readpng(path)
    tr, tg, tb = int(hexcol[1:3], 16), int(hexcol[3:5], 16), int(hexcol[5:7], 16)
    minx = miny = 10 ** 9
    maxx = maxy = -1
    n = 0
    for y in range(max(0, y0), min(h, y1)):
        row = rows[y]
        for x in range(max(0, x0), min(w, x1)):
            o = x * nch
            if abs(row[o] - tr) <= tol and abs(row[o + 1] - tg) <= tol and abs(row[o + 2] - tb) <= tol:
                n += 1
                if x < minx: minx = x
                if x > maxx: maxx = x
                if y < miny: miny = y
                if y > maxy: maxy = y
    if n == 0:
        print('none')
    else:
        print('n=%d box=(x %d..%d, y %d..%d) w=%d h=%d' % (n, minx, maxx, miny, maxy, maxx - minx + 1, maxy - miny + 1))


USAGE = """_png.py -- PNG 工具（纯标准库，直接打 stdout）

  size  <src>
  scan  <src> <x|y> <固定坐标> <from> <to>
  crop  <src> <x> <y> <宽> <高> <out> [scale]
  find  <src> <x0> <y0> <x1> <y1> <#RRGGBB> [tol]

⚠️ crop 的第 4/5 个参数是**宽 / 高**，不是右下角坐标；find 才是 x0 y0 x1 y1 矩形。
   两者语义不同，照 find 的写法去裁 crop 会整体多裁一大块（踩过）。
⚠️ 裁之前先确认坐标系：UIA 的 BoundingRectangle 是**屏幕坐标**，
   而截图是**窗口坐标**，两者差一个窗口原点（用同一次运行的窗口矩形原点换算）。
"""

if __name__ == '__main__':
    if len(sys.argv) < 2 or sys.argv[1] in ('-h', '--help', 'help'):
        print(USAGE)
        sys.exit(0)
    cmd = sys.argv[1]
    if cmd == 'size':
        w, h, nch, _ = readpng(sys.argv[2])
        print(w, h, nch)
    elif cmd == 'scan':
        scan(sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5]), int(sys.argv[6]))
    elif cmd == 'crop':
        sc = int(sys.argv[8]) if len(sys.argv) > 8 else 1
        crop(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5]), int(sys.argv[6]),
             sys.argv[7], sc)
    elif cmd == 'find':
        tol = int(sys.argv[9]) if len(sys.argv) > 9 else 16
        find(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5]), int(sys.argv[6]),
             sys.argv[7], tol)
    else:
        print(USAGE)
        sys.exit(1)
