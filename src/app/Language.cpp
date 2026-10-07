#include "app/Language.h"

#include "core/config/AppConfig.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSettings>
#include <QTranslator>

namespace {

// 翻译目录的文件名前缀：<软件目录>/i18n/imtool_<locale>.qm
const char kCatalog[] = "imtool";

} // namespace

namespace Language {

QString code()
{
    const QSettings s = AppConfig::settings(QStringLiteral("app"));
    const QString saved = s.value(QStringLiteral("app/language")).toString();
    return saved.isEmpty() ? QString::fromLatin1(kSourceLocale) : saved;
}

void setCode(const QString &code)
{
    QSettings s = AppConfig::settings(QStringLiteral("app"));
    s.setValue(QStringLiteral("app/language"), code);
}

QStringList available()
{
    const QString pattern = QStringLiteral("%1_*.qm").arg(QString::fromLatin1(kCatalog));
    QStringList out;
    for (const QString &f : QDir(AppConfig::i18nDir())
                                .entryList({pattern}, QDir::Files, QDir::Name)) {
        // imtool_en.qm → en
        const QString loc = QFileInfo(f).completeBaseName()
                                .mid(int(qstrlen(kCatalog)) + 1);
        if (loc.isEmpty() || loc == QString::fromLatin1(kSourceLocale))
            continue;
        // 刚 lrelease 出来的目录可能是空的（一条译文都还没写）。
        // 空的也要列进下拉，就等于给用户一个「切了没反应」的假选项。
        QTranslator probe;
        if (!probe.load(AppConfig::i18nDir() + QLatin1Char('/') + f) || probe.isEmpty())
            continue;
        out << loc;
    }
    out.prepend(QString::fromLatin1(kSourceLocale));
    return out;
}

QString displayName(const QString &locale)
{
    // 语言名一律用**它自己的语言**写（英文界面里也该看到 English，中文界面里看到 中文），
    // 所以这里不进翻译表 —— 翻成「英语」反而不如原名直观。
    static const QHash<QString, QString> kNames {
        {QStringLiteral("zh_CN"), QStringLiteral("中文")},
        {QStringLiteral("en"), QStringLiteral("English")},
    };
    return kNames.value(locale, locale);
}

bool install(QCoreApplication &app)
{
    const QString locale = code();
    if (locale == QString::fromLatin1(kSourceLocale))
        return false;   // 源语言：代码里的原文就是中文，不需要翻译器

    const QString file = QStringLiteral("%1/%2_%3.qm")
                             .arg(AppConfig::i18nDir(), QString::fromLatin1(kCatalog), locale);
    auto *translator = new QTranslator(&app);
    if (!translator->load(file) || translator->isEmpty())
        return false;   // 目录没放对 / 还没人翻译 → 保持中文，别让界面变成一堆空白
    return app.installTranslator(translator);
}

}
