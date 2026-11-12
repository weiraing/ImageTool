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

    int rubberFun() const { return rubberFun_; }
    void setRubberFun(int fun);
    int zoom() const { return zoom_; }
    void setZoom(int z);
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

protected:
    void resizeEvent(QResizeEvent *e) override;

private slots:
    void onStroke(const QPointF &pos);
    void onRubberFunClicked();
    void onZoomClicked();

private:
    void refreshCanvas();
    void refreshButtons();
    void refreshPreview();
    void setTipForRubberFun();
    // 竖长图左右不再空出一大片浅灰。
    void fitPhotoArea();
    void syncStatus();
    void invalidateResult(bool backToOrig);
    QString backgroundName() const;
    bool appendStroke(const QPointF &pos, int radius);
    void rebuildDisplay();
    void patchDisplay(const QRect &imgRect);
    void refreshZoomed();

    QImage src_;
    QString specsDir_;
    QVector<algo::BackgroundPreset> presets_;

    QVector<algo::BackEraserStroke> strokes_;
    QVector<algo::BackEraserStroke> redo_;

    QImage paintLayer_;
    QImage clearLayer_;
    QImage dispMask_;
    QImage srcArgb_;
    QImage tinted_;
    QImage zoomed_;
    int zoomedZoom_ = 0;

    QImage mask_;
    QImage cutout_;
    QImage preview_;

    int rubberFun_ = 1;
    int zoom_ = 1;
    int selectedIndex_ = 0;
    algo::BackgroundPreset selected_;
    algo::BackgroundPreset initialPreset_;
    int initialIndex_ = 0;
    QString statusOverride_;
    bool ran_ = false;
    bool stale_ = false;
    bool dirty_ = false;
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
    QLabel *currentLbl_ = nullptr;
    QPushButton *undoBtn_ = nullptr;
    QPushButton *redoBtn_ = nullptr;
    QPushButton *reloadBtn_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    QPushButton *okBtn_ = nullptr;
    QPushButton *backColorBtn_ = nullptr;
    QPushButton *backFileBtn_ = nullptr;
    QVector<QPushButton *> shapeBtns_;
    QVector<QRadioButton *> funRadios_;
    QVector<QRadioButton *> zoomRadios_;
};

} // namespace idui
