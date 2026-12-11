#include "infer/DeviceNames.h"

#include "infer/GpuAdapters.h"

namespace infer {

QString displayName(const QString &adapterName)
{
    static const char *const kStrip[] = {"NVIDIA GeForce ", "AMD Radeon(TM) ", "Intel(R) ",
                                         "NVIDIA ", "AMD ", "Intel "};
    QString model = adapterName;
    for (const char *p : kStrip) {
        const QString prefix = QLatin1String(p);
        if (!model.startsWith(prefix, Qt::CaseInsensitive) || model.size() <= prefix.size())
            continue;
        model = prefix.endsWith(QLatin1String("(TM) "))
                    ? QLatin1String("Radeon ") + model.mid(prefix.size())
                    : model.mid(prefix.size());
        break;
    }
    const QString gpuSuffix = QStringLiteral(" GPU");
    if (model.size() > gpuSuffix.size() && model.endsWith(gpuSuffix, Qt::CaseInsensitive))
        model.chop(gpuSuffix.size());
    return model;
}

QString cpuDisplayName(const QString &rawName)
{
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

} // namespace infer
