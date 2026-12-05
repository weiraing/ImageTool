#include "features/idphoto/ui/BackEditDialog.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/ui/DetailCanvas.h"
#include "ui/SwatchStyle.h"
#include "ui/Theme.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QColor>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QLineF>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

// 滚轮+空格缩放的空格键态：只声明用到的 user32 导出函数，避免 windows.h 的宏与 Qt 头文件打架。
#ifdef Q_OS_WIN
extern "C" __declspec(dllimport) short __stdcall GetKeyState(int nVirtKey);
#endif

// 智能背景替换对话框的「常量契约 + 小帮手」：装配（BackEditDialogBuild.cpp）与行为域
// （BackEditDialog.cpp）共用。匿名 ns 保内部链接，函数加 inline 防未用实例化告警。

namespace idui {

namespace {


namespace {

// 窗口与展示区几何（用户口径：窗口随照片自适应，图片四周不留空缺）。
// 视口 = 夹在 [300,718]×[300,590] 的「源图 + 4」（+4 = QSS 1px 边框 ×2，保证贴合档整图
// 不出滚动条）；窗宽 = 视口宽 + 182（右侧 140 工具列 + 间距 + 边距，c73 门禁冻这个关系）
// ⇒ [482,900]；窗高 = 视口高 + 108（页签行 + 底部操作行 + 边距）⇒ [408,698]。
constexpr int kMaxViewH = 590;     // 视口高上限
constexpr int kMinViewH = 300;     // 视口高下限（右栏工具列的硬约束）
constexpr int kChromeH = 108;      // 视口之外的窗高开销（页签行 + 底部操作行 + 边距）
constexpr int kViewW = 450;       // 图像区视口宽（用户口径：定值 300×1.5，照片 contain 缩放贴合）
constexpr int kChromeW = 182;     // 视口之外的窗宽开销（右栏 + 间距 + 边距 + 窗框）
// 缩放停靠点（×贴合档）：贴合窗口 = 最小档，最大 = 5×初始（用户口径）。五档几何步进；
// 档位入口 = 滚轮+空格（画布）/ 窗体滚轮，「重置缩放」回贴合档。
constexpr double kZoomStops[5] = {1.0, 1.5, 2.25, 3.5, 5.0};

// 右栏操作钮图标（撤销/恢复/重载）：32×32 绘制、16×16 显示（2× 超采样），
// 线条取按钮文字色，禁用态给浅色 —— 不引外部资源，几何即语义。
// kind：0=撤销(↶) 1=恢复(↷) 2=重载(⟳)
inline QPixmap opIconPixmap(int kind, const QColor &c)
{
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(c, 3.0);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    if (kind == 0 || kind == 1) {
        // 上半圆弧：撤销 = 左端箭头向下，恢复 = 右端箭头向下（镜像）
        p.drawArc(QRectF(7, 5, 18, 18), 0 * 16, 180 * 16);
        QPolygonF head;
        if (kind == 0) {
            head << QPointF(7, 22) << QPointF(2.6, 14.5) << QPointF(11.4, 14.5);
        } else {
            head << QPointF(25, 22) << QPointF(20.6, 14.5) << QPointF(29.4, 14.5);
        }
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        p.drawPolygon(head);
    } else {
        // 圆弧留缺口，缺口端一枚顺时针箭头（⟳）
        p.drawArc(QRectF(7, 5, 18, 18), 30 * 16, 300 * 16);
        QPolygonF head;
        head << QPointF(27.5, 5.5) << QPointF(19.5, 3.5) << QPointF(25.5, 11.5);
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        p.drawPolygon(head);
    }
    p.end();
    return pm;
}

inline QIcon opIcon(int kind, const QColor &normal, const QColor &disabled)
{
    QIcon icon;
    icon.addPixmap(opIconPixmap(kind, normal), QIcon::Normal);
    icon.addPixmap(opIconPixmap(kind, disabled), QIcon::Disabled);
    return icon;
}

// 涂抹/清除的画布染色（原版截图实测：涂抹=绿色 Transparent，一组皮肤串里另有红/蓝变体）。
constexpr int kTintPaint = 0x00FF00;   // clLime（涂抹标记的显示染色，原版皮肤=绿色 Transparent）

inline QRgb tintHalf(QRgb c, int tint)
{
    return qRgb((qRed(c) + ((tint >> 16) & 0xFF)) / 2,
                (qGreen(c) + ((tint >> 8) & 0xFF)) / 2,
                (qBlue(c) + (tint & 0xFF)) / 2);
}

// 显示染色：仅 0xFF 涂抹标记染绿；0x80（已擦除）与 0x00 显示原图（原版清除=恢复原状）。
inline QImage retint(const QImage &srcArgb, const QImage &markLayer, const QRect &region = QRect())
{
    QImage out = region.isEmpty() ? srcArgb.copy() : srcArgb.copy(region);
    const QRect rc = region.isEmpty() ? srcArgb.rect() : region.intersected(srcArgb.rect());
    const int dx = rc.left(), dy = rc.top();
    for (int y = rc.top(); y <= rc.bottom(); ++y) {
        const uchar *m = markLayer.constScanLine(y);
        const QRgb *srow = reinterpret_cast<const QRgb *>(srcArgb.constScanLine(y));
        QRgb *row = reinterpret_cast<QRgb *>(out.scanLine(y - dy));
        for (int x = rc.left(); x <= rc.right(); ++x)
            if (m[x] == 0xFF)
                row[x - dx] = tintHalf(srow[x], kTintPaint);
    }
    return out;
}

inline QImage blankGray(const QSize &size)
{
    QImage m(size, QImage::Format_Grayscale8);
    m.fill(0);
    return m;
}

// 笔画的圆盘包围盒（外扩 2px 兜住圆盘边缘的取整）
inline QRect strokeBBox(const algo::BackEraserStroke &s)
{
    const double r = s.radius < 1 ? 1 : double(s.radius);
    return QRect(int(s.pos.x() - r) - 2, int(s.pos.y() - r) - 2,
                 int(2 * r) + 5, int(2 * r) + 5);
}

inline void setPreviewLabel(QLabel *lbl, const QImage &img, const QString &emptyText)
{
    if (!lbl)
        return;
    if (img.isNull()) {
        lbl->setPixmap(QPixmap());
        lbl->setText(emptyText);
        return;
    }
    lbl->setText(QString());
    QPixmap pm = QPixmap::fromImage(img);
    // 目标尺寸取滚动区**外框**而非 label 当前尺寸 —— label 会被上一张 pixmap 撑大
    // （widgetResizable 按内容放大），按它缩放 = 大图永远缩不回去、滚动条常驻，
    // 「抠出后」页曾只能滚动看局部。减 2px = QSS 1px 边框 ×2；label 钉成视口大小，
    // 等比缩放后居中（灰带浮底同旧观感），任何尺寸都不再出滚动条。
    QSize avail = lbl->size();
    if (QScrollArea *box = qobject_cast<QScrollArea *>(lbl->parentWidget()->parentWidget()))
        avail = box->size() - QSize(2, 2);
    if (avail.width() > 48 && avail.height() > 48) {
        // ⚠️ 不用 KeepAspectRatio：Qt 走整数除法会截断（同图得 359 宽，画布是 qRound 的 360），
        //    切页时描边框左右各错 1px。这里按 qRound 算，尺寸与画布逐像素对齐。
        const double k = qMin(double(avail.width()) / pm.width(),
                              double(avail.height()) / pm.height());
        pm = pm.scaled(QSize(qRound(pm.width() * k), qRound(pm.height() * k)),
                       Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    // 「原图」页的画布自带 1px 描边（DetailCanvas 的 imageFrame），预览页若没有，切页时
    // 照片边缘的框会突然消失/长出 ⇒ 贴同色同宽的 1px 到 pixmap 上（只动显示，preview_ 原图不脏）。
    if (!pm.isNull()) {
        QPainter p(&pm);
        p.setPen(Qt::NoPen);
        const QColor edge(theme::kBorderStrong);
        p.fillRect(QRect(0, 0, pm.width(), 1), edge);
        p.fillRect(QRect(0, pm.height() - 1, pm.width(), 1), edge);
        p.fillRect(QRect(0, 0, 1, pm.height()), edge);
        p.fillRect(QRect(pm.width() - 1, 0, 1, pm.height()), edge);
    }
    lbl->setFixedSize(avail);
    lbl->setPixmap(pm);
}

} // namespace

namespace {

// 最近邻整数倍放大（任意倍数）：原版显示缓冲是整数最近邻采样；100% 时 1:1 原尺寸
// （原版截图实测：AutoSize 图贴 TScrollBox，无 ×3 —— FormShow 的 ×3 仅是画布控件初值）。
// Color.ini（原版 TFRM_BACK 的色板持久化，口径见 CUT15 §1.6）：Color1..5 = 纯色槽
// （R/G/B 分键），BackImage = 自定义背景图路径，CurColor = 上次选中槽位。
// 落在 AppConfig 根目录（IMTOOL_ROOT 测试重定向天然生效）。
inline QString colorIniPath()
{
    return appconfig::rootDir() + QStringLiteral("/Color.ini");
}

struct ColorIniState
{
    QRgb colors[5];
    bool hasColor[5];
    QString backImage;
    bool exists = false;
};

inline ColorIniState loadColorIni()
{
    ColorIniState st;
    for (int i = 0; i < 5; ++i) {
        st.colors[i] = 0xFFFFFFFF;
        st.hasColor[i] = false;
    }
    QSettings s(colorIniPath(), QSettings::IniFormat);
    st.exists = QFileInfo::exists(colorIniPath());
    for (int i = 1; i <= 5; ++i) {
        const QVariant r = s.value(QStringLiteral("Palette/Color%1/R").arg(i));
        const QVariant g = s.value(QStringLiteral("Palette/Color%1/G").arg(i));
        const QVariant b = s.value(QStringLiteral("Palette/Color%1/B").arg(i));
        if (r.isValid() && g.isValid() && b.isValid()) {
            st.colors[i - 1] = qRgb(r.toInt(), g.toInt(), b.toInt());
            st.hasColor[i - 1] = true;
        }
    }
    st.backImage = s.value(QStringLiteral("State/BackImage")).toString();
    return st;
}

} // namespace

} // namespace

} // namespace idui
