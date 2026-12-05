#include "ui/widgets/ToggleSwitch.h"

#include "ui/Theme.h"

#include <QPainter>

namespace {
// 轨道几何：圆钮与轨道内缘各留 2px 缝（圆钮直径 = 轨道高 - 2×缝）。
constexpr int kTrackW = 36;
constexpr int kTrackH = 18;
constexpr int kKnobGap = 2;
} // namespace

ToggleSwitch::ToggleSwitch(QWidget *parent)
    : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(kTrackW, theme::kHeadButtonHeight);
}

QSize ToggleSwitch::sizeHint() const
{
    return {kTrackW, theme::kHeadButtonHeight};
}

void ToggleSwitch::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    // 轨道竖直居中（控件高度钉的是标题行行高 24，轨道 18，上下各留 3px 余量）。
    const QRectF track(0, (height() - kTrackH) / 2.0, kTrackW, kTrackH);
    const qreal radius = kTrackH / 2.0;

    // 轨道：开 = 强调色，关 = 灰；悬停/按下各加深一档，禁用整体褪色。
    QColor trackColor;
    if (!isEnabled())
        trackColor = QColor(theme::kBorder);
    else if (isChecked())
        trackColor = QColor(isDown()     ? theme::kAccentPressed
                            : hovered_   ? theme::kAccentHover
                                         : theme::kAccent);
    else
        trackColor = QColor(hovered_ || isDown() ? theme::kTextMuted : theme::kBorderStrong);
    p.setPen(Qt::NoPen);
    p.setBrush(trackColor);
    p.drawRoundedRect(track, radius, radius);

    // 圆钮：白底 + 细描边压住浅灰轨道，按下描边略深；开态贴右、关态贴左。
    const qreal knobD = kTrackH - kKnobGap * 2;
    const qreal x = isChecked() ? track.right() - kKnobGap - knobD
                                : track.left() + kKnobGap;
    const QRectF knob(x, track.top() + kKnobGap, knobD, knobD);
    p.setPen(QPen(QColor(0, 0, 0, isDown() ? 40 : 28), 1.0));
    p.setBrush(isEnabled() ? QColor(Qt::white) : QColor(0xF2, 0xF3, 0xF5));
    p.drawEllipse(knob);
}

void ToggleSwitch::enterEvent(QEnterEvent *event)
{
    hovered_ = true;
    update();
    QAbstractButton::enterEvent(event);
}

void ToggleSwitch::leaveEvent(QEvent *event)
{
    hovered_ = false;
    update();
    QAbstractButton::leaveEvent(event);
}
