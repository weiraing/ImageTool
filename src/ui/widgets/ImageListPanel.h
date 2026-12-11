#pragma once

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QList>
#include <QPoint>
#include <QStringList>
#include <QWidget>

class QDragEnterEvent;
class QDropEvent;
class QEvent;
class QHideEvent;
class QAbstractItemDelegate;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QResizeEvent;
class QShortcut;
class QShowEvent;
class QTimer;
class ReorderGhost;
class ReorderIndicator;

class ImageListPanel : public QWidget
{
    Q_OBJECT

public:
    explicit ImageListPanel(QWidget *parent = nullptr);

    QString currentFolder() const { return folder_; }
    QStringList currentImages() const { return images_; }
    QString currentImage() const { return image_; }
    int cachedThumbCount() const { return thumbCache_.size(); }

    bool scopeAll() const;
    void setScopeSelectorVisible(bool on);

    void addPaths(const QStringList &paths);
    // 拖入的图片交给宿主页（默认 false = 本面板接住并拒绝）。开了之后光标是「可放下」，
    // 松手从 filesDropped 把路径发出去 —— 图像处理页「拖进列表就加图」用的就是这条。
    void setDropForwarding(bool on);
    bool dropForwarded() const { return dropForward_; }
    // 列表底色与画布一致（图像处理页用，超分等页的紧凑条仍保持白底）。
    void setCanvasBackground(bool on);
    // 图像处理页的大卡片：缩略图原色、标题 11px 两行、卡片放大、不弹悬浮提示。
    void setLargeCards(bool on);
    // 长按条目后拖动排列表序（图像处理页开启）；短按仍按选中/双击处理。
    void setReorderEnabled(bool on);
    bool reorderEnabled() const { return reorderEnabled_; }

    // 底部工具条整体并入标题行（超分页把列表当底部横条用的口径）：添加/文件夹/移除/
    // 清除/计数全部上移，按键收成 24 见方扁平图标钮；视图切换钮不参与。
    // ⚠️ 只支持构造后调一次 true，不可逆 —— 其余页左栏只有 270 宽，标题行装不下。
    void setCompactToolbar(bool on);
    // 紧凑面板固定为单行网格（左右滚）：这是恰好容下一行缩略图 + 横滚条的高度。
    bool compact() const { return compact_; }
    int compactStripHeight() const;
    bool compactCollapsed() const { return compactCollapsed_; }
    int compactCollapsedHeight() const;   // 只剩标题行

    // 预览阅览态置灰标题行里的列表管理钮（添加/文件夹/移除/清除/切换视图），
    // 左右切换键保持可用。
    void setHeaderActionsEnabled(bool on);
    // 让宿主页标题行的上一张/下一张对落在整行中线（分屏视图的中缝）。
    void balanceHeaderNav();

    // 宿主页接管标题行：把图片数据按钮（添加/文件夹/移除/清除/视图）搬进传入的标题行，
    // 收起本面板自带标题行与底部工具条，只留列表本体。不改视图模式、不折叠。只许调一次。
    void detachToolbarTo(QHBoxLayout *hostHead);

    void setStatusColor(const QString &path, const QColor &color);
    void refresh();
    // 跑批期间冻结整个面板
    void setInteractionEnabled(bool on);

    enum class ViewMode { List, Grid };
    // 切换布局，会写进 config/app.ini —— 全局偏好（五页共用一个左栏）。
    void setViewMode(ViewMode mode);

signals:
    // 紧凑面板折叠状态变化：宿主页据此重算分栏高度。
    void compactCollapseChanged(bool collapsed);
    void folderChanged(const QString &folder);
    void imagesChanged(const QStringList &images);
    void imageChanged(const QString &path);
    // 双击某张图（=「打开这张的预览」）；单击只改选中，不发这个。
    void imageActivated(const QString &path);
    void scopeChanged(bool all);
    // 开了 setDropForwarding 时，拖进列表的图片路径从这里交给宿主页（本面板不自己加）。
    void filesDropped(const QStringList &paths);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;   // 接住拖拽（见 cpp：拖入列表已取消）
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    // 每次显示都跟 config/app.ini 里的布局偏好对齐 —— 别的页面切换过就跟着变。
    void showEvent(QShowEvent *event) override;
    // 页面切走就把条目缩略图全收回占位图（缓存留着），回来再按视口补 —— 八个模块各一份列表，
    // 全量驻留会按页数翻倍。
    void hideEvent(QHideEvent *event) override;

private:
    void addFilesDialog();
    void addFolderDialog();
    void removeSelected();
    void removePaths(const QStringList &paths);
    void clearList();

    void appendPaths(const QStringList &paths, QString *firstAdded);
    // 缩略图懒加载：只有落在「视口 + 一屏预取余量」里的条目才解码并挂图标，
    // 滑出去就收回占位图 —— 条目数再多，常驻的缩略图也只跟可视条目数走。
    void scheduleThumbPass();
    void updateThumbWindow();
    void requestThumb(const QString &path, const QString &key);
    QIcon thumbPlaceholder() const;
    void releaseThumb(QListWidgetItem *item);
    void dropCachedThumb(const QString &key);
    void syncImages();
    void syncCount();
    void startReorder();
    // 拖影贴着光标走（夹在视口内）。起手只摆拖影，不先挪一次条目。
    void moveGhostTo(const QPoint &pos) const;
    void updateReorderTarget(const QPoint &pos);
    // 落点 = 「插到第几号位」。网格/列表两态共用的唯一落点算法，差异只在方位怎么读。
    int insertIndexAt(const QPoint &pos) const;
    // 非连续多选时，「落点在源行范围内」不代表原地：用最终顺序判断要不要画插入线。
    bool moveWouldChange(const QList<int> &rows, int insert) const;
    // 拖动期间只画插入线，不挪条目；松手才一次性搬组。
    void updateDropIndicator();
    // 被拖那组当前的行号（升序）；条目中途被外部改动时返回空 = 停止让位。
    QList<int> currentReorderRows() const;
    void finishReorder(const QPoint &pos);
    // 把整组行搬到 insert 处并统一同步；拖动落下与键盘 Ctrl+↑/↓ 共用同一条路。
    void moveRowsTo(const QList<int> &rows, int insert, QListWidgetItem *anchor);
    void cancelReorder();
    void clearLift();   // 收起整组的拿起态（不挪序）
    void syncEmptyHint();
    void syncCurrent();

    void stepImage(int delta);
    void toggleViewMode();
    void toggleCompactCollapse();
    void applyViewMode();
    void syncViewButton();
    void balanceCompactHead();
    void applyHeaderActions();

    QListWidgetItem *itemFor(const QString &path) const;
    QListWidgetItem *itemForKey(const QString &key) const;
    // 按落点取条目。列表模式整行都是可交互区，但 Qt 的命中框只有条目内容宽（≈sizeHint），
    // 行右半边 itemAt 一律取不到 —— 这里统一按 y 取行，别再直接调 itemAt。
    QListWidgetItem *itemAtPoint(const QPoint &pos) const;
    QStringList listPaths() const;

    QListWidget *list_ = nullptr;
    QLabel *emptyHint_ = nullptr;
    QLabel *count_ = nullptr;
    QLabel *scopeLabel_ = nullptr;
    QComboBox *scope_ = nullptr;
    QLabel *title_ = nullptr;
    QHBoxLayout *head_ = nullptr;
    QHBoxLayout *hostHead_ = nullptr;   // detachToolbarTo 的宿主页标题行
    QHBoxLayout *bar_ = nullptr;
    // 紧凑网格条目委托（GridThumbDelegate，铺满 + 大圆角）：setCompactToolbar(true) 才装上。
    QAbstractItemDelegate *gridDelegate_ = nullptr;
    QAbstractItemDelegate *infoDelegate_ = nullptr;   // 图像处理页的大卡片/两行标题委托
    bool largeCards_ = false;
    bool reorderEnabled_ = false;
    QTimer *reorderTimer_ = nullptr;
    QTimer *edgeScrollTimer_ = nullptr;
    int edgeScrollDir_ = 0;
    QPoint reorderPress_;
    QPoint lastDragPos_;
    // 按下落在条目上就吞掉后续 move：ExtendedSelection 会拿它做跨图拉框连选，
    // 把已经选好的整组拆成一张，还会画出跟着鼠标跑的矩形。
    bool pressOnItem_ = false;
    QListWidgetItem *reorderItem_ = nullptr;
    // 被拖的整组条目（多选一起搬，和 ExtendedSelection 对齐）：记指针不记行号 ——
    // 让位过程中行号一直在变，指针才跟得住这组（Esc 退回原位也靠它）。
    QList<QListWidgetItem *> reorderItems_;
    bool reorderActive_ = false;
    int dropIndex_ = -1;   // 起手到松手期间的落点，-1 = 无效（原地 / 界外）
    QShortcut *reorderCancel_ = nullptr;
    ReorderGhost *dragGhost_ = nullptr;       // 抬起后的半透明圆角快照（视口子控件）
    ReorderIndicator *dropIndicator_ = nullptr; // 条目之间的插入线（两态共用）
    bool headerActionsEnabled_ = true;
    int detachedLeftStretchIdx_ = -1;
    int detachedRightStretchIdx_ = -1;
    QString lastDblPath_;       // 自计双击：同一张图两次按下即打开，不依赖 itemDoubleClicked
    qint64 lastDblMs_ = 0;
    bool activationHandled_ = false;
    QPushButton *viewBtn_ = nullptr;
    QPushButton *foldBtn_ = nullptr;
    QPushButton *prevBtn_ = nullptr;
    QPushButton *nextBtn_ = nullptr;
    int leftStretchIdx_ = -1;
    int rightStretchIdx_ = -1;
    QPushButton *addBtn_ = nullptr;
    QPushButton *folderBtn_ = nullptr;
    QPushButton *removeBtn_ = nullptr;
    QPushButton *clearBtn_ = nullptr;
    bool compact_ = false;
    bool compactCollapsed_ = false;
    bool toolbarDetached_ = false;
    bool dropForward_ = false;   // true = 拖放不接，冒泡给宿主页（见 setDropForwarding）

    QString folder_;
    QString image_;
    QStringList images_;
    QHash<QString, QColor> statusColors_;
    QHash<QString, QIcon> thumbCache_;
    QStringList thumbOrder_;   // 缩略图入缓存的次序，用来按最早的一批淘汰
    // 懒加载的节拍器与「当前该有缩略图」的区域（视口 + 一屏预取余量）。
    // 滚动一次会连发几十个 valueChanged，合并成一遍扫；异步结果落地时也按这个区域判断要不要挂图标。
    QTimer *thumbTimer_ = nullptr;
    QTimer *balanceTimer_ = nullptr;   // 宿主标题行定稿后重算切换键对中线（延一轮事件循环）
    QRect thumbWant_;
    int placeholderPx_ = 0;    // 当前占位图标的像素边长，视图模式一变就要换（换大格时 26px 会被拉糊）
    bool syncing_ = false;     // 重建列表期间屏蔽选中回调，避免一串中间态信号
    ViewMode viewMode_ = ViewMode::List;
};
