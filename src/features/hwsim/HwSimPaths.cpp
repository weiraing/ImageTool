#include "features/hwsim/HwSimPaths.h"

#include <QDir>
#include <QFileInfo>

namespace hwsim {

QString hwsimAssetPath(const QString &moduleDataDir, const char *sub, const QString &name)
{
    QString dir = moduleDataDir + QLatin1Char('/') + QString::fromUtf8(sub);
    return name.isEmpty() ? dir : dir + QLatin1Char('/') + name;
}

QString hwsimResolveAssetPath(const QString &moduleDataDir, const QString &path)
{
    if (path.isEmpty())
        return QString();
    if (QFileInfo(path).isAbsolute())
        return path;
    // 预设里写相对路径时，一律相对「手写模拟的素材根目录」解析
    return moduleDataDir + QLatin1Char('/') + path;
}

QString hwsimPortableAssetPath(const QString &moduleDataDir, const QString &path)
{
    if (path.isEmpty())
        return path;
    const QString base = QDir::cleanPath(moduleDataDir);
    const QString clean = QDir::cleanPath(path);
    if (clean == base)
        return QString();
    if (clean.startsWith(base + QLatin1Char('/')))
        return clean.mid(base.size() + 1);
    return path;   // 用户自选的外部文件：只能写绝对路径
}

} // namespace hwsim
