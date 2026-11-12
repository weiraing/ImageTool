#include "features/idphoto/IdLayout.h"

#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace algo {

namespace {

QSize mmToPx(const QSizeF &mm, int dpi)
{
    const int w = qMax(1, qRound(mm.width() * dpi / 25.4));
    const int h = qMax(1, qRound(mm.height() * dpi / 25.4));
    return QSize(w, h);
}

quint16 code39Pattern(QChar c)
{
    switch (c.toUpper().toLatin1()) {
    case '0': return 0b000110100;
    case '1': return 0b100100001;
    case '2': return 0b001100001;
    case '3': return 0b101100000;
    case '4': return 0b000110001;
    case '5': return 0b100110000;
    case '6': return 0b001110000;
    case '7': return 0b000100101;
    case '8': return 0b100100100;
    case '9': return 0b001100100;
    case 'A': return 0b100001001;
    case 'B': return 0b001001001;
    case 'C': return 0b101001000;
    case 'D': return 0b000011001;
    case 'E': return 0b100011000;
    case 'F': return 0b001011000;
    case 'G': return 0b000001101;
    case 'H': return 0b100001100;
    case 'I': return 0b001001100;
    case 'J': return 0b000011100;
    case 'K': return 0b100000011;
    case 'L': return 0b001000011;
    case 'M': return 0b101000010;
    case 'N': return 0b000010011;
    case 'O': return 0b100010010;
    case 'P': return 0b001010010;
    case 'Q': return 0b000000111;
    case 'R': return 0b100000110;
    case 'S': return 0b001000110;
    case 'T': return 0b000010110;
    case 'U': return 0b110000001;
    case 'V': return 0b011000001;
    case 'W': return 0b111000000;
    case 'X': return 0b010010001;
    case 'Y': return 0b110010000;
    case 'Z': return 0b011010000;
    case '-': return 0b010000101;
    case '.': return 0b110000100;
    case ' ': return 0b011000100;
    case '$': return 0b010101000;
    case '/': return 0b010100010;
    case '+': return 0b010001010;
    case '%': return 0b000101010;
    case '*': return 0b011001001;
    default: return 0;
    }
}

QString code39Text(const QString &text)
{
    QString body;
    for (const QChar c : text) {
        if (code39Pattern(c) && c.toUpper() != QLatin1Char('*'))
            body += c.toUpper();
    }
    if (body.isEmpty())
        return {};
    return QLatin1Char('*') + body + QLatin1Char('*');
}

} // namespace

QSize paperPixelSize(SheetPaper paper, bool landscape, int dpi)
{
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

QSize paperPixelSizeMM(const QSizeF &mm, bool landscape, int dpi)
{
    QSizeF m = mm;
    if (landscape)
        m.transpose();
    return mmToPx(m, dpi);
}

QSize paperSizePx(const SheetParams &p, int dpi)
{
    return p.paper == SheetPaper::Custom ? paperPixelSizeMM(p.customMM, p.landscape, dpi)
                                         : paperPixelSize(p.paper, p.landscape, dpi);
}

QSize maxGrid(const QSize &paperPx, const QSize &cellPx, int gapXPx, int gapYPx)
{
    if (cellPx.isEmpty())
        return QSize(1, 1);
    const int cw = cellPx.width() + gapXPx;
    const int ch = cellPx.height() + gapYPx;
    const int cols = std::max(1, (paperPx.width() + gapXPx) / cw);
    const int rows = std::max(1, (paperPx.height() + gapYPx) / ch);
    return QSize(cols, rows);
}

QSize code39Size(const QString &text, int unitPx, int heightPx)
{
    const QString t = code39Text(text);
    if (t.isEmpty())
        return {};
    const int u = std::max(1, unitPx);
    return QSize(u * (16 * t.size() - 1), std::max(1, heightPx));
}

void drawCode39(QPainter *p, const QPointF &topLeft, const QString &text,
                int unitPx, int heightPx)
{
    if (!p)
        return;
    const QString t = code39Text(text);
    if (t.isEmpty())
        return;
    const int h = std::max(1, heightPx);
    QRectF rect(topLeft, QSizeF(code39Size(text, unitPx, h)));
    if (rect.width() < 1)
        return;
    p->save();
    p->setPen(Qt::NoPen);
    p->setBrush(QColor(20, 20, 20));
    double x = rect.left();
    const double unit = rect.width() / (16.0 * t.size() - 1.0);
    for (int i = 0; i < t.size(); ++i) {
        const quint16 pat = code39Pattern(t.at(i));
        for (int e = 0; e < 9; ++e) {
            const double w = ((pat >> (8 - e)) & 1) ? unit * 3.0 : unit;
            if ((e % 2) == 0)
                p->drawRect(QRectF(x, rect.top(), w, rect.height()));
            x += w;
        }
        x += unit;
    }
    p->restore();
}

QImage layoutSheet(const QImage &photo, const SheetParams &p, int dpi,
                   bool blankPlate)
{
    if (photo.isNull() || dpi < 1)
        return {};
    const QSize paper = paperSizePx(p, dpi);
    const int gapX = qMax(0, qRound(p.gapXMm * dpi / 25.4));
    const int gapY = qMax(0, qRound(p.gapYMm * dpi / 25.4));

    QImage sheet(paper, QImage::Format_RGB32);
    if (!p.backPlate.isNull()) {
        // 底版铺满纸面（导出的底版就是纸面尺寸；忽略比例以保证网格对齐不漂）
        sheet.fill(qRgb(255, 255, 255));
        QPainter plate(&sheet);
        plate.drawImage(QRect(QPoint(0, 0), paper), p.backPlate);
        plate.end();
    } else {
        sheet.fill(qRgb(255, 255, 255));
    }
    QPainter painter(&sheet);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const bool drawCode = !blankPlate && p.codeOn && !p.caption.isEmpty();
    const int codeH = drawCode
                          ? std::max(1, qRound(p.codeHeightMm * dpi / 25.4))
                          : 0;
    QFont font = painter.font();
    if (!p.codeFont.isEmpty()) {
        QFont f;
        if (f.fromString(p.codeFont))
            font = f;
    }
    if (codeH > 0) {
        font.setPointSizeF(std::max(1.0, codeH * 72.0 / dpi));
        painter.setFont(font);
    }
    const QFontMetrics fm(font);
    const int capRowH = (drawCode && p.codePos == CodePos::Outside)
                            ? std::max(codeH, fm.height()) + gapY / 2
                            : 0;

    const int pitchW = photo.width() + gapX;
    const int pitchH = photo.height() + gapY + capRowH;

    int availW = paper.width();
    int availH = paper.height();
    int x0 = 0;
    int y0 = 0;
    if (!p.centered) {
        x0 = qRound(p.originXMm * dpi / 25.4);
        y0 = qRound(p.originYMm * dpi / 25.4);
        availW = paper.width() - x0;
        availH = paper.height() - y0;
    }
    const int maxCols = pitchW > 0 ? std::max(0, (availW + gapX) / pitchW) : 0;
    const int maxRows = pitchH > 0 ? std::max(0, (availH + gapY) / pitchH) : 0;
    const int cols = p.autoFill ? maxCols : std::min(p.cols, maxCols);
    const int rows = p.autoFill ? maxRows : std::min(p.rows, maxRows);
    if (cols >= 1 && rows >= 1) {
        const int totalW = cols * photo.width() + (cols - 1) * gapX;
        const int totalH = rows * photo.height() + (rows - 1) * gapY + rows * capRowH;
        if (p.centered) {
            x0 = std::max(0, (paper.width() - totalW) / 2);
            y0 = std::max(0, (paper.height() - totalH) / 2);
        }

        QPen cutPen(QColor(160, 160, 160), std::max(1, dpi / 300), Qt::DashLine);
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                const int x = x0 + c * pitchW;
                const int y = y0 + r * pitchH;
                if (!blankPlate)
                    painter.drawImage(QPoint(x, y), photo);
                if (drawCode && p.codePos == CodePos::Inside) {
                    const QRectF strip(x, y + photo.height() - codeH, photo.width(), codeH);
                    painter.fillRect(strip, QColor(255, 255, 255, 200));
                    painter.setPen(QColor(30, 30, 30));
                    if (p.codeStyle == CodeStyle::Bar) {
                        drawCode39(&painter, QPointF(strip.left() + 1, strip.top()),
                                   p.caption, 1, strip.height());
                    } else {
                        painter.drawText(strip, Qt::AlignHCenter | Qt::AlignVCenter,
                                         p.caption);
                    }
                } else if (drawCode && p.codePos == CodePos::Outside) {
                    const QRectF cr(x, y + photo.height() + gapY / 2, photo.width(),
                                    capRowH);
                    if (p.codeStyle == CodeStyle::Bar) {
                        drawCode39(&painter, QPointF(cr.left(), cr.center().y() - codeH / 2.0),
                                   p.caption, 1, codeH);
                    } else {
                        painter.setPen(QColor(60, 60, 60));
                        painter.drawText(cr, Qt::AlignHCenter | Qt::AlignVCenter,
                                         p.caption);
                    }
                }
                if (p.cutLines) {
                    painter.setPen(cutPen);
                    painter.setBrush(Qt::NoBrush);
                    painter.drawRect(QRect(x, y, photo.width(), photo.height()));
                }
            }
        }
        if (drawCode && p.codePos == CodePos::Bottom) {
            const QRectF br(0, paper.height() - codeH - gapY, paper.width(), codeH);
            if (p.codeStyle == CodeStyle::Bar) {
                const int w = code39Size(p.caption, 1, codeH).width();
                drawCode39(&painter, QPointF((paper.width() - w) / 2.0, br.top()),
                           p.caption, 1, codeH);
            } else {
                painter.setPen(QColor(60, 60, 60));
                painter.drawText(br, Qt::AlignHCenter | Qt::AlignVCenter, p.caption);
            }
        }
    }
    painter.end();
    return sheet;
}

} // namespace algo
