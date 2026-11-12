#pragma once

#include <QImage>
#include <QRectF>
#include <QSize>
#include <QRgb>

namespace algo {

// 纯色背景抠图（证照之星「抠图」的复刻，经典非 AI 路线）。
struct MattingParams {
    int tolerance = 40;
    int edgeFeather = 2;
    int maskShift = 0;
};

QImage cutoutColorKey(const QImage &src, const MattingParams &p);

// 图内已含 sigmoid），设备 "dml"（不可用自动回退 CPU）。输出 ARGB32：RGB = 原图像素、alpha = matte
QImage aiMatteFor(const QImage &src, QString *err = nullptr);
// AI 抠图可用性：返回缺失原因（空 = 可用）。运行时 dll / 模型文件两项。
QStringList aiMatteMissing();

QImage compositeOnColor(const QImage &cutout, QRgb color);
QImage compositeOnImage(const QImage &cutout, const QImage &background);
QImage gradientBackground(const QSize &size, QRgb top, QRgb bottom, bool horizontal = false);

// 头部不可信时返回空矩形，调用方回退居中默认框。
QRectF estimateHeadCrop(const QImage &src, const QSize &outPx, int facePx, int headPx);

} // namespace algo
