#pragma once

#include <QImage>
#include <QPointF>
#include <QRgb>
#include <QVector>

namespace algo {

// ⚠️ 像素算法无可对照逆向产物、为自定实现，契约由 detailgate 冻结：removeHighlight 压肤色区显著高光 / removeStain 环采样均值回填 / eraserPaint 替换色硬边圆刷（原 TRubbe...

// 肤色判据与 IdSkin::isSkinLike 同一条（YCbCr 宽域）：亮度显著高于局部均值才动、向局部均值拉回（权重 = strength/100 × 超出量归一化）；strength=0 恒等（别名返回）。
QImage removeHighlight(const QImage &src, int strength);

// 每个点击点：取半径 radius..radius+2 环带像素均值，圆内按 2px 羽化混向环均值；spots 按序应用（后点看到前点结果）；空列表恒等（别名返回）。
struct StainSpot {
    QPointF pos;
    int radius = 5;
};
QImage removeStain(const QImage &src, const QVector<StainSpot> &spots);

// 以 replace color 为颜料的硬边圆刷按笔画顺序涂抹；空列表恒等（别名返回）；取色只是 UI 换颜料，算法侧无差别。
struct EraserStroke {
    QPointF pos;
    int radius = 10;
    QRgb color = qRgb(255, 255, 255);
};
QImage eraserPaint(const QImage &src, const QVector<EraserStroke> &strokes);

} // namespace algo
