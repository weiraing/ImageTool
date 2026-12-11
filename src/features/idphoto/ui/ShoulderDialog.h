#pragma once

#include "features/idphoto/IdShoulder.h"

#include <QDialog>
#include <QImage>

class QLabel;
class QPushButton;
class QScrollArea;

namespace idui {

class ShoulderCanvas;   // 图像 + 4 块可拖标识牌（定义在 .cpp，无 Q_OBJECT）

// 「调整肩膀高低」对话框 —— 复刻 TFRM_SHOULDER。原控件 objectName 沿用 Delphi 原名：Lbl_Tip + Lbl_Flag1..4 + ScrollBox/Img_Shoulder + Pnl_Fla...
// 交互照 Btn_ShoulderClick：点「矫正」先两处校验（不过弹提示不改图），过则矫正 + 隐藏四牌 + 撤销/确定可用；点「撤销」恢复原图、按钮态复位。⚠️ 作用在裁剪后的工作图上（确定后破坏性烘回裁剪区）。
class ShoulderDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ShoulderDialog(const QImage &image, QWidget *parent = nullptr);

    algo::ShoulderFlags flags() const;
    void setFlags(const algo::ShoulderFlags &f);
    algo::ShoulderError tryCorrect();
    void undoCorrection();
    void resetFlagsToDefault();     // 按当前图重摆牌子（= FormShow 的摆放公式）

    bool corrected() const { return corrected_; }
    bool hasResult() const { return corrected_ && !result_.isNull(); }
    QImage result() const { return result_; }
    bool dirty() const { return corrected_; }
    bool markersVisible() const;

    // 门禁缝（ShoulderCanvas 无 Q_OBJECT，外部只能经这里读牌子几何 / 驱动微调）
    QRect markerRect(int i) const;
    int hitTest(const QPoint &pos) const;
    void selectMarker(int i);
    int selectedMarker() const;
    void nudgeSelected(int dx, int dy);
    QString statusText() const;

private:
    void buildUi();
    void refreshButtons();
    void updateStatus();
    void applyCorrectOrWarn();
    void showError(algo::ShoulderError e);

    QImage src_;
    QImage result_;
    bool corrected_ = false;

    ShoulderCanvas *canvas_ = nullptr;
    QScrollArea *scroll_ = nullptr;
    QLabel *tip_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    QPushButton *reloadBtn_ = nullptr;
    QPushButton *okBtn_ = nullptr;
};

} // namespace idui
