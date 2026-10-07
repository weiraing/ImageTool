#pragma once

#include <QString>
#include <QStringList>

class QCoreApplication;

// ---------------------------------------------------------------- 多语言
//
// 中文是**源语言**：代码里 tr("…") 的原文就是中文，所以中文界面不需要任何 .qm 文件，
// 也永远不会因为翻译缺失而显示空白 —— 这是「中文仍是默认」的实现方式。
//
// 其它语言 = 往 <软件目录>/i18n/ 放一个 imtool_<locale>.qm 即可，不必重新编译。
// 词条清单就是仓库里的 resources/strings/imtool_<语言>.ts（Qt 翻译源格式，XML，带源码 <location>），
// lrelease 直接编它 —— 见 CMakeLists.txt 的多语言一节。
//
// 语言只在启动时读一次（config/app.ini 的 [app] language），改完重启生效：
// 界面文案是一次性 setText 建起来的，没有 Designer 的 retranslateUi，
// 热切换要把每个控件的原文存下来重放，代价远大于「重启一下」。
namespace Language {

// 源语言代号 —— 命中它就不装翻译器
constexpr const char *kSourceLocale = "zh_CN";

QString code();                       // 当前语言（缺省 = 源语言）
void setCode(const QString &code);    // 写进 config/app.ini，重启后生效

// <软件目录>/i18n/imtool_*.qm 扫出来的可用语言（含源语言，按代号排序）
QStringList available();
// 某语言的显示名（下拉框用）：中文 / English / 其它按代号原样显示
QString displayName(const QString &code);

// 装好 QTranslator；返回是否真的切换了语言。
// .qm 缺失或为空时什么都不做（界面保持源语言），所以放错文件不会把程序变成乱码。
bool install(QCoreApplication &app);

}
