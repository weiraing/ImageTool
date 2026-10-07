#pragma once

#include <QImage>
#include <QPolygonF>

namespace algo {

// 四角检测参数
//   fast  : 快速模式——先把图缩到 480px 内用最近邻采样，速度优先；否则缩到 960px 平滑采样
//   sigma : 检测前的平滑强度（对应参考软件的 ConersDetectSigma），
//           越大越抗纸张纹理/噪点干扰，越小越能保留细微边界。范围 0.5..3.0
struct DetectOptions {
    bool fast = true;
    double sigma = 1.8;
};

// 自动检测文档四角（按 左上/右上/右下/左下 顺序返回原图像素坐标）。
// 失败返回空多边形。
QPolygonF detectCorners(const QImage &src, const DetectOptions &opt = DetectOptions());

// 四点透视校正：将 srcQuad 区域校正为单位矩形（再按目标尺寸放大）
QImage perspectiveCorrect(const QImage &src, const QPolygonF &srcQuad);

// 裁切（rect 规范化后取交集）
QImage cropRect(const QImage &src, const QRectF &rect);

// 留白裁切：保持原图尺寸，只把 rect 之外的部分涂成 bg（对应「裁边留白」模式）
QImage cropRectLeaveBlank(const QImage &src, const QRectF &rect, QRgb bg = qRgb(255, 255, 255));

}
