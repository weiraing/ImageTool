#pragma once

#include <QColor>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

// 手写模拟：参数预设的 18 行纯文本格式（顺序不能改，两边预设可互相直接用）。本 TU 只做「文本 ⇄ 状态表」「文件名列表 ⇄ 下拉项」的纯变换（不碰磁盘不碰控件）。
// ⚠️ tr() 一律写显式上下文 QCoreApplication::translate("HwSimPage", …)，否则词条「缺失+失效」、旧译文被删。
namespace hwsim {

// 参考软件 18 行格式的字段**顺序**。顺序是契约：改一行两边的预设就对不上了。
extern const char *const kPresetKeys[];
constexpr int kPresetFieldCount = 18;

struct HwSimPresetView {
    QString fontPath;
    QString bgPath;
    QColor ink = QColor(0, 0, 0);
    double perturbTheta = 0;
    int wordSpacing = 0;
    int wordSpacingSigma = 0;
    int lineGap = 0;
    int lineGapSigma = 0;
    int fontSize = 0;
    int fontSizeSigma = 0;
    int perturbX = 0;
    int perturbY = 0;
    int marginUp = 0;
    int marginLeft = 0;
    int marginRight = 0;
    int marginDown = 0;
};

// 解析：18 行文本（行尾可有换行、可有空行）→ 状态表。行数不足 ⇒ false。
bool hwsimParsePresetText(const QString &text, const QString &moduleDataDir,
                          QHash<QString, QVariant> *state);

QStringList hwsimSerializePreset(const QString &moduleDataDir, const HwSimPresetView &view);

struct HwSimPresetEntry {
    QString name;
    QString path;
};
QVector<HwSimPresetEntry> hwsimPresetEntries(const QString &userDir,
                                             const QStringList &userFiles,
                                             const QString &factoryDir,
                                             const QStringList &factoryFiles);

} // namespace hwsim
