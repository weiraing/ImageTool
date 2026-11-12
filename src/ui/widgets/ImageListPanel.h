#pragma once

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QStringList>
#include <QWidget>

class QDragEnterEvent;
class QDropEvent;
class QEvent;
class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QResizeEvent;
class QShowEvent;

class ImageListPanel : public QWidget
{
    Q_OBJECT

public:
    explicit ImageListPanel(QWidget *parent = nullptr);

    QString currentFolder() const { return folder_; }
    QStringList currentImages() const { return images_; }
    QString currentImage() const { return image_; }

    QComboBox *scopeCombo() const { return scope_; }
    bool scopeAll() const;
    void setScopeSelectorVisible(bool on);

    void addPaths(const QStringList &paths);


    void setStatusColor(const QString &path, const QColor &color);
    void refresh();
    // 跑批期间冻结整个面板
    void setInteractionEnabled(bool on);

    enum class ViewMode { List, Grid };
    // 切换布局，会写进 config/app.ini —— 全局偏好（五页共用一个左栏）。
    void setViewMode(ViewMode mode);

signals:
    void folderChanged(const QString &folder);
    void imagesChanged(const QStringList &images);
    void imageChanged(const QString &path);
    void scopeChanged(bool all);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    // 每次显示都跟 config/app.ini 里的布局偏好对齐 —— 别的页面切换过就跟着变。
    void showEvent(QShowEvent *event) override;

private:
    void addFilesDialog();
    void addFolderDialog();
    void removeSelected();
    void removePaths(const QStringList &paths);
    void clearList();

    void appendPaths(const QStringList &paths, QString *firstAdded);
    void loadThumbnail(const QString &path);
    void syncImages();
    void syncCount();
    void syncEmptyHint();
    void syncCurrent();

    void toggleViewMode();
    void applyViewMode();
    void syncViewButton();

    QListWidgetItem *itemFor(const QString &path) const;
    QStringList listPaths() const;

    QListWidget *list_ = nullptr;
    QLabel *emptyHint_ = nullptr;
    QLabel *count_ = nullptr;
    QLabel *scopeLabel_ = nullptr;
    QComboBox *scope_ = nullptr;
    QPushButton *viewBtn_ = nullptr;
    QPushButton *removeBtn_ = nullptr;
    QPushButton *clearBtn_ = nullptr;

    QString folder_;
    QString image_;
    QStringList images_;
    QHash<QString, QColor> statusColors_;
    QHash<QString, QIcon> thumbCache_;
    QStringList thumbOrder_;   // 缩略图入缓存的次序，用来按最早的一批淘汰
    bool syncing_ = false;     // 重建列表期间屏蔽选中回调，避免一串中间态信号
    ViewMode viewMode_ = ViewMode::List;
};
