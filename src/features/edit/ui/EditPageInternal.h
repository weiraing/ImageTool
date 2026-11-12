#pragma once

// EditPage 各实现分片共用的常量、工具函数与公共前置头（每个分片只需一行 include）。
// ⚠️ 这里的函数必须显式 inline：多 TU 各有一个定义时，缺 inline 就是链接期重定义。

#include "features/edit/ui/EditPage.h"

#include "core/io/ImageIO.h"
#include "features/edit/Inpaint.h"
#include "features/edit/Sam.h"
#include "features/edit/Transform.h"
#include "features/superres/SuperRes.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/ParamCard.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace editpage {

// ⚠️ 改按钮尺寸或 miniRow 的上下 margin（27 + 5 + 5）时，这个常量要一起重算。
inline constexpr int kMiniBarHeight = 37;

struct RemoveModeDef { algo::RemoveMode mode; const char *tip; const char *name; };
inline constexpr RemoveModeDef kRemoveModeDefs[] = {
    {algo::RemoveMode::Smooth,
     QT_TRANSLATE_NOOP("EditPage", "适合纯色/渐变背景上的水印"),
     QT_TRANSLATE_NOOP("EditPage", "平滑填充")},
    {algo::RemoveMode::Edge,
     QT_TRANSLATE_NOOP("EditPage", "边界向内扩散，边缘结构最直"),
     QT_TRANSLATE_NOOP("EditPage", "边缘填充")},
    {algo::RemoveMode::Texture,
     QT_TRANSLATE_NOOP("EditPage", "适合有纹理的背景，效果最稳"),
     QT_TRANSLATE_NOOP("EditPage", "纹理修补")},
    {algo::RemoveMode::Ai,
     QT_TRANSLATE_NOOP("EditPage", "过渡最自然，也最慢"),
     QT_TRANSLATE_NOOP("EditPage", "AI 修补")},
    {algo::RemoveMode::Texture2,
     QT_TRANSLATE_NOOP("EditPage", "与上一档相互独立的算法，可对比选用"),
     QT_TRANSLATE_NOOP("EditPage", "纹理修补(2)")},
};
inline constexpr int kRemoveModes = int(algo::RemoveMode::Count);
inline constexpr int kDefaultRemoveMode = int(algo::RemoveMode::Texture);

// 编译期：kRemoveModeDefs 必须与 algo::RemoveMode 一一对应（无重复、无遗漏）。
// 漏一档（按钮凭空消失）或写重（两个按钮同 id）都在这里编译失败。
constexpr bool removeModeDefsCoverAll()
{
    bool seen[kRemoveModes] = {};
    for (const RemoveModeDef &d : kRemoveModeDefs) {
        const int i = int(d.mode);
        if (i < 0 || i >= kRemoveModes || seen[i])
            return false;
        seen[i] = true;
    }
    for (int i = 0; i < kRemoveModes; ++i)
        if (!seen[i])
            return false;
    return true;
}
static_assert(removeModeDefsCoverAll(),
              "kRemoveModeDefs 必须与 algo::RemoveMode 一一对应（无重复、无遗漏）");

// 抹除的接缝羽化宽度（像素）。⚠️ 恒为 0（硬切，复刻原版引擎）：开羽化会持续破坏保真度，
// 别改回 3；需要外扩时用界面已有的「外扩像素」控件（removeDilate_）。
inline constexpr int kRemoveFeather = 0;

// 选区工具序号（与 EditCanvas::SelectTool 一致）。⚠️ 只能末尾追加，插中间会让既有 id 全错位。
inline constexpr int kSelectBrush = 0, kSelectEraser = 1, kSelectRect = 2,
                     kSelectPolygon = 3, kSelectLasso = 4, kSelectSmartPen = 5;

// 「画笔大小」滑杆的取值域。⚠️ 界面值是「直径」，画布要的是半径 → 消费处除以 2（见 wireSignals）。
inline constexpr int kBrushMin = 2, kBrushMax = 100, kBrushDefault = 50;

inline constexpr int kDrawLine = 0, kDrawFreeLine = 1, kDrawRect = 2,
                     kDrawEllipse = 3, kDrawArrow = 4;

// 裁剪比例档位（复刻参考软件 CropType，它的隐藏值写在注释里）
struct CropRatio { const char *text; double value; };
inline constexpr CropRatio kCropRatios[] = {
    {QT_TRANSLATE_NOOP("EditPage", "自定义"),        -1.0},
    {QT_TRANSLATE_NOOP("EditPage", "保持原始比例"),   0.0},
    {QT_TRANSLATE_NOOP("EditPage", "1:1 正方形"),     1.0},
    {QT_TRANSLATE_NOOP("EditPage", "3:2 横幅"),       1.5},
    {QT_TRANSLATE_NOOP("EditPage", "4:3 横幅"),       1.3333333},
    {QT_TRANSLATE_NOOP("EditPage", "6:4 横幅"),       1.5},
    {QT_TRANSLATE_NOOP("EditPage", "5:4 横幅"),       1.25},
    {QT_TRANSLATE_NOOP("EditPage", "7:5 横幅"),       1.4},
    {QT_TRANSLATE_NOOP("EditPage", "16:9 宽屏"),      1.7777778},
    {QT_TRANSLATE_NOOP("EditPage", "9:16 竖屏"),      0.5625},
};
inline constexpr int kCropRatioCount = int(sizeof(kCropRatios) / sizeof(kCropRatios[0]));

// 绘制 / 文字共用的预设色（第一项给「自定义…」留位）
struct PresetColor { const char *text; const char *hex; };
inline constexpr PresetColor kPresetColors[] = {
    {QT_TRANSLATE_NOOP("EditPage", "红色"),   "#E61E1E"},
    {QT_TRANSLATE_NOOP("EditPage", "橙色"),   "#F0862B"},
    {QT_TRANSLATE_NOOP("EditPage", "黄色"),   "#F2C200"},
    {QT_TRANSLATE_NOOP("EditPage", "绿色"),   "#12A150"},
    {QT_TRANSLATE_NOOP("EditPage", "蓝色"),   "#2F6FEB"},
    {QT_TRANSLATE_NOOP("EditPage", "紫色"),   "#7C4DFF"},
    {QT_TRANSLATE_NOOP("EditPage", "黑色"),   "#16181C"},
    {QT_TRANSLATE_NOOP("EditPage", "白色"),   "#FFFFFF"},
};
inline constexpr int kPresetColorCount = int(sizeof(kPresetColors) / sizeof(kPresetColors[0]));

// 可用字体族：中文优先，装上哪个列哪个（不装的就别摆个选不动的下拉）
inline QStringList availableFonts()
{
    QStringList wanted{QStringLiteral("微软雅黑"), QStringLiteral("黑体"),
                       QStringLiteral("宋体"),     QStringLiteral("楷体"),
                       QStringLiteral("仿宋"),     QStringLiteral("Arial"),
                       QStringLiteral("Times New Roman")};
    QStringList out;
    const QStringList have = QFontDatabase::families();
    for (const QString &w : wanted)
        if (have.contains(w))
            out << w;
    if (out.isEmpty())
        out << QFontDatabase::families().value(0);
    return out;
}

// 是不是「正在打字」的控件。空格与 Ctrl+C 在这些控件里必须保持原生语义
inline bool isTextEntry(const QWidget *w)
{
    return qobject_cast<const QLineEdit *>(w) != nullptr
        || qobject_cast<const QAbstractSpinBox *>(w) != nullptr;
}

} // namespace editpage
