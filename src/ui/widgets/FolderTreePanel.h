#pragma once

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QStringList>
#include <QUrl>
#include <QWidget>

class QDragEnterEvent;
class QDropEvent;
class QFileInfo;
class QFileSystemWatcher;
class QLabel;
class QLineEdit;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

// 资源管理器风格的目录树（左侧面板）
//   · 根节点「此电脑」→ 各驱动器，逐级懒加载
//   · 目录节点带展开箭头与文件夹图标，展开后列出子目录和图片
//   · 图片条目按处理状态着色（未处理黑 / 已处理橙 / 已保存绿）
//   · 支持把文件或目录拖入，自动定位并展开；F2 刷新
class FolderTreePanel : public QWidget
{
    Q_OBJECT

public:
    explicit FolderTreePanel(QWidget *parent = nullptr);

    // 当前工作目录（选中目录或选中图片所在目录）
    QString currentFolder() const { return folder_; }
    // 当前工作目录下的图片（批量处理的工作集）
    QStringList currentImages() const { return images_; }
    // 当前选中的图片；选中目录时为空
    QString currentImage() const { return image_; }

    // 定位到某个目录，或某个文件所在目录并选中该文件
    void navigateTo(const QString &path);
    // 设置某个图片条目的状态色
    void setStatusColor(const QString &path, const QColor &color);
    // 重新加载当前工作目录
    void refresh();
    void setInteractionEnabled(bool on);
    // 底部图例（富文本，空则隐藏）
    void setLegend(const QString &richText);

signals:
    void folderChanged(const QString &folder);
    void imagesChanged(const QStringList &images);
    void imageChanged(const QString &path);
    void pathsDropped(const QStringList &paths);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    enum Kind { KindComputer = 0, KindDrive = 1, KindFolder = 2, KindImage = 3 };

    void buildRoot();
    QTreeWidgetItem *addDrive(const QString &rootPath);
    QTreeWidgetItem *addFolder(QTreeWidgetItem *parent, const QFileInfo &info);
    QTreeWidgetItem *addImage(QTreeWidgetItem *parent, const QFileInfo &info);
    void showContextMenu(const QPoint &pos);   // 资源管理器直达 / 复制路径
    void syncPathLabel();                      // 路径框 ↔ 当前目录
    void goUpLevel();                          // 向上一级（Backspace）
    void ensurePopulated(QTreeWidgetItem *item, bool force = false);
    void loadThumbnail(const QString &path);
    QTreeWidgetItem *findChild(QTreeWidgetItem *parent, const QString &absPath) const;
    QTreeWidgetItem *driveItemFor(const QString &path) const;
    void selectItem(QTreeWidgetItem *item);
    void updateWorkSet();
    void handleDrop(const QList<QUrl> &urls);
    void watchFolder(const QString &dir);

    QTreeWidget *tree_ = nullptr;
    QLineEdit *pathEdit_ = nullptr;   // 当前目录；可直接输入路径回车跳转
    QLabel *legend_ = nullptr;
    QTreeWidgetItem *computerItem_ = nullptr;
    QFileSystemWatcher *watcher_ = nullptr;
    QTimer *watchDebounce_ = nullptr;
    QString folder_;
    QString image_;
    QStringList images_;
    QHash<QString, QColor> statusColors_;
    QHash<QString, QIcon> thumbCache_;
    QStringList thumbOrder_;   // 缩略图入缓存的次序，用来按最早的一批淘汰
};
