#pragma once

#include "features/idphoto/IdSkin.h"

#include <QDialog>
#include <QImage>

class QLabel;
class QPushButton;
class QSpinBox;

namespace idui {

// 「肤色参数设置」对话框 —— 复刻 TFRM_COLOR。原控件 objectName 沿用 Delphi 原名（门禁按它定位）：GB_SkinColor「设定目标肤色」= 标准照取样面板（150×150）+ SpinEdit_R/G...
// ⚠️ 六框是同一颜色的两种表示（RGB 与 CIE Lab）：原 DFM 每框各挂 OnChange ⇒ 改任一边必须立刻换算刷新另一边（setRGB/setLab 保证不变量）。
class SkinDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SkinDialog(const algo::SkinParams &initial, QWidget *parent = nullptr);

    algo::SkinParams params() const { return p_; }
    // 是否动过任何一项（照 AdjustDialog 的口径；本对话框原 DFM 的 Btn_Ok 并未禁用，这里补上 dirty 判据）。
    bool dirty() const { return dirty_; }

    // 门禁缝：把一张图当标准照灌进去（等价于点面板选文件），返回是否测到了肤色。
    bool loadStandardPhoto(const QImage &img);
    // 门禁缝：直接读六框当前值（不走 params()，用来验「改 RGB 立刻刷新 Lab」）。
    algo::SkinParams spinValues() const;

signals:
    void paramsChanged(const algo::SkinParams &p);

private:
    void buildUi();
    void syncFromRgb();
    void syncFromLab();
    void pushValues();
    void onPickStandardPhoto();

    algo::SkinParams p_;
    bool dirty_ = false;
    bool syncing_ = false;

    QSpinBox *r_ = nullptr;
    QSpinBox *g_ = nullptr;
    QSpinBox *b_ = nullptr;
    QSpinBox *cl_ = nullptr;
    QSpinBox *ca_ = nullptr;
    QSpinBox *cb_ = nullptr;
    QLabel *thumb_ = nullptr;
    QPushButton *panel_ = nullptr;
    QPushButton *okBtn_ = nullptr;
};

} // namespace idui
