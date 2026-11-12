#include "features/shape/ui/ShapeSilhouette.h"

#include "features/shape/ShapeCollage.h"
#include "features/shape/ShapeRender.h"

#include <QImage>
#include <QPainter>

namespace shapeui {

using shapecollage::BgKind;

// 逐字搬迁自 ShapePage::withSilhouette，只把「读控件」换成「读入参」（mask / on / p）；
// 绘制语句、顺序、取整口径一字未改 ⇒ 由 silhouettegate 逐字节证明。
QImage applySilhouette(const QImage &base, const QImage &mask,
                       const shapecollage::Params &p, bool on)
{
    if (base.isNull() || mask.isNull() || mask.size() != base.size())
        return base;
    if (!on)
        return base;

    QImage bg;
    if (p.bg == BgKind::Color) {
        bg = QImage(base.size(), QImage::Format_ARGB32);
        bg.fill(p.bgColor);
    } else if (p.bg == BgKind::Photo && !p.bgPhotoPath.isEmpty()) {
        // 照片底图铺满：与成品 / 回放备底共用同一实现（含加载失败的兜底填白）
        bg = QImage(base.size(), QImage::Format_ARGB32);
        bg.fill(Qt::transparent);
        QPainter bp(&bg);
        bp.setRenderHint(QPainter::SmoothPixmapTransform, true);
        shapecollage::paintBackgroundPhoto(bp, base.size(), p.bgPhotoPath);
    }

    QImage out = base;
    for (int y = 0; y < base.height(); ++y) {
        const uchar *m = mask.constScanLine(y);
        const QRgb *b = reinterpret_cast<const QRgb *>(base.constScanLine(y));
        const QRgb *g = bg.isNull()
                            ? nullptr
                            : reinterpret_cast<const QRgb *>(bg.constScanLine(y));
        QRgb *o = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < base.width(); ++x) {
            if (m[x] == 0)
                continue;
            bool isBg;
            if (g) {
                // 容差 8：底图重放理论上逐字节一致，留余量吸收光栅化误差；误判只值 8% 亮度看不出来
                isBg = qAbs(qRed(b[x]) - qRed(g[x])) <= 8
                       && qAbs(qGreen(b[x]) - qGreen(g[x])) <= 8
                       && qAbs(qBlue(b[x]) - qBlue(g[x])) <= 8;
            } else {
                isBg = qAlpha(b[x]) == 0;
            }
            if (!isBg)
                continue;
            o[x] = qRgba(qRed(b[x]) * 23 / 25, qGreen(b[x]) * 23 / 25,
                         qBlue(b[x]) * 23 / 25, qAlpha(b[x]));
        }
    }
    return out;
}

} // namespace shapeui
