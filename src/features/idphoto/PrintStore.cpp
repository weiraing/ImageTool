#include "features/idphoto/PrintStore.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace algo {

namespace {

QString papersPath(const QString &moduleDataDir)
{
    return moduleDataDir + QStringLiteral("/presets/user/idphoto_papers.ini");
}

QString printSetsPath(const QString &moduleDataDir)
{
    return moduleDataDir + QStringLiteral("/presets/user/idphoto_printsets.ini");
}

void writeSheet(QSettings &s, const SheetParams &p)
{
    s.setValue(QStringLiteral("paper"), int(p.paper));
    s.setValue(QStringLiteral("customW"), p.customMM.width());
    s.setValue(QStringLiteral("customH"), p.customMM.height());
    s.setValue(QStringLiteral("landscape"), p.landscape);
    s.setValue(QStringLiteral("cols"), p.cols);
    s.setValue(QStringLiteral("rows"), p.rows);
    s.setValue(QStringLiteral("gapX"), p.gapXMm);
    s.setValue(QStringLiteral("gapY"), p.gapYMm);
    s.setValue(QStringLiteral("autoFill"), p.autoFill);
    s.setValue(QStringLiteral("cutLines"), p.cutLines);
    s.setValue(QStringLiteral("caption"), p.caption);
    s.setValue(QStringLiteral("codeOn"), p.codeOn);
    s.setValue(QStringLiteral("codeStyle"), int(p.codeStyle));
    s.setValue(QStringLiteral("codePos"), int(p.codePos));
    s.setValue(QStringLiteral("codeHeight"), p.codeHeightMm);
    s.setValue(QStringLiteral("codeFont"), p.codeFont);
    s.setValue(QStringLiteral("centered"), p.centered);
    s.setValue(QStringLiteral("originX"), p.originXMm);
    s.setValue(QStringLiteral("originY"), p.originYMm);
    s.setValue(QStringLiteral("backPlatePath"), p.backPlatePath);
}

SheetParams readSheet(const QSettings &s)
{
    SheetParams p;
    p.paper = SheetPaper(s.value(QStringLiteral("paper"), int(SheetPaper::Photo6in)).toInt());
    p.customMM = QSizeF(s.value(QStringLiteral("customW"), 102.0).toDouble(),
                        s.value(QStringLiteral("customH"), 152.0).toDouble());
    p.landscape = s.value(QStringLiteral("landscape"), true).toBool();
    p.cols = s.value(QStringLiteral("cols"), 4).toInt();
    p.rows = s.value(QStringLiteral("rows"), 2).toInt();
    p.gapXMm = s.value(QStringLiteral("gapX"), 1).toInt();
    p.gapYMm = s.value(QStringLiteral("gapY"), 1).toInt();
    p.autoFill = s.value(QStringLiteral("autoFill"), false).toBool();
    p.cutLines = s.value(QStringLiteral("cutLines"), true).toBool();
    p.caption = s.value(QStringLiteral("caption")).toString();
    p.codeOn = s.value(QStringLiteral("codeOn"), true).toBool();
    p.codeStyle = CodeStyle(s.value(QStringLiteral("codeStyle"), int(CodeStyle::Text)).toInt());
    p.codePos = CodePos(s.value(QStringLiteral("codePos"), int(CodePos::Outside)).toInt());
    p.codeHeightMm = s.value(QStringLiteral("codeHeight"), 4.0).toDouble();
    p.codeFont = s.value(QStringLiteral("codeFont")).toString();
    p.centered = s.value(QStringLiteral("centered"), false).toBool();
    p.originXMm = s.value(QStringLiteral("originX"), 1.0).toDouble();
    p.originYMm = s.value(QStringLiteral("originY"), 1.0).toDouble();
    p.backPlatePath = s.value(QStringLiteral("backPlatePath")).toString();
    return p;
}

} // namespace

QVector<CustomPaper> customPapers(const QString &moduleDataDir)
{
    const QString path = papersPath(moduleDataDir);
    QVector<CustomPaper> out;
    if (!QFile::exists(path))
        return out;
    QSettings s(path, QSettings::IniFormat);
    const int n = s.beginReadArray(QStringLiteral("paper"));
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        CustomPaper p;
        p.name = s.value(QStringLiteral("name")).toString();
        p.wmm = s.value(QStringLiteral("wmm")).toDouble();
        p.hmm = s.value(QStringLiteral("hmm")).toDouble();
        if (p.name.isEmpty() || p.wmm <= 0 || p.hmm <= 0)
            continue;
        out << p;
    }
    s.endArray();
    return out;
}

bool saveCustomPapers(const QString &moduleDataDir, const QVector<CustomPaper> &papers)
{
    const QString path = papersPath(moduleDataDir);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings s(path, QSettings::IniFormat);
    s.clear();
    s.beginWriteArray(QStringLiteral("paper"), papers.size());
    for (int i = 0; i < papers.size(); ++i) {
        s.setArrayIndex(i);
        s.setValue(QStringLiteral("name"), papers.at(i).name);
        s.setValue(QStringLiteral("wmm"), papers.at(i).wmm);
        s.setValue(QStringLiteral("hmm"), papers.at(i).hmm);
    }
    s.endArray();
    s.sync();
    return s.status() == QSettings::NoError;
}

QStringList printSetNames(const QString &moduleDataDir, const QString &specId)
{
    QStringList out;
    const QString path = printSetsPath(moduleDataDir);
    if (!QFile::exists(path))
        return out;
    QSettings s(path, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("spec/") + specId);
    const int n = s.beginReadArray(QStringLiteral("set"));
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        const QString name = s.value(QStringLiteral("name")).toString();
        if (!name.isEmpty())
            out << name;
    }
    s.endArray();
    s.endGroup();
    return out;
}

bool savePrintSet(const QString &moduleDataDir, const QString &specId,
                  const QString &name, const SheetParams &p)
{
    if (name.isEmpty())
        return false;
    const QString path = printSetsPath(moduleDataDir);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings s(path, QSettings::IniFormat);
    const QString group = QStringLiteral("spec/") + specId;
    s.beginGroup(group);
    QVector<SheetParams> keep;
    QStringList keepNames;
    const int n = s.beginReadArray(QStringLiteral("set"));
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        const QString nm = s.value(QStringLiteral("name")).toString();
        if (nm.isEmpty() || nm == name)
            continue;
        keepNames << nm;
        keep << readSheet(s);
    }
    s.endArray();
    s.remove(QStringLiteral("set"));
    const QStringList names = keepNames << name;
    keep << p;
    s.beginWriteArray(QStringLiteral("set"), names.size());
    for (int i = 0; i < names.size(); ++i) {
        s.setArrayIndex(i);
        s.setValue(QStringLiteral("name"), names.at(i));
        writeSheet(s, keep.at(i));
    }
    s.endArray();
    s.endGroup();
    s.sync();
    return s.status() == QSettings::NoError;
}

bool loadPrintSet(const QString &moduleDataDir, const QString &specId,
                  const QString &name, SheetParams *out)
{
    if (!out || name.isEmpty())
        return false;
    const QString path = printSetsPath(moduleDataDir);
    if (!QFile::exists(path))
        return false;
    QSettings s(path, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("spec/") + specId);
    const int n = s.beginReadArray(QStringLiteral("set"));
    bool found = false;
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        if (s.value(QStringLiteral("name")).toString() == name) {
            *out = readSheet(s);
            found = true;
            break;
        }
    }
    s.endArray();
    s.endGroup();
    return found;
}

bool removePrintSet(const QString &moduleDataDir, const QString &specId,
                    const QString &name)
{
    const QString path = printSetsPath(moduleDataDir);
    if (!QFile::exists(path))
        return false;
    QSettings s(path, QSettings::IniFormat);
    const QString group = QStringLiteral("spec/") + specId;
    s.beginGroup(group);
    QVector<SheetParams> keep;
    QStringList keepNames;
    const int n = s.beginReadArray(QStringLiteral("set"));
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        const QString nm = s.value(QStringLiteral("name")).toString();
        if (nm.isEmpty() || nm == name)
            continue;
        keepNames << nm;
        keep << readSheet(s);
    }
    s.endArray();
    s.remove(QStringLiteral("set"));
    if (!keepNames.isEmpty()) {
        s.beginWriteArray(QStringLiteral("set"), keepNames.size());
        for (int i = 0; i < keepNames.size(); ++i) {
            s.setArrayIndex(i);
            s.setValue(QStringLiteral("name"), keepNames.at(i));
            writeSheet(s, keep.at(i));
        }
        s.endArray();
    }
    s.endGroup();
    s.sync();
    return s.status() == QSettings::NoError;
}

} // namespace algo
