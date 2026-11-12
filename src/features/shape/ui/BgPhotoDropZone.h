#pragma once

#include <QImage>
#include <QPushButton>
#include <QString>

class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QDropEvent;
class QPaintEvent;

// 「外观 → 背景 → 照片」的小方框（**正方形 60×60**，紧贴「照片」）。原版**不是按钮**，
// 是白底深灰描边小方框「把照片拉到这里」（role=41 静态文本 65x65）：点击选文件 / 拖图进来自接当背景 /
class BgPhotoDropZone : public QPushButton
{
    Q_OBJECT

public:
    explicit BgPhotoDropZone(QWidget *parent = nullptr);

    void setPhoto(const QString &path);

signals:
    void photoDropped(const QString &path);

protected:
    void paintEvent(QPaintEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    QString path_;
    QImage thumb_;
    bool dragOver_ = false;
};
