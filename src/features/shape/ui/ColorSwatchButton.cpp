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
    // ⚠️ 控件一旦挂了自己的样式表，悬浮提示就不再继承全局 QSS 的 QToolTip 深色规则，
    //    回落成默认白底黑字（2026-11-08 用户发现与全站不一致）—— 把全局那条 QToolTip
    //    原样并进控件样式表（颜色取 Theme::kText，与 style.qss 的 {{text}} 同源）。
    setStyleSheet(QStringLiteral(
                      "background:%1;"
                      "QToolTip{background:%2;color:#FFFFFF;border:none;"
                      "padding:4px 7px;border-radius:5px;font-size:11px;}")
                      .arg(c.name(), QLatin1String(Theme::kText)));
}
