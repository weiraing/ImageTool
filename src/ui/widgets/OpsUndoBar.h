#pragma once

#include <QGroupBox>

class QPushButton;

namespace ui {

// 对话框底部「撤销 / 恢复 / 重载」操作组：GB_Operate 透明壳 + 三枚扁平按钮 + Ctrl+Z/Ctrl+Y 快捷键。
// 原本 Stain / Rubber（及同族）各手抄约 37 行同款（样式串逐字相同），收敛到这一份。
// 按钮的语义回调走三个信号（按钮点击与快捷键同源）；重载按钮的文案/悬浮提示由构造参数给（各对话框语义不同）。
// ⚠️ objectName 契约：GB_Operate / Btn_Undo / Btn_Redo / Btn_Reload（自动化与门禁按名定位）。
class OpsUndoBar : public QGroupBox
{
    Q_OBJECT

public:
    OpsUndoBar(const QString &reloadText, const QString &reloadTip, QWidget *parent = nullptr);

    QPushButton *undoBtn() const { return undoBtn_; }
    QPushButton *redoBtn() const { return redoBtn_; }

signals:
    void undoRequested();
    void redoRequested();
    void reloadRequested();

private:
    QPushButton *undoBtn_ = nullptr;
    QPushButton *redoBtn_ = nullptr;
    QPushButton *reloadBtn_ = nullptr;
};

} // namespace ui
