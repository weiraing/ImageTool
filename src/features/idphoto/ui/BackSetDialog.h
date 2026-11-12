#pragma once

#include "features/idphoto/IdBackset.h"

#include <QCheckBox>
#include <QDialog>
#include <QImage>
#include <QVector>

class QLabel;
class QPushButton;

namespace idui {

// 「默认背景设置」对话框 —— 复刻 TFRM_BACKSET。原控件 objectName 沿用 Delphi 原名：Pnl_New/Img_Sample 左栏预览（样例合成）+ Pnl_Color 色板（Shape1..5 五色块...
// 语义：点色板任一项 ⇒ 选中并重画预览，确定后交回页面。色板是出厂固定项；「背景颜色.../背景图片...」选的不进色板 —— 直接把当前选中项换成自定值。
class BackSetDialog : public QDialog
{
    Q_OBJECT

public:
    BackSetDialog(const QString &specsDir, algo::IdBgKind kind, QRgb color,
                  const QString &imagePath, QWidget *parent = nullptr);

    algo::BackgroundPreset selected() const;
    int selectedIndex() const { return customActive_ ? -1 : selected_; }

    bool gradientChosen() const { return gradientActive_; }
    QRgb gradientTo() const { return gradientTo_; }
    QRgb gradientFrom() const;
    bool gradientHorizontal() const { return gradientHorizontal_; }

    void selectPreset(int index);
    void applyCustomColor(QRgb color);
    void applyCustomImage(const QString &path);
    void setGradient(QRgb to, bool horizontal, bool active);
    void applyGradientTo(QRgb color);             // 「渐变至...」确认后（门禁缝，同上三口）

    // 只读缝（门禁用）。
    QImage previewImage() const { return preview_; }
    bool hasPreview() const { return !preview_.isNull(); }

private:
    void buildUi();
    void refresh();
    void pickColor();
    void pickImage();
    void pickGradientTo();
    void syncGradientUi();
    void syncStatus();
    void setPreview(const QImage &img);

    QString specsDir_;
    QVector<algo::BackgroundPreset> presets_;
    int selected_ = 0;
    bool customActive_ = false;
    algo::BackgroundPreset custom_;
    QImage preview_;
    QRgb gradientTo_ = qRgb(219, 233, 248);
    bool gradientHorizontal_ = false;
    bool gradientActive_ = false;

    QLabel *sample_ = nullptr;
    QLabel *statusLbl_ = nullptr;
    QVector<QPushButton *> swatches_;
    QPushButton *colorBtn_ = nullptr;
    QPushButton *gradientBtn_ = nullptr;
    QCheckBox *horizontalBox_ = nullptr;
    QPushButton *fileBtn_ = nullptr;
};

} // namespace idui
