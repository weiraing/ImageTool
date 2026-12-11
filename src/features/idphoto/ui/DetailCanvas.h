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
    // 只有 BackEditDialog 打开；其它共用本画布的对话框渲染逐像素不变。
    void setImageFrame(bool on) { imageFrame_ = on; update(); }
    bool imageFrame() const { return imageFrame_; }
    // 像素风缩放（BackEdit 连续缩放用）：放大走 FastTransformation（最近邻块状感，原版口径），
    // 缩小时仍平滑抗锯齿（大图贴合窗口需要）。其余对话框保持默认（恒平滑）。
    void setPixelated(bool on) { pixelated_ = on; update(); }

    // ⚠️ onDrag 只在「左键仍按着」时触发；onRelease 在松开 / 拖出画布时各触发一次。
    std::function<void(const QPointF &)> onPick;
    std::function<void(const QPointF &)> onDrag;
    std::function<void()> onRelease;
    std::function<void(int)> onRadiusChanged;
    // 滚轮+空格 = 缩放（BackEditDialog 口径，替代原版 RG_Zoom 固定档位钮）：
    // spaceDown 探针由对话框注入（Win32 GetKeyState 实时查询，门禁可注入替身），置空 = 无缩放手势；
    // 触发时画布吞掉滚轮事件（不透传给滚动区），onZoomRequest(±1 档, 光标画布坐标) 交对话框
    // setZoom —— 光标位用于「以指针为锚」的缩放（指针下的内容保持原地）。
    std::function<bool()> spaceDown;
    std::function<void(int, const QPointF &)> onZoomRequest;
    // 平移手势（高倍缩放看边缘）：中键拖动或空格+左键拖动，参数 = 视口滚动增量（像素）。
    // 画布只报增量，滚动条归外层 QScrollArea；未接回调时中键/空格拖动无副作用。
    std::function<void(const QPointF &)> onPanRequest;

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
    void updateCursor();
    QPointF toImage(const QPointF &widgetPos) const;

    QImage img_;
    QRectF dst_;
    int radius_ = 5;
    int radiusMax_ = 50;
    bool imageFrame_ = false;
    bool pixelated_ = false;
    bool hover_ = false;
    QPointF lastImgPos_;
    bool dragging_ = false;
    bool panning_ = false;
    QPointF panLastGlobal_;
};

} // namespace idui
