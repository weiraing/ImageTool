#pragma once

#include <QColor>
#include <QCursor>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QVector>
#include <QWidget>

class QPainter;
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
    // 选区工具传自绘位图光标（selectCursor），形状枚举仍可直接传（隐式转换）。
    void setIdleCursor(const QCursor &c);
    // 掩码涂刷总开关：关掉时选区工具不再响应鼠标（平移/缩放仍可用）。
    void setMaskEditing(bool on);
    bool maskEditing() const { return maskEditing_; }
    void setCropping(bool on);
    void setTextBoxMode(bool on);

    void setBrushRadius(int r);
    int brushRadius() const { return brushRadius_; }

    void setDrawColor(const QColor &c);
    void setDrawWidth(int w);

    // 掩码 = 要抹掉的区域（Grayscale8，白 = 选中）。画布只在其上作画，不负责清空。
    void setMask(const QImage &mask);
    const QImage &mask() const { return mask_; }
    void clearMask();
    bool maskEmpty() const;
    void setMaskVisible(bool on);
    // 掩码叠加的着色（叠加透明度不变）。抹除页语义 = 红（要抹掉）；内容感知缩放页
    // 用它区分「保护层（绿）/移除层（红）」两层掩码。⚠️ 只改色不改语义：白 = 选中恒成立。
    void setMaskTint(const QColor &c);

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
    // 只有在框外重新拖成一个有效新框时发；拖手柄 / 整框平移 / 误触都不算。
    void cropNewDrawFinished();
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
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    // ═══ 绘制层：paintEvent 按叠放次序调用；各方法直接画在传入的 painter 上 ═══
    // （选区相关三层的实现在 EditCanvasSelect.cpp，其余在本分片 Paint.cpp。）
    void paintImage(QPainter &p, const QRectF &ir);
    void paintMaskOverlay(QPainter &p, const QRectF &ir);
    // 画笔拖动的高频路径：掩码只变了 bbox 一小块，叠加缓存只重铺这一块（图像坐标）。
    // 缓存还没建好/尺寸不符时什么都不做 —— 下一帧 paintMaskOverlay 走全量重建。
    void patchMaskOverlay(const QRect &imgRect);
    // 智能笔提示点（正/负）。实现在 EditCanvasSelect.cpp。
    void paintSmartPoints(QPainter &p, const QRectF &ir);
    // 进行中选区预览（矩形/套索/多边形 + 起点盘）。实现在 EditCanvasSelect.cpp。
    void paintLiveSelection(QPainter &p);
    // 画笔/橡皮的圆环光标（细线圆=笔刷半径预览，颜色与选区叠加一致 + 中心记号）。
    // 实现在 EditCanvasSelect.cpp。
    void paintBrushCursor(QPainter &p);
    void paintLiveShape(QPainter &p);
    void paintCropFrame(QPainter &p, const QRectF &ir);
    void paintTextBox(QPainter &p);

    // ═══ 选区工具层：交互与光标（实现在 EditCanvasSelect.cpp）═══
    // 按下分发（含智能笔正/负点；返回 false = 未接管，交给裁剪/文字/绘制）。
    bool pressSelectTool(QMouseEvent *event);
    // 移动分发：涂抹 / 矩形拖拽 / 套索轨迹 / 多边形橡皮筋 / 圆环悬停。
    bool moveSelectTool(QMouseEvent *event, const QPointF &ip, const QPoint &pt);
    // 松开分发：涂抹提交 / 矩形落定 / 套索待定。
    bool releaseSelectTool(QMouseEvent *event);
    // 键盘：多边形 Backspace 退点 / Enter 确认 / Esc 取消。
    bool keySelectTool(QKeyEvent *event);
    // 套索/多边形共用的落掩码收口：≥3 点填掩码 + 局部重铺 + 双信号。
    bool commitMaskPolygon(const QVector<QPoint> &pts);
    // 多边形闭合（点回起点 / 双击 / Enter 共用）。
    void finishPolygon();
    // 套索闭合（回起点入圈自动 / 再次单击）。
    void finishLasso();
    // 光标进入起点圆盘（浅灰）半径时自动确认选区（≥3 点才生效）。
    void maybeSnapClose();
    // 各工具的工作区光标工厂（每个光标只造一次）。
    static QCursor selectCursorFor(SelectTool tool);
    // 光标贴身绘制（圆环/轨迹/起点盘）的局部重铺：只刷「上次区域 ∪ 本次区域」，
    // 移入移出工作区时圆环才跟手（整幅重刷会滞后一截，边界上看起来就是切换不流畅）。
    void updateCursorRect(const QRect &r);
    QRect brushRingRect(const QPointF &imgPt) const;   // 圆环光标的绘制区域（控件坐标）
    QRect livePreviewRect() const;                     // 进行中预览（路径/盘/橡皮筋）的区域

    // ═══ 视图数学：唯一的坐标换算口径，别各自写一遍 ═══
    QPointF viewToImage(const QPointF &p) const;
    QPointF imageToView(const QPointF &p) const;
    QRectF imageRectView() const;
    QPoint clampImagePt(const QPointF &p) const;
    // 视口点是否落在图片本身 —— 图片周围的灰色工作区不算（选区工具只认图片）。
    bool hitImage(const QPointF &viewPos) const;

    // ═══ 裁剪取景 ═══
    int hitCropTarget(const QPointF &viewPos) const;
    void applyCropDrag(const QPointF &imgPos);
    void finishDrawing();

    // ═══ 空态块 ═══
    // 显隐与摆位（口径同 `ImageCanvas`：空图才显示，随画布居中收缩）
    void layoutDropZone();
    void syncDropZone();

    QImage image_;
    QImage mask_;
    // 掩码叠加与画笔圆环光标的着色（出厂 = 选区红）。默认值与原硬编码一致（255,60,60）。
    QColor maskTint_ = QColor(255, 60, 60);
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
    QCursor idleCursor_ = Qt::CrossCursor;
    bool maskEditing_ = true;
    QPointF dragStart_;

    bool painting_ = false;
    QPoint lastImgPt_;
    bool selectingRect_ = false;
    QPoint selectStart_;
    QPoint selectCur_;
    bool lassoActive_ = false;
    QVector<QPoint> lassoPts_;
    // 轨迹曾离开起点圆盘 —— 回起点自动闭合的前置条件，防止刚定起点就抖动误闭合。
    bool lassoLeftStart_ = false;
    bool polygonActive_ = false;
    QVector<QPoint> polyPts_;
    bool polygonLeftStart_ = false;

    // 画笔/橡皮的「圆环光标」悬停位（隐藏系统光标，画布内画与选区同色的细线圆）。
    // ⚠️ 存**未夹取**的图像坐标：出图片区仍在工作区时圆环要继续跟随，而不是钉在图边。
    bool brushHoverSeen_ = false;
    QPointF brushHoverPt_;
    // 上次贴身绘制的区域（控件坐标；无效 = 没画过/刚整幅刷过）。
    QRect cursorLastRect_;

    QVector<QPoint> smartPts_;
    QVector<int> smartLabels_;

    bool drawing_ = false;
    QPoint drawStart_, drawCur_;
    QVector<QPoint> freePts_;

    bool cropping_ = false;
    QRectF crop_;
    int cropHandle_ = -1;
    bool cropDragging_ = false;
    // 框外拖新框进行中：老框在按下瞬间就被替换，松手时退化则回退到按下时的框。
    bool cropDrawingNew_ = false;
    QPointF cropDragStartImg_;
    // 按下那一刻的裁剪框。缩放类手柄不用它（直接从当前鼠标位置算边）。
    QRectF cropStartRect_;

    bool textBoxMode_ = false;
    QRectF textBox_;
    bool textDragging_ = false;
    QPointF textDragStartImg_;

    CanvasDropZone *dropZone_ = nullptr;
};
