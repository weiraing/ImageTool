#pragma once

#include <QImage>
#include <QSize>
#include <QString>

namespace algo {

// 打印纸张（与 IdPhotoPage 的「纸张」下拉对应）
enum class SheetPaper { Photo6in, A4, A5 };

// 纸张像素尺寸（dpi 换算）。六寸相纸 102×152mm 竖向基准（landscape 互换宽高）。
QSize paperPixelSize(SheetPaper paper, bool landscape, int dpi);

// 给定纸张与单张成品尺寸，按间距能排下的最大行列数（至少 1）。
QSize maxGrid(const QSize &paperPx, const QSize &cellPx, int gapPx);

struct SheetParams {
    SheetPaper paper = SheetPaper::Photo6in;
    bool landscape = true;       // 六寸排 8 张一寸的经典摆法是横放
    int cols = 4;
    int rows = 2;
    int gapMm = 2;               // 相邻照片间距
    bool autoFill = false;       // 自动排满：忽略 cols/rows，按纸张能力铺到最多
    bool cutLines = true;        // 裁切虚线
    QString caption;             // 每格下方的证件号码（空则不画）
};

// 把成品照平铺到一张相纸上：居中网格 + 裁切线 + 证件号码。
// 每格尺寸即 photo 的尺寸（成品已经按规格像素生成）。
// 手动行列也会被钳到「纸面装得下」的上限（号码行占的高度算进行距）。
QImage layoutSheet(const QImage &photo, const SheetParams &p, int dpi);

} // namespace algo
