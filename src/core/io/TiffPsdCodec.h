#pragma once

#include <QByteArray>

class QImage;

// PackBits/RLE 压缩（同套共用）。不写分辨率标签、不写 16bit/LZW/分层/PSB；读取只认自己写的子集，PSD 不可读；验收：coretest 往返 + fmtcheck.py。
namespace algo {

QByteArray encodeTiff(const QImage &img);
QByteArray encodePsd(const QImage &img);

QImage decodeTiff(const QByteArray &data);

}
