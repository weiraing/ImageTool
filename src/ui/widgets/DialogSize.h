#pragma once

#include <QDialog>
#include <QSize>

// 对话框尺寸口径：一律钉死，禁掉标题栏拖拽缩放与最大化（这些窗的内容都是固定画布/固定列宽，
// 拉伸只会让某侧多出空白）。需要「跟着内容走」的窗先 adjustSize() 再钉死。
namespace ui {

// 去掉标题栏最大化按钮，并把可拉伸的粗边框换成细边框（Windows 上表现为最大化键置灰）。
// ⚠️ 别改用 setWindowFlag(Qt::WindowMaximizeButtonHint, false)：实测 Windows 下 MAXIMIZEBOX
//    仍是 1、按钮照旧可点（Qt 会按可调整大小重新补回），只有 MSWindowsFixedSizeDialogHint
//    才真的清掉 WS_MAXIMIZEBOX + WS_THICKFRAME。
inline void disableMaximize(QDialog *dlg)
{
    if (!dlg)
        return;
    dlg->setWindowFlag(Qt::MSWindowsFixedSizeDialogHint, true);
}

// ⚠️ 取 expandedTo(minimumSizeHint())：手写的设计尺寸若比布局最小尺寸还小，直接钉成设计尺寸
//    会把内容裁掉；放大到布局最小尺寸等价于「钉死且不裁切」，与 resize() 的实际落位一致。
inline void fixDialogSize(QDialog *dlg, int w, int h)
{
    if (!dlg)
        return;
    disableMaximize(dlg);
    dlg->setFixedSize(QSize(w, h).expandedTo(dlg->minimumSizeHint()));
}

// 尺寸由图片/文案撑开的窗（预览随图变大的）：按当前 sizeHint 落位后钉死。
// 内容再变（换图、换文案）时重调一次即可，窗口始终不可拖拽。
inline void fixDialogSizeToHint(QDialog *dlg)
{
    if (!dlg)
        return;
    disableMaximize(dlg);
    dlg->adjustSize();
    dlg->setFixedSize(dlg->size().expandedTo(dlg->minimumSizeHint()));
}

} // namespace ui
