#pragma once

#include <QWidget>

class ImageCanvas;
class QHBoxLayout;
class QLabel;
class QProgressBar;
class QPushButton;

class CanvasPane : public QWidget
{
    Q_OBJECT

public:
    CanvasPane(const QString &title, ImageCanvas *canvas, QWidget *parent = nullptr);
    // 泛化内容重载：内容不是 ImageCanvas（如 PageStackView）时没有缩放联动，
    // 标题行不放「适应窗口 / 1:1」按键；setZoomControlsVisible 对它是空操作。
    CanvasPane(const QString &title, QWidget *content, QWidget *parent = nullptr);

    ImageCanvas *canvas() const { return canvas_; }
    void setTitle(const QString &title);

    // 标题行右端的进度条（懒创建，插在「适应窗口 / 1:1」左边；页面照常 setRange/setValue）。
    // ⚠️ 默认 range (0,100)：(0,0) 是忙碌动画且忽略所有 setValue；左边另有百分比数字（条内文字被填充块盖住）。
    QProgressBar *progressBar();

    void addHeadWidget(QWidget *w);

    // 「适应窗口 / 1:1」两个缩放按键的显隐（不想给缩放入口的页面用，见 docclean/seal/superres/hwsim）。
    void setZoomControlsVisible(bool on);

protected:

private:

    // 泛化内容重载下为 null —— canvas() 的调用方（都是 ImageCanvas 页）不适用于它
    ImageCanvas *canvas_ = nullptr;
    QLabel *title_ = nullptr;
    QHBoxLayout *head_ = nullptr;
    QPushButton *fitBtn_ = nullptr;
    QPushButton *actualBtn_ = nullptr;
    QProgressBar *progress_ = nullptr;
};
