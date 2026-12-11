#include "infer/GpuAdapters.h"

#include <QSettings>
#include <QString>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>

namespace infer {

namespace {

const GUID kIdxgiFactory1 = {0x770aae78, 0xf26f, 0x4dba,
                             {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
constexpr qint64 kDiscreteVramFloor = qint64(1) << 30;   // 1GB

QVector<GpuAdapter> enumerateAdapters()
{
    QVector<GpuAdapter> out;
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(::CreateDXGIFactory1(kIdxgiFactory1, reinterpret_cast<void **>(&factory)))
        || !factory)
        return out;

    for (UINT i = 0;; ++i) {
        IDXGIAdapter1 *adapter = nullptr;
        if (factory->EnumAdapters1(i, &adapter) != S_OK || !adapter)
            break;
        DXGI_ADAPTER_DESC1 desc{};
        if (adapter->GetDesc1(&desc) == S_OK) {
            GpuAdapter a;
            a.index = int(i);
            a.name = QString::fromWCharArray(desc.Description).trimmed();
            a.vendorId = desc.VendorId;
            a.deviceId = desc.DeviceId;
            a.dedicatedVram = qint64(desc.DedicatedVideoMemory);
            a.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
            a.discrete = classifyDiscrete(a.vendorId, a.dedicatedVram, a.software);
            out.append(a);
        }
        adapter->Release();
    }
    factory->Release();
    return out;
}

} // namespace

const QVector<GpuAdapter> &gpuAdapters()
{
    static const QVector<GpuAdapter> cached = enumerateAdapters();
    return cached;
}

bool classifyDiscrete(quint32 vendorId, qint64 dedicatedVram, bool software)
{
    if (software)
        return false;
    if (vendorId == kVendorNvidia)
        return true;
    return dedicatedVram >= kDiscreteVramFloor;
}

int preferredAdapterIndex(const QVector<GpuAdapter> &list)
{
    int best = -1;
    for (int i = 0; i < list.size(); ++i) {
        const GpuAdapter &a = list.at(i);
        if (a.software || a.index < 0)
            continue;
        if (best < 0 || a.dedicatedVram > list.at(best).dedicatedVram
            || (a.dedicatedVram == list.at(best).dedicatedVram && a.index < list.at(best).index))
            best = i;
    }
    return best;
}

int resolveAdapter(const QVector<GpuAdapter> &list, const QString &device)
{
    if (!device.startsWith(QLatin1String("dml")))
        return -1;
    const int colon = device.indexOf(QLatin1Char(':'));
    if (colon < 0)
        return preferredAdapterIndex(list);
    const int pos = adapterIndexByName(list, device.mid(colon + 1));
    return pos >= 0 ? pos : preferredAdapterIndex(list);
}

int adapterIndexByName(const QVector<GpuAdapter> &list, const QString &name)
{
    for (int i = 0; i < list.size(); ++i) {
        if (!list.at(i).software && list.at(i).name == name)
            return i;
    }
    return -1;
}

QString adapterNameByIndex(const QVector<GpuAdapter> &list, int index)
{
    for (const GpuAdapter &a : list) {
        if (a.index == index)
            return a.name;
    }
    return QStringLiteral("GPU %1").arg(index);
}

QString cpuName()
{
    // 不引 WMI，也不多一个依赖
    QSettings reg(QStringLiteral(
                      "HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0"),
                  QSettings::NativeFormat);
    return reg.value(QStringLiteral("ProcessorNameString")).toString();
}

} // namespace infer
