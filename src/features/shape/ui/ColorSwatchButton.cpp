#include "features/shape/ui/ColorSwatchButton.h"

#include "ui/Theme.h"

ColorSwatchButton::ColorSwatchButton(QWidget *parent)
    : QPushButton(parent)
{
    // QSS 的 `#ShapeColorSwatch` 靠构造期 objectName 命中 —— 漏了不报错、规则只是静默失效
    setObjectName(QStringLiteral("ShapeColorSwatch"));
    setCursor(Qt::PointingHandCursor);
    setToolTip(QString());
}

void ColorSwatchButton::setColor(const QColor &c)
{
    if (color_ == c)
        return;
    color_ = c;
    // 与其它页色块同一套写法：底色给控件 styleSheet，描边/圆角来自全局 QSS #ShapeColorSwatch（不冲突会合并）。
    // ⚠️ 用 name() 而不是 name(HexArgb)：全项目色块不带透明通道；带 alpha 时没底衬的控件会透出卡片底色。
    // 控件自带 styleSheet 会切断全局 QToolTip 继承，这里同步一份提示样式。
    setStyleSheet(QStringLiteral(
                      "background:%1;"
                      "QToolTip{background:#f9f9f9;color:%2;border:1px solid %3;"
                      "padding:4px 7px;border-radius:4px;font-size:11px;}")
                      .arg(c.name(), QLatin1String(theme::kText),
                           QLatin1String(theme::kTextSecondary)));
}
