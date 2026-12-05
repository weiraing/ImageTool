#include "ui/widgets/OpsUndoBar.h"

#include "ui/widgets/DialogStyle.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QShortcut>

namespace ui {

OpsUndoBar::OpsUndoBar(const QString &reloadText, const QString &reloadTip, QWidget *parent)
    : QGroupBox(parent)
{
    setObjectName(QStringLiteral("GB_Operate"));
    // 透明壳：与所有对话框的扁平操作组同一套，全局 QWidget 规则刷不出灰块。
    setStyleSheet(dialogStyle::flatGroup(QStringLiteral("GB_Operate")));
    const QString btnStyle = dialogStyle::button();

    auto *ops = new QHBoxLayout(this);
    ops->setContentsMargins(0, 0, 0, 0);
    ops->setSpacing(4);
    undoBtn_ = new QPushButton(tr("撤  销"), this);
    undoBtn_->setObjectName(QStringLiteral("Btn_Undo"));
    undoBtn_->setToolTip(tr("撤销（Ctrl+Z）"));
    undoBtn_->setEnabled(false);
    undoBtn_->setStyleSheet(btnStyle);
    redoBtn_ = new QPushButton(tr("恢  复"), this);
    redoBtn_->setObjectName(QStringLiteral("Btn_Redo"));
    redoBtn_->setToolTip(tr("恢复（Ctrl+Y）"));
    redoBtn_->setEnabled(false);
    redoBtn_->setStyleSheet(btnStyle);
    reloadBtn_ = new QPushButton(reloadText, this);
    reloadBtn_->setObjectName(QStringLiteral("Btn_Reload"));
    reloadBtn_->setToolTip(reloadTip);
    reloadBtn_->setStyleSheet(btnStyle
                              + dialogStyle::flatButton(QStringLiteral("Btn_Reload")));
    ops->addWidget(undoBtn_);
    ops->addWidget(redoBtn_);
    ops->addWidget(reloadBtn_);

    connect(undoBtn_, &QPushButton::clicked, this, &OpsUndoBar::undoRequested);
    connect(redoBtn_, &QPushButton::clicked, this, &OpsUndoBar::redoRequested);
    connect(reloadBtn_, &QPushButton::clicked, this, &OpsUndoBar::reloadRequested);
    auto *undoShortcut = new QShortcut(QKeySequence(QKeySequence::Undo), this);
    connect(undoShortcut, &QShortcut::activated, this, &OpsUndoBar::undoRequested);
    auto *redoShortcut = new QShortcut(QKeySequence(QKeySequence::Redo), this);
    connect(redoShortcut, &QShortcut::activated, this, &OpsUndoBar::redoRequested);
}

} // namespace ui
