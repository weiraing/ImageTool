#pragma once

#include <QColor>
#include <QPushButton>

// 「颜色」右边那块**纯色色块**（点一下开取色器）。⚠️⚠️ 尺寸与观感**完全对齐
// 底色走控件自己的 setStyleSheet）。⚠️ 别退回自绘 paintEvent —— 画不出 QSS 圆角。
class ColorSwatchButton : public QPushButton
{
    Q_OBJECT

public:
    explicit ColorSwatchButton(QWidget *parent = nullptr);

    void setColor(const QColor &c);
    QColor color() const { return color_; }

private:
    QColor color_{Qt::white};
};
