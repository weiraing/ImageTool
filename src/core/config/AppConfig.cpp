#include "core/config/AppConfig.h"

#include <QCoreApplication>
#include <QDir>
#include <QMetaType>
#include <QStringList>
#include <QVariant>

namespace {

// 软件运行目录：<exe 所在目录>，所有配置/数据/缓存挂这下面（整包拷走即带走全部设置）。
// ⚠️ IMTOOL_ROOT 只给测试用：设了它 config/data/cache 全落那儿（门禁把写盘引到临时根，免得覆写用户 ini）；真实应用不设 = exe 目录。
QString root()
{
    const QString redirected = qEnvironmentVariable("IMTOOL_ROOT");
    if (!redirected.isEmpty())
        return QDir::cleanPath(redirected);
    return QDir::cleanPath(QCoreApplication::applicationDirPath());
}

QString sub(const QString &name)
{
    return root() + QLatin1Char('/') + name;
}

// 确保目录存在；创建失败时返回原路径（后续 QSettings 会自己再试一次并静默失败）
QString ensure(const QString &path)
{
    QDir().mkpath(path);
    return path;
}

} // namespace

namespace appconfig {

QString rootDir()
{
    return root();
}

QString configDir()
{
    return sub(QStringLiteral("config"));
}

QString dataDir()
{
    return sub(QStringLiteral("data"));
}

QString cacheDir()
{
    return sub(QStringLiteral("cache"));
}

QString moduleDataDir(const QString &module)
{
    return ensure(dataDir() + QLatin1Char('/') + module);
}

QString moduleCacheDir(const QString &module)
{
    return ensure(cacheDir() + QLatin1Char('/') + module);
}

QString configFile(const QString &module)
{
    // IMTOOL_CONFIG_DIR 重定向 ini 落点 —— 探针构造真页面会触发 touchParams → saveSettings，
    // 不重定向就会把用户真实的 config/<模块>.ini 覆写成探针夹具值。
    const QString redirect = qEnvironmentVariable("IMTOOL_CONFIG_DIR");
    if (!redirect.isEmpty())
        return redirect + QLatin1Char('/') + module + QStringLiteral(".ini");
    return configDir() + QLatin1Char('/') + module + QStringLiteral(".ini");
}

void ensureDirs()
{
    ensure(configDir());
    ensure(dataDir());
    ensure(cacheDir());
}

QList<int> commaInts(const QString &module, const QString &key)
{
    const QSettings s = settings(module);
    const QVariant saved = s.value(key);
    QStringList parts;
    if (saved.userType() == QMetaType::QStringList)
        parts = saved.toStringList();
    else
        parts = saved.toString().split(QLatin1Char(','), Qt::SkipEmptyParts);

    QList<int> out;
    for (const QString &part : parts) {
        bool ok = false;
        const int value = part.trimmed().toInt(&ok);
        if (!ok)
            return {};   // 有一项不是整数 → 整行作废，调用方回退默认值
        out << value;
    }
    return out;
}

QString joinCommaInts(const QList<int> &values)
{
    QStringList parts;
    for (int value : values)
        parts << QString::number(value);
    return parts.join(QLatin1Char(','));
}

} // namespace appconfig
