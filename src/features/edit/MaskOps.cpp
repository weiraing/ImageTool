// 选区块的构造与查询（公开接口，声明在 Inpaint.h）。
// `stampCircle` 留在匿名命名空间 —— 只有本文件用，不需要跨 TU 可见。

#include "features/edit/Inpaint.h"

#include <QImage>
#include <QPainter>
#include <QPoint>
#include <QRect>
#include <QVector>

namespace algo {


QImage makeMask(const QSize &size)
{
    QImage m(size, QImage::Format_Grayscale8);
    m.fill(0);
    return m;
}

bool maskIsEmpty(const QImage &mask)
{
    if (mask.isNull())
        return true;
    const QImage m = mask.convertToFormat(QImage::Format_Grayscale8);
    for (int y = 0; y < m.height(); ++y) {
        const uchar *line = m.constScanLine(y);
        for (int x = 0; x < m.width(); ++x) {
            if (line[x] > 127)
                return false;
        }
    }
    return true;
}

namespace {

// 在掩码上画/擦一个圆，合成模式由 erase 决定。开抗锯齿：边界落在真实几何边界上而非硬阶梯。
// ⚠️ 掩码因此会有 0~255 的中间值，maskToBits() 仍在 127 处二值化（「洞在哪」判据没变）。
void stampCircle(QImage &mask, const QPoint &c, int radius, bool erase)
{
    if (mask.isNull() || radius <= 0)
        return;
    QPainter p(&mask);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(erase ? QBrush(Qt::black) : QBrush(Qt::white));
    p.setCompositionMode(erase ? QPainter::CompositionMode_Source
                               : QPainter::CompositionMode_SourceOver);
    p.drawEllipse(c, radius, radius);
}

} // namespace

void maskDrawCircle(QImage &mask, const QPoint &center, int radius)
{
    stampCircle(mask, center, radius, false);
}

void maskEraseCircle(QImage &mask, const QPoint &center, int radius)
{
    stampCircle(mask, center, radius, true);
}

// 画一条两端带圆帽的粗线。⚠️ 圆帽由画笔自己的 RoundCap 画出；别在 painter 还开着的时候再去补两端的圆 ——
// 同一块画布同时只允许一个 QPainter，内层 begin 必然失败（每段线刷 12 条 "can only be painted by one
// painter" 警告，圆也没画上）。
void maskDrawLine(QImage &mask, const QPoint &a, const QPoint &b, int radius)
{
    if (mask.isNull() || radius <= 0)
        return;
    QPainter p(&mask);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(Qt::white, radius * 2.0);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.drawLine(a, b);
}

void maskEraseLine(QImage &mask, const QPoint &a, const QPoint &b, int radius)
{
    if (mask.isNull() || radius <= 0)
        return;
    QPainter p(&mask);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    QPen pen(Qt::black, radius * 2.0);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.drawLine(a, b);
}

void maskFillRect(QImage &mask, const QRect &rect)
{
    if (mask.isNull())
        return;
    QPainter p(&mask);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawRect(rect);
}

void maskFillPolygon(QImage &mask, const QVector<QPoint> &points)
{
    if (mask.isNull() || points.size() < 3)
        return;
    QPainter p(&mask);
    p.setRenderHint(QPainter::Antialiasing, true);   // 多边形要抗锯齿，否则斜边呈台阶
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawPolygon(points.constData(), points.size());
}

} // namespace algo
