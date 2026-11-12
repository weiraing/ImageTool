#include "features/idphoto/IdBackset.h"

#include "core/io/ImageIO.h"
#include "features/idphoto/IdMatting.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace algo {

namespace {

// Delphi 的 TColor 是 0x00BBGGRR（**低字节是红**）。DFM 里的十进制字面量按此换算成 QRgb。
constexpr QRgb tcolor(int bgr)
{
    return qRgb(bgr & 0xFF, (bgr >> 8) & 0xFF, (bgr >> 16) & 0xFF);
}

QString normalized(const QString &path)
{
    return path.isEmpty() ? QString() : QDir::cleanPath(path);
}

} // namespace

QVector<BackgroundPreset> defaultBackgroundPresets()
{
    return {
        {QString::fromUtf8(QT_TRANSLATE_NOOP("IdBackset", "白")), 0, tcolor(0x00FFFFFF), {}},
        {QString::fromUtf8(QT_TRANSLATE_NOOP("IdBackset", "蓝")), 0, tcolor(0x00FF0000), {}},
        {QString::fromUtf8(QT_TRANSLATE_NOOP("IdBackset", "标准蓝")), 0, tcolor(14388803), {}},
        {QString::fromUtf8(QT_TRANSLATE_NOOP("IdBackset", "红")), 0, tcolor(0x000000FF), {}},
        {QString::fromUtf8(QT_TRANSLATE_NOOP("IdBackset", "青")), 0, tcolor(0x00FFFF00), {}},
        {QString::fromUtf8(QT_TRANSLATE_NOOP("IdBackset", "背景图 1")), 1, qRgb(0, 0, 0),
         QStringLiteral("6")},
        {QString::fromUtf8(QT_TRANSLATE_NOOP("IdBackset", "背景图 2")), 1, qRgb(0, 0, 0),
         QStringLiteral("7")},
        {QString::fromUtf8(QT_TRANSLATE_NOOP("IdBackset", "背景图 3")), 1, qRgb(0, 0, 0),
         QStringLiteral("8")},
    };
}

QString backgroundPresetDisplayName(const BackgroundPreset &p)
{
    return QCoreApplication::translate("IdBackset", p.name.toUtf8().constData());
}

QString resolveBackgroundImage(const QString &specsDir, const QString &imageName)
{
    if (imageName.isEmpty())
        return {};
    // 绝对路径 = 用户在「背景图片...」里自选的文件（不进内置 backimage/ 目录）。
    if (QFileInfo(imageName).isAbsolute())
        return QFileInfo::exists(imageName) ? imageName : QString();
    if (specsDir.isEmpty())
        return {};
    const QString path = specsDir + QStringLiteral("/backimage/") + imageName
                         + QStringLiteral(".jpg");
    return QFileInfo::exists(path) ? path : QString();
}

QString builtinBacksetSample(const QString &specsDir)
{
    if (specsDir.isEmpty())
        return {};
    const QString path = specsDir + QStringLiteral("/backset.png");
    return QFileInfo::exists(path) ? path : QString();
}

QImage composeBacksetSample(const BackgroundPreset &p, const QString &specsDir)
{
    const QString samplePath = builtinBacksetSample(specsDir);
    if (samplePath.isEmpty())
        return {};
    const QImage sample = loadImage(samplePath);
    if (sample.isNull())
        return {};
    const QImage cutout = sample.convertToFormat(QImage::Format_ARGB32);
    if (p.kind != 1)
        return compositeOnColor(cutout, p.color);
    const QString bgPath = resolveBackgroundImage(specsDir, p.imageName);
    if (bgPath.isEmpty())
        return {};
    const QImage bg = loadImage(bgPath);
    if (bg.isNull())
        return {};
    return compositeOnImage(cutout, bg);
}

QImage composeGradientSample(const QString &specsDir, QRgb from, QRgb to, bool horizontal)
{
    const QString samplePath = builtinBacksetSample(specsDir);
    if (samplePath.isEmpty())
        return {};
    const QImage sample = loadImage(samplePath);
    if (sample.isNull())
        return {};
    const QImage cutout = sample.convertToFormat(QImage::Format_ARGB32);
    return compositeOnImage(cutout, gradientBackground(cutout.size(), from, to, horizontal));
}

BacksetResult presetToResult(const BackgroundPreset &p, const QString &specsDir)
{
    BacksetResult r;
    if (p.kind == 1) {
        r.kind = IdBgKind::Image;
        r.imagePath = resolveBackgroundImage(specsDir, p.imageName);
    } else {
        r.kind = IdBgKind::Color;
        r.color = p.color;
    }
    return r;
}

int matchBackgroundPreset(const QVector<BackgroundPreset> &presets, const QString &specsDir,
                          IdBgKind kind, QRgb color, const QString &imagePath)
{
    const QString want = normalized(imagePath);
    for (int i = 0; i < presets.size(); ++i) {
        const BackgroundPreset &p = presets.at(i);
        if (kind == IdBgKind::Color) {
            if (p.kind == 0 && p.color == color)
                return i;
            continue;
        }
        if (kind != IdBgKind::Image || p.kind != 1 || want.isEmpty())
            continue;
        const QString have = normalized(resolveBackgroundImage(specsDir, p.imageName));
        // Windows 下同一文件可能有大小写/分隔符差异 ⇒ 按规范化路径不区分大小写比。
        if (!have.isEmpty() && QString::compare(have, want, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

} // namespace algo
