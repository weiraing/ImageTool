#pragma once

#include "features/shape/ShapeCollage.h"

#include <QImage>
#include <QPointF>
#include <QSizeF>
#include <QVector>

QT_BEGIN_NAMESPACE
class QPainter;
QT_END_NAMESPACE

namespace shapeui {

// 「编辑」机件（复刻原版逐子图编辑）：持有引擎落位的**可变副本**，负责命中测试、拖动
// 显示口径两条线，别混：result = cleanImage()（无装饰，存盘走它）；display = cleanImage + 选中装饰
class ShapeTileEditor {
public:
    enum class Handle { Body = 0, Rotate, Resize, None };

    // 换 collage（创建完成 / 清空）。placements 为空 = 清空（编辑态一并退出）。
    // resolved / canvas / photoPx 必须来自引擎 Result 的同名字段 —— 重渲染要同一口径。
    void setCollage(const QVector<shapecollage::Placement> &placements,
                    const QVector<QImage> &thumbs, const shapecollage::Params &resolved,
                    const QSize &canvas, int photoPx);
    void clear();

    void setEditMode(bool on);
    bool editMode() const { return editMode_; }
    bool empty() const { return placements_.isEmpty(); }
    int selected() const { return selected_; }
    void clearSelection();
    void select(int index);

    // 行为门禁缝（tools/tileeditgate.cpp）：只读落位明细，把「命中/拖动/旋转/缩放」冻成确定性断言。
    const QVector<shapecollage::Placement> &placements() const { return placements_; }

    int hitTest(const QPointF &imgPos, qreal viewScale, Handle *handle = nullptr) const;

    void beginDrag(const QPointF &imgPos, Handle handle);
    void dragTo(const QPointF &imgPos);
    void endDrag();
    bool dragging() const { return dragging_; }

    // 当前显示图（可能含选中装饰）。decorated=false 时等价 cleanImage 的快捷路径。
    QImage displayImage(qreal viewScale) const;
    QImage cleanImage() const;

private:
    QPolygonF tilePolygon(int index) const;
    QPointF rotateHandleCenter(int index, qreal viewScale) const;
    QPointF resizeHandleCenter(int index) const;
    void drawDecoration(QPainter &p, qreal viewScale) const;

    QVector<shapecollage::Placement> placements_;
    QVector<QImage> thumbs_;
    shapecollage::Params resolved_;
    QSize canvas_;
    int photoPx_ = 0;

    bool editMode_ = false;
    int selected_ = -1;

    bool dragging_ = false;
    Handle dragHandle_ = Handle::None;
    QPointF grabOffset_;
    double rotateStart_ = 0;
    double rotateCursor0_ = 0;
    QSizeF resizeStart_ = {0, 0};
    double resizeDist0_ = 0;
    QImage dragBase_;

    // cleanImage 缓存：placements 没变不重渲（拖动每帧只走轻量合成）
    mutable QImage clean_;
    mutable bool cleanDirty_ = true;
};

} // namespace shapeui
