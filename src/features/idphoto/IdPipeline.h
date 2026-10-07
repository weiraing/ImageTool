#pragma once

#include "features/idphoto/IdAdjust.h"
#include "features/idphoto/IdMatting.h"

#include <QImage>
#include <QSize>
#include <QRgb>
#include <QString>

namespace algo {

// 背景种类（与 IdPhotoPage 的「背景」下拉一一对应，userData 存本枚举的 int 值）
enum class IdBgKind { Color, Gradient, Image };

struct BgParams {
    IdBgKind kind = IdBgKind::Color;
    QRgb color = qRgb(255, 255, 255);
    QRgb color2 = qRgb(219, 233, 248);   // 渐变的另一端
    bool horizontal = false;
    QString imagePath;                    // kind == Image 时用
};

// 证件照完整流水线的唯一真源：预览、保存、coretest 都走这一个入口，
// 改任何一步只改这里（与马赛克 buildMosaic / 文档漂白 DocPipeline 同一约定）。
// cropped：已按规格比例裁好、未缩放的原图局部。
// mattingApplied（可空）：返回是否真的抠了图 —— 容差拉满触发兜底或开关关闭时为 false，
// 界面据此提示「背景未抠净」。
struct IdPhotoParams {
    QSize outPx;              // 成品像素（specPixelSize）
    bool mattingOn = true;    // 关掉则原样铺底（不抠图）
    MattingParams matting;
    BgParams bg;
    AdjustParams adjust;
};

QImage runIdPipeline(const QImage &cropped, const IdPhotoParams &p,
                     bool *mattingApplied = nullptr);

} // namespace algo
