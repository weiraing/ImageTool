#pragma once

#include <QFont>
#include <QImage>
#include <QString>

#include "features/hwsim/HwSim.h"

// 手写模拟：素材下拉的 tooltip 与「派生提示」文案组装（纯文本，无 I/O / 无控件引用）。
// ⚠️ tr() 一律写显式上下文 QCoreApplication::translate("HwSimPage", …)：裸 tr() 会被按新文件名推断上下文 ⇒ 词条缺失、旧译文被删。
namespace hwsim {

QString hwsimFontComboTip(const QString &currentText);
QString hwsimBgComboTip(const QString &currentText);

// 「行距 / 可排行数」等即时提示。background 为空图 ⇒ 提示「还没有选择纸张底图。」；否则按横版/竖版两张模板，末尾如校验不通过再拼告警。
QString hwsimDerivedHint(const QImage &background, const QFont &renderFont,
                         const Params &p);

} // namespace hwsim
