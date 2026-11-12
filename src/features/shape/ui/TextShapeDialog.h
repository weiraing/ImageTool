#pragma once

#include "features/shape/ShapeCollage.h"

#include <QDialog>
#include <QImage>
#include <QWidget>

class QCheckBox;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QTabWidget;

// 形状拼图「文字形的拼贴形状」对话框（复刻原版同名窗口）：顶部「文字：」输入框、
// ⚠️ 原版把「字距 / 竖排」放在这个对话框里，形状卡上**没有**这两项 —— 复刻时照做。
namespace shapeui {

class TextShapePreview : public QWidget
{
    Q_OBJECT

public:
    explicit TextShapePreview(QWidget *parent = nullptr);

    void setParams(const shapecollage::Params &p);

    QSize sizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    void rebuild();

    shapecollage::Params params_;
    QImage mask_;
};

class TextShapeDialog : public QDialog
{
    Q_OBJECT

public:
    // 入参 = 打开对话框那一刻的形状参数（只有 text* 那几个字段会被读 / 改）。
    explicit TextShapeDialog(const shapecollage::Params &p, QWidget *parent = nullptr);

    QString text() const;
    QString fontFamily() const;
    bool bold() const;
    bool italic() const;
    int spacing() const;
    bool vertical() const;

private:
    void buildUi();
    void collect();
    void refreshPreview();
    void rebuildSymbols();

    shapecollage::Params params_;

    QLineEdit *textEdit_ = nullptr;
    TextShapePreview *preview_ = nullptr;
    QFontComboBox *fontCombo_ = nullptr;
    QPushButton *boldBtn_ = nullptr;
    QPushButton *italicBtn_ = nullptr;
    QSlider *spacingSlider_ = nullptr;
    QLabel *spacingValueLabel_ = nullptr;   // 文字间距只读数值显示（原可编辑数值框已删，滑块是唯一输入）
    QCheckBox *verticalCheck_ = nullptr;
    QListWidget *symbolList_ = nullptr;
};

} // namespace shapeui
