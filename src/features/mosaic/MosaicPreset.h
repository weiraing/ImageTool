#pragma once

// 马赛克「参数预设」的存储层 —— 命名 / 出厂顺序 / 读写 / 合并。
// 放**算法层**：不含任何 QWidget（只有 QtCore），才能被 imtool_algo 消费；交互与套回控件留在页面。
// ⚠️ 用户可见文案不进本 TU —— 那是 UI 的 tr()。

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

namespace algo {

// 预设子目录名（相对 <exe>/data/mosaic）：出厂 presets/system、用户 presets/user。
// ⚠️ 出厂目录**不 mkpath**（构建时拷入的只读素材）；用户目录要 mkpath —— 由调用方做。
QString mosaicPresetSubdir(bool factory);

QString mosaicPresetFileName(const QString &name);

// 出厂预设的**展示顺序**（复刻原版下拉顺序：缺省设置 → 横版/竖版/花式/混合 → 使用全部图片）。
// ⚠️ QDir::Name 按 Unicode 码位排与原版对不上，所以显式列出；表外文件不丢（见 mosaicPresetEntries 兜底）。
QVector<QString> mosaicFactoryPresetOrder();

// 下拉一项：显示名 + 预设文件的绝对路径（userData 存路径 —— 两个目录不同，不能再靠名字反推）。
struct MosaicPresetEntry {
    QString name;
    QString path;
};

// 下拉顺序：先用户预设、再出厂预设（按 mosaicFactoryPresetOrder()，表外按名接后面）。
// ⚠️ 两个文件列表必须是 QDir::entryList(..., QDir::Name) 的输出（已排序）—— 本函数不再排序。
QVector<MosaicPresetEntry> mosaicPresetEntries(const QString &userDir,
                                               const QStringList &userFiles,
                                               const QString &factoryDir,
                                               const QStringList &factoryFiles);

struct MosaicPresetData {
    QHash<QString, QVariant> values;
    QString tileDir;
    QString maskPath;
};

void mosaicPresetWrite(const QString &path, const MosaicPresetData &data);

// 读：path 的 [preset] 组，文件不存在返回 false（不动 *data）。
// ⚠️ values 会同时含 tileDir / maskPath（同一组里）—— 合并用不到（merge 只遍历 defaults 的键）。
bool mosaicPresetRead(const QString &path, MosaicPresetData *data);

// 合并：stored 覆盖 defaults，stored 里**没有**的键回退 defaults
QHash<QString, QVariant> mosaicPresetMerge(const QHash<QString, QVariant> &defaults,
                                           const QHash<QString, QVariant> &stored);

// 这个预设文件是不是**出厂预设**（随软件分发、不可删）。
// ⚠️ 按**目录**判断而不是按名字 —— 用户起一个与出厂同名的预设不该被当成只读。
bool mosaicPresetIsFactory(const QString &presetPath, const QString &factoryDir);

} // namespace algo
