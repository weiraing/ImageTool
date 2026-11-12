#pragma once

#include "features/idphoto/IdDetail.h"

#include <QDialog>
#include <QVector>

class QLabel;
class QPushButton;

namespace idui {

class BrushCanvas;

// 「去除皮肤斑点」对话框 —— 复刻 TFRM_STAIN。原控件 objectName 沿用 Delphi 原名：Lbl_Tip + 画布（BrushCanvas 承载）+ 撤销/恢复（初始禁用）/重载 + Btn_Ok（初始禁用，原...
// 语义：点击 = 以当前半径去斑（removeStain 单点）；撤销/恢复 = 列表式；重载 = 清空已点；确定后页面把结果烘进裁剪区（破坏性）。
class StainDialog : public QDialog
{
    Q_OBJECT

public:
    explicit StainDialog(const QImage &image, QWidget *parent = nullptr);

    QVector<algo::StainSpot> spots() const { return spots_; }
    int radius() const;   // 画布当前半径（BrushCanvas 在 .cpp 里才完整，别在头文件内联）
    bool dirty() const { return !spots_.isEmpty(); }

private slots:
    void onPick(const QPointF &pos);
    void onUndo();
    void onRedo();
    void onReload();

private:
    void refresh();
    void syncRadius();
    void syncButtons();

    QImage src_;
    QVector<algo::StainSpot> spots_;
    QVector<algo::StainSpot> redo_;

    BrushCanvas *canvas_ = nullptr;
    QLabel *radiusLbl_ = nullptr;
    QLabel *statusLbl_ = nullptr;
    QPushButton *undoBtn_ = nullptr;
    QPushButton *redoBtn_ = nullptr;
    QPushButton *okBtn_ = nullptr;
};

} // namespace idui
