#pragma once

#include <QDialog>

class QRadioButton;

namespace idui {

// 选择打印类型（复刻 TFRM_PRINTTYPE，RB_Press「送至冲印」设计期默认勾选）。
class PrintTypeDialog : public QDialog
{
    Q_OBJECT

public:
    explicit PrintTypeDialog(int type, QWidget *parent = nullptr);

    int printType() const;

private:
    QRadioButton *printRadio_ = nullptr;
    QRadioButton *pressRadio_ = nullptr;
};

} // namespace idui
