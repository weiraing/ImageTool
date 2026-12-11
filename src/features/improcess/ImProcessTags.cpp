#include "features/improcess/ImProcess.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QList>

#include <algorithm>
#include <cmath>

namespace algo {

namespace {

QByteArray jpegExifTiff(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = f.read(1 << 20);
    int pos = 0;
    while (pos + 4 <= head.size()) {
        if (uchar(head.at(pos)) != 0xFF) {
            ++pos;
            continue;
        }
        const uchar marker = uchar(head.at(pos + 1));
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            pos += 2;
            continue;
        }
        const int len = (uchar(head.at(pos + 2)) << 8) | uchar(head.at(pos + 3));
        if (len < 2 || pos + 2 + len > head.size())
            break;
        if (marker == 0xE1 && head.mid(pos + 4, 6) == QByteArray("Exif\0\0", 6))
            return head.mid(pos + 10, len - 8);
        pos += 2 + len;
    }
    return {};
}

quint16 tiffU16(const QByteArray &b, int off, bool little)
{
    if (off < 0 || off + 2 > b.size())
        return 0;
    const quint16 lo = uchar(b.at(off));
    const quint16 hi = uchar(b.at(off + 1));
    return little ? quint16(lo | (hi << 8)) : quint16((lo << 8) | hi);
}

quint32 tiffU32(const QByteArray &b, int off, bool little)
{
    if (off < 0 || off + 4 > b.size())
        return 0;
    const quint32 b0 = uchar(b.at(off));
    const quint32 b1 = uchar(b.at(off + 1));
    const quint32 b2 = uchar(b.at(off + 2));
    const quint32 b3 = uchar(b.at(off + 3));
    return little ? (b0 | (b1 << 8) | (b2 << 16) | (b3 << 24))
                  : ((b0 << 24) | (b1 << 16) | (b2 << 8) | b3);
}

// EXIF 条目定位：先走 IFD0，exifIfd 档再跟进 0x8769 指向的子 IFD。
struct ExifEntry {
    quint16 type = 0;
    quint32 count = 0;
    int offset = 0;
    bool ok = false;
};

ExifEntry exifEntry(const QByteArray &tiff, quint16 wanted, bool exifIfd)
{
    ExifEntry out;
    if (tiff.size() < 8 || (!tiff.startsWith("II") && !tiff.startsWith("MM")))
        return out;
    const bool little = tiff.startsWith("II");
    quint32 ifd = tiffU32(tiff, 4, little);
    if (exifIfd) {
        if (ifd + 2 > tiff.size())
            return out;
        quint32 sub = 0;
        const int n0 = tiffU16(tiff, int(ifd), little);
        for (int i = 0; i < n0; ++i) {
            const int e = int(ifd) + 2 + i * 12;
            if (tiffU16(tiff, e, little) == 0x8769) {
                sub = tiffU32(tiff, e + 8, little);
                break;
            }
        }
        if (!sub)
            return out;
        ifd = sub;
    }
    if (ifd + 2 > tiff.size())
        return out;
    const int n = tiffU16(tiff, int(ifd), little);
    for (int i = 0; i < n; ++i) {
        const int e = int(ifd) + 2 + i * 12;
        if (tiffU16(tiff, e, little) != wanted)
            continue;
        out.type = tiffU16(tiff, e + 2, little);
        out.count = tiffU32(tiff, e + 4, little);
        if (!out.count)
            return ExifEntry();
        static const int kUnit[13] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8};
        const int unit = out.type < 13 ? kUnit[out.type] : 1;
        const quint32 bytes = out.count * quint32(unit);
        if (bytes == 0 || bytes > 65535)
            return ExifEntry();
        out.offset = bytes <= 4 ? e + 8 : int(tiffU32(tiff, e + 8, little));
        if (out.offset < 0 || out.offset + int(bytes) > tiff.size())
            return ExifEntry();
        out.ok = true;
        return out;
    }
    return out;
}

QString exifAscii(const QByteArray &tiff, quint16 wanted, bool exifIfd)
{
    const ExifEntry e = exifEntry(tiff, wanted, exifIfd);
    if (!e.ok || e.type != 2)
        return QString();
    QByteArray raw = tiff.mid(e.offset, int(e.count));
    const int nul = raw.indexOf('\0');
    if (nul >= 0)
        raw.truncate(nul);
    return QString::fromUtf8(raw).trimmed();
}

qint64 exifScalar(const QByteArray &tiff, const ExifEntry &e, bool little)
{
    switch (e.type) {
    case 1: case 7: return uchar(tiff.at(e.offset));
    case 3: return tiffU16(tiff, e.offset, little);
    case 4: return qint64(tiffU32(tiff, e.offset, little));
    case 9: return qint64(qint32(tiffU32(tiff, e.offset, little)));
    default: return 0;
    }
}

// 有理数（5=无符号 / 10=有符号）：num/den 都按 TIFF 偏移取，den=0 视为无效。
QPair<qint64, qint64> exifRatio(const QByteArray &tiff, const ExifEntry &e, bool little)
{
    const quint32 rawNum = tiffU32(tiff, e.offset, little);
    const quint32 rawDen = tiffU32(tiff, e.offset + 4, little);
    const qint64 num = e.type == 10 ? qint64(qint32(rawNum)) : qint64(rawNum);
    const qint64 den = e.type == 10 ? qint64(qint32(rawDen)) : qint64(rawDen);
    return {num, den};
}

// 一位小数就够：50/1 → "50"，28/10 → "2.8"；分母为 0 返回空串。
QString ratioText(qint64 num, qint64 den)
{
    if (den == 0)
        return QString();
    if (num % den == 0)
        return QString::number(num / den);
    const double v = double(num) / double(den);
    return QString::number(v, 'f', qAbs(v) < 10 ? 1 : 0);
}

// 曝光时间：<1 秒写成分数 1/N（原版同样口径），>=1 秒写秒数。
QString exposureText(qint64 num, qint64 den)
{
    if (den == 0 || num == 0)
        return QString();
    if (num < den)
        return QStringLiteral("1/%1").arg(qRound(double(den) / double(num)));
    return ratioText(num, den);
}

QString exifNumber(const QByteArray &tiff, quint16 tag, bool exifIfd)
{
    const ExifEntry e = exifEntry(tiff, tag, exifIfd);
    if (!e.ok)
        return QString();
    const bool little = tiff.startsWith("II");
    if (e.type == 5 || e.type == 10) {
        const auto r = exifRatio(tiff, e, little);
        return ratioText(r.first, r.second);
    }
    return QString::number(exifScalar(tiff, e, little));
}

QString exifExposure(const QByteArray &tiff, quint16 tag, bool exifIfd)
{
    const ExifEntry e = exifEntry(tiff, tag, exifIfd);
    if (!e.ok)
        return QString();
    if (e.type != 5 && e.type != 10)
        return QString::number(exifScalar(tiff, e, tiff.startsWith("II")));
    const auto r = exifRatio(tiff, e, tiff.startsWith("II"));
    return exposureText(r.first, r.second);
}

// 快门速度是 APEX 值：秒 = 2^-apex，写回 1/N 形态。
QString exifApexShutter(const QByteArray &tiff, quint16 tag, bool exifIfd)
{
    const ExifEntry e = exifEntry(tiff, tag, exifIfd);
    if (!e.ok || (e.type != 5 && e.type != 10))
        return QString();
    const auto r = exifRatio(tiff, e, tiff.startsWith("II"));
    if (r.second == 0)
        return QString();
    const double apex = double(r.first) / double(r.second);
    const double seconds = std::pow(2.0, -apex);
    if (seconds <= 0.0)
        return QString();
    if (seconds < 1.0)
        return QStringLiteral("1/%1").arg(qRound(1.0 / seconds));
    return QString::number(seconds, 'f', 1);
}

QString exifTag(const QString &path, const QString &name)
{
    const QByteArray tiff = jpegExifTiff(path);
    if (tiff.isEmpty())
        return QString();
    // 文本类
    if (name == QStringLiteral("Artist"))
        return exifAscii(tiff, 0x013B, false);
    if (name == QStringLiteral("Copyright"))
        return exifAscii(tiff, 0x8298, false);
    if (name == QStringLiteral("DateModified"))
        return exifAscii(tiff, 0x0132, false);
    if (name == QStringLiteral("DateOriginal"))
        return exifAscii(tiff, 0x9003, true);
    if (name == QStringLiteral("DateDigitized"))
        return exifAscii(tiff, 0x9004, true);
    if (name == QStringLiteral("Date")) {   // 旧名：原始优先、退修改时间
        const QString original = exifAscii(tiff, 0x9003, true);
        return original.isEmpty() ? exifAscii(tiff, 0x0132, false) : original;
    }
    if (name == QStringLiteral("Description"))
        return exifAscii(tiff, 0x010E, false);
    if (name == QStringLiteral("Software"))
        return exifAscii(tiff, 0x0131, false);
    if (name == QStringLiteral("Make"))
        return exifAscii(tiff, 0x010F, false);
    if (name == QStringLiteral("Model"))
        return exifAscii(tiff, 0x0110, false);
    if (name == QStringLiteral("Camera")) {
        const QString model = exifAscii(tiff, 0x0110, false);
        return model.isEmpty() ? exifAscii(tiff, 0x010F, false) : model;
    }
    if (name == QStringLiteral("Owner"))
        return exifAscii(tiff, 0xA430, true);
    if (name == QStringLiteral("Lens"))
        return exifAscii(tiff, 0xA434, true);
    // 数值类
    if (name == QStringLiteral("Rating"))
        return exifNumber(tiff, 0x4746, false);
    if (name == QStringLiteral("Aperture"))       // 光圈值：APEX
        return exifNumber(tiff, 0x9202, true);
    if (name == QStringLiteral("FNumber"))        // 孔径：f/N
        return exifNumber(tiff, 0x829D, true);
    if (name == QStringLiteral("FocalLength"))    // 焦距：mm
        return exifNumber(tiff, 0x920A, true);
    if (name == QStringLiteral("ExposureTime"))   // 曝光时间
        return exifExposure(tiff, 0x829A, true);
    if (name == QStringLiteral("ShutterSpeed"))   // 快门速度：APEX 转秒
        return exifApexShutter(tiff, 0x9201, true);
    if (name == QStringLiteral("ShutterSeconds")) // 快门速度(秒)：同曝光时间
        return exifExposure(tiff, 0x829A, true);
    if (name == QStringLiteral("ISO"))
        return exifNumber(tiff, 0x8827, true);
    if (name == QStringLiteral("ExposureMode")) {
        const QString v = exifNumber(tiff, 0xA402, true);
        if (v == QStringLiteral("0")) return QStringLiteral("自动曝光");
        if (v == QStringLiteral("1")) return QStringLiteral("手动曝光");
        if (v == QStringLiteral("2")) return QStringLiteral("自动包围");
        return v;
    }
    if (name == QStringLiteral("ExposureProgram")) {
        const QString v = exifNumber(tiff, 0x8822, true);
        static const QHash<QString, QString> kProg{
            {QStringLiteral("0"), QStringLiteral("未定义")},
            {QStringLiteral("1"), QStringLiteral("手动")},
            {QStringLiteral("2"), QStringLiteral("标准")},
            {QStringLiteral("3"), QStringLiteral("光圈优先")},
            {QStringLiteral("4"), QStringLiteral("快门优先")},
            {QStringLiteral("5"), QStringLiteral("创意")},
            {QStringLiteral("6"), QStringLiteral("运动")},
            {QStringLiteral("7"), QStringLiteral("人像")},
            {QStringLiteral("8"), QStringLiteral("风景")}};
        return kProg.value(v, v);
    }
    return QString();
}

QByteArray jpegIptcData(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = f.read(1 << 20);
    int pos = 0;
    while (pos + 4 <= head.size()) {
        if (uchar(head.at(pos)) != 0xFF) {
            ++pos;
            continue;
        }
        const uchar marker = uchar(head.at(pos + 1));
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            pos += 2;
            continue;
        }
        const int len = (uchar(head.at(pos + 2)) << 8) | uchar(head.at(pos + 3));
        if (len < 2 || pos + 2 + len > head.size())
            break;
        if (marker == 0xED) {
            const QByteArray seg = head.mid(pos + 4, len - 2);
            const int at = seg.indexOf(QByteArray::fromHex("1c02"));
            if (at >= 0)
                return seg.mid(at);
        }
        pos += 2 + len;
    }
    return {};
}

QString iptcTag(const QString &path, const QString &name)
{
    static const QHash<QString, uchar> kSets{
        {QStringLiteral("Subject"), 0x0C},        {QStringLiteral("Headline"), 0x69},
        {QStringLiteral("Caption"), 0x78},       {QStringLiteral("Keywords"), 0x19},
        {QStringLiteral("Byline"), 0x50},        {QStringLiteral("BylineTitle"), 0x55},
        {QStringLiteral("Copyright"), 0x74},     {QStringLiteral("Credit"), 0x6E},
        {QStringLiteral("Contact"), 0x76},       {QStringLiteral("ObjectName"), 0x05},
        {QStringLiteral("DateCreated"), 0x37},   {QStringLiteral("DigitalCreated"), 0x3E},
        {QStringLiteral("City"), 0x5A},          {QStringLiteral("SubLocation"), 0x5C},
        {QStringLiteral("Province"), 0x5F},      {QStringLiteral("CountryCode"), 0x64},
        {QStringLiteral("CountryName"), 0x65},   {QStringLiteral("TransmissionRef"), 0x67},
        {QStringLiteral("Instructions"), 0x28},  {QStringLiteral("Source"), 0x73},
        {QStringLiteral("EditStatus"), 0x07},    {QStringLiteral("CaptionWriter"), 0x7A},
        {QStringLiteral("ImageType"), 0x82}};
    if (!kSets.contains(name))
        return QString();
    const QByteArray data = jpegIptcData(path);
    for (int p = 0; p + 4 < data.size();) {
        if (uchar(data.at(p)) != 0x1C)
            break;
        const uchar record = uchar(data.at(p + 1));
        const uchar set = uchar(data.at(p + 2));
        const uchar lenHead = uchar(data.at(p + 3));
        const bool wide = (lenHead & 0x80) != 0;
        if (p + (wide ? 5 : 4) > data.size())
            break;
        const int len = wide ? ((lenHead & 0x7F) << 8) | uchar(data.at(p + 4))
                             : lenHead;
        const int from = p + (wide ? 5 : 4);
        if (from + len > data.size())
            break;
        if (record == 0x02 && set == kSets.value(name))
            return QString::fromUtf8(data.mid(from, len)).trimmed();
        p = from + len;
    }
    return QString();
}

QList<QDateTime> imageDates(const QFileInfo &src)
{
    QList<QDateTime> out;
    const QDateTime born = src.birthTime();
    if (born.isValid())
        out << born;
    const QDateTime modified = src.lastModified();
    if (modified.isValid())
        out << modified;
    const QString exif = exifTag(src.absoluteFilePath(), QStringLiteral("Date"));
    const QDateTime shot = QDateTime::fromString(exif.left(19),
                                                 QStringLiteral("yyyy:MM:dd hh:mm:ss"));
    if (shot.isValid())
        out << shot;
    return out;
}

// 解析 %F-Date[格式] / %X-Date[格式]：返回方括号里的格式并推进 i；无方括号返回空串。
QString dateTagFormat(const QString &mask, int &i, int tagEnd)
{
    if (tagEnd >= mask.size() || mask.at(tagEnd) != QLatin1Char('['))
        return QString();
    const int close = mask.indexOf(QLatin1Char(']'), tagEnd + 1);
    if (close < 0)
        return QString();
    const QString fmt = dateFormatToQt(mask.mid(tagEnd + 1, close - tagEnd - 1));
    i = close + 1;
    return fmt;
}

QString fileNameSafe(QString value)
{
    for (int i = 0; i < value.size(); ++i) {
        const QChar c = value.at(i);
        if (c == QLatin1Char('/') || c == QLatin1Char('\\') || c == QLatin1Char(':')
            || c == QLatin1Char('*') || c == QLatin1Char('?') || c == QLatin1Char('"')
            || c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char('|')
            || c.unicode() < 0x20)
            value[i] = QLatin1Char('_');
    }
    return value.trimmed();
}

} // namespace

// 原版日期格式（Delphi FormatDateTime）转 Qt：nn=分、mm 在日期段=月。
QString dateFormatToQt(const QString &fmt)
{
    if (fmt.contains(QStringLiteral("am/pm"), Qt::CaseInsensitive)) {
        QString amp = fmt;
        return amp.replace(QStringLiteral("am/pm"), QStringLiteral("ap"),
                           Qt::CaseInsensitive);
    }
    QString out;
    out.reserve(fmt.size() + 4);
    bool afterTime = false;
    for (int i = 0; i < fmt.size(); ++i) {
        const QChar c = fmt.at(i);
        if (c == QLatin1Char('h') || c == QLatin1Char('H'))
            afterTime = true;
        if (c == QLatin1Char('n')) {
            out += QLatin1Char('m');
            continue;
        }
        if (c == QLatin1Char('m') && afterTime) {
            out += QLatin1Char('m');
            continue;
        }
        if (c == QLatin1Char('M')) {
            out += QLatin1Char('M');
            continue;
        }
        if (c == QLatin1Char('m')) {
            out += QLatin1Char('M');
            continue;
        }
        out += c;
    }
    return out;
}

QString maskDefaultFor(ImAction action)
{
    switch (action) {
    case ImAction::Rename:
        return QCoreApplication::translate("ImProcess", "%F (复制)");
    case ImAction::Copy:
        return QCoreApplication::translate("ImProcess", "%F (复制)");
    default:
        return QStringLiteral("%F");
    }
}

QString expandMask(const QString &mask, const QFileInfo &src, const QSize &dims, int seq,
                   int total, const QString &outFileName, bool forFileName)
{
    const auto clean = [forFileName](QString v) {
        return forFileName ? fileNameSafe(v) : v.trimmed();
    };
    QString out;
    out.reserve(mask.size() + 32);
    const QDateTime now = QDateTime::currentDateTime();
    const QString base = src.completeBaseName();
    // %OUTF/%OUTFILE 优先用真实输出名（水印在渲染时算一次），拿不到就退回源名。
    const QString outFile = outFileName.isEmpty() ? src.fileName() : outFileName;
    const QString outBase = QFileInfo(outFile).completeBaseName();
    // 多字符标签要先比长的：%F-Date 不能被 %F 吃掉，%FUP/%FLO 同理。
    const auto at = [&mask](int i, const char *lit) {
        const int n = int(qstrlen(lit));
        if (i + n > mask.size())
            return false;
        return mask.mid(i, n).compare(QLatin1String(lit), Qt::CaseInsensitive) == 0;
    };
    for (int i = 0; i < mask.size();) {
        if (mask.at(i) != QLatin1Char('%') || i + 1 >= mask.size()) {
            out += mask.at(i++);
            continue;
        }
        const int t = i + 1;
        if (mask.at(t) == QLatin1Char('%')) {
            out += QLatin1Char('%');
            i = t + 1;
            continue;
        }
        if (at(t, "OLDEST") || at(t, "NEWEST")) {
            const bool oldest = at(t, "OLDEST");
            const QList<QDateTime> dates = imageDates(src);
            QDateTime pick;
            if (!dates.isEmpty())
                pick = oldest ? *std::min_element(dates.begin(), dates.end())
                              : *std::max_element(dates.begin(), dates.end());
            out += clean(pick.isValid()
                                    ? pick.toString(QStringLiteral("yyyy-MM-dd"))
                                    : now.toString(QStringLiteral("yyyy-MM-dd")));
            i = t + 6;
            continue;
        }
        if (mask.at(t) == QLatin1Char('N')) {
            int end = t;
            while (end < mask.size() && mask.at(end) == QLatin1Char('N'))
                ++end;
            const int width = end - t;
            int start = 1;
            int next = end;
            if (end < mask.size() && mask.at(end) == QLatin1Char('=')) {
                int p = end + 1;
                int value = 0;
                int digits = 0;
                while (p < mask.size() && mask.at(p).isDigit()) {
                    value = value * 10 + mask.at(p).digitValue();
                    ++p;
                    ++digits;
                }
                if (digits > 0) {
                    start = value;
                    next = p;
                }
            }
            out += QString::number(qMax(start + qMax(seq, 1) - 1, 0))
                       .rightJustified(width, QLatin1Char('0'));
            i = next;
            continue;
        }
        if (at(t, "FUP")) { out += base.toUpper(); i = t + 3; continue; }
        if (at(t, "FLO")) { out += base.toLower(); i = t + 3; continue; }
        if (at(t, "F-CDate")) {
            const QString fmt = dateTagFormat(mask, i, t + 7);
            const QDateTime born = src.birthTime().isValid()
                                       ? src.birthTime()
                                       : src.lastModified();
            out += clean(born.toString(
                fmt.isEmpty() ? QStringLiteral("yyyy-MM-dd") : fmt));
            if (fmt.isEmpty())
                i = t + 7;
            continue;
        }
        if (at(t, "F-Date")) {
            const QString fmt = dateTagFormat(mask, i, t + 6);
            out += clean(src.lastModified().toString(
                fmt.isEmpty() ? QStringLiteral("yyyy-MM-dd") : fmt));
            if (fmt.isEmpty())
                i = t + 6;
            continue;
        }
        if (at(t, "DIR")) { out += src.dir().dirName(); i = t + 3; continue; }
        if (at(t, "YYYY")) { out += now.toString(QStringLiteral("yyyy")); i = t + 4; continue; }
        if (at(t, "YY")) { out += now.toString(QStringLiteral("yy")); i = t + 2; continue; }
        if (at(t, "X-")) {
            int p = t;
            while (p < mask.size() && (mask.at(p).isLetterOrNumber() || mask.at(p) == QLatin1Char('-')))
                ++p;
            const QString name = mask.mid(t + 2, p - t - 2);
            const QString value = exifTag(src.absoluteFilePath(), name);
            const QString fmt = dateTagFormat(mask, i, p);
            if (name.startsWith(QStringLiteral("Date")) && !fmt.isEmpty()) {
                const QDateTime dt = QDateTime::fromString(
                    value.left(19), QStringLiteral("yyyy:MM:dd hh:mm:ss"));
                out += clean(dt.isValid() ? dt.toString(fmt) : value);
            } else {
                out += clean(value);
                i = p;
            }
            continue;
        }
        if (at(t, "OUTFILE")) { out += clean(outFile); i = t + 7; continue; }
        if (at(t, "FILE")) { out += clean(src.fileName()); i = t + 4; continue; }
        if (at(t, "OUTF")) { out += clean(outBase); i = t + 4; continue; }
        if (at(t, "PATH")) {
            out += QDir::toNativeSeparators(src.absoluteFilePath());
            i = t + 4;
            continue;
        }
        if (at(t, "ENV(")) {
            const int close = mask.indexOf(QLatin1Char(')'), t + 4);
            if (close > t + 4) {
                const QString name = mask.mid(t + 4, close - t - 4);
                out += QString::fromLocal8Bit(qgetenv(name.toLocal8Bit().constData()));
                i = close + 1;
                continue;
            }
        }
        if (at(t, "I-")) {
            int p = t;
            while (p < mask.size()
                   && (mask.at(p).isLetterOrNumber() || mask.at(p) == QLatin1Char('-')))
                ++p;
            out += clean(iptcTag(src.absoluteFilePath(), mask.mid(t + 2, p - t - 2)));
            i = p;
            continue;
        }
        if (mask.at(t) == QLatin1Char('C')) {
            out += QString::number(qMax(total, 1));
            i = t + 1;
            continue;
        }
        switch (mask.at(t).unicode()) {
        case 'F': out += base; break;
        case 'f': out += base; break;                  // 旧写法别名
        case 'E': out += src.suffix(); break;
        case 'P': break;                               // 配置文件：本程序无配置文件，留空
        case 'W': out += QString::number(dims.width()); break;
        case 'H': out += QString::number(dims.height()); break;
        case 'N': break;                               // 上面已处理
        case 'i': out += QString::number(qMax(seq, 1)); break;
        case 'D': out += now.toString(QStringLiteral("dd")); break;
        case 'M': out += now.toString(QStringLiteral("MM")); break;
        case 'd': out += now.toString(QStringLiteral("dd")); break;   // 旧写法别名
        case 'm': out += now.toString(QStringLiteral("MM")); break;
        case 'y': out += now.toString(QStringLiteral("yy")); break;
        case 'Y': out += now.toString(QStringLiteral("yyyy")); break;
        case 'l': out += base.toLower(); break;
        default: out += mask.mid(i, 2); break;
        }
        i = t + 1;
    }
    return out;
}

} // namespace algo
