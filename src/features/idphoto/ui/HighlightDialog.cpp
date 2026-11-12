#include "features/idphoto/ui/HighlightDialog.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/IdDetail.h"

#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace idui {

HighlightDialog::HighlightDialog(const QImage &image, int initialStrength, QWidget *parent)
    : QDialog(parent)
    , src_(image)
    , strength_(initialStrength < 0 ? 0 : (initialStrength > 100 ? 100 : initialStrength))
{
    {
        QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
        const int saved = cfg.value(QStringLiteral("highlightStrength"), strength_).toInt();
        if (saved >= 0 && saved <= 100)
            strength_ = saved;
    }
    setWindowTitle(HighlightDialog::tr("去除皮肤高光"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *tip = new QLabel(HighlightDialog::tr("选择调整幅度，自动去除皮肤高光。"));
    tip->setObjectName(QStringLiteral("Lbl_Tip"));
    tip->setStyleSheet(QStringLiteral(
        "background:#E9F0FE;color:#16181C;padding:3px 6px;border-radius:3px;"));
    root->addWidget(tip);

    scroll_ = new QScrollArea;
    scroll_->setObjectName(QStringLiteral("Scroll_HighLight"));
    scroll_->setWidgetResizable(false);
    img_ = new QLabel;
    img_->setObjectName(QStringLiteral("Img_HighLight"));
    img_->setAlignment(Qt::AlignCenter);
    scroll_->setWidget(img_);
    root->addWidget(scroll_, 1);

    auto *rangeRow = new QHBoxLayout;
    auto *rangeLbl = new QLabel(HighlightDialog::tr("调整幅度："));
    rangeLbl->setObjectName(QStringLiteral("Lbl_Range"));
    slider_ = new QSlider(Qt::Horizontal);
    slider_->setObjectName(QStringLiteral("Slider_Range"));
    slider_->setRange(0, 100);
    slider_->setValue(strength_);
    value_ = new QLabel(QString::number(strength_));
    value_->setObjectName(QStringLiteral("Lbl_Value"));
    rangeRow->addWidget(rangeLbl);
    rangeRow->addWidget(slider_, 1);
    rangeRow->addWidget(value_);
    root->addLayout(rangeRow);

    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    okBtn_ = new QPushButton(HighlightDialog::tr("确  定"));
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setEnabled(false);
    okBtn_->setDefault(true);
    auto *cancel = new QPushButton(HighlightDialog::tr("取  消"));
    cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    btnRow->addWidget(okBtn_);
    btnRow->addWidget(cancel);
    root->addLayout(btnRow);

    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    // 滑杆防抖：removeHighlight 是全图重算，逐 tick 跑大图会卡；停手 120ms 再渲染终帧
    renderTimer_ = new QTimer(this);
    renderTimer_->setSingleShot(true);
    renderTimer_->setInterval(120);
    connect(renderTimer_, &QTimer::timeout, this, &HighlightDialog::render);
    connect(slider_, &QSlider::valueChanged, this, [this](int v) {
        strength_ = v;
        value_->setText(QString::number(v));
        dirty_ = true;
        okBtn_->setEnabled(true);
        renderTimer_->start();
    });

    render();
}

void HighlightDialog::render()
{
    const QImage out = algo::removeHighlight(src_, strength_);
    const QPixmap pm = QPixmap::fromImage(out);
    const QPixmap scaled = pm.size().width() > 584 || pm.size().height() > 500
                               ? pm.scaled(584, 500, Qt::KeepAspectRatio,
                                           Qt::SmoothTransformation)
                               : pm;
    img_->setPixmap(scaled);
    img_->resize(scaled.size());
    if (scroll_->width() != scaled.width() + 2 || scroll_->height() != scaled.height() + 2) {
        scroll_->setFixedSize(scaled.width() + 2, scaled.height() + 2);
        adjustSize();
    }
}


HighlightDialog::~HighlightDialog()
{
    QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
    cfg.setValue(QStringLiteral("highlightStrength"), strength_);
}
} // namespace idui
