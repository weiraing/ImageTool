#pragma once

#include <QPushButton>
#include <QStringList>

// 画布空态：一块「点击或拖入图片」的虚线区域。
//
// 为什么做成真控件，而不是画在 `ImageCanvas::paintEvent` 里：
//   ① **UIA 看得见** —— 画上去的像素既定位不到也点不了，自动化只能靠硬编码坐标；
//      做成控件后 UIA 能按名字找到它、能用 `InvokePattern` 点，验证脚本才写得稳。
//   ② 悬停高亮、手型光标、拖放高亮都是 Qt 的原生行为，不用在 `paintEvent` 里手写状态机。
//   ③ 六个模块的八个画布共用同一份，改文案或配色只改一处。
//
// 继承 `QPushButton` 只是为了白拿 `clicked()` 与 UIA 的 `InvokePattern`（外观全部自绘）。
//
// 为什么放在画布空态而不是侧栏底部：原来那个「打开图片…」按钮在侧栏最底下，
// 离眼睛正在看的预览区很远，而且六个模块都得先低头找它。空态那块地方本来就在提示
// 「还没有图」，把入口放那儿既是提示也是按钮 —— 点击和拖入两条路都落在同一处。
class CanvasDropZone : public QPushButton
{
    Q_OBJECT

public:
    explicit CanvasDropZone(QWidget *parent = nullptr);

signals:
    // 拖进来的文件（已展开目录、只留图片）。点击走继承来的 `clicked()`。
    void filesDropped(const QStringList &paths);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    bool dragOver_ = false;   // 有文件正悬在这块上面（拖放高亮）
};
