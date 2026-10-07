#include "ui/widgets/CanvasInfoBar.h"

#include <QHBoxLayout>
#include <QLabel>

CanvasInfoBar::CanvasInfoBar(const QString &emptyHint, QWidget *parent)
    : QWidget(parent), emptyHint_(emptyHint)
{
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);

    info_ = new QLabel(emptyHint_);
    info_->setObjectName(QStringLiteral("Hint"));
    row->addWidget(info_, 1);
}

void CanvasInfoBar::setInfo(const QString &text)
{
    info_->setText(text.isEmpty() ? emptyHint_ : text);
}
