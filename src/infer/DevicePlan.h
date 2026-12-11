#pragma once

// 设备规划层（纯逻辑，无 IO、无 ORT 依赖，门禁可直接喂假列表）：
// 设备串 ↔ 偏好 ↔ 适配器排序 ↔ 建会话时的候选序列。

#include "infer/GpuAdapters.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace infer {

// 推理设备偏好：Auto = 独显 → 核显 → CPU；其余为强制档。
// 各档仍保留 CPU 兜底（模型跑不起来比慢更糟）。设备串既是界面下拉的 itemData，
// 也是 config/*.ini 里落盘的值。
enum class DevicePreference { Auto, Discrete, Integrated, Cpu };

// 设备串 → 偏好。点名的 "dml:<显卡名>" 按 Auto 排（卡不在了就按自动顺序重挑）。
DevicePreference preferenceFromDevice(const QString &device);
// 偏好的落盘值："auto" / "dgpu" / "igpu" / "cpu"
QString preferenceKey(DevicePreference pref);

// 适配器在候选序列里的设备串：恒为 "dml:<完整显卡名>"（DXGI 序号即 DirectML device_id）。
QString adapterDeviceKey(const GpuAdapter &adapter);

// 按偏好排好的适配器下标（剔除软件适配器）：独显按显存降序、同类按枚举序号；
// Auto 先独显后核显。
QVector<int> adaptersByPreference(const QVector<GpuAdapter> &list, DevicePreference pref);

// 设备串 → 建会话时逐档尝试的候选序列，**末尾恒为 "cpu"**。
// 点名某块卡时只有它 + CPU（用户点了名就别偷偷换卡）。
QStringList deviceCandidates(const QVector<GpuAdapter> &list, const QString &device);

// 最近一次成功建会话的设备与 EP（界面看「模型实际跑在哪块卡上」）。
// 只做展示，不参与调度；模型可能各自落在不同设备上，这里记最后一条。
void reportDeviceUse(const QString &device, const QString &ep);
QString lastUsedDevice();
QString lastUsedEp();

} // namespace infer
