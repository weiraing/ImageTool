#pragma once

#include <QDialog>
#include <QImage>
#include <QStringList>
#include <QWidget>

class QButtonGroup;
class QComboBox;
class QPushButton;
class QSlider;
class QSpinBox;

// 形状拼图「订制拼贴形状」对话框（复刻参考软件同名窗口）：笔刷 / 橡皮擦 / 笔刷大小、
// **原版那 10 个形状**（顺序照原版）+ 「打开文件夹」。
namespace shapeui {

// 绘图区：白底，按住左键按当前工具涂抹（笔刷 = 黑 / 橡皮 = 白）。
// QImage 与控件像素一一对应，不做缩放。
class ShapeCanvas : public QWidget
{
    Q_OBJECT

public:
    explicit ShapeCanvas(QWidget *parent = nullptr);

    QImage image() const { return image_; }
    void setImage(const QImage &img);
    void clearImage();

    void setBrushSize(int px);
    void setEraser(bool on);

    QSize sizeHint() const override;

signals:
    void edited();

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    void strokeTo(const QPointF &pos);

    QImage image_;
    QPointF last_;
    bool drawing_ = false;
    int brushSize_ = 50;
    bool eraser_ = false;
};

class ShapeEditorDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ShapeEditorDialog(const QImage &initial, QWidget *parent = nullptr);

    QImage resultImage() const;

private:
    void buildUi();
    void buildPresetItems();
    void onPresetChanged(int index);
    void onReset();
    void onLoad();
    void onSave();
    void openShapesFolder();

    ShapeCanvas *canvas_ = nullptr;
    QButtonGroup *toolGroup_ = nullptr;
    QPushButton *brushBtn_ = nullptr;
    QPushButton *eraserBtn_ = nullptr;
    QSlider *sizeSlider_ = nullptr;
    QSpinBox *sizeSpin_ = nullptr;
    QComboBox *presetCombo_ = nullptr;
    QStringList presetFiles_;
    QStringList presetNames_;
};

} // namespace shapeui
