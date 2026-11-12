#include "features/mosaic/Mosaic.h"
#include "features/mosaic/MosaicInternal.h"
#include <QSize>
#include <cmath>
#include <algorithm>
#include <limits>

namespace algo {

QSize mosaicOutputSize(double wCm, double hCm, int dpi)
{
    // 截断而不是四舍五入：参考软件的 A3（42 × 29 cm）@300PPI 正好显示 4960 × 3425，
    // ⚠️ 先在 double 域钳到 int 量程再转：cm × dpi 的上限组合（20 万 cm × 4800 PPI
    const int w = qMax(16, int(qBound<double>(16.0, std::floor(wCm / 2.54 * dpi), 1e9)));
    const int h = qMax(16, int(qBound<double>(16.0, std::floor(hCm / 2.54 * dpi), 1e9)));
    return QSize(w, h);
}

QSize mosaicTileSize(const QSize &output, int tilesPerRow, double aspect)
{
    const int cols = qMax(1, tilesPerRow);
    const int tw = qMax(4, output.width() / cols);
    const double a = qMax(0.05, aspect);
    const int th = qMax(4, qRound(tw / a));
    return QSize(tw, th);
}

int mosaicRows(const QSize &output, const QSize &tile)
{
    if (tile.height() <= 0)
        return 1;
    return qMax(1, qRound(double(output.height()) / tile.height()));
}

// 单块镶元的像素尺寸，**只由「镶元尺寸」参数决定**（与画布尺寸无关）。
// 「块镶元 / 块镶元 x 行」这类相对口径在画布未知时无解 → 取 2 厘米的名义值。

QSize MosaicParams::limitSize() const
{
    // 蒙板模式：原版手册「The size of the maskfile determines the size of the final
    // mosaic」—— 画布尺寸完全由蒙板图决定，宽/高/分辨率/规格都不参与。
    if (sizeUnit == LenUnit::MaskFile)
        return maskSize;

    if (sizeUnit == LenUnit::Pixel)
        return QSize(qMax(16, int(std::lround(sizeWidth))),
                     qMax(16, int(std::lround(sizeHeight))));

    if (sizeUnit == LenUnit::MegaPixel) {
        // 原版手册：写 50 MP 时「总尺寸 宽 × 高 = 50 百万像素」，与 PX（最长边上限）不同。
        const double total = qMax(0.01, sizeWidth) * 1e6;
        const PaperPreset pre = paperPreset(paper);
        const double ar = (pre.keepUser || pre.width <= 0.0 || pre.height <= 0.0)
                              ? (42.0 / 29.0)
                              : (pre.width / pre.height);
        const double h = std::sqrt(total / ar);
        const double w = h * ar;
        return QSize(qMax(16, int(std::lround(w))), qMax(16, int(std::lround(h))));
    }

    if (sizeUnit == LenUnit::Tiles) {
        const QSize t = tilePixelSizeAbsolute(*this);
        return QSize(qMax(16, int(std::lround(sizeWidth)) * t.width()),
                     qMax(16, int(std::lround(sizeHeight)) * t.height()));
    }

    return mosaicOutputSize(lenToCm(sizeWidth, sizeUnit),
                            lenToCm(sizeHeight, sizeUnit), resolution);
}

QSize MosaicParams::outputSize() const
{
    const QSize limit = limitSize();
    if (limit.isEmpty())
        return limit;

    // 蒙板模式：按源图宽高比**裁剪**蒙板尺寸（原版手册：cropped to match the aspect
    // ratio of the input image）。注意是裁剪不是留白 —— 蒙板的构图不该被改变比例。
    if (sizeUnit == LenUnit::MaskFile) {
        if (sourceAspect <= 0.0)
            return limit;
        const double maskAspect = double(limit.width()) / qMax(1, limit.height());
        QSize out = limit;
        if (maskAspect > sourceAspect)
            out.setWidth(qMax(16, int(std::lround(limit.height() * sourceAspect))));
        else
            out.setHeight(qMax(16, int(std::lround(limit.width() / sourceAspect))));
        return out;
    }

    // 成品 = 整块镶元的整数倍（见上面 MosaicMetrics 的 ①~⑤），**不等于**画布：
    // 画布只是「上限最长边 + 源图比例」给出的取景框，成品要按镶元尺寸向下对齐。
    return mosaicMetrics(*this).output;
}

QSize MosaicParams::tilePixelSize() const
{
    if (sizeUnit == LenUnit::MaskFile)
        return maskMaxRegion.isEmpty() ? QSize(64, 64) : maskMaxRegion;
    return mosaicMetrics(*this).tile;
}

QSize MosaicParams::tilePixelSizeLimit() const
{
    // 蒙板模式：素材库按「最大区域」的长边载入（上限 512，再大没意义）。
    // 区域尺寸千差万别，用小尺寸载库会让大区域糊掉。
    if (sizeUnit == LenUnit::MaskFile) {
        const QSize r = maskMaxRegion.isEmpty() ? QSize(64, 64) : maskMaxRegion;
        const int edge = qBound(32, qMax(r.width(), r.height()), 512);
        return QSize(edge, edge);
    }
    // 镶元尺寸只由「上限尺寸 + 源图比例 + 镶元口径」决定，与成品尺寸无关 ——
    return tilePixelSize();
}


QTransform mosaicVariantTransform(int variant)
{
    // D4 群：先镜像（v >= 4），再按 v&3 旋转。
    // 顺序不重要 —— 只要「特征提取」和「绘制」用同一个函数，两者必然一致。
    QTransform t;
    if (variant >= 4)
        t.scale(-1.0, 1.0);
    switch (variant & 3) {
    case 1: t.rotate(90); break;
    case 2: t.rotate(180); break;
    case 3: t.rotate(270); break;
    default: break;
    }
    return t;
}

QVector<int> mosaicEnabledVariants(const MosaicParams &p)
{
    QVector<int> ids;
    auto add = [&ids](int v) {
        if (!ids.contains(v))
            ids << v;
    };

    // 于是「旋转 270 度」只在没勾 90 时才起作用，两个开关看着像重复选项）。
    if (p.vOriginal)
        add(0);
    if (p.vRotate90)
        add(1);
    if (p.vRotate180)
        add(2);
    if (p.vRotate270)
        add(3);
    if (p.vMirror) {
        if (p.vOriginal)
            add(4);
        if (p.vRotate90)
            add(5);
        if (p.vRotate180)
            add(6);
        if (p.vRotate270)
            add(7);
    }
    if (p.vFlipVertically)
        add(6);

    if (ids.isEmpty())
        ids << 0;   // 全不勾时退回原图，否则一块都放不上去
    return ids;
}

} // namespace algo
