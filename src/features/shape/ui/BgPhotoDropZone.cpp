#include "features/shape/ui/BgPhotoDropZone.h"

#include "core/io/ImageIO.h"

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QImageReader>
#include <QMimeData>
#include <QPainter>
#include <QPen>
#include <QUrl>

namespace {

// 原版配色（对原版界面逐像素采样）：
// 白底 + 1px #828790 描边，中间灰色提示字（原版是 ClearType 渲染、逐像素取不准，取等观感的中灰）。
constexpr QRgb kBoxBorder = qRgb(0x82, 0x87, 0x90);
constexpr QRgb kBoxFill = qRgb(0xff, 0xff, 0xff);
constexpr QRgb kHintInk = qRgb(0x6e, 0x6e, 0x6e);

// 拖放高亮：底色点亮成白，描边与文字转强调色（与 CanvasDropZone 同一语义）
inline QColor accentColor()
{
    return QColor(0x2f, 0x6f, 0xbf);
}

}   // namespace

BgPhotoDropZone::BgPhotoDropZone(QWidget *parent)
    : QPushButton(parent)
{
    // ⚠️ 尺寸由 QSS 的 #ShapeBgDropZone 四条 min/max 钉死（内容区 58×58 + 2px border =
    setObjectName(QStringLiteral("ShapeBgDropZone"));
    setCursor(Qt::PointingHandCursor);
    setAcceptDrops(true);
    // 原版的无障碍名就是这块的提示字（accName='把照片拉到这里'）
    setAccessibleName(tr("把照片拉到这里"));
    setToolTip(tr("点一下选一张照片当背景，或把图片直接拖进来"));
}

void BgPhotoDropZone::setPhoto(const QString &path)
{
    path_ = path;
    thumb_ = QImage();
    if (!path_.isEmpty()) {
        // 只为填这块小方框，读个缩略图就够 —— 原图可能几千万像素，别整张读进来
        QImageReader reader(path_);
        reader.setAutoTransform(true);
        const QSize full = reader.size();
        if (full.isValid()) {
            const int box = qMin(width(), height());
            const QSize target = full.scaled(qMax(1, box), qMax(1, box), Qt::KeepAspectRatio);
            reader.setScaledSize(target);
        }
        thumb_ = reader.read();
    }
    update();
}

void BgPhotoDropZone::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const bool active = dragOver_;
    const QColor border(active ? accentColor() : QColor(kBoxBorder));

    p.fillRect(rect(), QColor(kBoxFill));
    QPen pen(border, active ? 2.0 : 1.0);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    const qreal inset = active ? 1.0 : 0.5;
    p.drawRect(QRectF(inset, inset, width() - 2 * inset, height() - 2 * inset));

    if (!thumb_.isNull()) {
        // 有照片：aspect-fit 画进去（留 1px 边距，别贴着描边）
        const QRectF body = QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0);
        const double k = qMin(body.width() / thumb_.width(), body.height() / thumb_.height());
        const qreal dw = thumb_.width() * k, dh = thumb_.height() * k;
        p.drawImage(QRectF(body.center().x() - dw / 2, body.center().y() - dh / 2, dw, dh), thumb_);
        return;
    }

    // 没照片：居中灰字（自动折行 —— 原版在 65px 里折成三行，我们框更宽，折两行是同一效果）
    p.setPen(QColor(active ? accentColor() : kHintInk));
    p.setFont(font());
    p.drawText(rect().adjusted(4, 4, -4, -4),
               Qt::AlignCenter | Qt::TextWordWrap, tr("把照片拉到这里"));
}

void BgPhotoDropZone::dragEnterEvent(QDragEnterEvent *event)
{
    // 只认**图片文件**的 URL —— 拖一段文字 / 一个文件夹进来不该点亮这块
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }
    bool hasImage = false;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile() && algo::isImageFile(url.toLocalFile())) {
            hasImage = true;
            break;
        }
    }
    if (!hasImage) {
        event->ignore();
        return;
    }
    dragOver_ = true;
    update();
    event->acceptProposedAction();
}

void BgPhotoDropZone::dragMoveEvent(QDragMoveEvent *event)
{
    event->acceptProposedAction();
}

void BgPhotoDropZone::dragLeaveEvent(QDragLeaveEvent *event)
{
    dragOver_ = false;
    update();
    QPushButton::dragLeaveEvent(event);
}

void BgPhotoDropZone::dropEvent(QDropEvent *event)
{
    dragOver_ = false;
    update();
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        if (algo::isImageFile(path)) {
            emit photoDropped(path);
            return;
        }
    }
}
