#pragma once

#include <QImage>
#include <QPointF>
#include <QWidget>

#include <functional>

namespace idui {

// 斑点魔术擦 / 精细橡皮擦两个对话框共用的画布：等比缩放显示 + 点击/拖动回调 + 滚轮调半径 + 圆刷光标。
// 故意不用 Q_OBJECT（std::function 回调，免 moc）；对话框自己持有编辑栈（列表式撤销），本类只管「显示哪张图、点在哪」。
class BrushCanvas : public QWidget
{
public:
    explicit BrushCanvas(QWidget *parent = nullptr);

    void setImage(const QImage &img);
    void setRadius(int r);
    int radius() const { return radius_; }
    // 半径上限（默认 50 = TFRM_STAIN/RUBBER 滚轮上限；TFRM_BACK 的 BackRubber 上限 100，
    // 常量出自 FormMouseWheelDown 的 eax := 100 ⇒ 该对话框构造时改成 100）。下限恒为 2。
    void setRadiusMax(int r);
    // 画布上的图相对「半径所属坐标系」的放大倍数：BackEditDialog 挂的是 zoomNearest 后的图
    void setBrushScale(double s) { brushScale_ = s; }
    // 只有 BackEditDialog 打开；其它共用本画布的对话框渲染逐像素不变。
    void setImageFrame(bool on) { imageFrame_ = on; update(); }
    bool imageFrame() const { return imageFrame_; }

    // ⚠️ onDrag 只在「左键仍按着」时触发；onRelease 在松开 / 拖出画布时各触发一次。
    std::function<void(const QPointF &)> onPick;
    std::function<void(const QPointF &)> onDrag;
    std::function<void()> onRelease;
    std::function<void(int)> onRadiusChanged;

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void enterEvent(QEnterEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    void finishDrag();
    QPointF toImage(const QPointF &widgetPos) const;

    QImage img_;
    QRectF dst_;
    int radius_ = 5;
    int radiusMax_ = 50;
    double brushScale_ = 1.0;
    bool imageFrame_ = false;
    bool hover_ = false;
    QPointF lastImgPos_;
    bool dragging_ = false;
};

} // namespace idui
