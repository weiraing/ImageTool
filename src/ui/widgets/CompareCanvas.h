#pragma once

#include "ui/ImageCanvas.h"

#include <QImage>
#include <QPointF>
#include <QVector>

class QEvent;
class QMouseEvent;
class QPainter;
class QPaintEvent;
class QResizeEvent;
class QWheelEvent;

// 超分页对比画布：单图态走基类绘制（预览输入图）；拿到「原图 + 产物」进入对比态，
// 复刻 Upscayl v2.15.0（renderer/components/main-content/lens-view.tsx / slider-view.tsx）的两种视图：
//   滑块视图 = 竖直分割条，按住拖动分界，左原图右产物（Upscayl 用 react-compare-slider）；
//   分屏视图 = 左半 contain 原图、右半 contain 产物，中缝一条分界线（bgsub 的 side-by-side 口径）。
//   透镜视图 = 光标处跟一个 48px 圆圈，下方浮出两块 192px 的 4× 放大镜（原图/产物各一块），
//              鼠标出图即隐。两块放大镜都以「原图自然尺寸 ×4」为基准换算 —— 任意倍率的产物都对得齐。
// 缩放/平移沿用基类的禁用配置（页面 setZoomEnabled(false)），对比态的鼠标事件在本类全权接管。
class CompareCanvas : public ImageCanvas
{
    Q_OBJECT

public:
    enum class View { Lens, Slider, Side };
    // bgsub 网站编辑口径：擦除 = 该处蒙版挖空；复原 = 从原图取像素铺回（全不透明）。
    enum class EditMethod { Erase, Restore };
    // 编辑形状：圆 / 方是笔刷（半径 = 尺寸滑杆）；智能笔 = 点一下按点中的主体整块处理。
    // 分割由页面拿 models/sam/ 异步跑（smartPenTriggered → applyEditRegion），画布只管落点和落图。
    enum class EditShape { Circle, Square, SmartPen };

    // 笔刷尺寸按屏幕像素（bgsub 网站同款 4..63），落到图像上按 zoom 换算。
    static constexpr int kEditRadiusMin = 4;
    static constexpr int kEditRadiusMax = 63;
    static constexpr int kEditRadiusDefault = 20;
    // 撤销栈深度（bgsub 网站 maxHistorySize = 8）。
    static constexpr int kEditHistoryMax = 8;
    // 掩膜红色叠加的不透明度默认值（bgsub 网站 editMaskTransparency = 0.2）。
    static constexpr double kEditMaskAlphaDefault = 0.2;

    explicit CompareCanvas(QWidget *parent = nullptr);

    // 单图态（无产物可比）：等同 setImage，并清掉对比态。
    void showSingle(const QImage &img);
    // 对比态：原图 + 产物（同宽高比、任意倍率）。
    void showCompare(const QImage &original, const QImage &upscaled);
    void setView(View view);
    View view() const { return view_; }
    bool comparing() const { return !upscaled_.isNull(); }
    // 分屏视图的同步平移量（屏幕像素，两半共用）：放大后拖图查看其它区域。
    QPointF sidePan() const { return sidePan_; }
    bool canSidePan() const;
    // 对比态滚轮缩放的相对倍率（1 = 适应窗口）；换图/关预览归 1，单图态用基类 zoom_。
    double viewZoom() const { return viewZoom_; }

    // 编辑态：画布只显示抠图产物，笔刷直接改它的 alpha（擦除/复原）。
    // source = 原图：既是「复原」的像素源（bgsub 的 srcImage），也是掩膜红色叠加的底图。
    void enterEdit(const QImage &result, const QImage &source = QImage());
    void exitEdit();
    bool editing() const { return editMode_; }
    QImage editedResult() const { return editMode_ ? image() : QImage(); }
    void setEditMethod(EditMethod m) { editMethod_ = m; }
    void setEditShape(EditShape s);
    void setEditMaskView(bool on);
    bool editMaskView() const { return editMask_; }
    // 掩膜 = 原图铺底 + 红色半透明叠加（0..1，bgsub 网站同款）。
    void setEditMaskTransparency(double t);
    // 笔刷半径（屏幕像素口径）。
    void setEditBrushRadius(int screenPx);
    int editBrushRadius() const { return editScreenRadius_; }
    // 抠图背景（对比态/编辑态共用）：无效色 = 棋盘格，darkChecker 选深色格；
    // 有效色垫在产物 alpha 下面。保存时是否合成由页面按 backdrop().isValid() 决定。
    void setMattingBackdrop(const QColor &c, bool darkChecker = false)
    {
        backdrop_ = c;
        darkChecker_ = c.isValid() ? false : darkChecker;
        update();
    }
    QColor mattingBackdrop() const { return backdrop_; }
    bool usingDarkMattingChecker() const { return !backdrop_.isValid() && darkChecker_; }

    // 撤销/重做（bgsub 网站 8 步历史）。UI 三钮在预览标题行（撤销/重做/确定）。
    bool canUndoEdit() const;
    bool canRedoEdit() const;
    void undoEdit();
    void redoEdit();

    // ---- 智能笔（形状第三档）：画布管落点与落图，分割在页面 ----
    // 一次点提示：pts 与 labels 等长，label 1 = 正点（要这个）/ 0 = 负点（不要这个）。
    struct SmartPrompt {
        QVector<QPoint> pts;
        QVector<int> labels;
        int target = -1;   // 负点重算时被替换的那一步下标；-1 = 新开一步
        int index = 0;     // 落点时的撤销指针：结果回来时它没变才算数（变了 = 等结果期间撤销/重做/涂过）
        // 落点时的编辑方法：分割要跑一会儿，期间切了擦除/复原不能改这一步的口径。
        EditMethod method = EditMethod::Erase;
    };
    // 喂分割引擎的原图（产物背景已抠透明，认不出主体）。
    QImage editSource() const { return editSrc_; }
    // 等分割结果期间为真：这期间画布不接新点。
    bool smartPenBusy() const { return !smartPending_.pts.isEmpty(); }
    // 分割结果落图并记成一步可撤销操作。mask = 与产物同尺寸的 Grayscale8（非 0 = 命中）。
    // Applied = 画布变了（含负点把那一步减得一点不剩 = 那一步作废）；Empty = 一个像素都没圈到；
    // Stale = 结果过期（等结果期间历史栈动过 / 已不在编辑态），画布不变。
    enum class RegionResult { Applied, Empty, Stale };
    RegionResult applyEditRegion(const QImage &mask);
    // 分割没跑成：撤掉等待点，画布恢复接点。
    void cancelSmartPrompt();

signals:
    // 智能笔落点：左键 = 正点，新开一步；右键 / Ctrl+左键 = 负点，追加到栈顶那次智能笔结果上重算。
    // 页面拿去异步跑分割，结果交 applyEditRegion / cancelSmartPrompt；等结果期间不再发。
    void smartPenTriggered(const QVector<QPoint> &pts, const QVector<int> &labels);
    // 落的是负点，栈顶却没有可减的智能笔结果：这次没触发分割，页面可给句提示。
    void smartPenOrphanNegative();
    // 笔刷半径（屏幕像素）变化 —— 页面据此回填尺寸滑杆。
    void editScreenRadiusChanged(int screenPx);
    // 撤销/重做可用性变化 —— 页面据此点亮/置灰两枚按钮。
    void editHistoryChanged();

public slots:
    // 接 ImageCanvas::brushStroke（图像自然坐标）：按当前方法/形状/半径改 alpha。
    void applyEditStroke(const QPointF &from, const QPointF &to);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    // 一笔操作（可重放）：撤销/重做靠重放这些记录，不存整幅快照（省内存）。
    struct EditOp {
        QPointF from;
        QPointF to;
        int radius = 0;      // 图像像素半径（落笔时的实际值）
        bool circle = true;
        EditMethod method = EditMethod::Erase;
        // 智能笔那一步（smart = true）：上面三项笔迹字段无效，换成 maskRect 内的 1bpp 位图 mask
        //（行内高位在前，1 = 命中）；pts/labels 是它的点提示 —— 负点就是往这后面追加再重算、原地替换。
        bool smart = false;
        QImage mask;
        QRect maskRect;
        QVector<QPoint> pts;
        QVector<int> labels;
    };

    QRectF displayRect(const QImage &img) const;   // 贴边 contain（fitMargin = 0 的口径）
    // 分屏视图的单侧取景区：左右两半紧贴画布边，中缝不留空档（只叠 1px 浅灰线）。
    QRectF sideHalfArea(bool right = false) const;
    // 分屏视图取景：area 内 contain × viewZoom_，再叠同步平移 sidePan_。
    QRectF sideRect(const QImage &img, const QRectF &area) const;
    // 平移量钳回「图不出半区」：图比半区小则归零，否则最多滑到图边贴住半区边。
    void clampSidePan();
    void updatePanCursor();
    void drawTag(QPainter &p, const QRectF &anchor, Qt::Alignment align,
                 const QString &text, const QRectF &clampTo = QRectF()) const;
    // 抠图背景：设置好的纯色优先，否则棋盘格（深/浅）—— 对比态各视图共用同一口径。
    void fillMattingBackdrop(QPainter &p, const QRectF &rect) const;
    void drawLensPanel(QPainter &p, const QRectF &panel, const QImage &img,
                       const QPointF &srcCenter, double srcHalf, const QString &label) const;
    void stampEdit(QImage &target, const QPointF &imgPt, int radius, bool circle,
                   EditMethod method);
    void paintOp(QImage &target, const EditOp &op);
    void paintRegion(QImage &target, const EditOp &op);
    // 掩膜（Grayscale8）→ 命中包围盒 + 盒内 1bpp 位图，写回 op；一个像素都没命中返回 false。
    static bool packRegion(const QImage &mask, EditOp *op);
    void rebuildFromOps();   // 从 editBase_ 重放到当前撤销指针（撤销/重做共用）
    void applyScreenRadius();// 屏幕半径 → 图像半径（按当前 zoom 换算）
    void drawEditCursor(QPainter &p, const QRectF &disp) const;
    void drawSmartPoints(QPainter &p) const;
    void pressSmartPen(QMouseEvent *event);   // 智能笔落点（编辑态 + 智能笔形状时的按下）
    // 圆 / 方藏掉系统光标、由 paintEvent 画笔刷圈；智能笔 = 箭头，等分割结果 = 忙碌圈。
    void syncEditCursor();

    QImage original_;
    QImage upscaled_;
    View view_ = View::Slider;      // Upscayl 出厂 viewType = "slider"（开关默认勾着）
    double viewZoom_ = 1.0;         // 对比态相对缩放（三视图共用）；只在 zoomEnabled() 时滚轮生效
    QPointF sidePan_;            // 分屏视图同步平移；换视图/换图归零
    bool panning_ = false;
    QPointF panPressView_;
    QPointF panPressOrigin_;
    double divider_ = 0.5;          // 滑块视图分界（0..1，相对显示矩形）
    bool draggingDivider_ = false;
    QPointF lensPos_;
    bool lensInside_ = false;

    bool editMode_ = false;
    EditShape editShape_ = EditShape::Circle;   // 编辑形状：圆笔刷 / 方笔刷 / 智能笔
    bool editMask_ = false;         // 掩膜视图：原图 + 红色半透明叠加
    QColor backdrop_;               // 抠图背景色；无效 = 棋盘格
    bool darkChecker_ = false;      // 无效色时选深/浅棋盘格
    EditMethod editMethod_ = EditMethod::Erase;
    QImage editBase_;               // 进编辑时的产物原像素（撤销基准）
    QImage editSrc_;                // 原图（复原像素源 + 掩膜红色叠加的底图）
    double editMaskAlpha_ = kEditMaskAlphaDefault;   // 掩膜红色叠加不透明度
    int editScreenRadius_ = kEditRadiusDefault;       // 笔刷半径（屏幕像素）
    QVector<EditOp> editOps_;       // 笔迹历史（最多 kEditHistoryMax 条）
    int editOpIndex_ = 0;           // 已生效的笔迹数（撤销指针）
    SmartPrompt smartPending_;      // 等结果的智能笔提示（pts 空 = 没在等）
};
