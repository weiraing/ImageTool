#pragma once

#include "features/idphoto/IdBackEditor.h"

#include <QDialog>
#include <QImage>
#include <QRgb>
#include <QString>
#include <QVector>

class QLabel;
class QPushButton;
class QRadioButton;
class QResizeEvent;
class QScrollArea;
class QTabWidget;
class QWheelEvent;
class QGroupBox;
class QHBoxLayout;

namespace idui {

class BrushCanvas;

// 「智能背景替换」对话框 —— 复刻 TFRM_BACK。原控件 objectName 沿用 Delphi 原名：Tab1「原图」= 提示 + BackRubber 画布（BrushCanvas 承载，Radius 出厂 12）+ 涂抹...
class BackEditDialog : public QDialog
{
    Q_OBJECT

public:
    BackEditDialog(const QImage &image, const QString &specsDir, QWidget *parent = nullptr);

    // 渐变底在 TFRM_BACK 里没有对应项（色板只有纯色/图片）⇒ 退到它的基色。
    void setInitialBackground(algo::IdBgKind kind, QRgb color, const QString &imagePath);

    int eraseMode() const { return eraseMode_; }
    void setEraseMode(int fun);
    // 缩放档位 [0,4]：0 = 贴合窗口（最小档/初始），4 = 5×贴合（最大档）。
    int zoom() const { return zoomLevel_; }
    void setZoom(int level);
    int radius() const;
    void setRadius(int r);

    int strokeCount() const { return strokes_.size(); }
    bool canUndo() const { return !strokes_.isEmpty(); }
    bool canRedo() const { return !redo_.isEmpty(); }
    // 直接 addStroke() 仍是独立一笔（旧 204 行契约不变）。
    void beginStrokeGesture();
    void endStrokeGesture();
    int strokeGroupCount() const
    {
        return groups_.size() + (groupOpen_ && activeCount_ > 0 ? 1 : 0);
    }
    // 落一笔（等价于在画布上按一下/拖一下）；pos 是**图像坐标**
    void addStroke(const QPointF &pos, int radius);
    void undo();
    void redo();
    void reload();

    bool tryRun();
    bool hasCutout() const { return !cutout_.isNull(); }
    QImage cutout() const { return cutout_; }
    QImage mask() const { return mask_; }
    QImage rawMask() const;                               // 未处理的笔画蒙版（门禁对比用）

    int selectedIndex() const { return selectedIndex_; }
    algo::BackgroundPreset selected() const { return selected_; }
    void selectPreset(int index);
    void applyCustomColor(QRgb c);
    bool applyCustomImage(const QString &path);

    QImage previewImage() const { return preview_; }
    bool hasPreview() const { return !preview_.isNull(); }
    bool dirty() const { return dirty_; }
    bool resultReady() const { return !preview_.isNull(); }
    QImage result() const { return preview_; }

    // 既有抠图 matte（复刻原版：背景在进对话框前已抠好）——处理时以此为底，
    // 涂抹/清除只做修边；同时其 alpha 边缘生成预置涂抹绿圈（原版打开即有）。
    // 尺寸须与源图一致；matte 为空 = 无抠图底（笔画独裁）。
    void setBaseMatte(const QImage &matte);
    QImage seedPaintMask() const { return seedMask_; }   // 预置绿圈（门禁/展示用）

protected:
    void resizeEvent(QResizeEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private slots:
    void onStroke(const QPointF &pos);
    void onEraseModeClicked();

private:
    void refreshCanvas();
    void refreshButtons();
    void refreshPreview();
    void setTipForEraseMode();
    // 构造器分段构建（每段一棵控件子树 + 自己的接线；objectName 全为门禁锚点，不得改名）。
    QWidget *buildOrigPane(const QString &scrollStyle);
    QLayout *buildToolColumn(const QString &cardStyle, const QString &btnStyle,
                             const QString &softStyle, const QString &accentStyle);
    void buildResultTab(QWidget *corner, QHBoxLayout *cornerLay, const QString &scrollStyle,
                        const QString &btnStyle, const QString &badgeStyle,
                        const QString &secStyle, const QString &sepStyle);
    // 两块展示区统一视口（kViewW×viewH_ 同宽同高，照片 contain 缩放贴合，切页/处理前后零变化）。
    void fitPhotoArea();
    // 贴合窗口档（contain）计算 + 档位落地（zoomFactor_/徽标/重置键/画布）。
    void updateFitZoom();
    void applyZoom();
    // 以视口中心为锚换档：按钮 / 快捷键 / 窗体滚轮共用，连按不会把视图甩回画布中心。
    void zoomBy(int delta);
    // 以视口点 viewportPos 为锚换档（画布 Ctrl/空格+滚轮传指针位）。
    void zoomAt(const QPoint &viewportPos, int delta);
    void syncStatus();
    void invalidateResult(bool backToOrig);
    QString backgroundName() const;
    bool appendStroke(const QPointF &pos, int radius);
    void rebuildDisplay();
    void persistColorIni();

    QImage src_;
    QString specsDir_;
    QVector<algo::BackgroundPreset> presets_;

    QVector<algo::BackEraserStroke> strokes_;
    QVector<algo::BackEraserStroke> redo_;

    QImage markLayer_;   // 单标记层（0xFF 涂抹 / 0x80 已擦除 / 0x00 未触），按笔画时间顺序盖章
    QImage srcArgb_;
    QImage tinted_;

    QImage mask_;
    QImage cutout_;
    QImage preview_;
    QImage baseMatte_;   // 既有抠图 matte（alpha = 底稿裁剪；空 = 无抠图底）
    QImage seedMask_;    // 预置绿圈（baseMatte 边缘带，仅显示指示）

    int viewH_ = 590;    // 展示区视口高（夹在 [300,590] 的源图高+4；窗高 = viewH_+108）
    bool hintsFull_ = true;   // 底部操作行是否装得下三条提示（窄窗自动收敛两条灰色补充）

    int eraseMode_ = 1;
    int zoomLevel_ = 0;        // 缩放档位 [0,4]，0 = 贴合窗口
    double fitZoom_ = 1.0;     // 贴合窗口档（contain，视口内框 / 源图）
    double zoomFactor_ = 1.0;  // 当前缩放（源图像素 → 画布像素）= fitZoom_ × kZoomStops[zoomLevel_]
    QPointF zoomAnchorVp_;     // 缩放锚：光标的视口位置（换档前后应一致）
    QPointF zoomAnchorSrc_;    // 锚的源图坐标（= 画布坐标 / 当前档）
    bool zoomAnchorValid_ = false;
    bool zoomPending_ = false; // 本轮连点/连滚还没落地：共享同一个锚，别按中间态重算
    int zoomSerial_ = 0;       // 换档序号：连点时只让最后一次的滚动定位生效
    int selectedIndex_ = 0;
    algo::BackgroundPreset selected_;
    algo::BackgroundPreset initialPreset_;
    int initialIndex_ = 0;
    QString statusOverride_;
    bool ran_ = false;
    bool stale_ = false;
    bool dirty_ = false;
    QString lastCustomImage_;   // Color.ini 的 BackImage 槽（自定义背景图跨会话记忆）
    // 圆盘笔画；程序化 addStroke() 不在手势里 ⇒ 各自单独成组，旧门禁零变化。
    QVector<int> groups_;
    QVector<int> redoGroups_;
    bool groupOpen_ = false;
    int activeCount_ = 0;
    QPointF lastGroupPos_;
    bool lastGroupValid_ = false;

    QTabWidget *tabs_ = nullptr;
    QScrollArea *orgArea_ = nullptr;
    QScrollArea *newArea_ = nullptr;
    QWidget *origBadges_ = nullptr;
    QWidget *resultBadges_ = nullptr;
    BrushCanvas *canvas_ = nullptr;
    QLabel *tip_ = nullptr;
    QLabel *newView_ = nullptr;
    QLabel *statusLbl_ = nullptr;
    QLabel *radiusLbl_ = nullptr;
    QLabel *zoomLbl_ = nullptr;       // 缩放档徽标（滚轮+空格缩放的可见反馈）
    QLabel *currentLbl_ = nullptr;
    QPushButton *undoBtn_ = nullptr;
    QPushButton *redoBtn_ = nullptr;
    QPushButton *reloadBtn_ = nullptr;
    QPushButton *resetZoomBtn_ = nullptr;   // 重置缩放（回 100% + 摇回左上）
    QPushButton *zoomOutBtn_ = nullptr;     // 缩小一档（与滚轮/快捷键同口径）
    QPushButton *zoomInBtn_ = nullptr;      // 放大一档
    QPushButton *runBtn_ = nullptr;
    QPushButton *okBtn_ = nullptr;
    QPushButton *backColorBtn_ = nullptr;
    QPushButton *backFileBtn_ = nullptr;
    QVector<QPushButton *> shapeBtns_;
    QVector<QRadioButton *> funRadios_;
};

} // namespace idui
