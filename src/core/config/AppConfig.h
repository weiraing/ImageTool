#pragma once

#include <QList>
#include <QSettings>
#include <QString>

// 软件运行目录下的数据目录（便携化：不写注册表、不写 AppData）：config/<模块>.ini 参数；
// data/<模块>/ 用户数据；cache/<模块>/ 可再生缓存。「模块」= 功能模块名，各模块互不干扰。
namespace appconfig {

QString rootDir();

QString configDir();
QString dataDir();
QString cacheDir();

QString moduleDataDir(const QString &module);
QString moduleCacheDir(const QString &module);

// 模块配置文件：config/<模块>.ini（只给路径，不创建文件）。
// 门禁/探针进程设 IMTOOL_CONFIG_DIR 环境变量可把整个 config/ 重定向到临时目录
QString configFile(const QString &module);

// 随软件分发的只读素材也在 data/<模块>/ 下，与用户数据靠目录名分开：出厂预设 presets/system、
// 「另存为…」presets/user（删除只放行后者）；目录名一律英文（会出现在文件对话框与预设路径里）。

void ensureDirs();

// 打开某模块的设置文件（INI 格式，Qt6 下 INI 一律按 UTF-8 读写）。
inline QSettings settings(const QString &module)
{
    return QSettings(configFile(module), QSettings::IniFormat);
}

// 读写一行「逗号分隔的整数」（如 [shell] 的 rect / workspace）。
// ⚠️ 不直接用 QSettings 的 QStringList：INI 读写不对称（用户手删引号后同一行变 QStringList、旧配置静默失效），读时两种都认。
QList<int> commaInts(const QString &module, const QString &key);
QString joinCommaInts(const QList<int> &values);

} // namespace appconfig
