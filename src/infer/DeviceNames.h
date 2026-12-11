#pragma once

// 设备名的**显示口径**（纯函数，门禁可测）：一行放不下完整显卡名，去掉厂商样板前缀与末尾
// 多余的 "GPU"；处理器名去掉 "with Radeon Graphics" 之类的后缀。
// ⚠️ 只影响显示：设备串（ini 落盘值、会话键）始终用完整名字，键不能随显示变。

#include <QString>

namespace infer {

// "NVIDIA GeForce RTX 5060 Laptop GPU" → "RTX 5060 Laptop"
QString displayName(const QString &adapterName);

// "AMD Ryzen 9 8940HX with Radeon Graphics" → "AMD Ryzen 9 8940HX"
QString cpuDisplayName(const QString &rawName);
// 上面那个的便利版：自己读注册表取处理器型号
QString cpuDisplayName();

} // namespace infer
