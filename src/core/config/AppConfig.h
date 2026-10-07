#pragma once

#include <QList>
#include <QSettings>
#include <QString>

// 软件运行目录下的三类数据目录（便携化：不写注册表、不写用户 AppData）。
//
//   <exe>/config/<模块>.ini    模块参数与开关（软件设置）
//   <exe>/data/<模块>/…        用户数据（参数预设、素材列表等，需长期保留）
//   <exe>/cache/<模块>/…       可再生的缓存（主题箭头位图等，删掉会自动重建）
//   <exe>/i18n/…               翻译目录（imtool_<locale>.qm，见 app/Language.h）
//
// 「模块」= 功能模块名（docclean / compress / mosaic / theme），
// 用它做文件名或子目录名，三个模块的设置互不干扰。
namespace AppConfig {

// 软件运行目录（可执行文件所在目录）。开发期从 build/ 运行即指 build/。
QString rootDir();

// 三个数据根目录的绝对路径
QString configDir();   // <root>/config
QString dataDir();     // <root>/data
QString cacheDir();    // <root>/cache

// 模块专属子目录（不存在时创建）：data/<模块>、cache/<模块>
QString moduleDataDir(const QString &module);
QString moduleCacheDir(const QString &module);

// 模块配置文件：config/<模块>.ini（只给路径，不创建文件）
QString configFile(const QString &module);

// 随软件分发的只读素材也放在 data/<模块>/ 下（手写字体、纸张底图、出厂预设），
// 与用户自己写的东西靠目录名分开：出厂预设进 presets/system，「另存为…」进 presets/user，
// 删除只放行后者。目录名一律用英文 —— 它们会出现在文件对话框与预设文件的路径里。
// 取路径直接用上面的 moduleDataDir()。

// 翻译目录：<root>/i18n —— 放 imtool_<语言代号>.qm（见 app/Language.h）。
// 和 data/ 下的素材一样随程序分发，但语言包允许用户自行增补：丢一个 .qm 进去就能多一门语言。
QString i18nDir();

// 首次运行时创建 config / data / cache / i18n 四个目录。main() 里 QApplication 之后调用一次。
void ensureDirs();

// 打开某模块的设置文件（INI 格式，Qt6 下 INI 一律按 UTF-8 读写）。
//     QSettings s = AppConfig::settings(QStringLiteral("mosaic"));
inline QSettings settings(const QString &module)
{
    return QSettings(configFile(module), QSettings::IniFormat);
}

// 读写一行「逗号分隔的整数」（如 [shell] 里的 rect / workspace）。
// 为什么不直接用 QSettings 的 QStringList：INI 的读写并不对称 —— 我们写入
// "10,10,1320,624" 这样的字符串时 Qt 会带引号存，读回来还是 QString；可一旦用户
// 手工编辑 ini 把引号删了，同一行读回来就变成 QStringList，toString() 给出空串，
// 旧配置静默失效。所以读的时候两种都认。
QList<int> commaInts(const QString &module, const QString &key);
QString joinCommaInts(const QList<int> &values);

} // namespace AppConfig
