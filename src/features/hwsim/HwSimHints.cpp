#include "features/hwsim/HwSimHints.h"

#include <QCoreApplication>

namespace hwsim {

QString hwsimFontComboTip(const QString &currentText)
{
    return QCoreApplication::translate(
        "HwSimPage",
        "软件自带的手写字体；要换成自己的字体，"
        "选列表最后的「选择字体…」\n"
        "当前：%1").arg(currentText);
}

QString hwsimBgComboTip(const QString &currentText)
{
    return QCoreApplication::translate(
        "HwSimPage",
        "软件自带的纸张底图；要用自己的图，"
        "选列表最后的「选择底图…」\n"
        "当前：%1").arg(currentText);
}

QString hwsimDerivedHint(const QImage &background, const QFont &renderFont, const Params &p)
{
    if (background.isNull())
        return QCoreApplication::translate("HwSimPage", "还没有选择纸张底图。");
    const int lineSpacing = p.lineGap + p.fontSize;
    QString s;
    if (p.layout == hwsim::TextLayout::Horizontal) {
        const int rightMargin = p.marginRight - p.wordSpacing * 2;
        const int span = background.height() - p.marginDown - p.marginUp - lineSpacing;
        const int lines = lineSpacing > 0 ? qMax(0, span / lineSpacing + 1) : 0;
        s = QCoreApplication::translate(
            "HwSimPage",
            "横版 ｜ 纸张 %1×%2 px ｜ 行距 %3（竖直间距 %4 + 字号 %5）｜ "
            "每页约 %6 行 ｜ 行宽 %7 px")
                .arg(background.width())
                .arg(background.height())
                .arg(lineSpacing)
                .arg(p.lineGap)
                .arg(p.fontSize)
                .arg(lines)
                .arg(background.width() - p.marginLeft - rightMargin);
    } else {
        const int bottomMargin = p.marginDown - p.wordSpacing * 2;
        const int span = background.width() - p.marginRight - p.marginLeft - lineSpacing;
        const int cols = lineSpacing > 0 ? qMax(0, span / lineSpacing + 1) : 0;
        s = QCoreApplication::translate(
            "HwSimPage",
            "竖版（%1）｜ 纸张 %2×%3 px ｜ 列距 %4（行距设置 %5 + 字号 %6）｜ "
            "每页约 %7 列 ｜ 列高 %8 px")
                .arg(p.layout == hwsim::TextLayout::VerticalRight
                         ? QCoreApplication::translate("HwSimPage", "右侧起")
                         : QCoreApplication::translate("HwSimPage", "左侧起"))
                .arg(background.width())
                .arg(background.height())
                .arg(lineSpacing)
                .arg(p.lineGap)
                .arg(p.fontSize)
                .arg(cols)
                .arg(background.height() - p.marginUp - bottomMargin);
    }

    QFont probe = renderFont;
    probe.setPixelSize(qMax(1, p.fontSize));
    const QString problem = hwsim::validate(background, probe, p);
    if (!problem.isEmpty())
        s += QCoreApplication::translate("HwSimPage", "　⚠ %1").arg(problem);
    return s;
}

} // namespace hwsim
