#pragma once

#include <QColor>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QVector>
#include <QWidget>

class QPainter;
class QRubberBand;
class QShowEvent;
class CanvasDropZone;

// 编辑画布：图像显示 + 选区/绘制/文字/浏览四套交互（同一时间只启用一套，由当前工具决定）。
class EditCanvas : public QWidget
{
    Q_OBJECT

public:
    // 选区类工具。⚠️ 只能在末尾追加：枚举值 = selectGroup_ 的 id = 各 kSelectXxx 常量的序号。
    enum class SelectTool { Brush, Eraser, Rect, Polygon, Lasso, SmartPen };
    enum class DrawTool { None, Line, FreeLine, Rect, Ellipse, Arrow };
    enum class NavTool { None, Pan };
    // 非交互「模式」：裁剪取景 / 文字框选。两者都只有一个开关，不跟其它工具并存。
    enum class FrameMode { None, Crop, TextBox };

    explicit EditCanvas(QWidget *parent = nullptr);

    void setImage(const QImage &img);
    const QImage &image() const { return image_; }
    bool hasImage() const { return !image_.isNull(); }

    void setSelectTool(SelectTool t);
    SelectTool selectTool() const { return selectTool_; }
    void setDrawTool(DrawTool t);
    DrawTool drawTool() const { return drawTool_; }
    void setNavTool(NavTool t);
    // 「按住空格临时平移」——由页面在空格按下/松开时调用（见 EditPage::eventFilter）。
    // 与「移动」开关（NavTool::Pan）并存：空格优先、松手即退，不影响当前工具。
    void setSpacePan(bool on);
    // 记录并应用「当前工具该显示的光标」。空格临时平移期间只记不换（抓手优先）。
    // ⚠️ 页面切工具必须走这个入口，别直接 setCursor —— 否则松空格时恢复的是旧形状。
    void setIdleCursor(Qt::CursorShape s);
    void setCropping(bool on);
    void setTextBoxMode(bool on);

    void setBrushRadius(int r);
    int brushRadius() const { return brushRadius_; }

    void setDrawColor(const QColor &c);
    QColor drawColor() const { return drawColor_; }
    void setDrawWidth(int w);
    int drawWidth() const { return drawWidth_; }

    // 掩码 = 要抹掉的区域（Grayscale8，白 = 选中）。画布只在其上作画，不负责清空。
    void setMask(const QImage &mask);
    const QImage &mask() const { return mask_; }
    void clearMask();
    bool maskEmpty() const;
    void setMaskVisible(bool on);

    // ⚠️ 提示点不是文档状态（撤销栈里没有它），只是「下一次分割的提示」；进撤销栈的是分割出的选区。
    void setSmartPoints(const QVector<QPoint> &pts, const QVector<int> &labels);
    QVector<QPoint> smartPoints() const { return smartPts_; }
    QVector<int> smartLabels() const { return smartLabels_; }
    void clearSmartPoints();

    void fitView();
    void actualSize();
    void setZoom(double z);
    double zoom() const { return zoom_; }
    static constexpr double kMinZoom = 0.02;
    static constexpr double kMaxZoom = 3.0;

    void setCropRect(const QRectF &r);
    QRectF cropRect() const { return crop_; }

    QRectF textBox() const { return textBox_; }
    void clearTextBox();

    // 空态「点击或拖入图片」入口：CanvasDropZone 子控件，可点、可拖入、UIA 看得见。
    // ⚠️ 只有这块能弹「打开图片」对话框，画布本体的左键点空态不响应。
    CanvasDropZone *dropZone();   // 懒建（见 cpp 注释：别在 paintEvent 里建子控件）

    // 画布不保存已画完的形状：一笔画完即由页面落图进撤销栈（画完即落图，没有草稿表）。
    // 画布只实时预览拖动中的那一笔（paintLiveShape），松鼠标时报告新画完的一笔。
    struct Shape {
        DrawTool tool = DrawTool::Line;
        QPoint a, b;
        QVector<QPoint> points;
        QColor color = QColor(230, 30, 30);
        int width = 4;
    };
    Shape finishedShape() const;

signals:
    void maskChanged();
    // 一次选区操作**确定**了（松鼠标 / 双击闭合 / 框选落定）。与 maskChanged 的区别：
    // 后者在涂抹中每动一下都发；这个只在选区做完时发一次，页面据此记一步「选择」。
    void maskCommitted();
    // 智能笔的提示点变了 → 页面去跑一次分割。
    // ⚠️ 故意与 maskChanged/maskCommitted 分开：这里只是「有个新提示」，掩码还没产生。
    void smartPromptChanged();
    void cropRectChanged(const QRectF &r);
    void shapeFinished();
    void textBoxChanged(const QRectF &r);
    void zoomChanged(double zoom);
    void openRequested();
    void filesDropped(const QStringList &paths);

protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    // 各方法都直接画在传进来的 painter 上，不要在内部乱改 save/restore。
    void paintImage(QPainter &p, const QRectF &ir);
    void paintMaskOverlay(QPainter &p, const QRectF &ir);
    // 画笔拖动的高频路径：掩码只变了 bbox 一小块，叠加缓存只重铺这一块（图像坐标）。
    // 缓存还没建好/尺寸不符时什么都不做 —— 下一帧 paintMaskOverlay 走全量重建。
    void patchMaskOverlay(const QRect &imgRect);
    void paintSmartPoints(QPainter &p, const QRectF &ir);
    void paintLiveSelection(QPainter &p);
    void paintLiveShape(QPainter &p);
    void paintCropFrame(QPainter &p, const QRectF &ir);
    void paintTextBox(QPainter &p);

    QPointF viewToImage(const QPointF &p) const;
    QPointF imageToView(const QPointF &p) const;
    QRectF imageRectView() const;
    QPoint clampImagePt(const QPointF &p) const;
    int hitCropTarget(const QPointF &viewPos) const;
    void applyCropDrag(const QPointF &imgPos);
    void finishDrawing();
    // 空态块的显隐与摆位（口径同 `ImageCanvas`：空图才显示，随画布居中收缩）
    void layoutDropZone();
    void syncDropZone();

    QImage image_;
    QImage mask_;
    bool maskVisible_ = true;
    // 选区叠加的绘制缓存（12MP 图全量重建每帧 ~48MB）。脏标记由 maskChanged 信号置位
    QImage maskOverlay_;
    bool maskOverlayDirty_ = true;

    SelectTool selectTool_ = SelectTool::Brush;
    DrawTool drawTool_ = DrawTool::None;
    NavTool navTool_ = NavTool::None;

    int brushRadius_ = 18;
    QColor drawColor_ = QColor(230, 30, 30);
    int drawWidth_ = 4;

    double zoom_ = 1.0;
    QPointF offset_;
    bool userZoomed_ = false;
    bool panning_ = false;
    bool spacePan_ = false;
    Qt::CursorShape idleCursor_ = Qt::CrossCursor;
    QPointF dragStart_;

    bool painting_ = false;
    QPoint lastImgPt_;
    bool selectingRect_ = false;
    QPoint selectStart_;
    QPoint selectCur_;
    bool lassoActive_ = false;
    QVector<QPoint> lassoPts_;
    bool polygonActive_ = false;
    QVector<QPoint> polyPts_;

    QVector<QPoint> smartPts_;
    QVector<int> smartLabels_;

    bool drawing_ = false;
    QPoint drawStart_, drawCur_;
    QVector<QPoint> freePts_;

    bool cropping_ = false;
    QRectF crop_;
    int cropHandle_ = -1;
    bool cropDragging_ = false;
    QPointF cropDragStartImg_;
    // 按下那一刻的裁剪框。缩放类手柄不用它（直接从当前鼠标位置算边）。
    QRectF cropStartRect_;

    bool textBoxMode_ = false;
    QRectF textBox_;
    bool textDragging_ = false;
    QPointF textDragStartImg_;

    CanvasDropZone *dropZone_ = nullptr;
};
