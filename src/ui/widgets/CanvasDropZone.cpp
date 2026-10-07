#include "ui/widgets/CanvasDropZone.h"

#include "core/io/FileScan.h"
#include "ui/Theme.h"

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFontMetrics>
#include <QMimeData>
#include <QPainter>
#include <QPen>
#include <QUrl>

namespace {

// 图标与文案的纵向节奏（逻辑像素）。整块高度由 ImageCanvas 给，这里只按固定间距往下排。
constexpr int kIconPx = 44;      // 图标边长
constexpr int kPadTop = 26;      // 图标距虚线框顶
constexpr int kGapIconText = 12; // 图标 → 主文案
constexpr int kGapTexts = 6;     // 主文案 → 次文案

// 主文案字号比控件默认大一点：这块是空态的主角，跟正文一样大就压不住场
constexpr qreal kMainFontDelta = 1.5;   // 字体用 pt 时加这么多
constexpr int kMainFontDeltaPx = 2;     // 字体用 px 时加这么多

// ⚠️ 全局 QSS 里写的是 `font-size: 12px`，QStyleSheetStyle 会把像素字号灌进控件字体，
//    这时 `pointSizeF()` 返回 **-1**（不是 12）。直接 `setPointSizeF(-1 + 1.5)` = 0.5pt，
//    渲染出来几乎不可见 —— 表现为「图标和次文案都在，主文案凭空消失」（踩过）。
//    所以按控件当前用的单位去加：pt 加 pt，px 加 px。
void bumpFont(QFont &f, qreal deltaPt, int deltaPx)
{
    if (f.pointSizeF() > 0)
        f.setPointSizeF(f.pointSizeF() + deltaPt);
    else if (f.pixelSize() > 0)
        f.setPixelSize(f.pixelSize() + deltaPx);
}

// 底色：平时近乎透明（露出画布凹陷底），悬停/拖入时点亮成强调色浅底
QColor zoneFill(bool active)
{
    return active ? QColor(Theme::kAccentSoft) : QColor(255, 255, 255, 110);
}

}   // namespace

CanvasDropZone::CanvasDropZone(QWidget *parent)
    : QPushButton(parent)
{
    setCursor(Qt::PointingHandCursor);
    // 点一下不该在画布上留个焦点框 —— 这块的语义是「一个入口」，不是表单控件
    setFocusPolicy(Qt::NoFocus);
    setAcceptDrops(true);
    // 画布上的这块是自绘的，给它一个名字既是为了读屏，也是为了自动化能定位
    setAccessibleName(tr("点击或拖入图片"));
    setToolTip(tr("点一下从磁盘选图片，或把图片 / 文件夹直接拖进来"));
}

void CanvasDropZone::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const bool active = dragOver_ || underMouse();
    const QRectF box = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);

    // 子控件拿不到父控件的背景，必须自己铺一层 —— 不铺的话这里会露出窗口的默认底色
    // （比画布的凹陷底更亮），看着像在画布上贴了张白纸。
    p.fillRect(rect(), QColor(Theme::kCanvasBg));

    // 虚线圆角框。Qt 内置的 Qt::DashLine 在这段长度上点划太稀，自己给 dash pattern。
    QPen pen(QColor(active ? Theme::kAccent : Theme::kBorderStrong), active ? 2.0 : 1.5);
    pen.setDashPattern({5, 4});
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    p.setBrush(zoneFill(active));
    p.drawRoundedRect(box, 12, 12);

    const QColor ink(active ? Theme::kAccent : Theme::kTextMuted);

    // 图标：与文案同色系，悬停时一起点亮（Theme::icon 内部按 名字|尺寸|颜色 缓存，绘制不贵）
    const QRect iconRect(0, int(box.top()) + kPadTop, width(), kIconPx);
    Theme::icon(QStringLiteral("image"), kIconPx, ink).paint(&p, iconRect, Qt::AlignCenter);

    QFont main = font();
    bumpFont(main, kMainFontDelta, kMainFontDeltaPx);
    main.setWeight(QFont::DemiBold);
    const QFontMetrics mainFm(main);
    p.setFont(main);
    p.setPen(QColor(active ? Theme::kAccent : Theme::kTextSecondary));
    const QRect mainRect(0, iconRect.bottom() + kGapIconText, width(), mainFm.height());
    p.drawText(mainRect, Qt::AlignCenter, tr("点击或拖入图片"));

    // 次文案（支持的格式）。窄画布上用省略号收尾，别让它顶出虚线框。
    const QFontMetrics fm(font());
    const QRect subRect(int(box.left()) + 12, mainRect.bottom() + kGapTexts,
                        int(box.width()) - 24, fm.height());
    p.setFont(font());
    p.setPen(QColor(Theme::kTextMuted));
    p.drawText(subRect, Qt::AlignCenter,
               fm.elidedText(tr("支持 JPG、PNG、WebP、BMP 等常见格式"), Qt::ElideRight, subRect.width()));
}

void CanvasDropZone::enterEvent(QEnterEvent *event)
{
    update();   // 悬停要换色，underMouse() 变化本身不会触发重绘
    QPushButton::enterEvent(event);
}

void CanvasDropZone::leaveEvent(QEvent *event)
{
    update();
    QPushButton::leaveEvent(event);
}

void CanvasDropZone::dragEnterEvent(QDragEnterEvent *event)
{
    // 只认文件 / 文件夹；拖一段文字进来不该把这块点亮
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }
    dragOver_ = true;
    update();
    event->acceptProposedAction();
}

void CanvasDropZone::dragMoveEvent(QDragMoveEvent *event)
{
    event->acceptProposedAction();
}

void CanvasDropZone::dragLeaveEvent(QDragLeaveEvent *event)
{
    dragOver_ = false;
    update();
    QPushButton::dragLeaveEvent(event);
}

void CanvasDropZone::dropEvent(QDropEvent *event)
{
    dragOver_ = false;
    update();
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    // 与 WorkbenchPage::dropEvent 用同一个展开函数：拖一个文件夹进来也是展开成里面的图片，
    // 两条路（拖到画布空态 / 拖到页面其它地方）行为必须一致。
    const QStringList files = algo::expandDropUrls(event->mimeData()->urls());
    if (!files.isEmpty())
        emit filesDropped(files);
}
