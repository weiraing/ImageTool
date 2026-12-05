#pragma once

#include <QAbstractButton>

// 滑动开关（滑键两态：轨道 + 圆钮左右滑），给画布窗格标题行这类窄行用。
// 控件高度 = 标题行行高（theme::kHeadButtonHeight），轨道竖直居中绘制，宽度即轨道宽。
// 状态语义与 QCheckBox 一致（checkable + toggled），页面接线不必改口径。
class ToggleSwitch : public QAbstractButton
{
    Q_OBJECT

public:
    explicit ToggleSwitch(QWidget *parent = nullptr);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    bool hovered_ = false;
};
