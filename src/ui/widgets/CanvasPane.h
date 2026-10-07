#pragma once

#include <QWidget>

class ImageCanvas;
class QHBoxLayout;
class QLabel;
class QProgressBar;

// 画布窗格：顶部标题 + 画布本体，统一各功能页的画布外观。
class CanvasPane : public QWidget
{
    Q_OBJECT

public:
    CanvasPane(const QString &title, ImageCanvas *canvas, QWidget *parent = nullptr);

    ImageCanvas *canvas() const { return canvas_; }
    void setTitle(const QString &title);

    // 标题行右端的进度条（懒创建，插在「适应窗口 / 1:1」左边、标题右边的空白处）。
    //
    // 各页原来把进度条挂在画布**下方**单独一行（左下角）—— 白白占掉一整行高度，
    // 而且离标题、离按钮都很远。搬进标题行后那一行整行省掉，进度就贴在「预览」旁边。
    // 页面拿到的就是普通 QProgressBar：setRange / setValue / setVisible 照旧用，
    // 所以「忙时才显示、平时不占位」的行为不变（隐藏时这一行只剩标题与两个按钮）。
    // ⚠️ 高度钉到标题行（kHeadButtonHeight）：样式表基础规则里 QProgressBar 写死了
    //    `height: 6px`，必须配一条 `QProgressBar[inHead]` 规则才压得住（见 Theme.cpp）。
    // ⚠️ 默认 range 是 **(0, 100)**，不是 (0, 0)。(0, 0) 在 Qt 里是「不确定进度」，
    //    会走来回滑动的忙碌动画，而且**所有 setValue() 都被忽略** —— 页面明明在报进度，
    //    用户看到的却是一条空转的蓝块（超分页从前就是这样）。
    //    真要忙碌态（进度不可知）的页面自己 `setRange(0, 0)`。
    // ⚠️ 进度条左边还有一个**百分比数字**（见 syncProgressText）：条子内部的文字
    //    会被蓝色填充块盖住（Qt 把文字画在 chunk 之上，深字压蓝底、白字压浅底，
    //    总有一头看不清），所以数字单独放在条子外面。两者同显同隐，不用页面操心。
    QProgressBar *progressBar();

    // 在标题行右端（「适应窗口」左边）插一个自定义控件。
    // 目前只有马赛克页用（「网格」开关 —— 布局框架的显示开关），接口本身是通用的。
    void addHeadWidget(QWidget *w);

protected:
    // 盯着进度条的 Show/Hide：数字要跟着条子一起出现/消失。
    // （光靠 valueChanged 不够 —— 页面可能只改 range 不改 value，比如「压缩」先
    //   setRange(0, N) 再 setValue(0)，值没变就不发信号，数字会停在上一轮。）
    bool eventFilter(QObject *obj, QEvent *ev) override;

private:
    // 把进度条当前状态写成百分比文字；忙碌态（min >= max）或页面自定义 format 时另说。
    void syncProgressText();

    ImageCanvas *canvas_ = nullptr;
    QLabel *title_ = nullptr;
    QHBoxLayout *head_ = nullptr;   // 标题行，progressBar() 要往里插
    QProgressBar *progress_ = nullptr;
    QLabel *progressText_ = nullptr;   // 进度条左边的百分比数字
};
