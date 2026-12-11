#pragma once

#include <QColor>
#include <QString>

class QApplication;
class QIcon;
class QPushButton;
class QWidget;

// 全局视觉：调色板、样式表、内置矢量图标。
// 所有界面模块统一从这里取色与取图标，保证风格一致。
namespace theme {

constexpr const char *kAccent = "#2F6FEB";
constexpr const char *kAccentHover = "#1E5AD6";
constexpr const char *kAccentPressed = "#1747B0";
constexpr const char *kAccentSoft = "#E9F0FE";
constexpr const char *kAccentSoftDeep = "#C9DBFB";   // 按下档：比悬停 accentSoft 明显深一档，点击有可感知反馈
constexpr const char *kWindowBg = "#F0F1F3";
constexpr const char *kSurface = "#FFFFFF";
constexpr const char *kSidebarBg = "#FFFFFF";
constexpr const char *kCanvasBg = "#E4E5E8";
// 列表视图斑马纹的灰档：白底页隔行铺它；画布灰底页反过来隔行铺白（kSurface）。
constexpr const char *kListZebra = "#F1F3F6";
constexpr const char *kBorder = "#E4E5E8";
constexpr const char *kBorderStrong = "#D2D4D9";
constexpr const char *kText = "#16181C";
constexpr const char *kTextSecondary = "#5F646C";
constexpr const char *kTextMuted = "#9AA0A8";
constexpr const char *kSuccess = "#12A150";
constexpr const char *kWarning = "#D97706";
constexpr const char *kDanger = "#E60012";
constexpr const char *kDangerSoft = "#FDECEE";

//    手写墨色）是产品数据，不归主题管，别往这里搬。
inline const QColor kCheckerLight("#F2F2F2");
inline const QColor kCheckerDark("#D8D8D8");
// 深色透明棋盘格（抠图背景）：与浅色格一样代表无背景，仅底衬明暗不同。
inline const QColor kCheckerDeepLight("#3B3B3B");
inline const QColor kCheckerDeepDark("#242424");
inline const QColor kOverlayGrid(16, 18, 22, 165);
inline const QColor kMosaicGrid(235, 25, 25);
inline const QColor kCropShade(20, 23, 28, 96);

// 标题行行高 = 行内控件高度（CanvasPane/ImageListPanel/HwSimPage 三处表头钉同一值才等高，自定义表头控件也钉它）。
// ⚠️ 必须显式 setFixedHeight：样式表 QPushButton 的 min-height 会盖掉最小高度，不钉住按钮会被压矮、与相邻不齐。
constexpr int kHeadButtonHeight = 24;

// 加高的窗格标题行（SidebarPage 口径：预览行、右栏操作带、下方紧凑列表标题行同高；
// 经 CanvasPane::setHeadHeight 生效）。
constexpr int kTallPaneHead = 40;   // SidebarPage 三处标题行（预览/操作带/列表标题）统一 40

// 标题行功能钮固定占位：30×30 钮 + 4px 间距 = 34px 节距，每颗钮只占一个等宽槽位。
constexpr int kHeadSlotWidth = 30;
constexpr int kHeadSlotGap = 4;

// SidebarPage 右栏参数页签行：独立于标题行的紧凑页签带（只降这一行，标题行不动）。
constexpr int kSidebarTabBarHeight = 28;

// 表头与下面内容之间的间距：两个窗格共用同一个值，左右两栏内容顶边才齐平。
// ⚠️ 别在其中一处单独改（差 2px 列表就比画布矮一截），要改就改这里。
constexpr int kPaneSpacing = 4;

void apply(QApplication *app);

void applyWheelGuard(QWidget *root);

// 印章页口径：下拉一律不靠滚轮换项（有焦点也不放行、不在滚动区里也吞掉），只装组合框。
void applyStrictComboWheelGuard(QWidget *root);

// color 无效（默认）= 自动取色：按语义色表上色（Theme.cpp 的 autoIconColor，未登记回退墨色）。
// ⚠️ 窗口控制键、强调底白图标、取色色块等场景必须显式传色，别依赖默认值。
QIcon icon(const QString &name, int px = 16, const QColor &color = QColor());

// 「常色 + 禁用态」两套位图的 QIcon。normal 无效 = 自动取色（同 icon()）。
// ⚠️ 单色 QIcon 在 setEnabled(false) 后 Qt 几乎不淡化，须自己 addPixmap 一套 Disabled 位图才会真变灰。
QIcon iconDual(const QString &name, int px, const QColor &normal, const QColor &disabled);

// 仅图标的紧凑按钮：tooltip 与 accessibleName 用中文说明（识别与自动化用）。
QPushButton *iconButton(const QString &iconKey, const QString &tip, int side = 28,
                        int iconPx = 16);

// 图标 + 文字的次级按钮。
// ⚠️ accessibleName 固定取 text（不是 tip）——改提示文案才不会静默改掉自动化契约名；要另起名请在调用处显式 set。
QPushButton *glyphButton(const QString &iconKey, const QString &text,
                         const QString &tip = QString());

// 图标 + 文字的强调色按钮：模块主操作（白字+强调底；图标另备禁用态配色，避免白图标落浅灰底看不见）。
QPushButton *accentButton(const QString &iconKey, const QString &text,
                          const QString &tip = QString());
} // namespace theme
