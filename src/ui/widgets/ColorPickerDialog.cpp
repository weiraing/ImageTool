#include "ui/widgets/ColorPickerDialog.h"

#include <QAbstractSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QtGlobal>

ColorField::ColorField(Kind kind, QWidget *parent)
    : QWidget(parent)
    , kind_(kind)
{
    setMouseTracking(true);
    rebuild();
}

void ColorField::setHue(int hue)
{
    if (kind_ != Kind::SaturationValue || hue_ == hue)
        return;
    hue_ = hue;
    rebuild();
}

void ColorField::setMarker(qreal x, qreal y)
{
    mx_ = qBound(0.0, x, 1.0);
    my_ = qBound(0.0, y, 1.0);
    update();
}

void ColorField::onPick(const std::function<void(qreal, qreal)> &callback)
{
    pick_ = callback;
}

void ColorField::rebuild()
{
    const int w = qMax(2, width());
    const int h = qMax(2, height());
    cache_ = QImage(w, h, QImage::Format_RGB32);
    if (kind_ == Kind::Hue) {
        for (int x = 0; x < w; ++x) {
            const QRgb c = QColor::fromHsv(int(qreal(x) * 359.0 / (w - 1)), 255, 255).rgb();
            for (int y = 0; y < h; ++y)
                cache_.setPixel(x, y, c);
        }
    } else {
        for (int y = 0; y < h; ++y) {
            const int v = 255 - int(qreal(y) * 255.0 / (h - 1));
            auto *row = reinterpret_cast<QRgb *>(cache_.scanLine(y));
            for (int x = 0; x < w; ++x)
                row[x] = QColor::fromHsv(hue_, int(qreal(x) * 255.0 / (w - 1)), v).rgb();
        }
    }
    update();
}

void ColorField::pickAt(const QPoint &pos)
{
    if (width() < 2 || height() < 2)
        return;
    mx_ = qBound(0.0, qreal(pos.x()) / (width() - 1), 1.0);
    if (kind_ == Kind::SaturationValue)
        my_ = qBound(0.0, qreal(pos.y()) / (height() - 1), 1.0);
    update();
    if (pick_)
        pick_(mx_, my_);
}

void ColorField::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath clip;
    clip.addRoundedRect(r, 6.0, 6.0);
    p.setClipPath(clip);
    if (!cache_.isNull() && cache_.size() == size())
        p.drawImage(0, 0, cache_);
    p.setClipping(false);

    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor::fromRgb(0xC9CDD4), 1.0));
    p.drawRoundedRect(r, 6.0, 6.0);

    if (kind_ == Kind::Hue) {
        const qreal cx = qBound(4.5, mx_ * width(), width() - 4.5);
        const QRectF handle(cx - 4.5, 1.5, 9.0, qMax(2.0, height() - 3.0));
        p.setPen(QPen(QColor(0, 0, 0, 70), 1.0));
        p.setBrush(Qt::white);
        p.drawRoundedRect(handle, 3.0, 3.0);
    } else {
        const qreal cx = qBound(8.0, mx_ * width(), width() - 8.0);
        const qreal cy = qBound(8.0, my_ * height(), height() - 8.0);
        p.setPen(QPen(QColor(0, 0, 0, 90), 3.0));
        p.drawEllipse(QPointF(cx, cy), 8.0, 8.0);
        p.setPen(QPen(Qt::white, 2.0));
        p.drawEllipse(QPointF(cx, cy), 7.0, 7.0);
    }
}

void ColorField::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    dragging_ = true;
    pickAt(event->position().toPoint());
}

void ColorField::mouseMoveEvent(QMouseEvent *event)
{
    if (dragging_)
        pickAt(event->position().toPoint());
}

void ColorField::mouseReleaseEvent(QMouseEvent *)
{
    dragging_ = false;
}

void ColorField::resizeEvent(QResizeEvent *)
{
    rebuild();
}

QVector<QRgb> ColorPickerDialog::presetColors()
{
    static const QVector<QRgb> kColors = {
        qRgb(0xFF, 0xFF, 0xFF), qRgb(0xF2, 0xF3, 0xF5), qRgb(0xD9, 0xDC, 0xE1),
        qRgb(0x9A, 0xA0, 0xA8), qRgb(0x5F, 0x64, 0x6C), qRgb(0x2B, 0x2F, 0x36),
        qRgb(0x16, 0x18, 0x1C), qRgb(0xFF, 0x3B, 0x30), qRgb(0xFF, 0x95, 0x00),
        qRgb(0xFF, 0xCC, 0x00), qRgb(0x34, 0xC7, 0x59), qRgb(0x00, 0xC7, 0xBE),
        qRgb(0x2F, 0x6F, 0xEB), qRgb(0x5E, 0x5C, 0xE6), qRgb(0xAF, 0x52, 0xDE),
        qRgb(0xFF, 0x2D, 0x55), qRgb(0xA2, 0x84, 0x5E), qRgb(0xDB, 0xE9, 0xF8),
        qRgb(0x43, 0x8E, 0xDB), qRgb(0xF4, 0xC7, 0xC3)
    };
    return kColors;
}

ColorPickerDialog::ColorPickerDialog(const QColor &initial, QWidget *parent)
    : QDialog(parent)
    , initial_(QColor::fromRgb(initial.isValid() ? initial.rgb() : qRgb(255, 255, 255)))
{
    current_ = initial_;
    const int h = current_.hue();
    if (h >= 0)
        hue_ = h;
    sat_ = current_.saturation();
    val_ = current_.value();
    buildUi();
    syncAll();
}

void ColorPickerDialog::buildUi()
{
    setWindowTitle(tr("选择颜色"));
    setModal(true);
    setFixedSize(420, 512);

    auto *root = new QVBoxLayout(this);
    root->setObjectName(QStringLiteral("ColorPickerRoot"));
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(10);

    const QString btnStyle = QStringLiteral(
        "QPushButton{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:3px 14px;min-height:24px;max-height:28px;color:#16181C;}"
        "QPushButton:hover{border-color:#2F6FEB;color:#1E5AD6;}"
        "QPushButton:pressed{background:#E9F0FE;}"
        "QPushButton:disabled{color:#9AA0A8;background:#F0F1F3;border-color:#E4E5E8;}");
    const QString okStyle = QStringLiteral(
        "QPushButton#Btn_Ok{background:#2F6FEB;color:#FFFFFF;border:1px solid #2F6FEB;"
        "border-radius:5px;padding:3px 18px;min-height:24px;max-height:28px;font-weight:600;}"
        "QPushButton#Btn_Ok:hover{background:#1E5AD6;border-color:#1E5AD6;}"
        "QPushButton#Btn_Ok:pressed{background:#1747B0;border-color:#1747B0;}");
    const QString labelStyle = QStringLiteral("color:#5F646C;font-size:11px;");
    const QString inputStyle = QStringLiteral(
        "QLineEdit, QSpinBox{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:0px 6px;min-height:24px;max-height:26px;color:#16181C;font-size:12px;}"
        "QLineEdit:focus, QSpinBox:focus{border-color:#2F6FEB;}"
        "QSpinBox::up-button, QSpinBox::down-button{width:0px;height:0px;border:0;}");

    auto *head = new QHBoxLayout;
    head->setObjectName(QStringLiteral("ColorPickerHead"));
    auto *title = new QLabel(tr("选择颜色"), this);
    title->setObjectName(QStringLiteral("Lbl_Title"));
    title->setStyleSheet(QStringLiteral(
        "QLabel#Lbl_Title{color:#16181C;font-size:14px;font-weight:600;}"));
    head->addWidget(title);
    head->addStretch(1);
    badge_ = new QLabel(this);
    badge_->setObjectName(QStringLiteral("Lbl_Badge"));
    badge_->setStyleSheet(QStringLiteral(
        "QLabel#Lbl_Badge{background:#E9F0FE;color:#2F6FEB;border-radius:4px;"
        "padding:3px 9px;font-size:11px;font-weight:600;}"));
    head->addWidget(badge_);
    root->addLayout(head);

    auto *card = new QWidget(this);
    card->setObjectName(QStringLiteral("Pnl_Picker"));
    card->setStyleSheet(QStringLiteral(
        "QWidget#Pnl_Picker{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:8px;}"));
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(14, 14, 14, 14);
    cl->setSpacing(10);

    sv_ = new ColorField(ColorField::Kind::SaturationValue, card);
    sv_->setObjectName(QStringLiteral("SvSquare"));
    sv_->setFixedSize(360, 182);
    sv_->setCursor(Qt::CrossCursor);
    sv_->setStyleSheet(QStringLiteral(
        "QWidget#SvSquare{background:transparent;min-width:360px;max-width:360px;"
        "min-height:182px;max-height:182px;}"));
    cl->addWidget(sv_);

    hueBar_ = new ColorField(ColorField::Kind::Hue, card);
    hueBar_->setObjectName(QStringLiteral("HueBar"));
    hueBar_->setFixedSize(360, 14);
    hueBar_->setCursor(Qt::SizeHorCursor);
    hueBar_->setStyleSheet(QStringLiteral(
        "QWidget#HueBar{background:transparent;min-width:360px;max-width:360px;"
        "min-height:14px;max-height:14px;}"));
    cl->addWidget(hueBar_);

    auto *info = new QHBoxLayout;
    info->setObjectName(QStringLiteral("ColorPickerInfo"));
    info->setSpacing(12);
    auto *cmpCol = new QVBoxLayout;
    cmpCol->setSpacing(4);
    compare_ = new QFrame(card);
    compare_->setObjectName(QStringLiteral("Frm_Compare"));
    compare_->setFrameShape(QFrame::NoFrame);
    cmpCol->addWidget(compare_);
    auto *cmpLbl = new QLabel(tr("原色  →  新色"), card);
    cmpLbl->setObjectName(QStringLiteral("Lbl_Compare"));
    cmpLbl->setStyleSheet(QStringLiteral("color:#9AA0A8;font-size:11px;"));
    cmpCol->addWidget(cmpLbl);
    info->addLayout(cmpCol);

    auto *fields = new QVBoxLayout;
    fields->setSpacing(7);
    auto *hexRow = new QHBoxLayout;
    hexRow->setSpacing(6);
    auto *hexLbl = new QLabel(QStringLiteral("HEX"), card);
    hexLbl->setObjectName(QStringLiteral("Lbl_Hex"));
    hexLbl->setFixedWidth(30);
    hexLbl->setStyleSheet(labelStyle);
    hexEdit_ = new QLineEdit(card);
    hexEdit_->setObjectName(QStringLiteral("Ed_Hex"));
    hexEdit_->setAccessibleName(QStringLiteral("HEX"));
    hexEdit_->setStyleSheet(inputStyle);
    hexEdit_->setToolTip(tr("输入 6 位十六进制颜色值"));
    hexRow->addWidget(hexLbl);
    hexRow->addWidget(hexEdit_, 1);
    fields->addLayout(hexRow);

    auto *rgbRow = new QHBoxLayout;
    rgbRow->setSpacing(5);
    auto *rgbLbl = new QLabel(QStringLiteral("RGB"), card);
    rgbLbl->setObjectName(QStringLiteral("Lbl_Rgb"));
    rgbLbl->setFixedWidth(30);
    rgbLbl->setStyleSheet(labelStyle);
    rgbRow->addWidget(rgbLbl);
    const char *spinNames[3] = {"Sb_Red", "Sb_Green", "Sb_Blue"};
    QSpinBox *spins[3] = {nullptr, nullptr, nullptr};
    for (int i = 0; i < 3; ++i) {
        auto *sb = new QSpinBox(card);
        sb->setObjectName(QString::fromLatin1(spinNames[i]));
        sb->setRange(0, 255);
        sb->setButtonSymbols(QAbstractSpinBox::NoButtons);
        sb->setAlignment(Qt::AlignCenter);
        sb->setStyleSheet(inputStyle);
        sb->setToolTip(tr("0–255，可直接输入"));
        rgbRow->addWidget(sb, 1);
        spins[i] = sb;
    }
    rSpin_ = spins[0];
    gSpin_ = spins[1];
    bSpin_ = spins[2];
    fields->addLayout(rgbRow);
    info->addLayout(fields, 1);
    cl->addLayout(info);

    auto *sec = new QLabel(tr("常用颜色"), card);
    sec->setObjectName(QStringLiteral("Lbl_Presets"));
    sec->setStyleSheet(QStringLiteral("color:#9AA0A8;font-size:11px;"));
    cl->addWidget(sec);

    auto *grid = new QGridLayout;
    grid->setObjectName(QStringLiteral("PresetGrid"));
    grid->setSpacing(5);
    grid->setColumnStretch(10, 1);
    const QVector<QRgb> colors = presetColors();
    for (int i = 0; i < colors.size(); ++i) {
        const QString hex = QColor(colors.at(i)).name().toUpper();
        auto *b = new QPushButton(card);
        b->setObjectName(QStringLiteral("Sw_%1").arg(i, 2, 10, QLatin1Char('0')));
        b->setAccessibleName(hex);
        b->setToolTip(hex);
        b->setFixedSize(30, 24);
        b->setCheckable(true);
        b->setAutoExclusive(false);
        b->setFocusPolicy(Qt::NoFocus);
        b->setStyleSheet(QStringLiteral(
            "QPushButton{border:1px solid rgba(0,0,0,0.10);border-radius:4px;background:%1;}"
            "QPushButton:hover{border:1px solid #2F6FEB;}"
            "QPushButton:checked{border:2px solid #2F6FEB;}")
            .arg(QColor(colors.at(i)).name()));
        connect(b, &QPushButton::clicked, this,
                [this, colors, i] { setColor(QColor::fromRgb(colors.at(i))); });
        grid->addWidget(b, i / 10, i % 10);
        presets_ << b;
    }
    cl->addLayout(grid);
    root->addWidget(card);

    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("OpsSep"));
    sep->setFrameShape(QFrame::HLine);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QStringLiteral(
        "QFrame#OpsSep{background:#E4E5E8;border:0;min-height:1px;max-height:1px;}"));
    root->addWidget(sep);

    auto *ops = new QHBoxLayout;
    ops->setObjectName(QStringLiteral("ColorPickerOps"));
    ops->setSpacing(6);
    auto *foot = new QLabel(tr("拖动取色或输入色值"), this);
    foot->setObjectName(QStringLiteral("Lbl_Foot"));
    foot->setStyleSheet(QStringLiteral("color:#9AA0A8;font-size:11px;"));
    ops->addWidget(foot);
    ops->addStretch(1);
    auto *cancel = new QPushButton(tr("取  消"), this);
    cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    cancel->setStyleSheet(btnStyle);
    cancel->setAutoDefault(false);
    auto *ok = new QPushButton(tr("确  定"), this);
    ok->setObjectName(QStringLiteral("Btn_Ok"));
    ok->setStyleSheet(okStyle);
    ok->setDefault(true);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    ops->addWidget(cancel);
    ops->addWidget(ok);
    root->addLayout(ops);

    sv_->onPick([this](qreal x, qreal y) {
        sat_ = qRound(x * 255.0);
        val_ = 255 - qRound(y * 255.0);
        current_ = QColor::fromHsv(hue_, sat_, val_);
        syncInputs();
        syncPreview();
    });
    hueBar_->onPick([this](qreal x, qreal) {
        hue_ = qRound(x * 359.0);
        current_ = QColor::fromHsv(hue_, sat_, val_);
        sv_->setHue(hue_);
        sv_->setMarker(qreal(sat_) / 255.0, 1.0 - qreal(val_) / 255.0);
        syncInputs();
        syncPreview();
    });
    connect(hexEdit_, &QLineEdit::textEdited, this, [this](const QString &text) {
        const QRgb parsed = parseHex(text);
        if (parsed == 0)
            return;
        hexEditing_ = true;
        setColor(QColor::fromRgb(parsed));
        hexEditing_ = false;
    });
    connect(hexEdit_, &QLineEdit::editingFinished, this, [this] { syncInputs(); });
    auto rgbChanged = [this](int) {
        if (syncing_)
            return;
        setColor(QColor::fromRgb(rSpin_->value(), gSpin_->value(), bSpin_->value()));
    };
    connect(rSpin_, qOverload<int>(&QSpinBox::valueChanged), this, rgbChanged);
    connect(gSpin_, qOverload<int>(&QSpinBox::valueChanged), this, rgbChanged);
    connect(bSpin_, qOverload<int>(&QSpinBox::valueChanged), this, rgbChanged);
}

QRgb ColorPickerDialog::parseHex(const QString &text)
{
    QString s = text.trimmed();
    if (s.startsWith(QLatin1Char('#')))
        s = s.mid(1);
    if (s.size() != 6)
        return 0;
    bool ok = false;
    const int v = s.toInt(&ok, 16);
    if (!ok)
        return 0;
    return qRgb((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

void ColorPickerDialog::setColor(const QColor &color)
{
    current_ = QColor::fromRgb(color.red(), color.green(), color.blue());
    const int h = current_.hue();
    if (h >= 0)
        hue_ = h;
    sat_ = current_.saturation();
    val_ = current_.value();
    syncAll();
}

void ColorPickerDialog::setHsv(int hue, int sat, int val)
{
    hue_ = qBound(0, hue, 359);
    sat_ = qBound(0, sat, 255);
    val_ = qBound(0, val, 255);
    current_ = QColor::fromHsv(hue_, sat_, val_);
    syncAll();
}

QVector<int> ColorPickerDialog::hsv() const
{
    return { hue_, sat_, val_ };
}

void ColorPickerDialog::setHexText(const QString &text)
{
    hexEdit_->setText(text);
    const QRgb parsed = parseHex(text);
    if (parsed != 0)
        setColor(QColor::fromRgb(parsed));
}

void ColorPickerDialog::syncAll()
{
    sv_->setHue(hue_);
    sv_->setMarker(qreal(sat_) / 255.0, 1.0 - qreal(val_) / 255.0);
    hueBar_->setMarker(qreal(hue_) / 359.0, 0.5);
    syncInputs();
    syncPreview();
}

void ColorPickerDialog::syncInputs()
{
    syncing_ = true;
    rSpin_->setValue(current_.red());
    gSpin_->setValue(current_.green());
    bSpin_->setValue(current_.blue());
    if (!hexEditing_)
        hexEdit_->setText(current_.name().toUpper());
    syncing_ = false;
}

void ColorPickerDialog::syncPreview()
{
    const QString a = initial_.name().toUpper();
    const QString b = current_.name().toUpper();
    compare_->setStyleSheet(QStringLiteral(
        "QFrame#Frm_Compare{border:1px solid #D2D4D9;border-radius:6px;"
        "min-width:112px;max-width:112px;min-height:56px;max-height:56px;"
        "background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
        "stop:0 %1,stop:0.499 %1,stop:0.5 %2,stop:1 %2);}")
        .arg(a, b));
    badge_->setText(b);
    const QVector<QRgb> colors = presetColors();
    const QRgb cur = current_.rgb();
    for (int i = 0; i < presets_.size() && i < colors.size(); ++i)
        presets_.at(i)->setChecked(colors.at(i) == cur);
}

QColor ColorPickerDialog::getColor(const QColor &initial, QWidget *parent, const QString &title)
{
    ColorPickerDialog dlg(initial, parent);
    if (!title.isEmpty())
        dlg.setWindowTitle(title);
    if (dlg.exec() != QDialog::Accepted)
        return QColor();
    return dlg.color();
}
