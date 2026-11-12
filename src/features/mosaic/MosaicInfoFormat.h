#pragma once

// 马赛克「信息面板」的文本组装 —— **纯字符串，无控件**；放算法层（不含 QWidget，可被 imtool_algo 消费）。
// ⚠️ 算法层**不依赖 ui/Theme.h**：告警色由 UI 注入（MosaicInfoView::warnColorHex）。

#include "features/mosaic/Mosaic.h"

#include <QSize>
#include <QString>
#include <QVector>

namespace algo {

struct MosaicInfoView {
    QSize srcImageSize;
    LenUnit infoUnit = LenUnit::Pixel;
    int dpi = 300;                       // 分辨率（英寸 / 厘米口径的换算用）
    int tilePixelWidth = 1;              // 「块镶元」口径：一块镶元多少像素宽
    bool hasLibrary = false;
    int landCount = 0;
    int portCount = 0;
    int skippedCount = 0;
    QString warnColorHex;
};

// 像素 → 带单位的文本（按 unit）。
// ⚠️ 返回值**自带单位**（像素 / 英寸 / 厘米 / 块）—— 调用方不要再补「像素」，会重复。
QString mosaicFmtLen(int px, LenUnit unit, int dpi, int tilePixelWidth);

// 统计素材库里「横/方」与「竖」各多少张（原版 List 行口径：宽 >= 高 算横/方）。
void mosaicOrientationCounts(const QVector<MosaicTileSource> &tiles, int *land, int *port);

// 组装「马赛克图信息」的富文本表格（原版 Mosaic Information 面板）。
QString mosaicInfoHtml(const MosaicInfo &info, const MosaicParams &params,
                       const MosaicInfoView &view);

} // namespace algo
