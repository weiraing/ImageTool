#pragma once

// 硬件探测层：本机显卡枚举（DXGI）、独显/核显判据、处理器型号。
// 只回答「本机有什么」，不做优先级排序（DevicePlan）也不做显示格式化（DeviceNames）。

#include <QString>
#include <QVector>

namespace infer {

// NVIDIA 的 PCI vendor id（判独显用，别在各处再写 0x10DE）
constexpr quint32 kVendorNvidia = 0x10DE;

struct GpuAdapter {
    int index = -1;              // DXGI 适配器序号（= DirectML 的 device_id）
    QString name;                // 完整名字：设备串的键，不能改
    quint32 vendorId = 0;
    quint32 deviceId = 0;
    qint64 dedicatedVram = 0;
    bool software = false;       // Basic Render Driver 之类的软件适配器
    bool discrete = false;       // 独显（见 classifyDiscrete）
};

// 首次调用枚举一次，之后返回缓存 —— 枚举会触发驱动查询，而建一次会话要问好几遍。
// ⚠️ 不响应热插拔（本进程生命周期内视为稳定），换卡需重启程序。
const QVector<GpuAdapter> &gpuAdapters();

// 独显/核显判据（纯函数，门禁可测）：软件适配器不是独显；NVIDIA 恒独显；其余按专用显存
// ≥ 1GB 判独显（Intel/AMD 核显的专用显存实测 128~512MB，Arc/RX 独显都在 4GB 以上）。
bool classifyDiscrete(quint32 vendorId, qint64 dedicatedVram, bool software);

// 综合最强的一块（显存优先，同显存取枚举序号小的）；无硬件适配器 → -1。
int preferredAdapterIndex(const QVector<GpuAdapter> &list);
// 设备串 → 适配器在 list 里的下标（"dml" = 综合最强那块；"dml:<显卡名>" 点名某块，
// 那张卡不在了同样回最强那块）；非 DML 设备串 → -1。
int resolveAdapter(const QVector<GpuAdapter> &list, const QString &device);
// 完整显卡名 → list 下标（跳过软件适配器）；找不到 -1。
int adapterIndexByName(const QVector<GpuAdapter> &list, const QString &name);
// list 下标 → 完整显卡名；找不到给 "GPU <序号>"。
QString adapterNameByIndex(const QVector<GpuAdapter> &list, int index);

// 处理器型号（注册表 ProcessorNameString；机器相关，别进基线）
QString cpuName();

} // namespace infer
