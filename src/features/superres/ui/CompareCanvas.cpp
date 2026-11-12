#include "features/superres/ui/CompareCanvas.h"

#include "ui/Theme.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {

// Upscayl lens-view 的三个固定量：光标圆圈 48px、放大镜面板 192px、放大倍数 4×。
constexpr double kLensCircle = 48.0;
constexpr double kLensPanel = 192.0;
constexpr double kLensZoom = 4.0;

// 角标样式（Upscayl：bg-black opacity-60 白字小圆角）
const QColor kTagBg(0, 0, 0, 153);

} // namespace

CompareCanvas::CompareCanvas(QWidget *parent)
    : ImageCanvas(parent)
{
}

void CompareCanvas::showSingle(const QImage &img)
{
    original_ = QImage();
    upscaled_ = QImage();
    setImage(img);
    update();
}

void CompareCanvas::showCompare(const QImage &original, const QImage &upscaled)
{
    original_ = original;
    upscaled_ = upscaled;
    // 基类状态（空态显隐 / 缩放下限）跟产物保持一致；对比态的绘制不用它。
    setImage(upscaled);
    update();
}

// contain 取景：fitMargin = 0 的口径 —— 整图放进画布、四边贴住。
QRectF CompareCanvas::displayRect(const QImage &img) const
{
    if (img.isNull() || width() < 1 || height() < 1)
        return QRectF();
    const double s = std::min(double(width()) / img.width(),
                              double(height()) / img.height());
    return QRectF((width() - img.width() * s) / 2.0, (height() - img.height() * s) / 2.0,
                  img.width() * s, img.height() * s);
}

void CompareCanvas::paintEvent(QPaintEvent *event)
{
    if (!comparing()) {
        ImageCanvas::paintEvent(event);
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(Theme::kCanvasBg));

    // 透镜视图主图 = 原图、滑块视图基准 = 产物（后者左右两段里各画一张）。
    const QImage &baseImg = (view_ == View::Lens) ? original_ : upscaled_;
    const QRectF rect = displayRect(baseImg);
    if (rect.isEmpty())
        return;

    // 抠图产物带 alpha：先铺棋盘格（同 ImageCanvas 口径）。
    if (original_.hasAlphaChannel() || upscaled_.hasAlphaChannel()) {
        static const QPixmap checkerTile = [] {
            QPixmap pm(20, 20);
            pm.fill(QColor(Theme::kCheckerLight));
            QPainter t(&pm);
            t.fillRect(0, 0, 10, 10, QColor(Theme::kCheckerDark));
            t.fillRect(10, 10, 10, 10, QColor(Theme::kCheckerDark));
            t.end();
            return pm;
        }();
        p.fillRect(rect, QBrush(checkerTile));
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (view_ == View::Slider) {
        p.drawImage(rect, upscaled_);
        p.save();
        p.setClipRect(QRectF(rect.left(), rect.top(), rect.width() * divider_, rect.height()));
        p.drawImage(rect, original_);
        p.restore();

        // 分割线 + 手柄（白圈双箭头，react-compare-slider 的默认手柄口径）。
        const double dx = rect.left() + rect.width() * divider_;
        const QPointF c(dx, rect.center().y());
        p.setPen(QPen(Qt::white, 2));
        p.drawLine(QPointF(dx, rect.top()), QPointF(dx, rect.bottom()));
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        p.drawEllipse(c, 13, 13);
        p.setBrush(QColor(Theme::kText));
        p.drawPolygon(QPolygonF({c + QPointF(-6, 0), c + QPointF(-2, -4), c + QPointF(-2, 4)}));
        p.drawPolygon(QPolygonF({c + QPointF(6, 0), c + QPointF(2, -4), c + QPointF(2, 4)}));

        drawTag(p, QRectF(rect.left(), rect.bottom() - 26, rect.width() / 2, 26), Qt::AlignLeft,
                tr("原图"));
        drawTag(p, QRectF(rect.right() - rect.width() / 2, rect.bottom() - 26,
                          rect.width() / 2, 26), Qt::AlignRight, tr("处理结果"));
    } else {
        p.drawImage(rect, original_);
        p.setPen(QPen(QColor(Theme::kBorderStrong), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect);

        if (lensInside_) {
            // 光标定位框：48×48 方框（Upscayl 原版是无圆角的 div：border-primary + bg-black/10）。
            p.setPen(QPen(QColor(Theme::kAccent), 1));
            p.setBrush(QColor(0, 0, 0, 26));
            p.drawRect(QRectF(lensPos_.x() - kLensCircle / 2, lensPos_.y() - kLensCircle / 2,
                              kLensCircle, kLensCircle));

            // 两块面板：光标下方 25px、水平居中于光标、左右并排（lens-view.tsx 的摆法）。
            // 画布装不下时钳回来，别让面板一半悬到画布外。
            double px = lensPos_.x() - kLensPanel;
            double py = lensPos_.y() + 25.0;
            px = std::clamp(px, 4.0, std::max(4.0, double(width()) - 2 * kLensPanel - 4.0));
            py = std::clamp(py, 4.0, std::max(4.0, double(height()) - kLensPanel - 4.0));

            // 光标在原图显示矩形里的比例 → 原图/产物的自然坐标（两块面板同看 48 个原始像素）。
            const QRectF oRect = displayRect(original_);
            const QPointF frac((lensPos_.x() - oRect.left()) / oRect.width(),
                               (lensPos_.y() - oRect.top()) / oRect.height());
            const double scale = upscaled_.width() / double(original_.width());

            drawLensPanel(p, QRectF(px, py, kLensPanel, kLensPanel), original_,
                           QPointF(frac.x() * original_.width(),
                                   frac.y() * original_.height()),
                           kLensPanel / (2 * kLensZoom), tr("原图"));
            drawLensPanel(p, QRectF(px + kLensPanel, py, kLensPanel, kLensPanel), upscaled_,
                           QPointF(frac.x() * upscaled_.width(),
                                   frac.y() * upscaled_.height()),
                           kLensPanel * scale / (2 * kLensZoom), tr("处理结果"));
        }
    }
}

// 角标：黑底白字小圆角条，贴 anchor 底边（Upscayl 的左下/右下与面板底部标签同款）。
void CompareCanvas::drawTag(QPainter &p, const QRectF &anchor, Qt::Alignment align,
                            const QString &text) const
{
    QFont f = font();
    f.setPixelSize(11);
    const QFontMetrics fm(f);
    const int w = fm.horizontalAdvance(text) + 12;
    const int h = 18;
    double x = align == Qt::AlignLeft ? anchor.left()
                                      : (align == Qt::AlignRight ? anchor.right() - w
                                                                 : anchor.center().x() - w / 2.0);
    x = std::clamp(x, 2.0, double(width()) - w - 2.0);
    const QRectF tag(x, anchor.bottom() - h, w, h);
    p.setPen(Qt::NoPen);
    p.setBrush(kTagBg);
    p.drawRoundedRect(tag, 4, 4);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(tag, Qt::AlignCenter, text);
}

// 放大镜面板：把 img 的 srcCenter ± srcHalf（自然像素）那块画进 panel。
// 源矩形越界时只画相交部分（同 Upscayl background-no-repeat 的空白边缘）。
void CompareCanvas::drawLensPanel(QPainter &p, const QRectF &panel, const QImage &img,
                                  const QPointF &srcCenter, double srcHalf,
                                  const QString &label) const
{
    const QRectF src(srcCenter.x() - srcHalf, srcCenter.y() - srcHalf, srcHalf * 2, srcHalf * 2);
    p.drawImage(panel, img, src);
    p.setPen(QPen(QColor(Theme::kBorderStrong), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(panel);
    drawTag(p, panel.adjusted(0, 0, 0, -6), Qt::AlignHCenter, label);
}

void CompareCanvas::mousePressEvent(QMouseEvent *event)
{
    if (!comparing()) {
        ImageCanvas::mousePressEvent(event);
        return;
    }
    if (view_ == View::Slider) {
        draggingDivider_ = true;
        const QRectF rect = displayRect(upscaled_);
        if (rect.width() > 0) {
            divider_ = std::clamp((event->position().x() - rect.left()) / rect.width(), 0.0, 1.0);
            update();
        }
    }
}

void CompareCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (!comparing()) {
        ImageCanvas::mouseMoveEvent(event);
        return;
    }
    if (view_ == View::Slider) {
        if (draggingDivider_) {
            const QRectF rect = displayRect(upscaled_);
            if (rect.width() > 0) {
                divider_ = std::clamp((event->position().x() - rect.left()) / rect.width(), 0.0, 1.0);
                update();
            }
        }
        return;
    }
    // 透镜视图：圆圈与放大镜跟光标走；出显示矩形即隐（lens-view.tsx 的 isWithinImage 口径）。
    lensPos_ = event->position();
    lensInside_ = displayRect(original_).contains(lensPos_);
    update();
}

void CompareCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (!comparing()) {
        ImageCanvas::mouseReleaseEvent(event);
        return;
    }
    draggingDivider_ = false;
}

void CompareCanvas::leaveEvent(QEvent *event)
{
    lensInside_ = false;
    update();
    ImageCanvas::leaveEvent(event);
}

ModeSwitch::ModeSwitch(QWidget *parent)
    : QAbstractButton(parent)
{
    setCheckable(true);
    setChecked(true);   // 出厂 = 滑块视图（Upscayl viewType 出厂 "slider"）
    setCursor(Qt::PointingHandCursor);
    setFixedSize(40, 22);
}

void ModeSwitch::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(isChecked() ? QColor(Theme::kAccent) : QColor(Theme::kBorderStrong));
    p.drawRoundedRect(rect(), height() / 2.0, height() / 2.0);
    const double d = height() - 4.0;
    p.setBrush(Qt::white);
    p.drawEllipse(QRectF(isChecked() ? width() - d - 2.0 : 2.0, 2.0, d, d));
}

