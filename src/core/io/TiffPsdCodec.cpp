#include "core/io/TiffPsdCodec.h"

#include <QImage>

#include <cstring>

namespace {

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

// TIFF 的 PackBits 与 PSD 的 RLE 是同一套，都按行独立压缩，所以两格式共用。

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
            out.append(char(257 - run));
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

constexpr quint32 kPsdMaxEdge = 30000;

}   // namespace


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

    struct IfdEntry { quint16 tag; quint16 type; quint32 count; quint32 value; };
    // ⚠️ 数组按「带 alpha 的上限」开：ExtraSamples 是后补的第 11 项，尺寸写成 10 就是越界写栈
    IfdEntry entries[11] = {
        {256, 4, 1, quint32(w)},
        {257, 4, 1, quint32(h)},
        {258, 3, quint32(nch), 0},
        {259, 3, 1, 32773},
        {262, 3, 1, 2},
        {273, 4, 1, 0},
        {277, 3, 1, quint32(nch)},
        {278, 4, 1, quint32(h)},
        {279, 4, 1, quint32(strip.size())},
        {284, 3, 1, 1},
    };
    int n = 10;
    if (withAlpha)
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
    putLE32(out, 0);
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
    // 偏移一律在 64 位域里做边界检查：quint32 加法在文件头声明的大偏移下会回绕
    if (ifdAt < 8 || quint64(ifdAt) + 2 > quint64(size))
        return {};
    const uchar *ifd = base + ifdAt;
    const int n = getLE16(ifd);
    if (quint64(ifdAt) + 2 + quint64(n) * 12 + 4 > quint64(size))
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
        auto value = [&](quint32 idx) -> quint32 {
            const int wide = type == 4 ? 4 : 2;
            if (type != 3 && type != 4)
                return 0;
            if (count == 1 && idx == 0)
                return wide == 2 ? getLE16(vp) : getLE32(vp);
            const quint64 at = quint64(voff) + quint64(idx) * quint32(wide);
            if (at + quint32(wide) > quint64(size))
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
        return {};

    // PSD 图像数据按通道分平面，每通道每行各自 PackBits，前面给长度表：nch*h 个 u16 记每行压缩后字节。
    // ⚠️ 必须 16 位不是 32 位（32 位是 PSB 的做法，Photoshop/Pillow 会把表当半长行号读，图像就废了）。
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
    putBE16(out, 1);
    for (int i = 0; i < 6; ++i)
        out.append('\0');                // 保留字节，必须为 0
    putBE16(out, quint16(nch));
    putBE32(out, quint32(h));            // ⚠️ 高在宽前面，和 TIFF 相反
    putBE32(out, quint32(w));
    putBE16(out, 8);
    putBE16(out, 3);
    putBE32(out, 0);
    putBE32(out, 0);
    putBE32(out, 0);
    putBE16(out, 1);
    out += counts;
    out += payload;
    return out;
}
