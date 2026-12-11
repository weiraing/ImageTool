#pragma once

#include <QWidget>

class QLabel;

class CanvasInfoBar : public QWidget
{
    Q_OBJECT

public:
    explicit CanvasInfoBar(const QString &emptyHint, QWidget *parent = nullptr);

    void setInfo(const QString &text);
    QString currentText() const;

signals:
    void infoChanged(const QString &text);

private:
    QLabel *info_ = nullptr;
    QString emptyHint_;
};
