#pragma once

#include "features/idphoto/IdPipeline.h"

#include <QImage>
#include <QRgb>
#include <QString>
#include <QVector>

namespace algo {

// 「默认背景设置」（复刻 TFRM_BACKSET）的背景预设项。原窗体右侧色板：Shape1..5 五色块 + Image6..8 三张内置图；
// 点中任一项左侧 Img_Sample 预览窗即合成样例人像，确定后成为默认背景。渐变不是预设项，由对话框另一组控件单独合成。
struct BackgroundPreset {
    QString name;
    int kind = 0;
    QRgb color = qRgb(255, 255, 255);
    QString imageName;
};

// ⚠️ Delphi 的 TColor 是 0x00BBGGRR（低字节是红）⇒ 14388803 = 0x00DB9B43 = RGB(67,155,219)。
QVector<BackgroundPreset> defaultBackgroundPresets();

// 预设显示名（QT_TRANSLATE_NOOP 存中文原文，这里按 "IdBackset" 上下文翻译）。
QString backgroundPresetDisplayName(const BackgroundPreset &p);

QString resolveBackgroundImage(const QString &specsDir, const QString &imageName);

QString builtinBacksetSample(const QString &specsDir);

QImage composeBacksetSample(const BackgroundPreset &p, const QString &specsDir);
QImage composeGradientSample(const QString &specsDir, QRgb from, QRgb to, bool horizontal);

// 预设 → 页面背景状态（门禁缝，纯函数）。
struct BacksetResult {
    IdBgKind kind = IdBgKind::Color;
    QRgb color = qRgb(255, 255, 255);
    QString imagePath;
};
BacksetResult presetToResult(const BackgroundPreset &p, const QString &specsDir);

int matchBackgroundPreset(const QVector<BackgroundPreset> &presets, const QString &specsDir,
                          IdBgKind kind, QRgb color, const QString &imagePath);

} // namespace algo
