#pragma once

#include <QColor>
#include <QString>

class QApplication;
class QIcon;
class QPushButton;
class QWidget;

// 全局视觉：调色板、样式表、内置矢量图标。
// 所有界面模块统一从这里取色与取图标，保证风格一致。
namespace Theme {

// ---------- 调色板 ----------
// 三层灰阶：纯白（侧栏/卡片/参数面板）→ 高级灰（内容背景）→ 深灰（画布/控件底）。
// 层次拉开，避免多种浅灰糊成一片。
constexpr const char *kAccent = "#2F6FEB";
constexpr const char *kAccentHover = "#1E5AD6";
constexpr const char *kAccentPressed = "#1747B0";
constexpr const char *kAccentSoft = "#E9F0FE";
constexpr const char *kWindowBg = "#F0F1F3";     // 内容区背景（高级灰）
constexpr const char *kSurface = "#FFFFFF";      // 卡片 / 面板 / 参数 Tab
constexpr const char *kSidebarBg = "#FFFFFF";    // 左侧导航（纯白，靠右边框分区）
constexpr const char *kCanvasBg = "#E4E5E8";     // 画布凹陷底
constexpr const char *kBorder = "#E4E5E8";
constexpr const char *kBorderStrong = "#D2D4D9";
constexpr const char *kText = "#16181C";
constexpr const char *kTextSecondary = "#5F646C";
constexpr const char *kTextMuted = "#9AA0A8";
constexpr const char *kSuccess = "#12A150";
constexpr const char *kWarning = "#D97706";

// ---------- 画布自绘区域的颜色（QSS 管不到的地方）----------
// ⚠️ 只收「界面观感」的颜色。算法输出里的颜色（马赛克镶元边框、证件照排版线、
//    手写墨色）是产品数据，不归主题管，别往这里搬。
inline const QColor kCheckerLight("#F2F2F2");        // 透明图棋盘格 · 亮格
inline const QColor kCheckerDark("#D8D8D8");         // 透明图棋盘格 · 暗格
inline const QColor kOverlayGrid(16, 18, 22, 165);   // 画布叠加格线（半透明深灰：压得住亮部又不糊暗部）
inline const QColor kCropShade(20, 23, 28, 96);      // 裁剪框外压暗（主流裁剪的通用做法）

// ---------- 初始化 ----------
void apply(QApplication *app);

// 未获焦点的下拉框/数值框不吞滚轮，转给外层滚动区
void applyWheelGuard(QWidget *root);

// ---------- 内置矢量图标（QPainter 现画，无外部资源）----------
// 可用名称：doc/compress/mosaic/idcard/superres/add/folder/remove/clear/rotateL/rotateR/invert/
//          fit/ruler/corners/check/crop/undo/run/stop/save/info/help/
//          computer/drive/image/refresh/up/print/chevronDown/chevronUp/
//          winMin/winMax/winRestore/winClose
QIcon icon(const QString &name, int px = 16, const QColor &color = QColor(kText));

// 仅图标的紧凑按钮：tooltip 与 accessibleName 用中文说明，便于识别与自动化
QPushButton *iconButton(const QString &glyph, const QString &tip, int side = 28);

// 自绘标题栏上的窗口按钮（最小化 / 最大化 / 关闭）：扁平无边框，悬停出底色
QPushButton *windowButton(const QString &glyph, const QString &tip);

// 图标 + 文字的次级按钮。
// ⚠️ `accessibleName` 固定取 **text**（不是 tip）—— 自动化脚本按它定位控件。
//    以前绑的是 tooltip，结果「改一句提示文案」会**静默改掉控件名**，脚本莫名其妙找不到控件。
//    要另起一个名字（如 text 是「选择蒙板图…」而脚本叫「蒙板图」）请在调用处显式 setAccessibleName。
QPushButton *glyphButton(const QString &glyph, const QString &text,
                         const QString &tip = QString());

// 图标 + 文字的**强调色**按钮：用于模块主操作（「开始处理」「保存」）。
// 白字 + 强调底，图标另备一套「禁用态」配色，避免禁用后白图标落在浅灰底上看不见。
// accessibleName 同样固定取 text，理由见 glyphButton。
QPushButton *accentButton(const QString &glyph, const QString &text,
                          const QString &tip = QString());

} // namespace Theme
