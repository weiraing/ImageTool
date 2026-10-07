#include "features/idphoto/IdLayout.h"

#include <QFont>
#include <QFontMetrics>
#include <QPainter>

#include <algorithm>

namespace algo {

QSize paperPixelSize(SheetPaper paper, bool landscape, int dpi)
{
    // 竖向基准：六寸相纸 102×152，A4 210×297，A5 148×210；横放时宽高互换
    QSize mm;
    switch (paper) {
    case SheetPaper::A4: mm = QSize(210, 297); break;
    case SheetPaper::A5: mm = QSize(148, 210); break;
    case SheetPaper::Photo6in:
    default: mm = QSize(102, 152); break;
    }
    if (landscape)
        mm.transpose();
    const int w = qMax(1, qRound(mm.width() * dpi / 25.4));
    const int h = qMax(1, qRound(mm.height() * dpi / 25.4));
    return QSize(w, h);
}

QSize maxGrid(const QSize &paperPx, const QSize &cellPx, int gapPx)
{
    if (cellPx.isEmpty())
        return QSize(1, 1);
    const int cw = cellPx.width() + gapPx;
    const int ch = cellPx.height() + gapPx;
    const int cols = std::max(1, (paperPx.width() + gapPx) / cw);
    const int rows = std::max(1, (paperPx.height() + gapPx) / ch);
    return QSize(cols, rows);
}

QImage layoutSheet(const QImage &photo, const SheetParams &p, int dpi)
{
    if (photo.isNull())
        return {};
    const QSize paper = paperPixelSize(p.paper, p.landscape, dpi);
    const int gap = qMax(0, qRound(p.gapMm * dpi / 25.4));

    QImage sheet(paper, QImage::Format_RGB32);
    sheet.fill(qRgb(255, 255, 255));
    QPainter painter(&sheet);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    // 证件号码字号随格子走（放不下就往下压字号，最低 8pt）
    QFont font = painter.font();
    font.setPointSizeF(std::max(8.0, photo.height() * 72.0 / dpi * 0.055));
    painter.setFont(font);
    const int captionH = p.caption.isEmpty()
                             ? 0
                             : QFontMetrics(font).height() + gap / 2;

    // 行列：自动排满用纸面能力；手动值钳到装得下的范围。
    // 行距里要给号码行留高度，否则带号码的手动排布会溢出纸面。
    const int pitchW = photo.width() + gap;
    const int pitchH = photo.height() + gap + captionH;
    const int maxCols = std::max(1, (paper.width() + gap) / pitchW);
    const int maxRows = std::max(1, (paper.height() + gap) / pitchH);
    const int cols = p.autoFill ? maxCols : std::min(p.cols, maxCols);
    const int rows = p.autoFill ? maxRows : std::min(p.rows, maxRows);
    if (cols < 1 || rows < 1) {
        painter.end();
        return sheet;
    }

    // 整体在纸上居中
    const int totalW = cols * photo.width() + (cols - 1) * gap;
    const int totalH = rows * photo.height() + (rows - 1) * gap + rows * captionH;
    const int x0 = std::max(0, (paper.width() - totalW) / 2);
    const int y0 = std::max(0, (paper.height() - totalH) / 2);

    QPen cutPen(QColor(160, 160, 160), std::max(1, dpi / 300), Qt::DashLine);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const int x = x0 + c * pitchW;
            const int y = y0 + r * pitchH;
            painter.drawImage(QPoint(x, y), photo);
            if (!p.caption.isEmpty()) {
                painter.setPen(QColor(60, 60, 60));
                painter.drawText(QRect(x, y + photo.height() + gap / 2, photo.width(), captionH),
                                 Qt::AlignHCenter | Qt::AlignVCenter, p.caption);
            }
            if (p.cutLines) {
                painter.setPen(cutPen);
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(QRect(x, y, photo.width(), photo.height()));
            }
        }
    }
    painter.end();
    return sheet;
}

} // namespace algo
