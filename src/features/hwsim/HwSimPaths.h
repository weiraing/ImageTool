#pragma once

#include <QString>

// 手写模拟：素材路径解析（纯函数，无 UI / 无 I/O / 不依赖 AppConfig）。素材根 = <exe>/data/hwsim（分发素材与用户数据同树，靠目录名分开）。
// ⚠️ moduleDataDir 以参数注入（算法层不 include AppConfig.h），探针才能喂确定性夹具、门禁才可移植。
namespace hwsim {

inline constexpr const char *kFontsSub = "fonts";
inline constexpr const char *kBackgroundsSub = "backgrounds";
inline constexpr const char *kFactoryPresetSub = "presets/system";
inline constexpr const char *kUserPresetSub = "presets/user";

QString hwsimAssetPath(const QString &moduleDataDir, const char *sub,
                       const QString &name = QString());

// 预设 / ini 里写相对路径时，一律相对**素材根目录**解析
QString hwsimResolveAssetPath(const QString &moduleDataDir, const QString &path);

// 与 hwsimResolveAssetPath 互逆：文件在素材目录里就写成相对路径，让预设可随软件搬走。
// 参考软件存的是绝对路径，那种预设仍能读（换机器失效）；我们自己另存的一律写相对路径。
QString hwsimPortableAssetPath(const QString &moduleDataDir, const QString &path);

} // namespace hwsim
