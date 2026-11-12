#include "features/mosaic/MosaicPreset.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QSettings>

namespace {

const char *const kFactoryPresetOrder[] = {
    "缺省设置", "横版", "竖版", "花式", "混合", "使用全部图片",
};

} // namespace

namespace algo {

QString mosaicPresetSubdir(bool factory)
{
    return QString::fromUtf8(factory ? "presets/system" : "presets/user");
}

QString mosaicPresetFileName(const QString &name)
{
    return name + QStringLiteral(".ini");
}

QVector<QString> mosaicFactoryPresetOrder()
{
    QVector<QString> out;
    for (const char *want : kFactoryPresetOrder)
        out.append(QString::fromUtf8(want));
    return out;
}

QVector<MosaicPresetEntry> mosaicPresetEntries(const QString &userDir,
                                               const QStringList &userFiles,
                                               const QString &factoryDir,
                                               const QStringList &factoryFiles)
{
    QVector<MosaicPresetEntry> out;
    // 先列用户自己的（数量少、更常用），再列出厂预设。
    // 顺序与「手写模拟」的预设下拉一致，两个模块看起来是同一套东西。
    const QDir ud(userDir);
    for (const QString &f : userFiles)
        out.append(MosaicPresetEntry{QFileInfo(f).completeBaseName(), ud.absoluteFilePath(f)});
    // 出厂预设按参考软件下拉里的原始顺序列；表里没提到的文件接在后面，
    // 保证「放在 resources 里就能用」。
    const QDir fd(factoryDir);
    QSet<QString> listed;
    for (const QString &want : mosaicFactoryPresetOrder()) {
        const QString f = mosaicPresetFileName(want);
        if (!factoryFiles.contains(f))
            continue;
        listed.insert(f);
        out.append(MosaicPresetEntry{want, fd.absoluteFilePath(f)});
    }
    for (const QString &f : factoryFiles) {
        if (listed.contains(f))
            continue;
        out.append(MosaicPresetEntry{QFileInfo(f).completeBaseName(), fd.absoluteFilePath(f)});
    }
    return out;
}

void mosaicPresetWrite(const QString &path, const MosaicPresetData &data)
{
    QSettings s(path, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("preset"));
    for (auto it = data.values.constBegin(); it != data.values.constEnd(); ++it)
        s.setValue(it.key(), it.value());
    s.setValue(QStringLiteral("tileDir"), data.tileDir);
    s.setValue(QStringLiteral("maskPath"), data.maskPath);
    s.endGroup();
    s.sync();
}

bool mosaicPresetRead(const QString &path, MosaicPresetData *data)
{
    if (!QFileInfo::exists(path))
        return false;
    QSettings s(path, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("preset"));
    QHash<QString, QVariant> got;
    const QStringList keys = s.allKeys();
    for (const QString &k : keys)
        got.insert(k, s.value(k));
    data->tileDir = s.value(QStringLiteral("tileDir")).toString();
    data->maskPath = s.value(QStringLiteral("maskPath")).toString();
    s.endGroup();
    data->values = got;
    return true;
}

QHash<QString, QVariant> mosaicPresetMerge(const QHash<QString, QVariant> &defaults,
                                           const QHash<QString, QVariant> &stored)
{
    QHash<QString, QVariant> out = defaults;
    // ⚠️ 先取一份键列表再插入：直接在 out 上迭代并 insert 会踩到 QHash 的迭代器失效。
    const QStringList keys = out.keys();
    for (const QString &k : keys) {
        const auto it = stored.constFind(k);
        if (it != stored.constEnd())
            out.insert(k, it.value());
    }
    return out;
}

bool mosaicPresetIsFactory(const QString &presetPath, const QString &factoryDir)
{
    return QFileInfo(presetPath).absolutePath() == QFileInfo(factoryDir).absoluteFilePath();
}

} // namespace algo
