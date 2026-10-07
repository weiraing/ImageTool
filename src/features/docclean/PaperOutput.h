#pragma once

#include <QImage>
#include <QString>

namespace algo {

enum class PaperSize {
    Original, // 按原图输出
    A4,
    B5,
};

// 规格化输出：等比缩放到目标纸张并白边居中（dpi 写入图像元数据）
QImage normalizeToPaper(const QImage &src, PaperSize paper, bool landscape, int dpi);

// 带 DPI 元数据保存（PNG 写 pHYs，JPEG 写 JFIF 密度），扩展名决定格式
bool saveWithDpi(const QImage &img, const QString &path, int dpi, int jpegQuality = 92);

// 把有轻微误差的分辨率对齐到标准值（72/96/150/300/600/1200/1440/2880），0 视作 72
int snapStandardDpi(int dpi);

// 像素 <-> 毫米换算（给定 dpi）
inline double pxToMm(double px, int dpi) { return px / dpi * 25.4; }
inline double mmToPx(double mm, int dpi) { return mm / 25.4 * dpi; }

}
