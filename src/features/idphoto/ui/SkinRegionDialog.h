#pragma once

#include <QDialog>
#include <QImage>
#include <QPolygonF>

#include "features/idphoto/IdSkin.h"

class QLabel;
class QPushButton;
class QScrollArea;

namespace idui {

class LassoView;

// 「基于肤色优化」对话框 —— 复刻 TFRM_SKINREGION。原控件 objectName 沿用 Delphi 原名：Lbl_Tip / Img_SkinRegion / Btn_Clear / Btn_Ok / Btn_Can...
// Lbl_Tip 文案由原版长句改短句（原句见 TFRM_SKINREGION.dfm），按钮文字与全部 objectName 未动。
class SkinRegionDialog : public QDialog
{
    Q_OBJECT

public:
    // target = 肤色参数设置的目标肤色 —— 套索圈完后对话框**就地显示校正结果**（原版 0x5db204）。
    explicit SkinRegionDialog(const QImage &image, const algo::SkinParams &target = algo::SkinParams(),
                              QWidget *parent = nullptr);

    // 圈出的区域（图像坐标，**未闭合** —— 同原版；算法只取外框，闭合与否无影响）
    QPolygonF region() const { return region_; }
    bool hasRegion() const { return has_; }
    // 门禁缝：直接灌一个区域，绕过鼠标（顺带验证 Btn_Ok 的可用性联动）。
    void setRegion(const QPolygonF &r);

    int trailPointCount() const;   // 点表长度（原版 TAntLine [+0xc].Count）
    bool antsRunning() const;      // 蚂蚁线定时器是否在跑（原版 [+0x4].Enabled）
    void freezeAntsForGate();
    void tickAntsForGate();        // 手动推进一格相位（= 原版 0x5da8f4 的定时器回调）

signals:
    void regionChanged(bool hasRegion);
    // 「清除区域」（**自定补充**：原 DFM 只有确定/取消，圈错了只能重圈无法撤销已存区域）。
    void regionCleared();

private:
    void onCanvasRegion(const QPolygonF &r, bool has, bool fromLasso);
    void syncStatus();

    QImage image_;
    QImage result_;            // 套索完成后的校正结果（对话框内即显，原版 0x5db204）
    algo::SkinParams target_;
    QPolygonF region_;
    bool has_ = false;
    bool previewing_ = false;
    LassoView *view_ = nullptr;
    QLabel *statusLbl_ = nullptr;
    QPushButton *okBtn_ = nullptr;
};

} // namespace idui
