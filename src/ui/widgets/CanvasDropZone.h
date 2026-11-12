#pragma once

#include <QPushButton>
#include <QRect>
#include <QSize>
#include <QStringList>

// 画布空态：一块「点击或拖入图片」的虚线区域。做成真控件而非 paintEvent 像素：UIA 能按名定位/Invoke、
// 悬停与拖放高亮走 Qt 原生行为、八个画布共用一份；继承 QPushButton 只为白拿 clicked()（外观全部自绘）。
class CanvasDropZone : public QPushButton
{
    Q_OBJECT

public:
    explicit CanvasDropZone(QWidget *parent = nullptr);

    // 空态块在画布里的标准几何：居中随画布收放（四周各留 40，上下限 300×180，窄画布 120×90 兜底）。
    // ⚠️ ImageCanvas 与 EditCanvas 必须共用这一份 —— 各写一套公式会让两页空态不一样（踩过）。
    static QRect geometryIn(const QSize &canvas);

signals:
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
    bool dragOver_ = false;
};
