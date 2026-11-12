#include "features/edit/Transform.h"

#include <QTransform>

namespace algo {

QImage rotateQuarter(const QImage &src, int quarter)
{
    if (src.isNull())
        return src;
    int q = quarter % 4;
    if (q < 0)
        q += 4;
    if (q == 0)
        return src;

    QTransform t;
    t.rotate(q * 90.0);
    return src.transformed(t, Qt::FastTransformation);
}

QImage flipImage(const QImage &src, bool horizontal)
{
    if (src.isNull())
        return src;
    // Qt6 起 `mirrored()` 已弃用（-Wdeprecated-declarations），改用 `flipped()`。
    // 两者语义一致：horizontal 为真时左右翻，否则上下翻。
    return src.flipped(horizontal ? Qt::Horizontal : Qt::Vertical);
}

QImage cropTo(const QImage &src, const QRect &rect)
{
    if (src.isNull())
        return src;
    const QRect r = rect.intersected(QRect(0, 0, src.width(), src.height()));
    if (r.isEmpty())
        return src;
    return src.copy(r);
}

} // namespace algo
