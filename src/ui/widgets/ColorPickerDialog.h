#pragma once

#include <QColor>
#include <QDialog>
#include <QImage>
#include <QVector>
#include <QWidget>

#include <functional>

class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

class ColorField : public QWidget
{
    Q_OBJECT

public:
    enum class Kind { SaturationValue, Hue };

    explicit ColorField(Kind kind, QWidget *parent = nullptr);

    void setHue(int hue);
    void setMarker(qreal x, qreal y);
    void onPick(const std::function<void(qreal, qreal)> &callback);
    QImage gradientImage() const { return cache_; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void rebuild();
    void pickAt(const QPoint &pos);

    Kind kind_;
    int hue_ = 210;
    qreal mx_ = 0.0;
    qreal my_ = 0.0;
    bool dragging_ = false;
    QImage cache_;
    std::function<void(qreal, qreal)> pick_;
};

class ColorPickerDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ColorPickerDialog(const QColor &initial, QWidget *parent = nullptr);

    QColor color() const { return current_; }
    void setColor(const QColor &color);
    void setHsv(int hue, int sat, int val);
    QVector<int> hsv() const;
    void setHexText(const QString &text);
    static QVector<QRgb> presetColors();

    // 取消返回无效色。
    static QColor getColor(const QColor &initial, QWidget *parent = nullptr,
                           const QString &title = QString());

private:
    static QRgb parseHex(const QString &text);
    void buildUi();
    void syncAll();
    void syncInputs();
    void syncPreview();

    QColor initial_;
    QColor current_;
    int hue_ = 210;
    int sat_ = 170;
    int val_ = 255;
    bool syncing_ = false;
    bool hexEditing_ = false;

    ColorField *sv_ = nullptr;
    ColorField *hueBar_ = nullptr;
    QFrame *compare_ = nullptr;
    QLabel *badge_ = nullptr;
    QLineEdit *hexEdit_ = nullptr;
    QSpinBox *rSpin_ = nullptr;
    QSpinBox *gSpin_ = nullptr;
    QSpinBox *bSpin_ = nullptr;
    QVector<QPushButton *> presets_;
};
