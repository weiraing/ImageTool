#include "features/hwsim/HwSimHints.h"


namespace hwsim {

QString hwsimFontComboTip(const QString &currentText)
{
    return QString::fromUtf8("软件自带手写字体；换自己的选「选择字体…」\n"
                             "当前：%1").arg(currentText);
}

QString hwsimBgComboTip(const QString &currentText)
{
    return QString::fromUtf8("软件自带纸张底图；换自己的选「选择底图…」\n"
                             "当前：%1").arg(currentText);
}

// 派生提示：马赛克信息面板同款双列表格（与全模块统计条样式一致）。
QString hwsimDerivedHint(const QImage &background, const QFont &renderFont, const Params &p)
{
    if (background.isNull())
        return "还没有选择纸张底图。";
    const int lineSpacing = p.lineGap + p.fontSize;
    QString s;
    if (p.layout == hwsim::TextLayout::Horizontal) {
        const int rightMargin = p.marginRight - p.wordSpacing * 2;
        const int span = background.height() - p.marginDown - p.marginUp - lineSpacing;
        const int lines = lineSpacing > 0 ? qMax(0, span / lineSpacing + 1) : 0;
        const int lineWidth = background.width() - p.marginLeft - rightMargin;
        s = QString::fromUtf8("纸张 %1×%2 px ｜ 行距 %3 px ｜ 每页约 %4 行 ｜ 行宽 %5 px")
                .arg(background.width())
                .arg(background.height())
                .arg(lineSpacing)
                .arg(lines)
                .arg(lineWidth);
    } else {
        const int bottomMargin = p.marginDown - p.wordSpacing * 2;
        const int span = background.width() - p.marginRight - p.marginLeft - lineSpacing;
        const int cols = lineSpacing > 0 ? qMax(0, span / lineSpacing + 1) : 0;
        const int colHeight = background.height() - p.marginUp - bottomMargin;
        s = QString::fromUtf8("纸张 %1×%2 px ｜ 列距 %3 px ｜ 每页约 %4 列 ｜ 列高 %5 px")
                .arg(background.width())
                .arg(background.height())
                .arg(lineSpacing)
                .arg(cols)
                .arg(colHeight);
    }

    QFont probe = renderFont;
    probe.setPixelSize(qMax(1, p.fontSize));
    const QString problem = hwsim::validate(background, probe, p);
    if (!problem.isEmpty())
        s += QString::fromUtf8("　⚠ %1").arg(problem);
    return s;
}

} // namespace hwsim
