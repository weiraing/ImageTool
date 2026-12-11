#pragma once

#include <QColor>
#include <QImage>
#include <QLineF>
#include <QPolygonF>
#include <QRectF>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "ui/Theme.h"

class CanvasDropZone;

class ImageCanvas : public QWidget
{
    Q_OBJECT

public:
    enum class EditMode { None, Corners, Crop, Rotate, QuadCrop };

    explicit ImageCanvas(QWidget *parent = nullptr);

    void setImage(const QImage &img);
    const QImage &image() const { return image_; }
    bool hasImage() const { return !image_.isNull(); }

    void setEditMode(EditMode mode);
    EditMode editMode() const { return editMode_; }

    void enterRotateMode(double maxAngle = 45);
    void exitRotateMode(bool commit);
    bool inRotateMode() const { return editMode_ == EditMode::Rotate; }
    double rotateAngle() const { return rotAngle_; }


    void setQuad(const QPolygonF &quad);
    QPolygonF quad() const { return quad_; }
    void setCropRect(const QRectF &rect);
    QRectF cropRect() const { return crop_; }
    // 裁剪纵横比锁定（宽/高，<=0 自由）：证件照规格裁剪用 —— 拖动手柄时
    void setCropAspect(double ratio) { cropAspect_ = ratio > 0 ? ratio : 0.0; }
    double cropAspect() const { return cropAspect_; }

    void setOverlayLines(const QVector<QLineF> &lines, const QColor &color);
    void clearOverlayLines() { setOverlayLines({}, theme::kOverlayGrid); }
    const QVector<QLineF> &overlayLines() const { return overlay_; }

    void fitView();
    void zoomTo(double factor, const QPointF &anchorView = QPointF(-1, -1));
    double zoom() const { return zoom_; }

    // 「适应窗口」四周留白总量（逻辑像素），出厂 24（每边 12：手写模拟要求纸长边靠近边界）。
    static constexpr double kFitMarginDefault = 24.0;
    void setFitMargin(double px);

    // ⚠️ fitView() 是自动取景不是用户缩放，不受此开关限制。
    void setZoomEnabled(bool on);
    bool zoomEnabled() const { return zoomEnabled_; }

    // 默认 = 绝对倍率 [0.02, 40]；setFitRelativeZoom 改成「适应窗口倍率 × 因子」，每次取值现算（不缓存）。
    // ⚠️ 相对模式下 zoomTo() 缩到下限会自动回中（见 .cpp）—— 下限就是「整页取景」，纸拖出画布就不叫整页了。
    void setFitRelativeZoom(double minFactor, double maxFactor);
    bool fitRelativeZoom() const { return fitRelative_; }
    // 「取景两端」（证件照预览）：下限 = 适应窗口（整图在画布内，最长边贴边）、上限 = 填满窗口（最短边贴边）。
    // ⚠️ 上限不能写成固定因子（两取景比值 = 画布宽高比 ÷ 图像宽高比，只能按取景定义现算）；要固定倍数用 setFitRelativeZoom。
    void setFitToCoverZoomRange();
    bool coverMaxZoom() const { return coverMax_; }
    double minZoom() const;
    double maxZoom() const;

    // 空态入口的开关（默认开）。结果画布要关掉 —— 产物画布摆「点击或拖入图片」是无意义的邀请；
    // 只有输入侧画布（原图/预览）才该给入口。
    void setDropZoneEnabled(bool on);

    // 画布只负责「画像素 + 发信号」；笔迹的持久化（记进页面遮罩/落盘语义）由页面接 brushStroke 做。
    void setBrushMode(bool on);
    bool brushMode() const { return brushMode_; }
    void setBrushRadius(int px);
    int brushRadius() const { return brushRadius_; }
    // 笔刷颜色（docclean 白笔、抠图编辑的透明空操作等）。
    void setBrushColor(const QColor &c) { brushColor_ = c; }
    // 半径调节范围（图像像素）：橡皮 2..300（用户口径）。
    static constexpr int kBrushRadiusMin = 2;
    static constexpr int kBrushRadiusMax = 300;

signals:
    void cropChanged(const QRectF &rect);
    // QuadCrop 模式下按 Enter：页面据此走与「确认裁剪」按钮同一条管线（文档漂白页在用）。
    void cropConfirmed();
    void doubleClicked();
    void rotateFinished(double degrees);
    // 缩放倍率变化；只在 zoomTo()/fitView()/setImage() 真正改到 zoom_ 后发一次。
    void zoomChanged(double factor);
    void openRequested();
    void filesDropped(const QStringList &paths);
    void brushStroke(const QPointF &from, const QPointF &to);
    void brushRadiusChanged(int px);

public:
    // 坐标换算（视图像素 ↔ 图像像素），公开给页面级交互用（如 ShapePage 的子图命中/拖动）。
    // ⚠️ 不是信号，必须落在 signals: 段之外 —— 否则 moc 生成同名发射函数与 .cpp 真身多重定义（踩过）。
    QPointF viewToImage(const QPointF &p) const;
    QPointF imageToView(const QPointF &p) const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    // 「适应窗口」的倍率：整张图放进画布（四周留 kFitMargin）。只算，不改任何状态 ——
    // 相对缩放下限要拿它现算，所以不能只存在于 fitView() 里。
    double fitZoom() const;
    // 「填满窗口」的倍率：图像最短的一边正好贴合预览两边（另一维溢出）。同样只算、
    // 不扣 fitMargin_ —— 那个留白是「整张图放进画布」的口径，填满的定义就是压到边界上。
    double coverZoom() const;
    void clampZoomIntoRange();
    QPointF centeredOffset() const;
    int hitHandle(const QPointF &viewPos) const;
    // ⚠️ 角优先于边、边优先于框内 —— 贴着框线的那圈像素要归「拖边」而不是「移框」。
    int hitQuadHandle(const QPointF &viewPos) const;
    // quad_ 的视图坐标副本（边光标按屏幕方向挑上下/左右箭头，斜框也正确）。
    QPolygonF quadView() const;
    QRectF imageRectView() const;
    // 裁剪框整体拖动：视图点是否落在框内部（手柄优先级更高，见 mousePressEvent）。
    // 只在 EditMode::Crop 且框非空时有意义；Corners 模式不参与（框内按下仍是平移整图）。
    bool inCropRect(const QPointF &viewPos) const;
    // 比例锁定下的拖动修正：raw 是按自由裁剪得到的矩形，返回套进 cropAspect_ 的结果
    QRectF applyCropAspect(const QRectF &raw, int handle, const QPointF &dragImg) const;
    CanvasDropZone *dropZone();
    void layoutDropZone();
    void syncDropZone();

    QImage image_;
    double rotAngle_ = 0.0;
    double rotMax_ = 45.0;
    bool rotating_ = false;
    double rotPressTheta_ = 0.0;
    double rotPressAngle_ = 0.0;
    QPointF rotCursor_;
    EditMode editMode_ = EditMode::None;
    bool fittedOnce_ = false;
    bool dropZoneEnabled_ = true;
    bool zoomEnabled_ = true;

    double zoom_ = 1.0;
    QPointF offset_;
    bool userZoomed_ = false;   // 用户手动缩放过（此后容器变化不再自动适配）
    double fitMargin_ = kFitMarginDefault;
    bool fitRelative_ = false;
    double fitMinFactor_ = 1.0;
    double fitMaxFactor_ = 1.0;
    bool coverMax_ = false;     // 上限 = 填满窗口（见 setFitToCoverZoomRange），优先级高于 fitMaxFactor_
    bool dragging_ = false;
    QPointF dragStart_;
    bool handleDrag_ = false;
    int dragHandle_ = -1;
    // 裁剪框整体平移：按下点在框内（非手柄）时置位；平移量按图像坐标算，钳回范围（同 keyPressEvent）。
    // ⚠️ 每帧都从 cropDragOrigin_（按下时的框）平移而非上一帧 crop_ —— 否则基准不匹配会逐帧复合放大。
    bool cropDrag_ = false;
    QPointF cropDragStart_;
    QRectF cropDragOrigin_;

    // ⚠️ 每帧都从按下时的 quadDragOrigin_ 重算，别用上一帧 quad_ 累积（会逐帧复合漂移）。
    int quadDragKind_ = -1;
    QPointF quadDragStart_;
    QPolygonF quadDragOrigin_;

protected:
    bool brushMode_ = false;
    bool brushDown_ = false;
    int brushRadius_ = 30;
    QColor brushColor_ = Qt::white;
    QPointF brushLastImg_;
    QPointF brushPos_;
    bool brushInside_ = false;
    QImage &imageRef() { return image_; }   // 子类就地改像素（抠图编辑的 alpha 写回）
    void paintBrushSegment(const QPointF &fromImg, const QPointF &toImg);

private:

    QPolygonF quad_;
    QRectF crop_;
    double cropAspect_ = 0.0;   // >0 时裁剪锁比例（宽/高）
    QVector<QLineF> overlay_;
    QColor overlayColor_ = theme::kOverlayGrid;
    CanvasDropZone *dropZone_ = nullptr;
};
