#include "ui/widgets/RunOverlay.h"

#include "ui/Theme.h"

#include <QEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>

#include <cmath>

namespace {

// 处理中遮罩卡片尺寸（固定，内容按行排：spinner / 进度文本 / 副标题 / 停止钮）
constexpr int kOverlayCardW = 280;
constexpr int kOverlayCardH = 170;

QRectF cardRect(const QWidget *w)
{
    return QRectF((w->width() - kOverlayCardW) / 2.0, (w->height() - kOverlayCardH) / 2.0,
                  kOverlayCardW, kOverlayCardH);
}

} // namespace

RunOverlay::RunOverlay(QWidget *parent)
    : QWidget(parent)
{
    stopBtn_ = new QPushButton(RunOverlay::tr("停止"), this);
    stopBtn_->setCursor(Qt::PointingHandCursor);
    stopBtn_->setAccessibleName(RunOverlay::tr("停止"));
    connect(stopBtn_, &QPushButton::clicked, this, &RunOverlay::stopRequested);

    anim_ = new QTimer(this);
    connect(anim_, &QTimer::timeout, this, [this] {
        spinDeg_ = (spinDeg_ + 6) % 360;   // 50ms 走 6° ≈ 1.2s 一圈
        pulse_ += 0.12;
        update();
    });

    hide();
    parent->installEventFilter(this);
    relayout();
}

void RunOverlay::begin()
{
    spinDeg_ = 0;
    pulse_ = 0.0;
    text_.clear();
    relayout();
    show();
    raise();
    anim_->start(50);
}

void RunOverlay::setText(const QString &t)
{
    text_ = t;
    update();
}

void RunOverlay::end()
{
    anim_->stop();
    hide();
}

void RunOverlay::setStopVisible(bool on)
{
    stopBtn_->setVisible(on);
}

void RunOverlay::relayout()
{
    if (!parentWidget())
        return;
    setGeometry(parentWidget()->rect());
    const QRectF card = cardRect(this);
    stopBtn_->setGeometry(int(card.center().x() - 45), int(card.bottom() - 38), 90, 28);
}

bool RunOverlay::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == parent() && event->type() == QEvent::Resize)
        relayout();
    return QWidget::eventFilter(obj, event);
}

void RunOverlay::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // 半透明灰底（Upscayl 的 bg-base-300/50；backdrop-blur 不复刻，用不透明度近似）
    p.fillRect(rect(), QColor(224, 229, 236, 175));

    const QRectF card = cardRect(this);
    p.setPen(QPen(QColor(theme::kBorderStrong), 1));
    p.setBrush(QColor(255, 255, 255, 200));
    p.drawRoundedRect(card, 10, 10);

    // spinner：一段 280° 圆弧绕转
    const QPointF sc(card.center().x(), card.top() + 42);
    p.setPen(QPen(QColor(theme::kAccent), 4, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    p.drawArc(QRectF(sc.x() - 20, sc.y() - 20, 40, 40), spinDeg_ * 16, 280 * 16);

    QFont f = font();
    f.setPixelSize(12);
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor(theme::kText));
    // 行位固定：文本行上方留的是旧版批量计数标题行的位置（该行已无调用方），位置不动、各页遮罩不跳位。
    p.drawText(QRectF(card.left(), card.top() + 92, kOverlayCardW, 18), Qt::AlignCenter, text_);

    // 呼吸副标题（Upscayl 的 animate-pulse：透明度正弦摆动）
    f.setBold(false);
    f.setPixelSize(11);
    p.setFont(f);
    QColor muted(theme::kTextMuted);
    muted.setAlpha(qBound(90, 130 + int(std::sin(pulse_) * 60), 200));
    p.setPen(muted);
    p.drawText(QRectF(card.left(), card.top() + 112, kOverlayCardW, 18), Qt::AlignCenter,
               RunOverlay::tr("正在处理…"));
}
