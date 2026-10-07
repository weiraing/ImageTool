#include "ui/widgets/FolderTreePanel.h"

#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include "core/util/Format.h"

#include <QApplication>
#include <QStyle>
#include <QClipboard>
#include <QCollator>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QProcess>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QPixmap>
#include <QPushButton>
#include <QSet>
#include <QShortcut>
#include <QStorageInfo>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>

namespace {

const int kPathRole = Qt::UserRole;

const int kKindRole = Qt::UserRole + 1;
const int kLoadedRole = Qt::UserRole + 2;

QString nativeDir(const QString &path)
{
    return QDir::toNativeSeparators(QDir(path).absolutePath());
}

bool samePath(const QString &a, const QString &b)
{
    return QDir::cleanPath(a).compare(QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
}

} // namespace

FolderTreePanel::FolderTreePanel(QWidget *parent)
    : QWidget(parent)
{
    setAcceptDrops(true);
    setMinimumWidth(240);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    // ---------- 标题 + 工具条 ----------
    auto *headRow = new QHBoxLayout;
    headRow->setSpacing(6);
    auto *title = new QLabel(FolderTreePanel::tr("目录"));
    title->setObjectName(QStringLiteral("PanelTitle"));
    headRow->addWidget(title);
    headRow->addStretch(1);

    auto *upLevelBtn = Theme::iconButton(QStringLiteral("upLevel"), FolderTreePanel::tr("向上一级 (Backspace)"), 26);
    auto *refreshBtn = Theme::iconButton(QStringLiteral("refresh"), FolderTreePanel::tr("刷新目录 (F2)"), 26);
    auto *homeBtn = Theme::iconButton(QStringLiteral("computer"), FolderTreePanel::tr("回到此电脑"), 26);
    headRow->addWidget(upLevelBtn);
    headRow->addWidget(refreshBtn);
    headRow->addWidget(homeBtn);
    root->addLayout(headRow);

    // ---------- 当前路径（可直接输入回车跳转）----------
    // 原来是只读 QLabel；改用 QLineEdit：显示当前目录，输入路径回车即跳
    // （目录不存在时红框提示，不改当前选择）。
    pathEdit_ = new QLineEdit(FolderTreePanel::tr("此电脑"));
    pathEdit_->setObjectName(QStringLiteral("TreePath"));
    pathEdit_->setToolTip(FolderTreePanel::tr("当前目录；直接输入路径回车跳转"));
    pathEdit_->setAccessibleName(FolderTreePanel::tr("当前路径"));
    root->addWidget(pathEdit_);
    // 「路径不存在」的橙色警示边框：颜色与规则都在 Theme 的 QSS 里
    // （TreePath[warn]），控件只切语义开关 —— 页面里不再出现任何色值。
    const auto setPathWarn = [this](bool on) {
        pathEdit_->setProperty("warn", on);
        pathEdit_->style()->unpolish(pathEdit_);
        pathEdit_->style()->polish(pathEdit_);
        pathEdit_->update();
    };
    connect(pathEdit_, &QLineEdit::returnPressed, this, [this, setPathWarn] {
        const QString target = pathEdit_->text().trimmed();
        const QFileInfo info(target);
        if (target.isEmpty() || !info.exists()) {
            setPathWarn(true);
            QTimer::singleShot(900, this, [this, setPathWarn] { setPathWarn(false); });
            return;
        }
        navigateTo(target);
        pathEdit_->clearFocus();
    });
    connect(pathEdit_, &QLineEdit::cursorPositionChanged, this, [this, setPathWarn] {
        // 用户一开始输入就清掉警示边框
        if (pathEdit_->property("warn").toBool())
            setPathWarn(false);
    });

    // ---------- 树 ----------
    tree_ = new QTreeWidget;
    tree_->setObjectName(QStringLiteral("FolderTree"));
    tree_->setHeaderHidden(true);
    tree_->setColumnCount(1);
    // 行高密度：图标 22×20（原来 34×26 把每行撑到 30+，用户反馈「每行过高」）；
    // 缩略图按同尺寸重取（loadThumbnail 目标尺寸同步改小）
    tree_->setIconSize(QSize(22, 20));
    tree_->setIndentation(14);
    tree_->setUniformRowHeights(true);
    tree_->setAnimated(true);
    tree_->setExpandsOnDoubleClick(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeWidget::customContextMenuRequested, this,
            &FolderTreePanel::showContextMenu);
    tree_->viewport()->installEventFilter(this);
    root->addWidget(tree_, 1);

    // ---------- 图例 ----------
    legend_ = new QLabel;
    legend_->setObjectName(QStringLiteral("Hint"));
    legend_->setTextFormat(Qt::RichText);
    legend_->setVisible(false);
    root->addWidget(legend_);

    buildRoot();

    connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
        ensurePopulated(item);
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *cur, QTreeWidgetItem *) {
                if (!cur)
                    return;
                const QString path = cur->data(0, kPathRole).toString();
                const int kind = cur->data(0, kKindRole).toInt();
                if (kind == KindImage) {
                    image_ = path;
                    folder_ = QFileInfo(path).absolutePath();
                } else {
                    image_.clear();
                    folder_ = path;
                    if (kind != KindComputer)
                        ensurePopulated(cur);
                }
                updateWorkSet();
                syncPathLabel();
                watchFolder(folder_);
                emit folderChanged(folder_);
                emit imageChanged(image_);
            });

    connect(refreshBtn, &QPushButton::clicked, this, &FolderTreePanel::refresh);
    connect(homeBtn, &QPushButton::clicked, this, [this] { selectItem(computerItem_); });

    auto *refreshShortcut = new QShortcut(QKeySequence(Qt::Key_F2), this);
    refreshShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(refreshShortcut, &QShortcut::activated, this, &FolderTreePanel::refresh);

    connect(upLevelBtn, &QPushButton::clicked, this, &FolderTreePanel::goUpLevel);
    auto *upShortcut = new QShortcut(QKeySequence(Qt::Key_Backspace), this);
    upShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(upShortcut, &QShortcut::activated, this, &FolderTreePanel::goUpLevel);

    // 输入目录监控：目录内容变化时自动刷新（批量运行时面板被禁用，不会互相触发）
    watcher_ = new QFileSystemWatcher(this);
    watchDebounce_ = new QTimer(this);
    watchDebounce_->setSingleShot(true);
    watchDebounce_->setInterval(700);
    connect(watchDebounce_, &QTimer::timeout, this, [this] {
        if (isEnabled())
            refresh();
    });
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString &dir) {
        // 刷新后需要重新挂载（某些平台会丢掉监视）
        watchFolder(dir);
        watchDebounce_->start();
    });
}

void FolderTreePanel::watchFolder(const QString &dir)
{
    if (!watcher_)
        return;
    const QStringList old = watcher_->directories();
    if (!old.isEmpty())
        watcher_->removePaths(old);
    if (!dir.isEmpty() && QDir(dir).exists())
        watcher_->addPath(QDir::toNativeSeparators(dir));
}

void FolderTreePanel::buildRoot()
{
    computerItem_ = new QTreeWidgetItem(tree_);
    computerItem_->setText(0, FolderTreePanel::tr("此电脑"));
    computerItem_->setIcon(0, Theme::icon(QStringLiteral("computer"), 26));
    computerItem_->setData(0, kPathRole, QString());
    computerItem_->setData(0, kKindRole, KindComputer);
    computerItem_->setData(0, kLoadedRole, true);

    const QFileInfoList drives = QDir::drives();
    for (const QFileInfo &drive : drives) {
        const QString rootPath = drive.absoluteFilePath();
        QStorageInfo storage(rootPath);
        if (storage.isValid() && !storage.isReady())
            continue;
        QString label = storage.isValid() ? storage.displayName() : QString();
        if (label.isEmpty() || label == rootPath)
            label = FolderTreePanel::tr("本地磁盘");
        addDrive(rootPath)->setText(0, QStringLiteral("%1 (%2)").arg(label, rootPath.left(2)));
    }

    computerItem_->setExpanded(true);
}

QTreeWidgetItem *FolderTreePanel::addDrive(const QString &rootPath)
{
    auto *item = new QTreeWidgetItem(computerItem_);
    item->setIcon(0, Theme::icon(QStringLiteral("drive"), 26));
    item->setData(0, kPathRole, rootPath);
    item->setData(0, kKindRole, KindDrive);
    item->setToolTip(0, nativeDir(rootPath));
    new QTreeWidgetItem(item);   // 占位子节点，让展开箭头出现
    return item;
}

QTreeWidgetItem *FolderTreePanel::addFolder(QTreeWidgetItem *parent, const QFileInfo &info)
{
    auto *item = new QTreeWidgetItem(parent);
    item->setText(0, info.fileName());
    item->setIcon(0, Theme::icon(QStringLiteral("folder"), 26));
    item->setData(0, kPathRole, info.absoluteFilePath());
    item->setData(0, kKindRole, KindFolder);
    item->setToolTip(0, nativeDir(info.absoluteFilePath()));
    new QTreeWidgetItem(item);   // 占位
    return item;
}

// 路径框同步显示当前目录（导航来自点选/拖拽/输入任一来源时都走这里）
void FolderTreePanel::syncPathLabel()
{
    const QString text = folder_.isEmpty() ? FolderTreePanel::tr("此电脑")
                                           : nativeDir(folder_);
    pathEdit_->setText(text);
    pathEdit_->setToolTip(text);
}

// 向上一级：回到当前目录的父目录（根盘符/此电脑则不动）
void FolderTreePanel::goUpLevel()
{
    if (folder_.isEmpty())
        return;
    const QDir d(folder_);
    const QString parent = d.absolutePath() == d.rootPath()
        ? QString() : QDir::cleanPath(folder_ + QStringLiteral("/.."));
    if (parent.isEmpty() || parent == folder_)
        selectItem(computerItem_);
    else
        navigateTo(parent);
}

// 右键菜单：资源管理器直达 + 复制路径（目录树原来只能点选，回资源管理器找文件很绕）
void FolderTreePanel::showContextMenu(const QPoint &pos)
{
    QTreeWidgetItem *item = tree_->itemAt(pos);
    if (!item)
        return;
    const QString path = item->data(0, kPathRole).toString();
    if (path.isEmpty())   // 「此电脑」根节点没有具体路径
        return;
    const int kind = item->data(0, kKindRole).toInt();

    QMenu menu(tree_);
    QAction *openAct = menu.addAction(kind == KindImage ? FolderTreePanel::tr("在资源管理器中显示")
                                                        : FolderTreePanel::tr("在资源管理器中打开"));
    QAction *copyAct = menu.addAction(FolderTreePanel::tr("复制完整路径"));
    QAction *chosen = menu.exec(tree_->viewport()->mapToGlobal(pos));
    if (chosen == openAct) {
        if (kind == KindImage) {
            // explorer /select：打开所在目录并选中该文件
            QProcess::startDetached(QStringLiteral("explorer.exe"),
                                    {QStringLiteral("/select,") + QDir::toNativeSeparators(path)});
        } else {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        }
    } else if (chosen == copyAct) {
        QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
    }
}

QTreeWidgetItem *FolderTreePanel::addImage(QTreeWidgetItem *parent, const QFileInfo &info)
{
    auto *item = new QTreeWidgetItem(parent);
    const QString path = info.absoluteFilePath();
    item->setText(0, info.fileName());
    item->setData(0, kPathRole, path);
    item->setData(0, kKindRole, KindImage);
    item->setToolTip(0, FolderTreePanel::tr("%1\n大小：%2")
                              .arg(nativeDir(path), util::humanSize(info.size())));
    if (statusColors_.contains(path)) {
        item->setForeground(0, statusColors_.value(path));
    }
    if (thumbCache_.contains(path)) {
        item->setIcon(0, thumbCache_.value(path));
    } else {
        item->setIcon(0, Theme::icon(QStringLiteral("image"), 26));
        loadThumbnail(path);
    }
    return item;
}

void FolderTreePanel::ensurePopulated(QTreeWidgetItem *item, bool force)
{
    if (!item)
        return;
    if (!force && item->data(0, kLoadedRole).toBool())
        return;
    const QString dir = item->data(0, kPathRole).toString();
    if (dir.isEmpty())
        return;

    // 清掉旧的（含占位）子节点
    const auto children = item->takeChildren();
    qDeleteAll(children);

    QDir d(dir);
    QFileInfoList entries =
        d.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    // 自然数字排序（QCollator numericMode：img2 排在 img10 前），文件夹在前；
    // QDir::Name 是纯字典序，编号目录会乱（img10 < img2）
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(entries.begin(), entries.end(),
              [&collator](const QFileInfo &a, const QFileInfo &b) {
                  if (a.isDir() != b.isDir())
                      return a.isDir();
                  return collator.compare(a.fileName(), b.fileName()) < 0;
              });
    for (const QFileInfo &info : entries) {
        if (info.isDir())
            addFolder(item, info);
        else if (info.isFile() && algo::isImageFile(info.filePath()))
            addImage(item, info);
    }
    item->setData(0, kLoadedRole, true);
}

void FolderTreePanel::loadThumbnail(const QString &path)
{
    ui::requestThumbnail(path, QSize(102, 78), this, [this, path](const QImage &thumb) {
        if (thumb.isNull())
            return;
        const QIcon icon(QPixmap::fromImage(thumb));
        const bool fresh = !thumbCache_.contains(path);
        thumbCache_.insert(path, icon);
        if (fresh)
            thumbOrder_ << path;
        // 缓存只增不减的话，翻过几个大目录就是几百 MB（一张 102×78 的图约 32KB）。
        // 超出上限就从最早入缓存的那张开始丢。
        constexpr int kMaxCachedThumbs = 1500;
        while (thumbOrder_.size() > kMaxCachedThumbs)
            thumbCache_.remove(thumbOrder_.takeFirst());
        // 按路径找回条目（期间目录可能已刷新，不能持有条目指针）
        QTreeWidgetItemIterator it(tree_);
        while (*it) {
            QTreeWidgetItem *node = *it;
            if (node->data(0, kKindRole).toInt() == KindImage
                && samePath(node->data(0, kPathRole).toString(), path)) {
                node->setIcon(0, icon);
                break;
            }
            ++it;
        }
    });
}

QTreeWidgetItem *FolderTreePanel::findChild(QTreeWidgetItem *parent, const QString &absPath) const
{
    if (!parent)
        return nullptr;
    for (int i = 0; i < parent->childCount(); ++i) {
        QTreeWidgetItem *child = parent->child(i);
        const QString have = child->data(0, kPathRole).toString();
        if (!have.isEmpty() && samePath(have, absPath))
            return child;
    }
    return nullptr;
}

QTreeWidgetItem *FolderTreePanel::driveItemFor(const QString &path) const
{
    const QString root = QDir::cleanPath(QDir(path).absolutePath()).left(2)
                         + QStringLiteral("/");
    for (int i = 0; i < computerItem_->childCount(); ++i) {
        QTreeWidgetItem *child = computerItem_->child(i);
        if (samePath(child->data(0, kPathRole).toString(), root))
            return child;
    }
    return nullptr;
}

void FolderTreePanel::selectItem(QTreeWidgetItem *item)
{
    if (!item)
        return;
    tree_->setCurrentItem(item);
    tree_->scrollToItem(item);
}

void FolderTreePanel::navigateTo(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists())
        return;
    const bool isFile = info.isFile();
    const QString targetPath = info.absoluteFilePath();
    const QString dir = isFile ? info.absolutePath() : info.absoluteFilePath();

    QTreeWidgetItem *node = driveItemFor(dir);
    if (!node)
        return;
    node->setExpanded(true);
    ensurePopulated(node);

    const QString rel = QDir(node->data(0, kPathRole).toString()).relativeFilePath(dir);
    if (rel != QLatin1String(".")) {
        const QStringList parts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString acc = node->data(0, kPathRole).toString();
        for (const QString &part : parts) {
            acc = QDir::cleanPath(acc + QLatin1Char('/') + part);
            QTreeWidgetItem *child = findChild(node, acc);
            if (!child)
                break;
            node = child;
            node->setExpanded(true);
            ensurePopulated(node);
        }
    }

    if (isFile) {
        if (QTreeWidgetItem *fileItem = findChild(node, targetPath))
            node = fileItem;
    }
    selectItem(node);
}

void FolderTreePanel::updateWorkSet()
{
    QStringList list;
    QTreeWidgetItem *item = tree_->currentItem();
    if (item) {
        QTreeWidgetItem *folderItem = item;
        if (item->data(0, kKindRole).toInt() == KindImage)
            folderItem = item->parent();
        if (folderItem) {
            ensurePopulated(folderItem);
            for (int i = 0; i < folderItem->childCount(); ++i) {
                QTreeWidgetItem *child = folderItem->child(i);
                if (child->data(0, kKindRole).toInt() == KindImage)
                    list << child->data(0, kPathRole).toString();
            }
        }
    }
    if (list == images_)
        return;
    images_ = list;
    emit imagesChanged(images_);
}

void FolderTreePanel::refresh()
{
    if (folder_.isEmpty()) {
        const auto children = computerItem_->takeChildren();
        qDeleteAll(children);
        const QFileInfoList drives = QDir::drives();
        for (const QFileInfo &drive : drives) {
            const QString rootPath = drive.absoluteFilePath();
            QStorageInfo storage(rootPath);
            if (storage.isValid() && !storage.isReady())
                continue;
            QString label = storage.isValid() ? storage.displayName() : QString();
            if (label.isEmpty() || label == rootPath)
                label = FolderTreePanel::tr("本地磁盘");
            addDrive(rootPath)->setText(0, QStringLiteral("%1 (%2)").arg(label, rootPath.left(2)));
        }
        computerItem_->setExpanded(true);
        return;
    }

    QTreeWidgetItem *item = tree_->currentItem();
    if (!item)
        return;
    const QString keep = item->data(0, kPathRole).toString();
    QTreeWidgetItem *folderItem =
        item->data(0, kKindRole).toInt() == KindImage ? item->parent() : item;
    if (!folderItem)
        return;

    // 记住展开状态与选中项，重建后恢复
    QSet<QString> expanded;
    QTreeWidgetItemIterator it(folderItem);
    while (*it) {
        if ((*it)->isExpanded())
            expanded.insert((*it)->data(0, kPathRole).toString());
        ++it;
    }

    ensurePopulated(folderItem, true);

    QTreeWidgetItemIterator it2(folderItem);
    while (*it2) {
        if (expanded.contains((*it2)->data(0, kPathRole).toString()))
            (*it2)->setExpanded(true);
        ++it2;
    }

    if (QTreeWidgetItem *again = findChild(folderItem, keep)) {
        selectItem(again);
    } else {
        updateWorkSet();
    }
}

void FolderTreePanel::setStatusColor(const QString &path, const QColor &color)
{
    statusColors_.insert(path, color);
    QTreeWidgetItemIterator it(tree_);
    while (*it) {
        QTreeWidgetItem *item = *it;
        if (item->data(0, kKindRole).toInt() == KindImage
            && samePath(item->data(0, kPathRole).toString(), path)) {
            item->setForeground(0, color);
            break;
        }
        ++it;
    }
}

void FolderTreePanel::setInteractionEnabled(bool on)
{
    setEnabled(on);
}

void FolderTreePanel::setLegend(const QString &richText)
{
    legend_->setText(richText);
    legend_->setVisible(!richText.isEmpty());
}

bool FolderTreePanel::eventFilter(QObject *obj, QEvent *event)
{
    const QEvent::Type type = event->type();
    if (type == QEvent::DragEnter || type == QEvent::DragMove) {
        auto *de = static_cast<QDropEvent *>(event);
        if (de->mimeData()->hasUrls()) {
            de->acceptProposedAction();
            return true;
        }
    } else if (type == QEvent::Drop) {
        auto *de = static_cast<QDropEvent *>(event);
        if (de->mimeData()->hasUrls()) {
            handleDrop(de->mimeData()->urls());
            de->acceptProposedAction();
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void FolderTreePanel::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void FolderTreePanel::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls())
        return;
    handleDrop(event->mimeData()->urls());
    event->acceptProposedAction();
}

void FolderTreePanel::handleDrop(const QList<QUrl> &urls)
{
    // 这里**不**展开成图片清单：拖进文件夹时用户要的是「导航过去」，
    // 展开是页面级拖放（WorkbenchPage）的事。
    const QStringList paths = algo::dropLocalPaths(urls);
    if (paths.isEmpty())
        return;
    navigateTo(paths.first());
    emit pathsDropped(paths);
}
