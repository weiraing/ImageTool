#pragma once

#include <QImage>
#include <QLineF>
#include <QPolygonF>
#include <QRectF>
#include <QStringList>
#include <QVector>
#include <QWidget>

// 图片画布：滚轮缩放、拖拽平移、棋盘格透明背景、
// 可选四点橡皮筋（透视校正）与八点橡皮筋（裁切）编辑
class CanvasDropZone;

class ImageCanvas : public QWidget
{
    Q_OBJECT

public:
    enum class EditMode { None, Corners, Crop };
    enum class RulerUnit { None, Pixel, Mm, Cm, Inch };

    explicit ImageCanvas(QWidget *parent = nullptr);

    void setImage(const QImage &img);
    const QImage &image() const { return image_; }
    bool hasImage() const { return !image_.isNull(); }

    void setEditMode(EditMode mode);
    EditMode editMode() const { return editMode_; }

    void setQuad(const QPolygonF &quad);   // 图像坐标
    QPolygonF quad() const { return quad_; }
    void setCropRect(const QRectF &rect);  // 图像坐标
    QRectF cropRect() const { return crop_; }
    // 裁剪纵横比锁定（宽/高，<=0 自由）：证件照规格裁剪用 —— 拖动手柄时
    // 另一维自动跟随，角点手柄以对角为锚、边中点手柄沿中轴对称展开。
    void setCropAspect(double ratio) { cropAspect_ = ratio > 0 ? ratio : 0.0; }
    double cropAspect() const { return cropAspect_; }

    void setRulerUnit(RulerUnit unit);
    void setDpi(int dpi) { dpi_ = dpi; }
    // 滚轮缩放方向反转
    void setWheelReversed(bool on) { wheelReversed_ = on; }

    // 叠加层（**图像坐标**的线段）：马赛克页用它画「布局框架」——
    // 参考软件改参数时会在预览图上直接画出每一块镶元的格子。
    // 传空列表 = 不画；坐标按当前缩放/平移换算到屏幕，缩放拖动时自动跟着走。
    void setOverlayLines(const QVector<QLineF> &lines);
    void clearOverlayLines() { setOverlayLines({}); }
    const QVector<QLineF> &overlayLines() const { return overlay_; }

    void fitView();
    void zoomTo(double factor, const QPointF &anchorView = QPointF(-1, -1));
    double zoom() const { return zoom_; }

    // 空态入口的开关（默认开）。**结果画布**要关掉：文档漂白的「漂白结果」、证件照的
    // 「成品」那块地方装的是**产物**，摆一句「点击或拖入图片」是在邀请一个没有意义的动作。
    // 只有「输入侧」画布（原图 / 预览）才该给入口。
    void setDropZoneEnabled(bool on);

signals:
    void quadChanged(const QPolygonF &quad);
    void cropChanged(const QRectF &rect);
    void doubleClicked();
    // 空态那块「点击或拖入图片」被点了一下 → 页面去弹「打开图片」对话框
    // （画布不认识对话框，也不该认识；它只负责说「用户想放图进来」）
    void openRequested();
    // 文件被拖到空态那块上面 → 已展开目录、只留图片
    void filesDropped(const QStringList &paths);

protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    QPointF viewToImage(const QPointF &p) const;
    QPointF imageToView(const QPointF &p) const;
    int hitHandle(const QPointF &viewPos) const; // -1 无；四点模式 0..3；裁切 0..7
    QRectF imageRectView() const;
    // 比例锁定下的拖动修正：raw 是按自由裁剪得到的矩形，返回套进 cropAspect_ 的结果
    QRectF applyCropAspect(const QRectF &raw, int handle, const QPointF &dragImg) const;
    // 空态那块「点击或拖入图片」：懒建、居中、按有无图显隐（见 .cpp 里的说明）
    CanvasDropZone *dropZone();
    void layoutDropZone();
    void syncDropZone();

    QImage image_;
    EditMode editMode_ = EditMode::None;
    RulerUnit ruler_ = RulerUnit::None;
    int dpi_ = 96;
    bool fittedOnce_ = false;
    bool wheelReversed_ = false;
    bool dropZoneEnabled_ = true;   // 见 setDropZoneEnabled()

    double zoom_ = 1.0;
    QPointF offset_;            // 图像(0,0) 在视图中的位置
    bool userZoomed_ = false;   // 用户手动缩放过（此后容器变化不再自动适配）
    bool dragging_ = false;
    QPointF dragStart_;
    bool handleDrag_ = false;
    int dragHandle_ = -1;

    QPolygonF quad_;
    QRectF crop_;
    double cropAspect_ = 0.0;   // >0 时裁剪锁比例（宽/高）
    QVector<QLineF> overlay_;   // 图像坐标的叠加线段（布局框架）
    CanvasDropZone *dropZone_ = nullptr;   // 空态入口，懒建（见 dropZone()）
};
