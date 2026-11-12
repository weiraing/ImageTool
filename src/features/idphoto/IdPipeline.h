#pragma once

#include "features/idphoto/IdAdjust.h"
#include "features/idphoto/IdMatting.h"
#include "features/idphoto/IdSkin.h"

#include <QImage>
#include <QSize>
#include <QRgb>
#include <QString>
#include <QVector>

namespace algo {

// 背景种类（与 IdPhotoPage 的「背景」下拉一一对应，userData 存本枚举的 int 值）
enum class IdBgKind { Color, Gradient, Image };

struct BgParams {
    IdBgKind kind = IdBgKind::Color;
    QRgb color = qRgb(255, 255, 255);
    QRgb color2 = qRgb(219, 233, 248);
    bool horizontal = false;
    QString imagePath;
};

// 证件照完整流水线的唯一真源：预览、保存、coretest 都走这一个入口，改任何一步只改这里（与马赛克/文档漂白同一约定）。
// cropped：已按规格比例裁好、未缩放的原图局部。mattingApplied（可空）：是否真的抠了图 —— 容差拉满触发兜底或开关关闭时为 false，界面据此提示「背景未抠净」。
struct IdPhotoParams {
    QSize outPx;
    bool mattingOn = true;
    // AI 抠图（原版 ComBack 口径）：开且 aiMatte 非空时，抠图步用 AI matte 替代泛洪；
    // aiMatte 为空则回退泛洪。matte 层 ARGB32（RGB=原图像素、alpha=matte），页面缓存/供给。
    bool aiMatting = false;
    QImage aiMatte;
    MattingParams matting;
    BgParams bg;
    AdjustParams adjust;
    // 肤色优化（复刻 TFRM_COLOR + TFRM_SKINREGION，见 IdSkin.h）：目标肤色（仅 RGB 是真源，Lab 恒由 rgbToLab 派生）
    SkinParams skinTarget;
    QVector<QPolygonF> skinRegions;
};

QImage runIdPipeline(const QImage &cropped, const IdPhotoParams &p,
                     bool *mattingApplied = nullptr);

} // namespace algo
