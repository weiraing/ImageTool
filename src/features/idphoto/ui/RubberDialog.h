#pragma once

#include "features/idphoto/IdDetail.h"

#include <QDialog>
#include <QVector>

class QLabel;
class QPushButton;
class QRadioButton;
class QWidget;

namespace idui {

// 「精细橡皮擦」对话框 —— 复刻 TFRM_RUBBER。原控件 objectName 沿用 Delphi 原名：Lbl_Hint 原文 + ScrollBox_Img 左侧整图（红框选区）+ GB_Fun 擦除(默认)/取色 + 替...
// 笔刷滑杆与滚轮同源、提示随模式切换、状态条反馈笔数、Ctrl+Z / Ctrl+Y 快捷键、框外压暗凸显选区。
class RubberDialog : public QDialog
{
    Q_OBJECT

public:
    explicit RubberDialog(const QImage &image, QWidget *parent = nullptr);

    QVector<algo::EraserStroke> strokes() const;
    QRgb replaceColor() const { return color_; }
    int radius() const { return radius_; }
    bool dirty() const { return !gestures_.isEmpty(); }
    // 门禁读缝（tools/detailgate.cpp）：增量预览必须与「源图重放全部笔画」逐像素一致
    QImage previewImage() const { return preview_; }

private slots:
    void onPick(const QPointF &pos);
    void onDrag(const QPointF &pos);
    void onUndo();
    void onRedo();
    void onReload();
    void setRegionCenter(const QPointF &center);   // 门禁驱动口：直接挪选区（等价于在左图上拖红框）

private:
    void setRadius(int r);
    void syncMode();
    void refresh();
    void extendPreview();
    void syncPreview();
    void syncButtons();
    void syncColorSwatch();
    void syncRadius();
    void saveColor();

    QImage src_;
    struct Gesture {
        QVector<QPointF> pts;
        int radius = 10;
        QRgb color = qRgb(255, 255, 255);
    };
    QVector<Gesture> gestures_;
    QVector<Gesture> redo_;
    bool drawing_ = false;
    QImage preview_;       // 增量预览：已含 applied_ 记过的全部点
    QVector<int> applied_; // 每笔已落进 preview_ 的点数
    QRgb color_ = qRgb(255, 255, 255);
    int radius_ = 10;

    QRectF region_;
    double regionSide_ = 100.0;
    QWidget *overview_ = nullptr;
    QWidget *mag_ = nullptr;
    QRadioButton *eraseMode_ = nullptr;
    QRadioButton *colorMode_ = nullptr;
    QWidget *swatch_ = nullptr;
    QLabel *tipLbl_ = nullptr;
    QLabel *statusLbl_ = nullptr;
    QLabel *radiusLbl_ = nullptr;
    QPushButton *undoBtn_ = nullptr;
    QPushButton *redoBtn_ = nullptr;
    QPushButton *okBtn_ = nullptr;
};

} // namespace idui
