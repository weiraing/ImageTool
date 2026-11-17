#include "ui/widgets/ImageListPanel.h"

#include "core/config/AppConfig.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include "core/util/Format.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/ParamCard.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QCollator>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMimeData>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QSettings>
#include <QShowEvent>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

const int kPathRole = Qt::UserRole;

// 布局偏好存在 config/app.ini —— **全局一份**，五个功能页的左栏共用（见 setViewMode 注释）。
const char kSettingsModule[] = "app";
const char kViewKey[] = "app/photoListView";
const char kViewGrid[] = "grid";
// 「打开文件夹」起点的跨进程记忆：上次用对话框成功打开的目录（同 app.ini，全局一份）。
const char kLastOpenDirKey[] = "app/photoOpenDir";

// 缩略图解码上限。⚠️ 必须 ≥ 最大的那个显示尺寸（kGridIcon），否则网格里是放大出来的糊图。
// 两种模式共用同一份缓存，按大的那个取。
const QSize kThumbDecode(160, 120);
// 缓存上限按内存倒推：一张解码图 ≈ 75KB → 600 张 ≈ 45MB。
const int kMaxCachedThumbs = 600;

const QSize kRowIcon(40, 30);
const QSize kGridIcon(80, 60);

// 网格单元宽是按面板宽算出来的（270 − 边框/padding/滚动条 ≈ 254 可用：96×2 放得下、×3 放不下），
// ⚠️ 有/无滚动条都必须稳定两列；改面板宽要连着重算，余量不足会在 2↔3 列间跳或掉成一列（静默不报错）。
const QSize kGridCell(96, 100);

bool samePath(const QString &a, const QString &b)
{
    return QDir::cleanPath(a).compare(QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
}

QString nativeFile(const QString &path)
{
    return QDir::toNativeSeparators(path);
}

QString pathKey(const QString &path)
{
    return QDir::cleanPath(path).toLower();
}

ImageListPanel::ViewMode readViewMode()
{
    const QSettings s = AppConfig::settings(QString::fromLatin1(kSettingsModule));
    return s.value(QString::fromLatin1(kViewKey)).toString() == QLatin1String(kViewGrid)
               ? ImageListPanel::ViewMode::Grid
               : ImageListPanel::ViewMode::List;
}

void writeViewMode(ImageListPanel::ViewMode mode)
{
    QSettings s = AppConfig::settings(QString::fromLatin1(kSettingsModule));
    s.setValue(QString::fromLatin1(kViewKey),
               mode == ImageListPanel::ViewMode::Grid ? QLatin1String(kViewGrid)
                                                      : QLatin1String("list"));
}

// 上次打开的目录（读时校验还在——用户可能删了目录/换了盘）。空 = 没记过或已失效。
QString readLastOpenDir()
{
    const QSettings s = AppConfig::settings(QString::fromLatin1(kSettingsModule));
    const QString d = s.value(QString::fromLatin1(kLastOpenDirKey)).toString();
    return !d.isEmpty() && QFileInfo::exists(d) ? d : QString();
}

void writeLastOpenDir(const QString &dir)
{
    QSettings s = AppConfig::settings(QString::fromLatin1(kSettingsModule));
    s.setValue(QString::fromLatin1(kLastOpenDirKey), QDir::cleanPath(dir));
}

} // namespace

ImageListPanel::ImageListPanel(QWidget *parent)
    : QWidget(parent)
{
    setAcceptDrops(true);
    // 兜底下限（工具条那一行放得下的最小宽度，见下面 addSpacing 处的算法）。
    setMinimumWidth(190);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    // ⚠️ 间距必须与 CanvasPane 同值（Theme::kPaneSpacing），两栏顶边才齐；
    //    「标题行→列表」「列表→底部工具条」两处都靠它。
    root->setSpacing(Theme::kPaneSpacing);

    // 高度钉到 Theme::kHeadButtonHeight，否则 QSS 的 min-height 会把整行撑高。
    auto *title = new QLabel(ImageListPanel::tr("图片列表"));
    title->setObjectName(QStringLiteral("PanelTitle"));
    // 与 CanvasPane 同一条口径：行高 = 行内最高项，标题自己也钉到 kHeadButtonHeight。
    title->setFixedHeight(Theme::kHeadButtonHeight);

    // ⚠️ 宽度账：标题+标签+下拉+视图按钮+间隙 ≈ 192，挤不下时 Qt 静默裁掉最右端的「切换视图」，加东西前先按式子算。
    // ⚠️ 高度钉在 Theme::kHeadButtonHeight（QSS 给 QComboBox 的 min-height 是 22，靠 #PhotoListScope 压下去），否则两栏顶边错开。
    scopeLabel_ = new QLabel(ImageListPanel::tr("范围"));
    scope_ = new QComboBox;
    scope_->setObjectName(QStringLiteral("PhotoListScope"));
    scope_->addItem(ImageListPanel::tr("当前图片"), 0);
    scope_->addItem(ImageListPanel::tr("列表全部"), 1);
    scope_->setCurrentIndex(0);
    scope_->setAccessibleName(ImageListPanel::tr("处理范围"));
    scope_->setToolTip(ImageListPanel::tr("运行时处理哪些图片"));
    ParamCard::hugContents(scope_);
    {
        // 条目文字过长时不许撑破标题行（超出就画省略号，绝不把右边的「切换视图」挤出去）
        const QFontMetrics fm(scope_->font());
        int w = 0;
        for (int i = 0; i < scope_->count(); ++i)
            w = qMax(w, fm.horizontalAdvance(scope_->itemText(i)));
        scope_->setMaximumWidth(w + 26);
    }
    scope_->setFixedHeight(Theme::kHeadButtonHeight);
    connect(scope_, &QComboBox::currentIndexChanged, this, [this] { emit scopeChanged(scopeAll()); });

    viewBtn_ = Theme::iconButton(QStringLiteral("grid"),
                                 ImageListPanel::tr("切换为网格视图"), 26);
    viewBtn_->setFixedHeight(Theme::kHeadButtonHeight);
    // ⚠️ inHead 才是真正钉死高度的：光 setFixedHeight 会被基础规则 min-height 改回 20。
    viewBtn_->setProperty("inHead", true);
    // ⚠️ accessibleName 固定成「切换视图」，不能让它跟着 tip 走（iconButton 默认拿 tip 当名字）。
    viewBtn_->setAccessibleName(ImageListPanel::tr("切换视图"));

    auto *head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(4);
    head->addWidget(title);
    head->addStretch(1);
    head->addWidget(scopeLabel_);
    head->addWidget(scope_);
    head->addWidget(viewBtn_);
    root->addLayout(head);

    // 免得同一条属性在两个地方各写一份、改一处漏一处。
    list_ = new QListWidget;
    list_->setObjectName(QStringLiteral("PhotoList"));
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setFrameShape(QFrame::NoFrame);   // 边框交给 QSS（直角 + 1px）
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    root->addWidget(list_, 1);

    emptyHint_ = new QLabel(ImageListPanel::tr("把照片拉到这里"), list_->viewport());
    emptyHint_->setObjectName(QStringLiteral("PhotoEmpty"));
    emptyHint_->setAlignment(Qt::AlignCenter);
    emptyHint_->setAttribute(Qt::WA_TransparentForMouseEvents);

    list_->viewport()->installEventFilter(this);

    //    加东西前先按式子算 —— QHBoxLayout 挤不下不报错，只会把最右端（计数）静默裁掉。
    auto *bar = new QHBoxLayout;
    bar->setSpacing(4);

    auto *addBtn = Theme::iconButton(QStringLiteral("add"),
                                     ImageListPanel::tr("添加照片…"), 36, 24);
    auto *folderBtn = Theme::iconButton(QStringLiteral("folder"),
                                        ImageListPanel::tr("添加文件夹里的照片…"), 36, 24);
    removeBtn_ = Theme::iconButton(QStringLiteral("remove"),
                                   ImageListPanel::tr("从列表移除选中"), 36, 24);
    addBtn->setProperty("big", true);
    folderBtn->setProperty("big", true);
    removeBtn_->setProperty("big", true);
    bar->addWidget(addBtn);
    bar->addWidget(folderBtn);
    bar->addWidget(removeBtn_);
    bar->addSpacing(8);

    clearBtn_ = new QPushButton(ImageListPanel::tr("清除列表"));
    clearBtn_->setProperty("bigText", true);
    clearBtn_->setAccessibleName(ImageListPanel::tr("清除列表"));
    bar->addWidget(clearBtn_);
    bar->addStretch(1);

    count_ = new QLabel;
    count_->setObjectName(QStringLiteral("PhotoCount"));
    bar->addWidget(count_);
    root->addLayout(bar);

    connect(addBtn, &QPushButton::clicked, this, &ImageListPanel::addFilesDialog);
    connect(folderBtn, &QPushButton::clicked, this, &ImageListPanel::addFolderDialog);
    connect(removeBtn_, &QPushButton::clicked, this, &ImageListPanel::removeSelected);
    connect(clearBtn_, &QPushButton::clicked, this, &ImageListPanel::clearList);
    connect(viewBtn_, &QPushButton::clicked, this, &ImageListPanel::toggleViewMode);

    connect(list_, &QListWidget::itemSelectionChanged, this, [this] {
        if (!syncing_)
            syncCurrent();
    });

    connect(list_, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *hit = list_->itemAt(pos);
        if (!hit)
            return;
        const QString path = hit->data(kPathRole).toString();

        QMenu menu(list_);
        QAction *revealAct = menu.addAction(ImageListPanel::tr("在资源管理器中显示"));
        QAction *copyAct = menu.addAction(ImageListPanel::tr("复制完整路径"));
        menu.addSeparator();
        QAction *removeAct = menu.addAction(ImageListPanel::tr("从列表移除"));

        const QAction *chosen = menu.exec(list_->viewport()->mapToGlobal(pos));
        if (chosen == revealAct) {
            ui::revealInExplorer(path);
        } else if (chosen == copyAct) {
            QApplication::clipboard()->setText(nativeFile(path));
        } else if (chosen == removeAct) {
            removePaths({path});
        }
    });

    syncCount();
    syncEmptyHint();
    syncCurrent();

    // 布局偏好是全局的：构造时按 config/app.ini 恢复（否则新建的面板总是列表模式）。
    viewMode_ = readViewMode();
    applyViewMode();
}

void ImageListPanel::addPaths(const QStringList &paths)
{
    QString firstAdded;
    appendPaths(paths, &firstAdded);
    if (firstAdded.isEmpty())
        return;

    if (QListWidgetItem *item = itemFor(firstAdded))
        list_->setCurrentItem(item);
    syncCurrent();
}

void ImageListPanel::appendPaths(const QStringList &paths, QString *firstAdded)
{
    QStringList batch;
    for (const QString &raw : paths) {
        if (raw.isEmpty())
            continue;
        const QFileInfo info(raw);
        if (info.isDir()) {
            batch << algo::findImages(info.absoluteFilePath(), /*recursive=*/false);
        } else if (info.isFile() && algo::isImageFile(info.absoluteFilePath())) {
            batch << info.absoluteFilePath();
        }
    }
    if (batch.isEmpty())
        return;

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(batch.begin(), batch.end(), [&collator](const QString &a, const QString &b) {
        return collator.compare(a, b) < 0;
    });

    QSet<QString> have;
    for (int i = 0; i < list_->count(); ++i)
        have.insert(pathKey(list_->item(i)->data(kPathRole).toString()));

    syncing_ = true;
    bool added = false;
    for (const QString &path : batch) {
        const QString key = pathKey(path);
        if (have.contains(key))
            continue;
        have.insert(key);

        const QFileInfo info(path);
        auto *item = new QListWidgetItem(info.fileName(), list_);
        item->setData(kPathRole, path);
        item->setToolTip(ImageListPanel::tr("%1\n大小：%2")
                             .arg(nativeFile(path), util::humanSize(info.size())));
        if (statusColors_.contains(key)) {
            item->setForeground(statusColors_.value(key));
        } else {
            item->setForeground(QColor(Theme::kText));
        }
        if (thumbCache_.contains(key)) {
            item->setIcon(thumbCache_.value(key));
        } else {
            // 占位图：网格模式的格子大得多，同一个 26px 图标在里面显得很空。
            item->setIcon(Theme::icon(QStringLiteral("image"),
                                      viewMode_ == ViewMode::Grid ? 44 : 26));
            loadThumbnail(path);
        }

        if (!added) {
            added = true;
            if (firstAdded && firstAdded->isEmpty())
                *firstAdded = path;
        }
    }
    syncing_ = false;

    if (!added)
        return;
    syncImages();
    syncCount();
    syncEmptyHint();
}

void ImageListPanel::removeSelected()
{
    QStringList paths;
    for (QListWidgetItem *item : list_->selectedItems())
        paths << item->data(kPathRole).toString();
    removePaths(paths);
}

void ImageListPanel::removePaths(const QStringList &paths)
{
    if (paths.isEmpty())
        return;

    syncing_ = true;
    for (const QString &path : paths) {
        if (QListWidgetItem *item = itemFor(path))
            delete list_->takeItem(list_->row(item));
    }
    syncing_ = false;

    syncImages();
    syncCount();
    syncEmptyHint();
    syncCurrent();
}

void ImageListPanel::clearList()
{
    if (list_->count() == 0)
        return;

    syncing_ = true;
    list_->clear();
    syncing_ = false;

    syncImages();
    syncCount();
    syncEmptyHint();
    syncCurrent();
}

void ImageListPanel::refresh()
{
    syncing_ = true;
    for (int i = list_->count() - 1; i >= 0; --i) {
        const QString path = list_->item(i)->data(kPathRole).toString();
        if (!QFileInfo::exists(path))
            delete list_->takeItem(i);
    }
    syncing_ = false;

    syncImages();
    syncCount();
    syncEmptyHint();
    syncCurrent();
}

void ImageListPanel::addFilesDialog()
{
    const QString start = folder_.isEmpty() ? QDir::homePath() : folder_;
    // 后缀真源 = algo::imageSuffixes()（ImageIO），别再手抄一份漂移
    QStringList patterns;
    for (const QString &s : algo::imageSuffixes())
        patterns << QStringLiteral("*.") + s;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, ImageListPanel::tr("添加照片"), start,
        ImageListPanel::tr("图片文件 (%1);;所有文件 (*)").arg(patterns.join(QLatin1Char(' '))));
    if (!files.isEmpty())
        addPaths(files);
}

void ImageListPanel::addFolderDialog()
{
    // 逻辑口径：默认**直接打开**上次打开过的目录（不弹框，重复载入按路径去重）；
    // 没有记录（或目录已失效）才弹文件夹选择框（起点 = 当前列表目录 → 家目录）。
    const QString last = readLastOpenDir();
    if (!last.isEmpty()) {
        addPaths({last});
        return;
    }
    const QString dir = QFileDialog::getExistingDirectory(
        this, ImageListPanel::tr("添加文件夹里的照片"),
        folder_.isEmpty() ? QDir::homePath() : folder_);
    if (dir.isEmpty())
        return;
    writeLastOpenDir(dir);
    addPaths({dir});
}

void ImageListPanel::setStatusColor(const QString &path, const QColor &color)
{
    statusColors_.insert(pathKey(path), color);
    if (QListWidgetItem *item = itemFor(path))
        item->setForeground(color);
}

void ImageListPanel::setInteractionEnabled(bool on)
{
    setEnabled(on);
}

bool ImageListPanel::scopeAll() const
{
    // 第 0 项 = 当前图片（出厂默认）。取 data 而不是 index —— 换文案/调顺序不会读串。
    return scope_ && scope_->currentData().toInt() == 1;
}

void ImageListPanel::setScopeSelectorVisible(bool on)
{
    // 「范围」二字与下拉一起显隐 —— 只留标签或只留下拉都会让人看不懂。
    // ⚠️ 两处都要 setVisible：Qt 的 hide() 会自动让下拉从布局里让出宽度（不参与布局）。
    scopeLabel_->setVisible(on);
    scope_->setVisible(on);
}

void ImageListPanel::setViewMode(ViewMode mode)
{
    if (mode == viewMode_)
        return;
    viewMode_ = mode;
    writeViewMode(mode);   // 全局偏好：别的页面靠 showEvent 读回去对齐
    applyViewMode();
}

void ImageListPanel::toggleViewMode()
{
    setViewMode(viewMode_ == ViewMode::List ? ViewMode::Grid : ViewMode::List);
}

void ImageListPanel::applyViewMode()
{
    const bool grid = (viewMode_ == ViewMode::Grid);

    list_->setViewMode(grid ? QListView::IconMode : QListView::ListMode);
    // ⚠️ setViewMode(IconMode) 会把 Movement 改成 Free（图标可以拖着摆位）。
    //    本列表的条目顺序就是工作集顺序，不能被拖乱 —— 显式按回 Static。
    list_->setMovement(QListView::Static);
    // ⚠️ 网格能否成两列的关键：静态网格布局 itemsInRow = wrap ? max(1, 视口宽/gridWidth) : 1。
    list_->setWrapping(grid);
    // ⚠️ resizeMode 默认 Fixed = 只排一次版（构造时按默认 640×480 算），落到真实分栏宽度也不重排，故要显式设 Adjust。
    list_->setResizeMode(QListView::Adjust);
    // 图标只是**显示尺寸**：缓存里那份位图由 QIcon 自己缩，不用重建条目。
    list_->setIconSize(grid ? kGridIcon : kRowIcon);
    list_->setWordWrap(grid);
    // 省略模式必须跟着换：ElideMiddle 时 QCommonStyle 走省略分支、不看 WrapText 标志。
    list_->setTextElideMode(grid ? Qt::ElideNone : Qt::ElideMiddle);
    // 网格：文件名居中、贴着缩略图下沿；列表：左对齐垂直居中。
    list_->setItemAlignment(grid ? (Qt::AlignHCenter | Qt::AlignTop)
                                 : (Qt::AlignLeft | Qt::AlignVCenter));
    list_->setGridSize(grid ? kGridCell : QSize());
    list_->setUniformItemSizes(true);

    syncViewButton();
}

void ImageListPanel::syncViewButton()
{
    const bool grid = (viewMode_ == ViewMode::Grid);
    viewBtn_->setIcon(Theme::icon(grid ? QStringLiteral("list") : QStringLiteral("grid"), 16));
    viewBtn_->setToolTip(grid ? ImageListPanel::tr("切换为列表视图")
                              : ImageListPanel::tr("切换为网格视图"));
}

QListWidgetItem *ImageListPanel::itemFor(const QString &path) const
{
    for (int i = 0; i < list_->count(); ++i) {
        QListWidgetItem *item = list_->item(i);
        if (samePath(item->data(kPathRole).toString(), path))
            return item;
    }
    return nullptr;
}

QStringList ImageListPanel::listPaths() const
{
    QStringList out;
    out.reserve(list_->count());
    for (int i = 0; i < list_->count(); ++i)
        out << list_->item(i)->data(kPathRole).toString();
    return out;
}

void ImageListPanel::syncImages()
{
    const QStringList now = listPaths();
    if (now == images_)
        return;
    images_ = now;
    emit imagesChanged(images_);
}

void ImageListPanel::syncCurrent()
{
    QListWidgetItem *cur = list_->currentItem();
    const QString path = cur ? cur->data(kPathRole).toString() : QString();

    // 没选中但有内容时，目录取第一张所在目录（「输出到源图旁」这类回退要有着落）。
    const QString folder = path.isEmpty()
        ? (list_->count() > 0
               ? QFileInfo(list_->item(0)->data(kPathRole).toString()).absolutePath()
               : QString())
        : QFileInfo(path).absolutePath();

    if (folder != folder_) {
        folder_ = folder;
        emit folderChanged(folder_);
    }
    if (path != image_) {
        image_ = path;
        emit imageChanged(image_);
    }
}

void ImageListPanel::syncCount()
{
    count_->setText(ImageListPanel::tr("%1 照片").arg(list_->count()));
}

void ImageListPanel::syncEmptyHint()
{
    const bool empty = list_->count() == 0;
    emptyHint_->setVisible(empty);
    if (empty)
        emptyHint_->setGeometry(list_->viewport()->rect());
}

void ImageListPanel::loadThumbnail(const QString &path)
{
    ui::requestThumbnail(path, kThumbDecode, this, [this, path](const QImage &thumb) {
        if (thumb.isNull())
            return;
        const QIcon icon(QPixmap::fromImage(thumb));
        const QString key = pathKey(path);
        const bool fresh = !thumbCache_.contains(key);
        thumbCache_.insert(key, icon);
        if (fresh)
            thumbOrder_ << key;
        // 缓存超上限就从最早入缓存的丢起（只增不减的话翻几个大目录就是几百 MB）。
        while (thumbOrder_.size() > kMaxCachedThumbs)
            thumbCache_.remove(thumbOrder_.takeFirst());

        // 按路径找回条目（期间列表可能已经变了，不能持有条目指针）
        if (QListWidgetItem *item = itemFor(path))
            item->setIcon(icon);
    });
}

bool ImageListPanel::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == list_->viewport()) {
        switch (event->type()) {
        case QEvent::DragEnter:
        case QEvent::DragMove: {
            auto *de = static_cast<QDropEvent *>(event);
            if (de->mimeData()->hasUrls()) {
                de->acceptProposedAction();
                return true;
            }
            break;
        }
        case QEvent::Drop: {
            auto *de = static_cast<QDropEvent *>(event);
            if (de->mimeData()->hasUrls()) {
                addPaths(algo::dropLocalPaths(de->mimeData()->urls()));
                de->acceptProposedAction();
                return true;
            }
            break;
        }
        case QEvent::Resize:
            emptyHint_->setGeometry(list_->viewport()->rect());
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void ImageListPanel::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void ImageListPanel::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls())
        return;
    addPaths(algo::dropLocalPaths(event->mimeData()->urls()));
    event->acceptProposedAction();
}

void ImageListPanel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    emptyHint_->setGeometry(list_->viewport()->rect());
}

void ImageListPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 布局偏好是全局的（config/app.ini）：在别的页面切换过之后，本页一显示就要跟上。
    // 只读不写 —— 值本来就一样，写回去纯属白碰一次磁盘。
    const ViewMode stored = readViewMode();
    if (stored != viewMode_) {
        viewMode_ = stored;
        applyViewMode();
    }
}
