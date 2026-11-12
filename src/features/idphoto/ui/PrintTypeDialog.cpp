#include "features/idphoto/ui/PrintTypeDialog.h"

#include <QDialogButtonBox>
#include <QGroupBox>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace idui {

PrintTypeDialog::PrintTypeDialog(int type, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("选择打印类型"));
    setModal(true);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 3, 8, 8);

    auto *group = new QGroupBox;
    auto *glay = new QVBoxLayout(group);
    glay->setContentsMargins(8, 8, 8, 8);
    auto *row = new QHBoxLayout;
    printRadio_ = new QRadioButton(tr("本机打印"));
    printRadio_->setObjectName(QStringLiteral("RB_Print"));
    pressRadio_ = new QRadioButton(tr("送至冲印"));
    pressRadio_->setObjectName(QStringLiteral("RB_Press"));
    // DFM 设计期 RB_Press.Checked=True：两张单选同组、互斥（同一 layout 的天然行为）
    row->addWidget(printRadio_);
    row->addWidget(pressRadio_);
    glay->addLayout(row);
    lay->addWidget(group);

    if (type == 0)
        printRadio_->setChecked(true);
    else
        pressRadio_->setChecked(true);

    auto *btns = new QDialogButtonBox;
    auto *ok = btns->addButton(tr("确  定"), QDialogButtonBox::AcceptRole);
    auto *cancel = btns->addButton(tr("取  消"), QDialogButtonBox::RejectRole);
    ok->setDefault(true);
    cancel->setAutoDefault(false);
    connect(btns, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(btns);

    setFixedWidth(245);
    adjustSize();
}

int PrintTypeDialog::printType() const
{
    return pressRadio_->isChecked() ? 1 : 0;
}

} // namespace idui
