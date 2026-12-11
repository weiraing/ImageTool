#include "features/idphoto/ui/SkinDialog.h"

#include "core/io/ImageIO.h"
#include "ui/widgets/DialogSize.h"

#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace idui {

namespace {

QSpinBox *makeSpin(QWidget *parent, const char *objName, int min, int max, int value)
{
    auto *s = new QSpinBox(parent);
    s->setObjectName(QString::fromLatin1(objName));
    s->setRange(min, max);
    s->setValue(value);
    return s;
}

QLabel *makeTag(QWidget *parent, const char *objName, const QString &text)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(QString::fromLatin1(objName));
    return l;
}

} // namespace

SkinDialog::SkinDialog(const algo::SkinParams &initial, QWidget *parent)
    : QDialog(parent)
    , p_(initial)
{
    setWindowTitle(SkinDialog::tr("肤色参数设置"));
    buildUi();
    pushValues();
}

void SkinDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *gb = new QGroupBox(SkinDialog::tr("设定目标肤色"));
    gb->setObjectName(QStringLiteral("GB_SkinColor"));
    auto *gbBox = new QVBoxLayout(gb);
    gbBox->setSpacing(4);

    panel_ = new QPushButton(SkinDialog::tr("点击选择标准照"));
    panel_->setObjectName(QStringLiteral("Pnl_NormalPhoto"));
    panel_->setCursor(Qt::PointingHandCursor);
    panel_->setFixedSize(210, 210);
    panel_->setStyleSheet(QStringLiteral("QPushButton { background-color: rgb(135, 206, 235); }"));
    thumb_ = new QLabel(panel_);
    thumb_->setObjectName(QStringLiteral("Img_NormalPhoto"));
    thumb_->setFixedSize(150, 150);
    thumb_->setAlignment(Qt::AlignCenter);
    thumb_->setStyleSheet(QStringLiteral("QLabel { background: transparent; }"));
    thumb_->move((panel_->width() - thumb_->width()) / 2,
                 (panel_->height() - thumb_->height()) / 2);
    connect(panel_, &QPushButton::clicked, this, &SkinDialog::onPickStandardPhoto);
    gbBox->addWidget(panel_, 0, Qt::AlignHCenter);

    r_ = makeSpin(gb, "SpinEdit_R", 0, 255, p_.r);
    g_ = makeSpin(gb, "SpinEdit_G", 0, 255, p_.g);
    b_ = makeSpin(gb, "SpinEdit_B", 0, 255, p_.b);
    cl_ = makeSpin(gb, "SpinEdit_CL", 0, 100, p_.l);
    ca_ = makeSpin(gb, "SpinEdit_Ca", -128, 128, p_.a);
    cb_ = makeSpin(gb, "SpinEdit_Cb", -128, 128, p_.bb);

    for (int row = 0; row < 2; ++row) {
        auto *grid = new QHBoxLayout;
        grid->setSpacing(4);
        const struct {
            const char *tag;
            QString tagText;
            QSpinBox *spin;
        } cols[3] = {
            {row == 0 ? "Lbl_R" : "Lbl_CL", row == 0 ? QStringLiteral("R:") : QStringLiteral("L:"),
             row == 0 ? r_ : cl_},
            {row == 0 ? "Lbl_G" : "Lbl_Ca", row == 0 ? QStringLiteral("G:") : QStringLiteral("a:"),
             row == 0 ? g_ : ca_},
            {row == 0 ? "Lbl_B" : "Lbl_Cb", row == 0 ? QStringLiteral("B:") : QStringLiteral("b:"),
             row == 0 ? b_ : cb_},
        };
        for (const auto &c : cols) {
            grid->addWidget(makeTag(gb, c.tag, c.tagText));
            grid->addWidget(c.spin);
        }
        gbBox->addLayout(grid);
    }
    root->addWidget(gb);

    auto *btnRow = new QHBoxLayout;
    okBtn_ = new QPushButton(SkinDialog::tr("设置参数"));
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setDefault(true);
    okBtn_->setMinimumWidth(70);
    auto *cancelBtn = new QPushButton(SkinDialog::tr("取  消"));
    cancelBtn->setObjectName(QStringLiteral("Btn_Cancel"));
    cancelBtn->setMinimumWidth(70);
    btnRow->addStretch(1);
    btnRow->addWidget(okBtn_);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);
    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    for (QSpinBox *s : {r_, g_, b_})
        connect(s, &QSpinBox::valueChanged, this, &SkinDialog::syncFromRgb);
    for (QSpinBox *s : {cl_, ca_, cb_})
        connect(s, &QSpinBox::valueChanged, this, &SkinDialog::syncFromLab);

    // 237 宽是 DFM 原值，但三列「标签+数字框」的最小宽度是 372：钉成 237 会把数字裁成
    // 半截、210 的选色板还会溢出分组框。取 expandedTo ⇒ 372x356，高度不变。
    ui::fixDialogSize(this, 237, 356);
}

void SkinDialog::pushValues()
{
    syncing_ = true;
    r_->setValue(p_.r);
    g_->setValue(p_.g);
    b_->setValue(p_.b);
    cl_->setValue(p_.l);
    ca_->setValue(p_.a);
    cb_->setValue(p_.bb);
    syncing_ = false;
}

void SkinDialog::syncFromRgb()
{
    if (syncing_)
        return;
    syncing_ = true;
    p_.r = r_->value();
    p_.g = g_->value();
    p_.b = b_->value();
    const algo::SkinLab lab = algo::rgbToLab(p_.r, p_.g, p_.b);
    p_.l = int(lab.l < 0 ? 0 : (lab.l > 100 ? 100 : lab.l + 0.5));
    p_.a = int(lab.a < 0 ? lab.a - 0.5 : lab.a + 0.5);
    p_.bb = int(lab.b < 0 ? lab.b - 0.5 : lab.b + 0.5);
    cl_->setValue(p_.l);
    ca_->setValue(p_.a);
    cb_->setValue(p_.bb);
    syncing_ = false;
    dirty_ = true;
    emit paramsChanged(p_);
}

void SkinDialog::syncFromLab()
{
    if (syncing_)
        return;
    syncing_ = true;
    p_.l = cl_->value();
    p_.a = ca_->value();
    p_.bb = cb_->value();
    algo::SkinLab lab;
    lab.l = p_.l;
    lab.a = p_.a;
    lab.b = p_.bb;
    const QRgb c = algo::labToRgb(lab);
    p_.r = qRed(c);
    p_.g = qGreen(c);
    p_.b = qBlue(c);
    r_->setValue(p_.r);
    g_->setValue(p_.g);
    b_->setValue(p_.b);
    syncing_ = false;
    dirty_ = true;
    emit paramsChanged(p_);
}

bool SkinDialog::loadStandardPhoto(const QImage &img)
{
    const QImage src = img.isNull() ? QImage() : img.convertToFormat(QImage::Format_ARGB32);
    if (src.isNull())
        return false;
    // 整图测量（标准照 = 一张完整的人像照）；measure 的 ok 是唯一可信判据 ——
    // 全 0 既可能是失败、也可能真是一张测不出肤色的图，不能拿数值猜。
    const algo::SkinMeasure m = algo::measureSkin(src, QPolygonF());
    if (!m.ok)
        return false;
    p_.r = int(m.meanR + 0.5);
    p_.g = int(m.meanG + 0.5);
    p_.b = int(m.meanB + 0.5);
    p_.l = int(m.mean.l < 0 ? 0 : (m.mean.l > 100 ? 100 : m.mean.l + 0.5));
    p_.a = int(m.mean.a < 0 ? m.mean.a - 0.5 : m.mean.a + 0.5);
    p_.bb = int(m.mean.b < 0 ? m.mean.b - 0.5 : m.mean.b + 0.5);
    pushValues();
    thumb_->setPixmap(QPixmap::fromImage(src).scaled(thumb_->size(), Qt::KeepAspectRatio,
                                                      Qt::SmoothTransformation));
    dirty_ = true;
    emit paramsChanged(p_);
    return true;
}

algo::SkinParams SkinDialog::spinValues() const
{
    algo::SkinParams v = p_;
    v.r = r_->value();
    v.g = g_->value();
    v.b = b_->value();
    v.l = cl_->value();
    v.a = ca_->value();
    v.bb = cb_->value();
    return v;
}

void SkinDialog::onPickStandardPhoto()
{
    // 过滤串照原 OpenPictureDialog 的 Filter（'*.jpg;*.bmp|*.jpg;*.bmp'），不进 tr()
    const QString path = QFileDialog::getOpenFileName(
        this, SkinDialog::tr("选择标准照"), QString(),
        QStringLiteral("Images (*.jpg *.bmp);;All files (*)"));
    if (path.isEmpty())
        return;
    const QImage img = algo::loadImage(path);
    if (img.isNull() || !loadStandardPhoto(img)) {
        QMessageBox::information(this, SkinDialog::tr("肤色参数设置"),
                                 SkinDialog::tr("这张图片里没有测到肤色像素，请换一张标准照。"));
    }
}

} // namespace idui
