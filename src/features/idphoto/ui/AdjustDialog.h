#pragma once

#include "features/idphoto/IdAdjust.h"

#include <QDialog>
#include <QList>

class QCheckBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QSlider;

namespace idui {

// 「图像增强」对话框 —— 复刻 TFRM_ADJUST。原控件 objectName 沿用 Delphi 原名（门禁按它定位）：GB_Light 中调 −64..64、Gb_Contrast 对比度 −50..50（GB_Param...
// 只编辑「图像增强」组参数，其余字段（白平衡/亮度/色温/磨皮）原样透传 —— 调用方递进页面当前 AdjustParams 拿回同一份结构；任何控件一动就发 paramsChanged（原 DFM 每滑杆挂 OnChange/OnCh...
class AdjustDialog : public QDialog
{
    Q_OBJECT

public:
    explicit AdjustDialog(const algo::AdjustParams &initial, QWidget *parent = nullptr);

    algo::AdjustParams params() const { return p_; }
    bool dirty() const { return dirty_; }

signals:
    void paramsChanged(const algo::AdjustParams &p);

private:
    void buildUi();
    QSlider *addSliderRow(QGroupBox *group, const QString &objName, int min, int max,
                          int value, bool withValue);
    void syncValues();
    void onAnyChange();

    algo::AdjustParams p_;
    bool dirty_ = false;

    QSlider *light_ = nullptr;
    QSlider *contrast_ = nullptr;
    QCheckBox *dark_ = nullptr;
    QCheckBox *lightChk_ = nullptr;
    QSlider *saturation_ = nullptr;
    QSlider *balR_ = nullptr;
    QSlider *balG_ = nullptr;
    QSlider *balB_ = nullptr;
    QSlider *sharp_ = nullptr;
    QPushButton *okBtn_ = nullptr;
    QList<QLabel *> valueLabels_;
};

} // namespace idui
