#pragma once

#include <QWidget>

#include "ui/Theme.h"

class ImageCanvas;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QShowEvent;
class QVBoxLayout;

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

    // 往标题行右端加一个功能控件（单颗按钮 / 成排的按钮行 / 其他控件），见 CanvasPane.cpp 的 addHeadWidget。
    void addHeadWidget(QWidget *w);

    // 「适应窗口 / 1:1」两个缩放按键的显隐（不想给缩放入口的页面用，见 docclean/seal/superres/hwsim）。
    void setZoomControlsVisible(bool on);

    // 加高标题行（默认仍是 kHeadButtonHeight）：行内已有控件随后重钉，之后 addHeadWidget
    // 进来的控件也按新高度钉。只影响本窗格，其余页不受牵连。
    void setHeadHeight(int h);

    // 标题行 → 内容的间距（默认 kPaneSpacing）；压到 0 让「窗格顶 → 内容顶」
    // 的可见条带与标题行同高，便于和其他页的纯标题行对齐。
    void setHeadSpacing(int px);

    // 标题墨迹光学下移 px 逻辑像素：行与内容之间还有 kPaneSpacing，「窗格顶 → 画布顶边」
    // 的可见条带比行本身高，几何居中的文字在这条带里偏高；加高行页面按需补偿
    // （行内自建控件由页面自己对齐，本接口只管标题 QLabel）。
    void setHeadVShift(int px);

    // 标题行左右各留 px 内边距：标题与行内附加控件都不贴窗格边界。
    void setHeadPadding(int px);

protected:
    void showEvent(QShowEvent *event) override;

private:
    // 把按钮行内各按钮包成固定宽槽位，分组留白按整槽位换算，行宽随之钉死。
    void normalizeHeadRow(QWidget *row, QHBoxLayout *lay);

    // 泛化内容重载下为 null —— canvas() 的调用方（都是 ImageCanvas 页）不适用于它
    ImageCanvas *canvas_ = nullptr;
    QLabel *title_ = nullptr;
    QHBoxLayout *head_ = nullptr;
    QVBoxLayout *rootBox_ = nullptr;
    QPushButton *fitBtn_ = nullptr;
    QPushButton *actualBtn_ = nullptr;
    int headH_ = theme::kHeadButtonHeight;
    int headVShift_ = 0;
};
