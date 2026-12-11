#pragma once

#include <QDialog>
#include <QTimer>

class QLabel;
class QPushButton;
class QScrollArea;
class QSlider;

namespace idui {

// 「去除皮肤高光」对话框 —— 复刻 TFRM_HIGHLIGHT。原控件 objectName 沿用 Delphi 原名：Lbl_Tip 原文 + 预览图 + 「调整幅度：」Slider_Range + 值标签 + Btn_Ok（De...
class HighlightDialog : public QDialog
{
    Q_OBJECT

public:
    explicit HighlightDialog(const QImage &image, int initialStrength = 0,
                             QWidget *parent = nullptr);
    ~HighlightDialog();

    int strength() const { return strength_; }
    bool dirty() const { return dirty_; }

private:
    void render();

    QImage src_;
    quint64 renderSeq_ = 0;      // 后台渲染序号：过期结果丢弃（滑杆连改只认最新）
    int strength_ = 0;
    bool dirty_ = false;
    QTimer *renderTimer_ = nullptr;   // 滑杆防抖：连续拖动不逐 tick 全图重算

    QLabel *img_ = nullptr;
    QScrollArea *scroll_ = nullptr;
    QSlider *slider_ = nullptr;
    QLabel *value_ = nullptr;
    QPushButton *okBtn_ = nullptr;
};

} // namespace idui
