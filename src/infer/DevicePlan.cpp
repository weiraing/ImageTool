#include "infer/DevicePlan.h"

#include <QMutex>
#include <QMutexLocker>

#include <algorithm>

namespace infer {

namespace {

QMutex g_useMutex;
QString g_usedDevice;
QString g_usedEp;

bool usable(const GpuAdapter &a)
{
    return !a.software && a.index >= 0;
}

QVector<int> byVram(const QVector<GpuAdapter> &list, const QVector<int> &ids)
{
    QVector<int> sorted = ids;
    std::sort(sorted.begin(), sorted.end(), [&list](int a, int b) {
        if (list.at(a).dedicatedVram != list.at(b).dedicatedVram)
            return list.at(a).dedicatedVram > list.at(b).dedicatedVram;
        return list.at(a).index < list.at(b).index;
    });
    return sorted;
}

} // namespace

DevicePreference preferenceFromDevice(const QString &device)
{
    if (device == QStringLiteral("cpu"))
        return DevicePreference::Cpu;
    if (device == QStringLiteral("dgpu"))
        return DevicePreference::Discrete;
    if (device == QStringLiteral("igpu"))
        return DevicePreference::Integrated;
    return DevicePreference::Auto;
}

QString preferenceKey(DevicePreference pref)
{
    switch (pref) {
    case DevicePreference::Discrete:   return QStringLiteral("dgpu");
    case DevicePreference::Integrated: return QStringLiteral("igpu");
    case DevicePreference::Cpu:        return QStringLiteral("cpu");
    case DevicePreference::Auto:       break;
    }
    return QStringLiteral("auto");
}

QString adapterDeviceKey(const GpuAdapter &adapter)
{
    return QStringLiteral("dml:") + adapter.name;
}

QVector<int> adaptersByPreference(const QVector<GpuAdapter> &list, DevicePreference pref)
{
    QVector<int> discrete, integrated;
    for (int i = 0; i < list.size(); ++i) {
        const GpuAdapter &a = list.at(i);
        if (!usable(a))
            continue;
        (a.discrete ? discrete : integrated).append(i);
    }
    switch (pref) {
    case DevicePreference::Discrete:   return byVram(list, discrete);
    case DevicePreference::Integrated: return byVram(list, integrated);
    case DevicePreference::Cpu:        return {};
    case DevicePreference::Auto:       break;
    }
    QVector<int> out = byVram(list, discrete);
    out += byVram(list, integrated);
    return out;
}

QStringList deviceCandidates(const QVector<GpuAdapter> &list, const QString &device)
{
    QStringList out;
    if (device.startsWith(QStringLiteral("dml:"))) {
        // 点名的卡不在了（换机 / BIOS 关核显）→ 回综合最强那块，而不是掉 CPU
        const int pos = resolveAdapter(list, device);
        if (pos >= 0)
            out << adapterDeviceKey(list.at(pos));
    }
    if (out.isEmpty()) {
        for (int i : adaptersByPreference(list, preferenceFromDevice(device)))
            out << adapterDeviceKey(list.at(i));
    }
    out << QStringLiteral("cpu");
    out.removeDuplicates();
    return out;
}

void reportDeviceUse(const QString &device, const QString &ep)
{
    QMutexLocker lock(&g_useMutex);
    g_usedDevice = device;
    g_usedEp = ep;
}

QString lastUsedDevice()
{
    QMutexLocker lock(&g_useMutex);
    return g_usedDevice;
}

QString lastUsedEp()
{
    QMutexLocker lock(&g_useMutex);
    return g_usedEp;
}

} // namespace infer
