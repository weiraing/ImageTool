// EditCanvas 的实现分片 ④ —— 空态投放区（CanvasDropZone 子控件）与控件级事件。
// ⚠️ 子控件显隐只在 setImage/showEvent/resizeEvent 同步，绝不能在 paintEvent 里建改（重入）。

#include "features/edit/ui/EditCanvasInternal.h"


using namespace editcanvas;

CanvasDropZone *EditCanvas::dropZone()
{
    if (dropZone_)
        return dropZone_;

    dropZone_ = new CanvasDropZone(this);
    // 空态下**唯一**能弹「打开图片」的地方就是这块（画布本体不再接管点击，见 mousePressEvent）
    connect(dropZone_, &QPushButton::clicked, this, &EditCanvas::openRequested);
    connect(dropZone_, &CanvasDropZone::filesDropped, this, &EditCanvas::filesDropped);
    syncDropZone();
    return dropZone_;
}
void EditCanvas::layoutDropZone()
{
    if (!dropZone_)
        return;
    dropZone_->setGeometry(CanvasDropZone::geometryIn(size()));
}
void EditCanvas::syncDropZone()
{
    if (!dropZone_ && !image_.isNull())
        return;
    if (image_.isNull())
        dropZone()->show();
    else
        dropZone_->hide();
    layoutDropZone();
}
void EditCanvas::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    syncDropZone();
}
void EditCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!image_.isNull() && !userZoomed_)
        fitView();
    layoutDropZone();
}
void EditCanvas::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}
void EditCanvas::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls())
        return;
    QStringList files;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile())
            files << url.toLocalFile();
    }
    event->acceptProposedAction();
    if (!files.isEmpty())
        emit filesDropped(files);
}
