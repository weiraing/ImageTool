#pragma once

// 马赛克「蒙板」的**纯逻辑**层 —— 尺寸分析 / 缓存判据 / 按钮文案。放算法层（不含 QWidget）。
// 选图与三个缓存成员、套回控件留在页面。

#include <QCoreApplication>
#include <QImage>
#include <QSize>
#include <QString>

namespace algo {

struct MosaicMaskStats {
    int regions = 0;
    QSize maxRegion;
};

// 蒙板尺寸分析（逐字搬自 analyzeMaskStats 核心）：按画布尺寸 out 做连通同色区域分割，
// 返回**色块数**与**最大色块**尺寸；空蒙板/空画布 ⇒ 全零。分割是 O(画布像素) 的，别挂在
MosaicMaskStats mosaicMaskStats(const QImage &mask, const QSize &out);

// 「要不要重跑分割」的判据：口径 = 画布尺寸，只有真的变了才重算。
bool mosaicMaskNeedsAnalyze(const QSize &analyzedFor, const QSize &out);

// 「要不要重读蒙板图」的判据：路径没变就复用已读的图（改路径才重读磁盘）。
bool mosaicMaskNeedsReload(const QString &loadedPath, const QString &maskPath);

struct MosaicMaskButtonView {
    QString text;
    QString tooltip;
};

MosaicMaskButtonView mosaicMaskButtonView(const QString &maskPath, bool hasImage,
                                          const QSize &maskSize, int regions,
                                          const QString &idleTip);

} // namespace algo
