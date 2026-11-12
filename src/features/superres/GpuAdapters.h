#pragma once

#include <QString>
#include <QVector>

namespace superres {

struct GpuAdapter {
    int index = -1;
    QString name;
    quint32 vendorId = 0;
    qint64 dedicatedVram = 0;
    bool software = false;
};

QVector<GpuAdapter> gpuAdapters();

int preferredAdapterIndex(const QVector<GpuAdapter> &list);
int resolveAdapter(const QVector<GpuAdapter> &list, const QString &device);
// 设备串 → 候选 device_id 序列，供建会话逐个试：点名某块 = 单元素；"dml" = 推荐块 + 其余硬件适配器（显存降序）兜底。
// 带 list 的重载是纯函数（门禁可测）；单参版本自己枚举。
QVector<int> dmlCandidates(const QVector<GpuAdapter> &list, const QString &device);
QVector<int> dmlCandidates(const QString &device);
// 适配器的设备串：推荐那块写 "dml"（不写死名字，换机自动跟上），其余写 "dml:<显卡名>"。
QString deviceKeyFor(const GpuAdapter &adapter, bool recommended);
// 界面显示名（GPU（<这里>）括号里那段）：去掉厂商样板前缀与末尾多余的 "GPU"（一行放不下，完整名给 tooltip）。
// 只影响显示，设备串始终用完整名字（键不能随显示变）。
QString displayName(const QString &adapterName);

// 处理器型号（注册表 ProcessorNameString；机器相关，别进基线）
QString cpuName();
QString cpuDisplayName(const QString &rawName);
QString cpuDisplayName();

} // namespace superres
