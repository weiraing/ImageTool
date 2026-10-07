#include "features/docclean/PaperOutput.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace algo {

int snapStandardDpi(int dpi)
{
    static const int kStandard[] = {72, 96, 150, 300, 600, 1200, 1440, 2880};
    if (dpi <= 0)
        return 72;
    int best = kStandard[0];
    int bestDiff = std::abs(dpi - best);
    for (int value : kStandard) {
        const int diff = std::abs(dpi - value);
        if (diff < bestDiff) {
            bestDiff = diff;
            best = value;
        }
    }
    // 只修正「轻微误差」，偏差过大时保留原值
    const int tolerance = std::max(2, int(best * 0.03));
    return bestDiff <= tolerance ? best : dpi;
}

QImage normalizeToPaper(const QImage &src, PaperSize paper, bool landscape, int dpi)
{
    if (paper == PaperSize::Original || dpi <= 0)
        return src;

    double mmW = 210, mmH = 297;
    if (paper == PaperSize::B5) {
        mmW = 176; mmH = 250;
    }
    if (landscape)
        std::swap(mmW, mmH);

    const int targetW = int(mmToPx(mmW, dpi) + 0.5);
    const int targetH = int(mmToPx(mmH, dpi) + 0.5);

    QImage out(targetW, targetH, QImage::Format_RGB32);
    out.fill(Qt::white);

    const double scale = std::min(double(targetW) / src.width(), double(targetH) / src.height());
    const int w = std::max(1, int(src.width() * scale));
    const int h = std::max(1, int(src.height() * scale));
    QImage scaled = src.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                        .convertToFormat(QImage::Format_RGB32);
    QPainter p(&out);
    p.drawImage((targetW - w) / 2, (targetH - h) / 2, scaled);
    p.end();
    return out;
}

namespace {

uint32_t crc32Of(const uchar *data, size_t len)
{
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i)
        c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

bool patchPngDpi(QByteArray &bytes, int dpi)
{
    if (bytes.size() < 33 || !bytes.startsWith("\x89PNG"))
        return false;
    const quint32 ihdrLen = qFromBigEndian<quint32>(bytes.constData() + 8);
    const int ihdrEnd = 8 + 4 + 4 + int(ihdrLen) + 4;

    // 已有 pHYs 则替换
    const QByteArray physType = "pHYs";
    int pos = ihdrEnd;
    while (pos + 8 <= bytes.size()) {
        const quint32 len = qFromBigEndian<quint32>(bytes.constData() + pos);
        if (bytes.mid(pos + 4, 4) == physType) {
            QByteArray chunk;
            const quint32 newLen = 9;
            QByteArray data;
            data.resize(9);
            const quint32 ppm = quint32(dpi / 0.0254 + 0.5);
            data[0] = char(ppm >> 24); data[1] = char(ppm >> 16);
            data[2] = char(ppm >> 8);  data[3] = char(ppm);
            data[4] = char(ppm >> 24); data[5] = char(ppm >> 16);
            data[6] = char(ppm >> 8);  data[7] = char(ppm);
            data[8] = 1;
            QByteArray type = physType;
            QByteArray crcIn = type + data;
            const quint32 crc = crc32Of(reinterpret_cast<const uchar *>(crcIn.constData()), size_t(crcIn.size()));
            chunk.append(char(newLen >> 24)); chunk.append(char(newLen >> 16));
            chunk.append(char(newLen >> 8));  chunk.append(char(newLen));
            chunk += type + data;
            chunk.append(char(crc >> 24)); chunk.append(char(crc >> 16));
            chunk.append(char(crc >> 8));  chunk.append(char(crc));
            bytes.replace(pos, 12 + int(len), chunk);
            return true;
        }
        if (bytes.mid(pos + 4, 4) == "IEND")
            break;
        pos += 12 + int(len);
    }

    // 插入新 pHYs
    QByteArray chunk;
    QByteArray data;
    data.resize(9);
    const quint32 ppm = quint32(dpi / 0.0254 + 0.5);
    data[0] = char(ppm >> 24); data[1] = char(ppm >> 16);
    data[2] = char(ppm >> 8);  data[3] = char(ppm);
    data[4] = char(ppm >> 24); data[5] = char(ppm >> 16);
    data[6] = char(ppm >> 8);  data[7] = char(ppm);
    data[8] = 1;
    QByteArray crcIn = physType + data;
    const quint32 crc = crc32Of(reinterpret_cast<const uchar *>(crcIn.constData()), size_t(crcIn.size()));
    chunk.append(char(0)); chunk.append(char(0)); chunk.append(char(0)); chunk.append(char(9));
    chunk += physType + data;
    chunk.append(char(crc >> 24)); chunk.append(char(crc >> 16));
    chunk.append(char(crc >> 8));  chunk.append(char(crc));
    bytes.insert(ihdrEnd, chunk);
    return true;
}

bool patchJpegDpi(QByteArray &bytes, int dpi)
{
    if (bytes.size() < 20 || uchar(bytes[0]) != 0xFF || uchar(bytes[1]) != 0xD8)
        return false;
    const int unit = dpi;
    // 查找 APP0 JFIF
    if (uchar(bytes[2]) == 0xFF && uchar(bytes[3]) == 0xE0
        && bytes.mid(6, 5) == "JFIF\0") {
        const int segLen = (uchar(bytes[4]) << 8) | uchar(bytes[5]);
        if (segLen >= 14) {
            bytes[13] = char(1); // units = DPI
            bytes[14] = char(unit >> 8); bytes[15] = char(unit & 0xFF);
            bytes[16] = char(unit >> 8); bytes[17] = char(unit & 0xFF);
            return true;
        }
    }
    // 插入 APP0
    QByteArray app0;
    app0.append(char(0xFF)); app0.append(char(0xE0));
    const int len = 16;
    app0.append(char(len >> 8)); app0.append(char(len & 0xFF));
    app0 += "JFIF\0";
    app0.append(char(1)); app0.append(char(2)); // version
    app0.append(char(0));                        // units 0
    app0.append(char(unit >> 8)); app0.append(char(unit & 0xFF));
    app0.append(char(unit >> 8)); app0.append(char(unit & 0xFF));
    app0.append(char(0)); app0.append(char(0));
    bytes.insert(2, app0);
    return true;
}

} // namespace

bool saveWithDpi(const QImage &img, const QString &path, int dpi, int jpegQuality)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    QByteArray format;
    if (ext == "png") format = "PNG";
    else if (ext == "webp") format = "WEBP";
    else if (ext == "bmp") format = "BMP";
    else format = "JPG";

    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    const int quality = format == "JPG" ? jpegQuality
                      : format == "WEBP" ? jpegQuality : -1;
    if (!img.save(&buffer, format.constData(), quality))
        return false;

    if (dpi > 0) {
        if (format == "PNG")
            patchPngDpi(bytes, dpi);
        else if (format == "JPG")
            patchJpegDpi(bytes, dpi);
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(bytes);
    return true;
}

}
