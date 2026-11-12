#pragma once

#include "ui/ImageCanvas.h"

#include <QAbstractButton>
#include <QImage>
#include <QPointF>

class QEvent;
class QMouseEvent;
class QPaintEvent;

// 超分页对比画布：单图态走基类绘制（预览输入图）；拿到「原图 + 产物」进入对比态，
// 复刻 Upscayl v2.15.0（renderer/components/main-content/lens-view.tsx / slider-view.tsx）的两种视图：
//   滑块视图 = 竖直分割条，按住拖动分界，左原图右产物（Upscayl 用 react-compare-slider）；
//   透镜视图 = 光标处跟一个 48px 圆圈，下方浮出两块 192px 的 4× 放大镜（原图/产物各一块），
//              鼠标出图即隐。两块放大镜都以「原图自然尺寸 ×4」为基准换算 —— 任意倍率的产物都对得齐。
// 缩放/平移沿用基类的禁用配置（页面 setZoomEnabled(false)），对比态的鼠标事件在本类全权接管。
class CompareCanvas : public ImageCanvas
{
    Q_OBJECT

public:
    enum class View { Lens, Slider };

    explicit CompareCanvas(QWidget *parent = nullptr);

    // 单图态（无产物可比）：等同 setImage，并清掉对比态。
    void showSingle(const QImage &img);
    // 对比态：原图 + 产物（同宽高比、任意倍率）。
    void showCompare(const QImage &original, const QImage &upscaled);
    void setView(View view) { view_ = view; update(); }
    bool comparing() const { return !upscaled_.isNull(); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QRectF displayRect(const QImage &img) const;   // 贴边 contain（fitMargin = 0 的口径）
    void drawTag(QPainter &p, const QRectF &anchor, Qt::Alignment align,
                 const QString &text) const;
    void drawLensPanel(QPainter &p, const QRectF &panel, const QImage &img,
                       const QPointF &srcCenter, double srcHalf, const QString &label) const;

    QImage original_;
    QImage upscaled_;
    View view_ = View::Slider;      // Upscayl 出厂 viewType = "slider"（开关默认勾着）
    double divider_ = 0.5;          // 滑块视图分界（0..1，相对显示矩形）
    bool draggingDivider_ = false;
    QPointF lensPos_;
    bool lensInside_ = false;
};

// 两档小开关（Upscayl MORE_OPTIONS_DRAWER 里那枚 toggle 的样子）：胶囊底 + 白色圆钮。
// checked = 滑块视图（同 Upscayl：checked = viewType === "slider"）。
class ModeSwitch : public QAbstractButton
{
    Q_OBJECT

public:
    explicit ModeSwitch(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;
};
