#pragma once

#include <QDialog>
#include <QImage>
#include <QRect>
#include <QRectF>

class QLabel;
class QPushButton;
class ImageCanvas;

namespace idui {

// 交互照原版反汇编（CUT39.md）：初始框 = 200 屏幕像素宽 × 规格比例高、左上 (10,10)，放不下每次减 10 重算；框锁规格纵横比；确定时屏幕矩形 ÷ 缩放比例 → 图像坐标、按框比例反算下边界（bottom = t...
class FrameCutDialog : public QDialog
{
    Q_OBJECT

public:
    // aspect = 规格像素宽/高（>0）；initial 为空 ⇒ 按原版 200 屏幕像素规则现算。
    explicit FrameCutDialog(const QImage &image, double aspect,
                            const QRectF &initial = QRectF(), QWidget *parent = nullptr);

    // 图像坐标整数矩形（口径同原版：宽 = right − left + 1，右/下边界含在内）
    QRect cropRect() const;

    ImageCanvas *canvas() const { return canvas_; }

private:
    void syncZoom();

    QImage src_;
    double aspect_ = 1.0;
    ImageCanvas *canvas_ = nullptr;
    QLabel *zoomLbl_ = nullptr;
    QPushButton *okBtn_ = nullptr;
};

} // namespace idui
