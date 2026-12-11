#include "features/idphoto/ui/HighlightDialog.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/IdDetail.h"
#include "ui/widgets/DialogStyle.h"
#include "ui/widgets/DialogSize.h"

#include <QLabel>
#include <QPointer>
#include <QThreadPool>
#include <QApplication>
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
        QSettings cfg = appconfig::settings(QStringLiteral("idphoto"));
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
    tip->setStyleSheet(ui::dialogStyle::guide());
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

    // 预览框按源图先钉好（与 render() 的缩放口径同一公式）：窗口一次定死，开窗不再由
    // 640×480 默认尺寸跳到图宽。首帧 pixmap 异步回来时尺寸已对，lambda 里不会再重钉。
    {
        QSize t = src_.size();
        if (t.width() > 584 || t.height() > 500)
            t = t.scaled(584, 500, Qt::KeepAspectRatio);
        scroll_->setFixedSize(t.width() + 2, t.height() + 2);
    }
    render();
    ui::fixDialogSizeToHint(this);
}

void HighlightDialog::render()
{
    // 全图 removeHighlight 是逐像素链（滑杆已 120ms 防抖，这里再把算力挪出主线程）：
    // 线程池计算 + 序号过期丢弃；缩放落位在主线程（QPixmap 只能在 GUI 线程构造）。
    ++renderSeq_;
    const quint64 seq = renderSeq_;
    const int strength = strength_;
    const QPointer<HighlightDialog> self(this);
    const QImage src = src_;   // src_ 构造后只读；线程池里用共享副本（隐式共享零拷贝）
    QThreadPool::globalInstance()->start([self, seq, strength, src] {
        const QImage out = algo::removeHighlight(src, strength);
        QMetaObject::invokeMethod(qApp, [self, seq, out] {
            if (!self || seq != self->renderSeq_)
                return;   // 迟到的结果：滑杆又动了，作废
            const QPixmap pm = QPixmap::fromImage(out);
            const QPixmap scaled = pm.size().width() > 584 || pm.size().height() > 500
                                       ? pm.scaled(584, 500, Qt::KeepAspectRatio,
                                                   Qt::SmoothTransformation)
                                       : pm;
            self->img_->setPixmap(scaled);
            self->img_->resize(scaled.size());
            if (self->scroll_->width() != scaled.width() + 2
                || self->scroll_->height() != scaled.height() + 2) {
                self->scroll_->setFixedSize(scaled.width() + 2, scaled.height() + 2);
                ui::fixDialogSizeToHint(self);
            }
        }, Qt::QueuedConnection);
    });
}


HighlightDialog::~HighlightDialog()
{
    QSettings cfg = appconfig::settings(QStringLiteral("idphoto"));
    cfg.setValue(QStringLiteral("highlightStrength"), strength_);
}
} // namespace idui
