#include "features/hwsim/HwSimPreset.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLatin1Char>
#include <QLatin1String>

#include "features/hwsim/HwSimPaths.h"

namespace hwsim {

const char *const kPresetKeys[] = {
    "red", "green", "blue", "fontPath", "bgPath",
    "wordSpacing", "wordSpacingSigma", "lineGap", "lineGapSigma",
    "fontSize", "fontSizeSigma", "perturbX", "perturbY", "perturbTheta",
    "marginUp", "marginLeft", "marginRight", "marginDown",
};

bool hwsimParsePresetText(const QString &text, const QString &moduleDataDir,
                          QHash<QString, QVariant> *state)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    for (QString &s : lines)
        s = s.trimmed();
    if (lines.size() < kPresetFieldCount)
        return false;

    for (int i = 0; i < kPresetFieldCount; ++i) {
        const QString key = QString::fromLatin1(kPresetKeys[i]);
        if (key == QLatin1String("fontPath") || key == QLatin1String("bgPath"))
            state->insert(key, hwsimResolveAssetPath(moduleDataDir, lines.at(i)));
        else if (key == QLatin1String("perturbTheta"))
            state->insert(key, lines.at(i).toDouble());
        else
            state->insert(key, lines.at(i).toInt());
    }
    return true;
}

QStringList hwsimSerializePreset(const QString &moduleDataDir, const HwSimPresetView &view)
{
    QStringList out;
    for (int i = 0; i < kPresetFieldCount; ++i) {
        const QString key = QString::fromLatin1(kPresetKeys[i]);
        if (key == QLatin1String("fontPath"))
            out << hwsimPortableAssetPath(moduleDataDir, view.fontPath);
        else if (key == QLatin1String("bgPath"))
            out << hwsimPortableAssetPath(moduleDataDir, view.bgPath);
        else if (key == QLatin1String("perturbTheta"))
            out << QString::number(view.perturbTheta, 'f', 2);
        else if (key == QLatin1String("red"))
            out << QString::number(view.ink.red());
        else if (key == QLatin1String("green"))
            out << QString::number(view.ink.green());
        else if (key == QLatin1String("blue"))
            out << QString::number(view.ink.blue());
        else {
            int v = 0;
            if (key == QLatin1String("wordSpacing")) v = view.wordSpacing;
            else if (key == QLatin1String("wordSpacingSigma")) v = view.wordSpacingSigma;
            else if (key == QLatin1String("lineGap")) v = view.lineGap;
            else if (key == QLatin1String("lineGapSigma")) v = view.lineGapSigma;
            else if (key == QLatin1String("fontSize")) v = view.fontSize;
            else if (key == QLatin1String("fontSizeSigma")) v = view.fontSizeSigma;
            else if (key == QLatin1String("perturbX")) v = view.perturbX;
            else if (key == QLatin1String("perturbY")) v = view.perturbY;
            else if (key == QLatin1String("marginUp")) v = view.marginUp;
            else if (key == QLatin1String("marginLeft")) v = view.marginLeft;
            else if (key == QLatin1String("marginRight")) v = view.marginRight;
            else if (key == QLatin1String("marginDown")) v = view.marginDown;
            out << QString::number(v);
        }
    }
    return out;
}

QVector<HwSimPresetEntry> hwsimPresetEntries(const QString &userDir,
                                             const QStringList &userFiles,
                                             const QString &factoryDir,
                                             const QStringList &factoryFiles)
{
    QVector<HwSimPresetEntry> entries;
    for (const QString &f : userFiles)
        entries.append({QFileInfo(f).completeBaseName(), QDir(userDir).absoluteFilePath(f)});
    for (const QString &f : factoryFiles)
        entries.append({QCoreApplication::translate("HwSimPage", "%1（出厂）")
                            .arg(QFileInfo(f).completeBaseName()),
                        QDir(factoryDir).absoluteFilePath(f)});
    return entries;
}

} // namespace hwsim
