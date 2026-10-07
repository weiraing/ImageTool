#include "core/io/TiffPsdCodec.h"

#include <QImage>

#include <cstring>

namespace {

// ---------------------------------------------------------------- 字节序
// TIFF 是小端（只写 "II"，也只认 "II"），PSD 是大端，所以两套都要。

void putLE16(QByteArray &b, quint16 v)
{
    b.append(char(quint8(v & 0xFF)));
    b.append(char(quint8(v >> 8)));
}

void putLE32(QByteArray &b, quint32 v)
{
    putLE16(b, quint16(v & 0xFFFF));
    putLE16(b, quint16(v >> 16));
}

void putBE16(QByteArray &b, quint16 v)
{
    b.append(char(quint8(v >> 8)));
    b.append(char(quint8(v & 0xFF)));
}

void putBE32(QByteArray &b, quint32 v)
{
    putBE16(b, quint16(v >> 16));
    putBE16(b, quint16(v & 0xFFFF));
}

quint16 getLE16(const uchar *p)
{
    return quint16(p[0]) | (quint16(p[1]) << 8);
}

quint32 getLE32(const uchar *p)
{
    return quint32(getLE16(p)) | (quint32(getLE16(p + 2)) << 16);
}

// ---------------------------------------------------------------- PackBits
//
// 一个头字节 + 载荷：头 >=0 表示「后面 头+1 个字节照抄」，头 <0 表示「后面 1 个字节
// 重复 1-头 次」，0x80 是行尾 no-op（编码器不会产出）。TIFF 的 PackBits 和 PSD 的 RLE
// 是同一套东西，都**按行**独立压缩，所以两个格式共用。

bool startsRun(const uchar *p, int i, int n)
{
    return i + 3 < n && p[i] == p[i + 1] && p[i + 1] == p[i + 2] && p[i + 2] == p[i + 3];
}

QByteArray packBits(const uchar *p, int len)
{
    QByteArray out;
    out.reserve(len + len / 64 + 16);
    int i = 0;
    while (i < len) {
        int run = 1;
        while (run < 128 && i + run < len && p[i + run] == p[i])
            ++run;
        if (run >= 4) {
            out.append(char(257 - run));       // = -(run-1) 的回绕写法
            out.append(char(p[i]));
            i += run;
            continue;
        }
        int lit = 1;
        while (lit < 128 && i + lit < len && !startsRun(p, i + lit, len))
            ++lit;
        out.append(char(lit - 1));
        out.append(reinterpret_cast<const char *>(p + i), lit);
        i += lit;
    }
    return out;
}

// 解一行：填满足 outLen 就停。→ 吃掉的输入字节数，出错返回 -1。
int unPackBits(const uchar *src, int srcLen, uchar *dst, int outLen)
{
    int si = 0, di = 0;
    while (di < outLen && si < srcLen) {
        const int hdr = static_cast<int>(static_cast<qint8>(src[si++]));
        if (hdr >= 0) {
            const int n = hdr + 1;
            if (si + n > srcLen || di + n > outLen)
                return -1;
            std::memcpy(dst + di, src + si, size_t(n));
            si += n;
            di += n;
        } else if (hdr != -128) {
            const int n = 1 - hdr;
            if (si >= srcLen || di + n > outLen)
                return -1;
            std::memset(dst + di, src[si++], size_t(n));
            di += n;
        }
    }
    return di == outLen ? si : -1;
}

constexpr quint32 kPsdMaxEdge = 30000;      // PSD v1 的边长上限，再大要写 PSB

}   // namespace

// ---------------------------------------------------------------- TIFF

QByteArray algo::encodeTiff(const QImage &in)
{
    if (in.isNull())
        return {};
    const bool withAlpha = in.hasAlphaChannel();
    // RGB888 / RGBA8888 的扫描线正好就是 TIFF 要的字节序（R,G,B[,A]），一行都不用重排
    const QImage img = in.convertToFormat(withAlpha ? QImage::Format_RGBA8888
                                                    : QImage::Format_RGB888);
    if (img.isNull())
        return {};
    const int w = img.width();
    const int h = img.height();
    const int nch = withAlpha ? 4 : 3;
    const int rowBytes = w * nch;

    QByteArray strip;
    strip.reserve(qint64(rowBytes) * h / 2);
    for (int y = 0; y < h; ++y)
        strip += packBits(reinterpret_cast<const uchar *>(img.constScanLine(y)), rowBytes);

    // IFD 项：tag / type（3=SHORT 4=LONG）/ count / 值。4 字节装得下就内联，
    // 装不下（BitsPerSample 那个数组）就放后面、这里存偏移。
    struct IfdEntry { quint16 tag; quint16 type; quint32 count; quint32 value; };
    // ⚠️ 数组按「带 alpha 的上限」开：ExtraSamples 那一项是后面补进去的第 11 项，
    // 尺寸写成 10 就是越界写栈，libtiff 会把栈上的垃圾当成标签读（实测报
    // 「custom tag 18912」，而且每次数字还不一样）。
    IfdEntry entries[11] = {
        {256, 4, 1, quint32(w)},                     // ImageWidth
        {257, 4, 1, quint32(h)},                     // ImageLength
        {258, 3, quint32(nch), 0},                   // BitsPerSample，偏移下面回填
        {259, 3, 1, 32773},                          // Compression = PackBits
        {262, 3, 1, 2},                              // Photometric = 2（带不带 alpha 都是它）
        {273, 4, 1, 0},                              // StripOffsets
        {277, 3, 1, quint32(nch)},                   // SamplesPerPixel
        {278, 4, 1, quint32(h)},                     // RowsPerStrip = 全高（就一条 strip）
        {279, 4, 1, quint32(strip.size())},          // StripByteCounts
        {284, 3, 1, 1},                              // PlanarConfiguration = chunky
    };
    int n = 10;
    if (withAlpha)
        // ExtraSamples = 2（unassociated alpha）。写 1 是「预乘过的 alpha」，
        // 读方会去反预乘 —— 我们那份是直 alpha，写 1 颜色当场错掉。
        entries[n++] = {338, 3, 1, 2};

    const quint32 ifdAt = 8;
    const quint32 bpsAt = ifdAt + 2 + quint32(12 * n) + 4;
    const quint32 stripAt = bpsAt + quint32(nch * 2);
    entries[2].value = bpsAt;
    entries[5].value = stripAt;

    QByteArray out;
    out.reserve(qint64(stripAt) + strip.size());
    out.append("II", 2);
    putLE16(out, 42);
    putLE32(out, ifdAt);
    putLE16(out, quint16(n));
    for (int i = 0; i < n; ++i) {
        putLE16(out, entries[i].tag);
        putLE16(out, entries[i].type);
        putLE32(out, entries[i].count);
        putLE32(out, entries[i].value);
    }
    putLE32(out, 0);                                 // 没有下一个 IFD
    for (int c = 0; c < nch; ++c)
        putLE16(out, 8);                             // 每通道 8 位
    out += strip;
    return out;
}

QImage algo::decodeTiff(const QByteArray &d)
{
    const int size = d.size();
    if (size < 16)
        return {};
    const uchar *base = reinterpret_cast<const uchar *>(d.constData());
    if (base[0] != 'I' || base[1] != 'I' || getLE16(base + 2) != 42)
        return {};
    const quint32 ifdAt = getLE32(base + 4);
    if (ifdAt < 8 || ifdAt + 2 > quint32(size))
        return {};
    const uchar *ifd = base + ifdAt;
    const int n = getLE16(ifd);
    if (ifdAt + 2 + quint32(n) * 12 + 4 > quint32(size))
        return {};

    struct Tags {
        quint32 w = 0, h = 0, stripAt = 0, stripLen = 0, rowsPerStrip = 0;
        quint16 compression = 0, photometric = 1, samples = 0, planar = 1;
        int stripCount = 0;
        bool bpsAll8 = false;
        int bpsCount = 0;
    } t;

    for (int i = 0; i < n; ++i) {
        const uchar *e = ifd + 2 + i * 12;
        const quint16 tag = getLE16(e);
        const quint16 type = getLE16(e + 2);
        const quint32 count = getLE32(e + 4);
        const uchar *vp = e + 8;
        const quint32 voff = getLE32(vp);
        // 单个 SHORT/LONG 内联在那 4 个字节里；数组的话 4 字节字段放的是偏移
        auto value = [&](quint32 idx) -> quint32 {
            const int wide = type == 4 ? 4 : 2;
            if (type != 3 && type != 4)
                return 0;
            if (count == 1 && idx == 0)
                return wide == 2 ? getLE16(vp) : getLE32(vp);
            const quint32 at = voff + idx * quint32(wide);
            if (at + quint32(wide) > quint32(size))
                return 0;
            return wide == 2 ? getLE16(base + at) : getLE32(base + at);
        };
        switch (tag) {
        case 256: t.w = value(0); break;
        case 257: t.h = value(0); break;
        case 258:
            t.bpsCount = int(count);
            t.bpsAll8 = count > 0;
            for (quint32 k = 0; k < count && k < 8; ++k)
                t.bpsAll8 = t.bpsAll8 && value(k) == 8;
            break;
        case 259: t.compression = quint16(value(0)); break;
        case 262: t.photometric = quint16(value(0)); break;
        case 273: t.stripAt = value(0); t.stripCount = int(count); break;
        case 277: t.samples = quint16(value(0)); break;
        case 278: t.rowsPerStrip = value(0); break;
        case 279: t.stripLen = value(0); break;
        case 284: t.planar = quint16(value(0)); break;
        default: break;
        }
    }

    // 只认 encodeTiff 写得出的那个子集，别的变体一律当读失败（见文件头）
    if (!t.w || !t.h || t.w > 65535 || t.h > 65535)
        return {};
    if (t.samples != 3 && t.samples != 4)
        return {};
    if (t.bpsCount != t.samples || !t.bpsAll8 || t.planar != 1 || t.stripCount != 1)
        return {};
    if (t.compression != 1 && t.compression != 32773)
        return {};
    if (t.photometric != 1 && t.photometric != 2)
        return {};
    if (t.rowsPerStrip < t.h || !t.stripLen)
        return {};
    if (quint64(t.stripAt) + t.stripLen > quint64(size))
        return {};
    const quint64 rowBytes = quint64(t.w) * t.samples;
    if (rowBytes * t.h > (quint64(1) << 31))
        return {};

    QImage img(int(t.w), int(t.h),
               t.samples == 4 ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
    if (img.isNull())
        return {};
    const uchar *sd = base + t.stripAt;
    int used = 0;
    for (quint32 y = 0; y < t.h; ++y) {
        uchar *line = reinterpret_cast<uchar *>(img.scanLine(int(y)));
        if (t.compression == 1) {
            if (used + int(rowBytes) > int(t.stripLen))
                return {};
            std::memcpy(line, sd + used, size_t(rowBytes));
            used += int(rowBytes);
        } else {
            const int took = unPackBits(sd + used, int(t.stripLen) - used, line, int(rowBytes));
            if (took < 0)
                return {};
            used += took;
        }
    }
    return img.convertToFormat(QImage::Format_ARGB32);
}

// ---------------------------------------------------------------- PSD

QByteArray algo::encodePsd(const QImage &in)
{
    if (in.isNull())
        return {};
    const bool withAlpha = in.hasAlphaChannel();
    const QImage img = in.convertToFormat(withAlpha ? QImage::Format_RGBA8888
                                                    : QImage::Format_RGB888);
    if (img.isNull())
        return {};
    const int w = img.width();
    const int h = img.height();
    const int nch = withAlpha ? 4 : 3;
    if (quint32(w) > kPsdMaxEdge || quint32(h) > kPsdMaxEdge)
        return {};                       // 超了得写 PSB（版本 2），这里不做

    // PSD 的图像数据按**通道分平面**：R 的全部行、G 的全部行、B（、A）。
    // 每通道每行各自 PackBits，数据前面先给一张长度表：nch*h 个 **u16**，
    // 逐个记「这一行压缩后多少字节」。⚠️ 是 16 位不是 32 位 —— 那是 PSB 的做法，
    // 写成 32 位别人（Photoshop / Pillow）会把整张表当半长的行号读，图像就废了。
    // 长度装不进 u16 也不可能发生：边长上限 30000，PackBits 最坏膨胀到 30235。
    QByteArray counts;
    QByteArray payload;
    counts.reserve(nch * h * 2);
    payload.reserve(qint64(w) * h * nch / 2);
    QByteArray row(w, '\0');
    for (int c = 0; c < nch; ++c) {
        for (int y = 0; y < h; ++y) {
            const uchar *p = reinterpret_cast<const uchar *>(img.constScanLine(y));
            uchar *d = reinterpret_cast<uchar *>(row.data());
            for (int x = 0; x < w; ++x)
                d[x] = p[x * nch + c];
            const QByteArray pk = packBits(d, w);
            putBE16(counts, quint16(pk.size()));
            payload += pk;
        }
    }

    QByteArray out;
    out.reserve(40 + counts.size() + payload.size());
    out.append("8BPS", 4);
    putBE16(out, 1);                     // 版本 1 = PSD（2 是 PSB）
    for (int i = 0; i < 6; ++i)
        out.append('\0');                // 保留字节，必须为 0
    putBE16(out, quint16(nch));
    putBE32(out, quint32(h));            // ⚠️ 高在宽前面，和 TIFF 相反
    putBE32(out, quint32(w));
    putBE16(out, 8);                     // 位深
    putBE16(out, 3);                     // 颜色模式 = RGB
    putBE32(out, 0);                     // Color Mode Data
    putBE32(out, 0);                     // Image Resources（DPI 标签该写在这儿，见文件头）
    putBE32(out, 0);                     // Layer & Mask Info：扁平一张，没有图层
    putBE16(out, 1);                     // 压缩 = 1（RLE，就是 PackBits 的换名叫法）
    out += counts;                       // 长度表没有自己的长度字段，条目数从头部算得出
    out += payload;
    return out;
}
