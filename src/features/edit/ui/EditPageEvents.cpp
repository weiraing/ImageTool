// EditPage 的实现分片 ⑦ —— 事件：拖放、键盘快捷键、全局事件过滤器。
// ⚠️ 撤销/重做故意不用 QShortcut（会截走 QLineEdit 的 Ctrl+C）；空格平移装在 qApp 上，析构必须摘。

#include "features/edit/ui/EditPageInternal.h"


using namespace editpage;


void EditPage::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}
void EditPage::dropEvent(QDropEvent *event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl &u : urls) {
        const QString path = u.toLocalFile();
        if (!path.isEmpty() && algo::isImageFile(path)) {
            openImage(path);
            event->acceptProposedAction();
            return;
        }
    }
}

// 撤销 / 重做快捷键：Ctrl+C / Ctrl+Z 撤销，Ctrl+Y 重做。
// ⚠️ 走 keyPressEvent 而不是 QShortcut：靠「子控件不认的按键沿父链冒泡」天然让位给正在打字的控件。
void EditPage::keyPressEvent(QKeyEvent *event)
{
    if (event->modifiers() == Qt::ControlModifier) {
        switch (event->key()) {
        case Qt::Key_C:
        case Qt::Key_Z:
            onUndo();
            event->accept();
            return;
        case Qt::Key_Y:
            onRedo();
            event->accept();
            return;
        default:
            break;
        }
    }
    QWidget::keyPressEvent(event);
}
// 全局过滤器：按住空格 → 画布进入临时平移，松开 → 退出。只处理「本页（含子孙控件）且
// 不是正在打字的控件」的事件，命中即吞掉 —— 否则空格会被有焦点的按钮当成「按下」再触发一次。
bool EditPage::eventFilter(QObject *watched, QEvent *event)
{
    const QEvent::Type t = event->type();
    if (t == QEvent::KeyPress || t == QEvent::KeyRelease) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Space && !ke->isAutoRepeat()) {
            auto *w = qobject_cast<QWidget *>(watched);
            if (w && (w == this || isAncestorOf(w)) && !isTextEntry(w)) {
                canvas_->setSpacePan(t == QEvent::KeyPress);
                return true;
            }
        }
    } else if (t == QEvent::WindowDeactivate) {
        canvas_->setSpacePan(false);
    }
    return QWidget::eventFilter(watched, event);
}
