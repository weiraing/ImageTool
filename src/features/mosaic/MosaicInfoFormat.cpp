#include "features/mosaic/MosaicInfoFormat.h"

#include <QColor>
#include <QCoreApplication>

#include <cmath>

namespace algo {

QString mosaicFmtLen(int px, LenUnit unit, int dpi, int tilePixelWidth)
{
    const int d = qMax(1, dpi);
    if (unit == LenUnit::Pixel)
        return QCoreApplication::translate("MosaicPage", "%1 像素").arg(px);
    // 「块镶元」= 这段长度相当于多少个镶元宽（原版信息面板的第 4 个口径）
    if (unit == LenUnit::Tiles) {
        const int t = qMax(1, tilePixelWidth);
        return QCoreApplication::translate("MosaicPage", "%1 块")
            .arg(double(px) / t, 0, 'f', 2);
    }
    const QString unitName = unit == LenUnit::Inch
        ? QCoreApplication::translate("MosaicPage", "英寸")
        : QCoreApplication::translate("MosaicPage", "厘米");
    return QStringLiteral("%1 %2").arg(pixelToLen(px, unit, d), 0, 'f', 2).arg(unitName);
}

void mosaicOrientationCounts(const QVector<MosaicTileSource> &tiles, int *land, int *port)
{
    int l = 0, p = 0;
    for (const MosaicTileSource &t : tiles) {
        if (t.image.width() >= t.image.height())
            ++l;
        else
            ++p;
    }
    *land = l;
    *port = p;
}

QString mosaicInfoHtml(const MosaicInfo &info, const MosaicParams &params,
                       const MosaicInfoView &view)
{
    // 面板里的每个长度都走这一个口径（原 MosaicPage::fmtLen）
    const auto fmt = [&](int px) {
        return mosaicFmtLen(px, view.infoUnit, view.dpi, view.tilePixelWidth);
    };

    const QString src = view.srcImageSize.isEmpty()
        ? QStringLiteral("—")
        : QStringLiteral("%1 × %2")
              .arg(fmt(view.srcImageSize.width()), fmt(view.srcImageSize.height()));

    // 原版「List」行报的是「多少张横/方图 + 多少张竖图」，用来判断该选什么样式
    const QString tiles = view.hasLibrary
        ? QCoreApplication::translate("MosaicPage", "横/方 %1 + 竖 %2%3")
              .arg(view.landCount)
              .arg(view.portCount)
              .arg(view.skippedCount > 0
                       ? QCoreApplication::translate("MosaicPage", "（跳过 %1）")
                             .arg(view.skippedCount)
                       : QString())
        : QCoreApplication::translate("MosaicPage", "未载入");

    const int borderPx = int(std::lround(
        params.borderSize * (params.borderUnit == LenUnit::Pixel
                                 ? 1.0
                                 : (params.borderUnit == LenUnit::Cm
                                        ? params.resolution / 2.54
                                        : params.resolution))));

    // 蒙板模式（原版手册 pp.）：行列/镶元尺寸/细分都没有意义，换成色块数与蒙板尺寸。
    if (params.sizeUnit == LenUnit::MaskFile) {
        const QString html = QCoreApplication::translate(
            "MosaicPage",
            "<table cellspacing='0' cellpadding='0'>"
            "<tr><td>蒙板尺寸&nbsp;&nbsp;</td><td>%1 × %2</td>"
            "<td width='26'></td><td>色&nbsp;&nbsp;&nbsp;&nbsp;块&nbsp;&nbsp;</td><td>%3 块</td></tr>"
            "<tr><td>原始图片&nbsp;&nbsp;</td><td>%4</td>"
            "<td></td><td>马赛克图&nbsp;&nbsp;</td><td>%5 × %6</td></tr>"
            "<tr><td>最大色块&nbsp;&nbsp;</td><td>%7 × %8</td>"
            "<td></td><td>文件尺寸&nbsp;&nbsp;</td><td>约 %9 MB</td></tr>"
            "<tr><td>边框尺寸&nbsp;&nbsp;</td><td>%10</td>"
            "<td></td><td>列表类型&nbsp;&nbsp;</td><td>%11</td></tr>"
            "<tr><td>模&nbsp;&nbsp;&nbsp;&nbsp;式&nbsp;&nbsp;</td><td>蒙板（不规则）</td>"
            "<td></td><td>白/黑规则</td><td>白=背景，黑=并入最近块</td></tr>"
            "</table>")
            .arg(params.maskSize.width()).arg(params.maskSize.height())
            .arg(params.maskRegions)
            .arg(src)
            .arg(info.outputSize.width()).arg(info.outputSize.height())
            .arg(params.maskMaxRegion.width()).arg(params.maskMaxRegion.height())
            .arg(info.fileSizeMB, 0, 'f', 1)
            .arg(borderPx > 0 ? fmt(borderPx) : QStringLiteral("0"))
            .arg(tiles);
        return html;
    }

    // 「只有 1 行或 1 列」是高频误操作（成品像没生成）—— 标成警告色，不用点生成就能发现。
    const bool tooFewCells = (info.cols <= 1 || info.rows <= 1);
    // ⚠️ qint64 域相乘：极端参数（1e9 px 画布 + 4px 镶元）下 cols×rows 可达 6e16，
    const qint64 totalCells = qint64(info.cols) * info.rows;
    const QString baseCountHtml = tooFewCells
        ? QStringLiteral("<span style='color:%1;'><b>%2</b></span>")
              .arg(QColor(view.warnColorHex).name())
              .arg(QCoreApplication::translate("MosaicPage", "%1 块").arg(totalCells))
        : QCoreApplication::translate("MosaicPage", "%1 块").arg(totalCells);

    const QString styleCell = patternIsParquet(params.pattern)
        ? QCoreApplication::translate("MosaicPage", "%1 · %2 块")
              .arg(info.patternName).arg(info.baseCells)
        : QStringLiteral("%1 · %2 × %3 = %4")
              .arg(info.patternName).arg(info.cols).arg(info.rows).arg(baseCountHtml);

    // 两列 × 5 行，条目对齐原版「马赛克图信息」面板
    const QString html = QCoreApplication::translate(
        "MosaicPage",
        "<table cellspacing='0' cellpadding='0'>"
        "<tr><td>上限尺寸&nbsp;&nbsp;</td><td>%1 × %2</td>"
        "<td width='26'></td><td>镶元尺寸&nbsp;&nbsp;</td><td>%3 × %4</td></tr>"
        "<tr><td>原始图片&nbsp;&nbsp;</td><td>%5</td>"
        "<td></td><td>镶元样式&nbsp;&nbsp;</td><td>%6</td></tr>"
        "<tr><td>马赛克图&nbsp;&nbsp;</td><td>%7 × %8</td>"
        "<td></td><td>镶元合计&nbsp;&nbsp;</td><td>%9 + %10½ + %11¼ = %12 块</td></tr>"
        "<tr><td>文件尺寸&nbsp;&nbsp;</td><td>约 %13 MB</td>"
        "<td></td><td>列表类型&nbsp;&nbsp;</td><td>列表：%14</td></tr>"
        "<tr><td>边框尺寸&nbsp;&nbsp;</td><td>%15</td>"
        "<td></td><td>分&nbsp;&nbsp;辨&nbsp;&nbsp;率</td><td>%16 %17</td></tr>"
        "</table>")
        .arg(fmt(info.limitSize.width()), fmt(info.limitSize.height()))
        .arg(fmt(info.tileSize.width()), fmt(info.tileSize.height()))
        .arg(src)
        .arg(styleCell)
        .arg(fmt(info.outputSize.width()), fmt(info.outputSize.height()))
        .arg(info.baseCells).arg(info.halfCells).arg(info.quarterCells).arg(info.totalCells)
        .arg(info.fileSizeMB, 0, 'f', 1)
        .arg(tiles)
        .arg(borderPx > 0 ? fmt(borderPx) : QStringLiteral("0"))
        .arg(params.resolution)
        .arg(params.resUnit == ResUnit::Ppi ? QStringLiteral("PPI")
                                            : QStringLiteral("DPI"));
    return html;
}

} // namespace algo
