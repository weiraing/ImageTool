#include "features/superres/GpuAdapters.h"

#include <QString>
#include <QSettings>

#include <algorithm>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>

namespace superres {

namespace {

const GUID kIdxgiFactory1 = {0x770aae78, 0xf26f, 0x4dba,
                             {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};

} // namespace

QVector<GpuAdapter> gpuAdapters()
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
            a.dedicatedVram = qint64(desc.DedicatedVideoMemory);
            a.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
            out.append(a);
        }
        adapter->Release();
    }
    factory->Release();
    return out;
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
    const QString name = device.mid(colon + 1);
    for (int i = 0; i < list.size(); ++i) {
        if (!list.at(i).software && list.at(i).name == name)
            return i;
    }
    return preferredAdapterIndex(list);
}

QVector<int> dmlCandidates(const QVector<GpuAdapter> &list, const QString &device)
{
    QVector<int> ids;
    const int pos = resolveAdapter(list, device);
    if (pos < 0)
        return ids;
    ids.append(list.at(pos).index);
    if (device.indexOf(QLatin1Char(':')) >= 0)
        return ids;                               // 点名了就不再换别的卡

    // "dml"：推荐那块优先，其余硬件适配器按显存降序兜底
    QVector<int> rest;
    for (int i = 0; i < list.size(); ++i) {
        if (i == pos || list.at(i).software || list.at(i).index < 0)
            continue;
        rest.append(i);
    }
    std::sort(rest.begin(), rest.end(), [&list](int a, int b) {
        return list.at(a).dedicatedVram > list.at(b).dedicatedVram;
    });
    for (int i : rest)
        ids.append(list.at(i).index);
    return ids;
}

QVector<int> dmlCandidates(const QString &device)
{
    return dmlCandidates(gpuAdapters(), device);
}

QString deviceKeyFor(const GpuAdapter &adapter, bool recommended)
{
    return recommended ? QStringLiteral("dml") : QStringLiteral("dml:") + adapter.name;
}

QString displayName(const QString &adapterName)
{
    // 显示口径：GPU（<这里>）—— 参数卡一行放不下完整显卡名，去掉厂商样板前缀与末尾多余的 "GPU"。
    static const char *const kStrip[] = {"NVIDIA GeForce ", "AMD Radeon(TM) ", "Intel(R) ",
                                         "NVIDIA ", "AMD ", "Intel "};
    QString model = adapterName;
    for (const char *p : kStrip) {
        const QString prefix = QLatin1String(p);
        if (!model.startsWith(prefix, Qt::CaseInsensitive) || model.size() <= prefix.size())
            continue;
        model = prefix.endsWith(QLatin1String("(TM) ")) ? QLatin1String("Radeon ") + model.mid(prefix.size())
                                                       : model.mid(prefix.size());
        break;
    }
    const QString gpuSuffix = QStringLiteral(" GPU");
    if (model.size() > gpuSuffix.size() && model.endsWith(gpuSuffix, Qt::CaseInsensitive))
        model.chop(gpuSuffix.size());
    return model;
}

QString cpuName()
{
    // 处理器型号：注册表里的 ProcessorNameString（不引 WMI，也不多一个依赖）。
    QSettings reg(QStringLiteral(
                      "HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0"),
                  QSettings::NativeFormat);
    return reg.value(QStringLiteral("ProcessorNameString")).toString();
}

QString cpuDisplayName(const QString &rawName)
{
    // 纯函数（门禁可测）：把 "AMD Ryzen 9 8940HX with Radeon Graphics" 收成 "AMD Ryzen 9 8940HX"
    QString s = rawName.simplified();
    int cut = -1;
    for (const char *sep : {" with ", " w/ "}) {
        const int at = s.indexOf(QLatin1String(sep), 0, Qt::CaseInsensitive);
        if (at > 0 && (cut < 0 || at < cut))
            cut = at;
    }
    if (cut > 0)
        s.truncate(cut);
    s.remove(QLatin1String("(R)"));
    s.remove(QLatin1String("(TM)"));
    s.remove(QLatin1String("(tm)"));
    return s.simplified();
}

QString cpuDisplayName()
{
    return cpuDisplayName(cpuName());
}

} // namespace superres
