#pragma once

#include "ui/widgets/DialogStyle.h"

#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

namespace ui {

struct DialogFooter {
    QFrame *sep = nullptr;        // withSep=false 时为空
    QHBoxLayout *row = nullptr;   // 调用方自行 addLayout（VBox/Grid 均可，布局无关）
    QPushButton *cancel = nullptr;
    QPushButton *ok = nullptr;
};

// 统一底部操作排：OpsSep 分割线（可选）+ 操作行 + 弹性 + 取消/确定。分割线与两按钮的样式
// 原本在 Stain / Rubber / SkinRegion / BackSet / ColorPicker 等对话框各手抄一份，收敛到这一份。
// 返回后由调用方把 sep / row 加进自己的布局；语义连接（accept/reject 等）也归调用方。
// ⚠️ objectName 契约：OpsSep / Btn_Cancel / Btn_Ok（自动化与门禁按名定位）；确定按钮恒
// default + accent 实心蓝（初始禁用等状态由调用方接着设）。行 objectName 由调用方传（保留各页行名契约）。
inline DialogFooter makeDialogFooter(const QString &rowObjectName,
                                     QWidget *leading = nullptr,
                                     const QString &footText = QString(),
                                     bool withSep = true,
                                     QWidget *parent = nullptr)
{
    DialogFooter f;
    if (withSep) {
        f.sep = new QFrame(parent);
        f.sep->setObjectName(QStringLiteral("OpsSep"));
        f.sep->setFrameShape(QFrame::HLine);
        f.sep->setFixedHeight(1);
        f.sep->setStyleSheet(dialogStyle::separator());
    }

    f.row = new QHBoxLayout;
    if (!rowObjectName.isEmpty())
        f.row->setObjectName(rowObjectName);
    f.row->setSpacing(6);
    if (leading)
        f.row->addWidget(leading);
    if (!footText.isEmpty()) {
        auto *foot = new QLabel(footText, parent);
        foot->setObjectName(QStringLiteral("Lbl_Foot"));
        foot->setStyleSheet(dialogStyle::status());
        f.row->addWidget(foot);
    }
    f.row->addStretch(1);
    f.cancel = new QPushButton(QObject::tr("取  消"), parent);
    f.cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    f.cancel->setStyleSheet(dialogStyle::button());
    f.cancel->setAutoDefault(false);   // BackSet/ColorPicker 口径：回车别误触取消（确定恒 default）
    f.ok = new QPushButton(QObject::tr("确  定"), parent);
    f.ok->setObjectName(QStringLiteral("Btn_Ok"));
    f.ok->setStyleSheet(dialogStyle::primaryButton());
    f.ok->setDefault(true);
    f.row->addWidget(f.cancel);
    f.row->addWidget(f.ok);
    return f;
}

} // namespace ui
