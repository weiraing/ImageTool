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
#include <QCollator>
#include <QComboBox>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineF>
#include <QListView>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSettings>
#include <QShowEvent>
#include <QStyle>
#include <QVariant>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <limits>

namespace {

const int kPathRole = Qt::UserRole;
// 条目上预存的规范化键（pathKey），异步回调按它找条目 —— 不必每次重跑 QDir::cleanPath。
const int kKeyRole = Qt::UserRole + 3;
// 条目缩略图状态：0 = 占位图、1 = 已发请求未回、2 = 已挂真图、3 = 解码失败（别重试）。
const int kThumbRole = Qt::UserRole + 1;
// 拿起态：被拖的那张（们）原位淡出；落点由独立的插入线表达，条目本身不挪。
const int kLiftRole = Qt::UserRole + 5;
const int kSnapshotRole = Qt::UserRole + 6;  // 抓拖影那一瞬：画内容但不画选中底/悬停
enum ThumbState { ThumbNone = 0, ThumbLoading = 1, ThumbReady = 2, ThumbFailed = 3 };
const int kLongPressMs = 450;
const int kEdgeScrollPx = 24;

} // namespace

// 抬起的拖影：圆角快照 + 轻投影 + 半透明。用视口子控件而不是系统拖拽图像，
// 才能在本项目里同时守住长按触发与可离线模拟的门禁（见 cancelReorder/finishReorder）。
class ReorderGhost : public QWidget
{
public:
    explicit ReorderGhost(QWidget *parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("PhotoDragGhost"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_TranslucentBackground);
        auto *shadow = new QGraphicsDropShadowEffect(this);
        shadow->setBlurRadius(20);
        shadow->setOffset(0, 5);
        shadow->setColor(QColor(0, 0, 0, 72));
        setGraphicsEffect(shadow);
    }

    void setSnapshot(const QPixmap &pm, const QPoint &hotspot)
    {
        snapshot_ = pm;
        hotspot_ = hotspot;
        update();
    }
    void setCount(int count)
    {
        if (count_ == count)
            return;
        count_ = count;
        setProperty("dragCount", count);
        update();
    }
    QPoint hotspot() const { return hotspot_; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (snapshot_.isNull())
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QRect body(8, 8, width() - 16, height() - 16);
        // 多选：底层错开两张空卡做「一叠」，比单靠徽标更直观（React Spectrum stack 口径）。
        if (count_ > 1) {
            for (int layer = 2; layer >= 1; --layer) {
                const QRect back = body.translated(-3 * layer, -3 * layer);
                QPainterPath bp;
                bp.addRoundedRect(back, 10, 10);
                p.setOpacity(0.42 + (2 - layer) * 0.12);
                p.fillPath(bp, QColor(theme::kSurface));
                p.setPen(QPen(QColor(theme::kBorderStrong), 1.0));
                p.drawPath(bp);
            }
            p.setOpacity(1.0);
        }
        QPainterPath path;
        path.addRoundedRect(body, 10, 10);
        p.setOpacity(0.97);
        p.fillPath(path, QColor(theme::kSurface));
        p.setClipPath(path);
        p.drawPixmap(body, snapshot_);
        p.setClipping(false);
        p.setOpacity(1.0);
        // 中性描边：强调色留给插入线，拖影只负责「这张被拿起来了」。
        p.setPen(QPen(QColor(theme::kBorderStrong), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        // 多选一起拖时用数字徽标说清「拖的是几张」（React Spectrum 的 stack badge 口径）。
        if (count_ > 1) {
            const QRect badge(body.right() - 30, body.top() + 6, 22, 17);
            QPainterPath bp;
            bp.addRoundedRect(badge, 8.5, 8.5);
            p.fillPath(bp, QColor(theme::kAccent));
            QFont f = p.font();
            f.setPixelSize(10);
            f.setBold(true);
            p.setFont(f);
            p.setPen(Qt::white);
            p.drawText(badge, Qt::AlignCenter, QString::number(count_));
        }
    }

private:
    QPixmap snapshot_;
    QPoint hotspot_;
    int count_ = 1;
};

// 条目之间的插入线：列表画横线、网格画竖线/行缝横线，两态共用同一块覆盖层。
// 只做视觉提示，不接管鼠标；真正的排序等信息落到才发生。
class ReorderIndicator : public QWidget
{
public:
    explicit ReorderIndicator(QWidget *parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("PhotoDropIndicator"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_TranslucentBackground);
    }

    void setLine(const QLineF &line)
    {
        if (line_ == line)
            return;
        line_ = line;
        update();
    }

    void clear()
    {
        if (line_.isNull())
            return;
        line_ = QLineF();
        setProperty("dropIndex", -1);
        hide();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (line_.isNull())
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor halo(theme::kAccent);
        halo.setAlpha(46);
        p.setPen(QPen(halo, 6.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(line_);
        p.setPen(QPen(QColor(theme::kAccent), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(line_);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(theme::kAccent));
        p.drawEllipse(line_.p1(), 3.2, 3.2);
        p.drawEllipse(line_.p2(), 3.2, 3.2);
    }

private:
    QLineF line_;
};

namespace {

// 当前预览被删掉时选中原位置的下一张（没有就末张），让页面跟着换图而不是停在已删图。
void restoreCurrentAfterRemoval(QListWidget *list, const QString &preview, int oldRow)
{
    if (preview.isEmpty() || !list || list->count() == 0)
        return;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->data(kPathRole).toString() == preview)
            return;
    list->setCurrentItem(list->item(qBound(0, oldRow, list->count() - 1)));
}

// 布局偏好存在 config/app.ini —— **全局一份**，五个功能页的左栏共用（见 setViewMode 注释）。
const char kSettingsModule[] = "app";
const char kViewKey[] = "app/photoListView";
const char kViewGrid[] = "grid";
// 「打开文件夹」起点的跨进程记忆：上次用对话框成功打开的目录（同 app.ini，全局一份）。
const char kLastOpenDirKey[] = "app/photoOpenDir";

// 缩略图解码上限。横屏由宽限（1200×800 → 168×112），竖屏由高限（800×1200 → 160×240）：
// 紧凑格 105×70 用 KeepAspectRatioByExpanding 铺满裁边，竖屏是拿高度换宽度 —— 要够 105×1.5
// 的设备像素宽，2:3 的源至少得 240 高，否则委托里再平滑也是放大出来的糊图。
const QSize kThumbDecode(168, 240);
// 缓存上限按内存倒推：一张解码图 ≈ 75KB → 160 张 ≈ 12MB。
// 条目本身只在可视时挂图（见 updateThumbWindow），缓存只负责「滑回来不用重新解码」，
// 所以不需要按整个目录的条目数留 —— 留太多等于又把内存吃回去。
const int kMaxCachedThumbs = 160;
// 懒加载合并窗口：滚动时 valueChanged 连发几十个，一次滚动只扫一遍。
const int kThumbPassDelayMs = 16;

const QSize kRowIcon(40, 30);
const QSize kGridIcon(80, 60);

// 网格单元宽是按面板宽算出来的（270 − 边框/padding/滚动条 ≈ 254 可用：96×2 放得下、×3 放不下），
// ⚠️ 有/无滚动条都必须稳定两列；改面板宽要连着重算，余量不足会在 2↔3 列间跳或掉成一列（静默不报错）。
const QSize kGridCell(96, 100);
// 图像处理页左栏更宽：卡片放大到 176×160（图 150×108 + 两行标题），一行约 5 张。
const QSize kLargeGridIcon(150, 108);
const QSize kLargeGridCell(176, 160);
const QSize kLargeRowIcon(48, 36);
const int kLargeRowHeight = 56;
const int kTitlePixelSize = 11;
// 紧凑模式的网格单元：无标题文字，图片居中裁边铺满整格 ——「网格在图片里」：
// 缩放只放大不缩小（KeepAspectRatioByExpanding），超出网格的部分被圆角路径裁掉不显示。
// 3:2 横格（用户口径：长 105、宽 70）；kThumbDecode(168,240) 的竖屏高度覆盖高分屏铺满裁边。
const QSize kCompactGridCell(105, 70);
// 紧凑网格的圆角半径与单元间隔（用户口径：图片铺满单元 + 大圆角 + 单元间有间隔）。
// ⚠️ 间隔定 4：选中描边（2px，画在单元矩形内缘）会各吃掉相邻两格 1px，视觉剩下 2px。
constexpr int kCompactGridRadius = 10;
constexpr int kCompactGridSpacing = 4;

bool samePath(const QString &a, const QString &b)
{
    return QDir::cleanPath(a).compare(QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
}

// 紧凑标题行高度（仅 setCompactToolbar(true) 时）：行高加大、白色竖线撑满上下两边。
// 非紧凑页保持 kHeadButtonHeight —— 那里标题行要与画布窗格标题行齐平，不能动。
constexpr int kCompactHeadHeight = 40;

QString nativeFile(const QString &path)
{
    return QDir::toNativeSeparators(path);
}

QString pathKey(const QString &path)
{
    return QDir::cleanPath(path).toLower();
}

// 占位图标（没解码出真缩略图时显示的那个「图片」字形）的边长：紧凑网格单元大得多（150×100），
// 占位字形也按大格给，别拉糊。
int placeholderPx(bool compact, ImageListPanel::ViewMode mode)
{
    return compact ? 120 : (mode == ImageListPanel::ViewMode::Grid ? 44 : 26);
}

ImageListPanel::ViewMode readViewMode()
{
    const QSettings s = appconfig::settings(QString::fromLatin1(kSettingsModule));
    return s.value(QString::fromLatin1(kViewKey)).toString() == QLatin1String(kViewGrid)
               ? ImageListPanel::ViewMode::Grid
               : ImageListPanel::ViewMode::List;
}

void writeViewMode(ImageListPanel::ViewMode mode)
{
    QSettings s = appconfig::settings(QString::fromLatin1(kSettingsModule));
    s.setValue(QString::fromLatin1(kViewKey),
               mode == ImageListPanel::ViewMode::Grid ? QLatin1String(kViewGrid)
                                                      : QLatin1String("list"));
}

// 上次打开的目录（读时校验还在——用户可能删了目录/换了盘）。空 = 没记过或已失效。
QString readLastOpenDir()
{
    const QSettings s = appconfig::settings(QString::fromLatin1(kSettingsModule));
    const QString d = s.value(QString::fromLatin1(kLastOpenDirKey)).toString();
    return !d.isEmpty() && QFileInfo::exists(d) ? d : QString();
}

void writeLastOpenDir(const QString &dir)
{
    QSettings s = appconfig::settings(QString::fromLatin1(kSettingsModule));
    s.setValue(QString::fromLatin1(kLastOpenDirKey), QDir::cleanPath(dir));
}

// 两个添加对话框共用的起点：上次成功打开的目录 → 当前列表目录 → 家目录。
QString dialogStartDir(const QString &folder)
{
    const QString last = readLastOpenDir();
    return !last.isEmpty() ? last : (folder.isEmpty() ? QDir::homePath() : folder);
}

// 紧凑网格的条目绘制（用户口径）：图片铺满单元（KeepAspectRatioByExpanding 裁边）+
// 大圆角；无文字标题（标题在 tooltip）。常规列表模式不装这个委托，走原生样式。
class GridThumbDelegate : public QStyledItemDelegate
{
public:
    explicit GridThumbDelegate(int radius, QObject *parent = nullptr)
        : QStyledItemDelegate(parent), radius_(radius)
    {
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return kCompactGridCell;
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt,
               const QModelIndex &idx) const override
    {
        // 布局过渡期 opt.rect 可能退化成空 —— scaled(0) 会给空图，直接跳过。
        if (opt.rect.isEmpty())
            return;

        const bool lifted = idx.data(kLiftRole).toBool();
        p->save();
        if (lifted)
            p->setOpacity(0.30);

        // 占位态（还没解码出来 / 解码失败）：灰底圆角块 + 居中白色图片字形。
        // 不能走下面那条「铺满裁边」—— 字形会被拉成整格大的糊块。
        if (idx.data(kThumbRole).toInt() != ThumbReady) {
            paintPlaceholder(p, opt.rect);
            paintFrame(p, opt);
        } else {
            const QIcon icon = idx.data(Qt::DecorationRole).value<QIcon>();
            const QList<QSize> avail = icon.availableSizes();
            // ⚠️ 不能问 icon.pixmap(rect.size())：竖屏源会先按 KeepAspectRatio 塞进 105×70 变成
            //    46×70，再铺满裁边就放大 2 倍多（高分屏更狠）。取原始像素，最后一次性扩到格子。
            const QPixmap raw = icon.pixmap(avail.isEmpty() ? opt.rect.size() : avail.first(), 1.0);

            // 铺满：裁边填充后居中，圆角路径内裁剪（溢出的边被剪掉）。
            // ⚠️ 高 DPI 口径：QPixmap::scaled 的目标尺寸按**设备像素**解释 —— 直接喂 opt.rect.size()
            //    （逻辑像素）会把图缩成 rect/dpr 居中，四周漏出大片空白。目标也按设备像素算。
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            if (!raw.isNull()) {
                const qreal dpr = opt.widget ? opt.widget->devicePixelRatioF()
                                             : qApp->devicePixelRatio();
                const QSize targetDev(qCeil(opt.rect.width() * dpr),
                                      qCeil(opt.rect.height() * dpr));
                QPixmap filled = raw.scaled(targetDev, Qt::KeepAspectRatioByExpanding,
                                            Qt::SmoothTransformation);
                filled.setDevicePixelRatio(dpr);
                const QSizeF over(filled.width() / dpr, filled.height() / dpr);
                const QPointF topLeft(opt.rect.left() - (over.width() - opt.rect.width()) / 2.0,
                                      opt.rect.top() - (over.height() - opt.rect.height()) / 2.0);
                QPainterPath clip;
                clip.addRoundedRect(QRectF(opt.rect), radius_, radius_);
                p->setClipPath(clip);
                p->drawPixmap(topLeft, filled);
            }
            p->restore();
            paintFrame(p, opt);
        }
        p->restore();

        if (lifted) {
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            QPainterPath frame;
            frame.addRoundedRect(QRectF(opt.rect).adjusted(1.0, 1.0, -1.0, -1.0),
                                 radius_, radius_);
            QColor tint(theme::kAccent);
            tint.setAlpha(24);
            p->fillPath(frame, tint);
            tint.setAlpha(140);
            p->setPen(QPen(tint, 1.2));
            p->setBrush(Qt::NoBrush);
            p->drawPath(frame);
            p->restore();
        }
    }

private:
    // 占位块：灰底（用户给的口径 #595959）+ 居中白色「图片」字形，字形约格高的 26%。
    void paintPlaceholder(QPainter *p, const QRect &rect) const
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect), radius_, radius_);
        p->fillPath(clip, QColor(0x59, 0x59, 0x59));

        const int px = qBound(18, qRound(rect.height() * 0.26), 44);
        if (glyph_.isNull() || glyphPx_ != px) {
            glyph_ = theme::icon(QStringLiteral("image"), px, QColor(Qt::white))
                         .pixmap(QSize(px, px));
            glyphPx_ = px;
        }
        if (!glyph_.isNull()) {
            const qreal dpr = glyph_.devicePixelRatio() > 0 ? glyph_.devicePixelRatio() : 1.0;
            const QSizeF size(glyph_.width() / dpr, glyph_.height() / dpr);
            p->drawPixmap(QPointF(rect.center().x() - size.width() / 2.0,
                                  rect.center().y() - size.height() / 2.0),
                          glyph_);
        }
        p->restore();
    }

    // 选中画强调描边、悬停轻微提亮。
    // ⚠️ 描边必须整体落在 opt.rect 内缘：pen 以路径为中心，画在矩形边界上会把
    //    外半边溢进 spacing——切换选中后该区域不重绘，留下残影描边。
    void paintFrame(QPainter *p, const QStyleOptionViewItem &opt) const
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        QPainterPath frame;
        frame.addRoundedRect(QRectF(opt.rect).adjusted(1.0, 1.0, -1.0, -1.0),
                             radius_, radius_);
        if (opt.state & QStyle::State_Selected) {
            QPen pen(QColor(theme::kAccent));
            pen.setWidthF(2.0);
            p->setPen(pen);
            p->setBrush(Qt::NoBrush);
            p->drawPath(frame);
        } else if (opt.state & QStyle::State_MouseOver) {
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(255, 255, 255, 40));
            p->drawPath(frame);
        }
        p->restore();
    }

    int radius_;
    mutable QPixmap glyph_;    // 白色占位字形，按边长缓存（每帧重渲染没必要）
    mutable int glyphPx_ = 0;
};

// 图像处理页的条目绘制：缩略图原色（选中只换背景），标题 11px 两行。
// 网格卡片放大；列表模式仍是一行一条，但同样缩字号、两行标题、不变色。
class InfoThumbDelegate : public QStyledItemDelegate
{
public:
    explicit InfoThumbDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }

    void setGrid(bool grid) { grid_ = grid; }
    void setReorderHint(bool on) { reorderHint_ = on; }

    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &) const override
    {
        if (grid_)
            return kLargeGridCell;
        // ⚠️ 列表模式必须把宽度报成视口宽：报固定 240 时视觉行是整宽的、Qt 的命中框却只有
        //    240 —— 行右半边点不中（选中被清空）、拖不起、右键无菜单，全是这一条引起的。
        int w = 240;
        if (const auto *view = qobject_cast<const QAbstractItemView *>(opt.widget))
            w = qMax(240, view->viewport()->width());
        return QSize(w, kLargeRowHeight);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt,
               const QModelIndex &idx) const override
    {
        if (opt.rect.isEmpty())
            return;
        const bool lifted = idx.data(kLiftRole).toBool();
        const bool snapshot = idx.data(kSnapshotRole).toBool();
        p->save();
        // 拿起态：原件淡出，落点只由插入线表达 —— 不再把整行/整卡画成虚线空槽。
        if (lifted)
            p->setOpacity(0.30);
        if (snapshot) {
            // 快照要的是「这张图本身」，不是按下时那层选中蓝底。
            p->fillRect(opt.rect, QColor(theme::kSurface));
        } else if (!lifted) {
            // 列表视图隔行灰/白：偶数行透出画布灰底，奇数行铺白。选中底与悬停压在上面。
            if (!grid_ && (idx.row() & 1))
                p->fillRect(opt.rect, QColor(theme::kSurface));
            if (opt.state & QStyle::State_Selected)
                p->fillRect(opt.rect, QColor(theme::kAccentSoft));
            else if (opt.state & QStyle::State_MouseOver)
                p->fillRect(opt.rect, QColor(0, 0, 0, 14));
        }

        const QSize want = grid_ ? kLargeGridIcon : kLargeRowIcon;
        const QIcon icon = idx.data(Qt::DecorationRole).value<QIcon>();
        const QList<QSize> avail = icon.availableSizes();
        const QPixmap raw = icon.pixmap(avail.isEmpty() ? want : avail.first(), 1.0);
        QRect iconBox;
        if (grid_) {
            iconBox = QRect(opt.rect.left() + (opt.rect.width() - want.width()) / 2,
                            opt.rect.top() + 6, want.width(), want.height());
        } else {
            iconBox = QRect(opt.rect.left() + 8,
                            opt.rect.top() + (opt.rect.height() - want.height()) / 2,
                            want.width(), want.height());
        }
        if (!raw.isNull()) {
            const qreal dpr = opt.widget ? opt.widget->devicePixelRatioF()
                                         : qApp->devicePixelRatio();
            QPixmap scaled = raw.scaled(qCeil(want.width() * dpr),
                                        qCeil(want.height() * dpr),
                                        Qt::KeepAspectRatio, Qt::SmoothTransformation);
            scaled.setDevicePixelRatio(dpr);
            const QSizeF shown(scaled.width() / dpr, scaled.height() / dpr);
            p->drawPixmap(QPointF(iconBox.left() + (iconBox.width() - shown.width()) / 2.0,
                                  iconBox.top() + (iconBox.height() - shown.height()) / 2.0),
                          scaled);
        }

        QFont font = opt.font;
        font.setPixelSize(kTitlePixelSize);
        p->setFont(font);
        QColor color = idx.data(Qt::ForegroundRole).value<QColor>();
        p->setPen(color.isValid() ? color : QColor(theme::kText));

        QRect textRect;
        if (grid_) {
            textRect = QRect(opt.rect.left() + 10, iconBox.bottom() + 6,
                             opt.rect.width() - 20, opt.rect.bottom() - iconBox.bottom() - 6);
        } else {
            textRect = QRect(iconBox.right() + 10, opt.rect.top() + 6,
                             opt.rect.right() - iconBox.right() - 18,
                             opt.rect.height() - 12);
        }
        const QFontMetrics fm(font);
        p->drawText(textRect,
                    grid_ ? (Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap)
                          : (Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap),
                    twoLines(idx.data(Qt::DisplayRole).toString(), fm, textRect.width()));

        // 悬停时露一个 2×3 圆点抓手柄（Finder / React Spectrum 的 drag handle 口径）。
        if (reorderHint_ && !snapshot && !lifted && (opt.state & QStyle::State_MouseOver)) {
            QColor handle(theme::kTextSecondary);
            handle.setAlpha(190);
            p->setPen(Qt::NoPen);
            p->setBrush(handle);
            const int x = grid_ ? opt.rect.right() - 16 : opt.rect.right() - 14;
            const int y = grid_ ? opt.rect.top() + 11 : opt.rect.center().y() - 5;
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 2; ++col)
                    p->drawEllipse(QPointF(x + col * 5, y + row * 5), 1.2, 1.2);
        }
        p->restore();
        if (lifted) {
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            QPainterPath frame;
            const int radius = grid_ ? 8 : 4;
            frame.addRoundedRect(QRectF(opt.rect).adjusted(1.0, 1.0, -1.0, -1.0),
                                 radius, radius);
            QColor tint(theme::kAccent);
            tint.setAlpha(22);
            p->fillPath(frame, tint);
            tint.setAlpha(120);
            p->setPen(QPen(tint, 1.2));
            p->setBrush(Qt::NoBrush);
            p->drawPath(frame);
            p->restore();
        }
    }

private:
    static QString twoLines(const QString &text, const QFontMetrics &fm, int width)
    {
        if (width <= 0 || text.isEmpty())
            return QString();
        if (fm.horizontalAdvance(text) <= width)
            return text;
        int cut = text.size();
        while (cut > 0 && fm.horizontalAdvance(text.left(cut)) > width)
            --cut;
        const int space = text.lastIndexOf(QLatin1Char(' '), cut - 1);
        if (space > cut / 2)
            cut = space;
        if (cut <= 0)
            return fm.elidedText(text, Qt::ElideRight, width);
        return text.left(cut).trimmed() + QLatin1Char('\n')
               + fm.elidedText(text.mid(cut).trimmed(), Qt::ElideRight, width);
    }

    bool grid_ = true;
    bool reorderHint_ = false;
};

} // namespace

ImageListPanel::ImageListPanel(QWidget *parent)
    : QWidget(parent)
{
    setAcceptDrops(true);
    // 兜底下限（工具条那一行放得下的最小宽度，见下面 addSpacing 处的算法）。
    setMinimumWidth(190);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    // ⚠️ 间距必须与 CanvasPane 同值（theme::kPaneSpacing），两栏顶边才齐；
    //    「标题行→列表」「列表→底部工具条」两处都靠它。
    root->setSpacing(theme::kPaneSpacing);

    // 高度钉到 theme::kHeadButtonHeight，否则 QSS 的 min-height 会把整行撑高。
    title_ = new QLabel(ImageListPanel::tr("图片列表"));
    title_->setObjectName(QStringLiteral("PanelTitle"));
    // 与 CanvasPane 同一条口径：行高 = 行内最高项，标题自己也钉到 kHeadButtonHeight。
    title_->setFixedHeight(theme::kHeadButtonHeight);

    // ⚠️ 宽度账：标题+标签+下拉+视图按钮+间隙 ≈ 192，挤不下时 Qt 静默裁掉最右端的「切换视图」，加东西前先按式子算。
    // ⚠️ 高度钉在 theme::kHeadButtonHeight（QSS 给 QComboBox 的 min-height 是 22，靠 #PhotoListScope 压下去），否则两栏顶边错开。
    scopeLabel_ = new QLabel(ImageListPanel::tr("范围"));
    scope_ = new QComboBox;
    scope_->setObjectName(QStringLiteral("PhotoListScope"));
    scope_->addItem(ImageListPanel::tr("当前图片"), 0);
    scope_->addItem(ImageListPanel::tr("列表全部"), 1);
    scope_->setCurrentIndex(0);
    scope_->setAccessibleName(ImageListPanel::tr("处理范围"));
    ParamCard::hugContents(scope_);
    {
        // 条目文字过长时不许撑破标题行（超出就画省略号，绝不把右边的「切换视图」挤出去）
        const QFontMetrics fm(scope_->font());
        int w = 0;
        for (int i = 0; i < scope_->count(); ++i)
            w = qMax(w, fm.horizontalAdvance(scope_->itemText(i)));
        scope_->setMaximumWidth(w + 26);
    }
    scope_->setFixedHeight(theme::kHeadButtonHeight);
    connect(scope_, &QComboBox::currentIndexChanged, this, [this] { emit scopeChanged(scopeAll()); });

    viewBtn_ = theme::iconButton(QStringLiteral("grid"),
                                 ImageListPanel::tr("切换为网格视图"), 26);
    // 图标走和同排功能钮同一套单色交互字形（iOS 描边 24px、常态灰、悬停加深、按下强调），
    // 不再用实心 Phosphor 的 grid/list 16px 图 —— 两套粗细摆在一行里不齐。
    ui::paintMonoIconOnInteraction(viewBtn_, QStringLiteral("iosGrid"), 24);
    viewBtn_->setFixedHeight(theme::kHeadButtonHeight);
    // ⚠️ inHead 才是真正钉死高度的：光 setFixedHeight 会被基础规则 min-height 改回 20。
    viewBtn_->setProperty("inHead", true);
    // ⚠️ accessibleName 固定成「切换视图」，不能让它跟着 tip 走（iconButton 默认拿 tip 当名字）。
    viewBtn_->setAccessibleName(ImageListPanel::tr("切换视图"));

    // 折叠键：紧凑条才显示（普通页左栏没有折叠形态），图标沿用「图片」语义名。
    foldBtn_ = theme::iconButton(QStringLiteral("image"),
                                 ImageListPanel::tr("折叠图片列表"), 26);
    foldBtn_->setAccessibleName(ImageListPanel::tr("折叠图片列表"));
    foldBtn_->hide();

    // 标题行中间的上一张 / 下一张（紧凑条与 detachToolbarTo 的宿主页显示）。
    prevBtn_ = theme::iconButton(QStringLiteral("chevronLeft"),
                                 ImageListPanel::tr("上一张图片"), 26);
    prevBtn_->setAccessibleName(ImageListPanel::tr("上一张图片"));
    prevBtn_->hide();
    nextBtn_ = theme::iconButton(QStringLiteral("chevronRight"),
                                 ImageListPanel::tr("下一张图片"), 26);
    nextBtn_->setAccessibleName(ImageListPanel::tr("下一张图片"));
    nextBtn_->hide();
    connect(prevBtn_, &QPushButton::clicked, this, [this] { stepImage(-1); });
    connect(nextBtn_, &QPushButton::clicked, this, [this] { stepImage(1); });

    auto *head = new QHBoxLayout;
    head_ = head;
    head->setContentsMargins(12, 0, 12, 0);   // 左右各留 12px，标题/计数不贴边
    head->setSpacing(4);
    head->addWidget(title_);
    head->addStretch(1);
    head->addWidget(scopeLabel_);
    head->addWidget(scope_);
    head->addWidget(viewBtn_);
    root->addLayout(head);

    // 免得同一条属性在两个地方各写一份、改一处漏一处。
    list_ = new QListWidget;
    list_->setObjectName(QStringLiteral("PhotoList"));
    // 悬停提亮反馈要靠条目委托里的 State_MouseOver —— 没有鼠标追踪就没悬浮态。
    list_->setMouseTracking(true);
    // 紧凑网格委托（铺满 + 大圆角）：构造好挂起，setCompactToolbar(true) 时才装上。
    gridDelegate_ = new GridThumbDelegate(kCompactGridRadius, list_);
    infoDelegate_ = new InfoThumbDelegate(list_);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setFrameShape(QFrame::NoFrame);   // 边框交给 QSS（直角 + 1px）
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    root->addWidget(list_, 1);

    emptyHint_ = new QLabel(ImageListPanel::tr("点上方「＋」添加照片"), list_->viewport());
    emptyHint_->setObjectName(QStringLiteral("PhotoEmpty"));
    emptyHint_->setAlignment(Qt::AlignCenter);
    emptyHint_->setAttribute(Qt::WA_TransparentForMouseEvents);

    // 拖放目标必须是面板自己：QListWidget 默认也接拖放，会把 dragEnter 截在视口上，
    // 面板的 dragEnterEvent / dropEvent 就永远不触发（拖进列表没反应）。
    list_->setAcceptDrops(false);
    list_->viewport()->setAcceptDrops(false);

    list_->viewport()->installEventFilter(this);
    list_->installEventFilter(this);   // 拖动中的 Esc 取消要落在有焦点的 list 上
    // 窗口切走时 Qt 会松开鼠标抓取，释放事件永远回不到这里 —— 不兜底就把拖影和
    // 插入线一直留在屏幕上。焦点窗口一变就当取消（拖动期间焦点窗口本来不该变）。
    connect(qApp, &QApplication::focusWindowChanged, this, [this](QWindow *) {
        if (reorderActive_)
            cancelReorder();
    });

    // 缩略图懒加载的节拍器：滚动/换视图/加图都只 schedule 一次，真正扫一遍在这个定时器里。
    thumbTimer_ = new QTimer(this);
    thumbTimer_->setSingleShot(true);
    thumbTimer_->setInterval(kThumbPassDelayMs);
    connect(thumbTimer_, &QTimer::timeout, this, &ImageListPanel::updateThumbWindow);
    // 长按排序：按住超过 kLongPressMs 才起拖，短按仍是选中/双击。
    reorderTimer_ = new QTimer(this);
    reorderTimer_->setSingleShot(true);
    reorderTimer_->setInterval(kLongPressMs);
    connect(reorderTimer_, &QTimer::timeout, this, &ImageListPanel::startReorder);
    // 拖到视口上下边缘时连续滚动（成熟列表重排的标配，长列表才能拖到远处）。
    // Esc 取消不依赖列表一定有焦点：窗口级快捷键在拖影抢走焦点时也生效。
    reorderCancel_ = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    reorderCancel_->setContext(Qt::WindowShortcut);
    reorderCancel_->setEnabled(false);
    connect(reorderCancel_, &QShortcut::activated, this, &ImageListPanel::cancelReorder);
    edgeScrollTimer_ = new QTimer(this);
    edgeScrollTimer_->setInterval(40);
    connect(edgeScrollTimer_, &QTimer::timeout, this, [this] {
        if (!reorderActive_)
            return;
        // 越贴近边缘滚得越快（6→30px / 40ms）：贴边时不会慢得像卡住，长列表才拖得动。
        const int over = edgeScrollDir_ < 0
                             ? kEdgeScrollPx - lastDragPos_.y()
                             : lastDragPos_.y() - (list_->viewport()->height() - kEdgeScrollPx);
        const int step = qBound(6, 6 + over / 3, 30);
        QScrollBar *bar = list_->verticalScrollBar();
        bar->setValue(bar->value() + edgeScrollDir_ * step);
        updateReorderTarget(lastDragPos_);
    });
    // 滚轮、拖动滚动条、键盘翻页最后都落到滚动条的 valueChanged 上。
    // 拖动排序中滚动（滚轮/边缘自动滚）要重算落点，否则条目从拖影底下滚过去了、线还停在原处。
    for (QScrollBar *sb : {list_->verticalScrollBar(), list_->horizontalScrollBar()})
        connect(sb, &QScrollBar::valueChanged, this, [this] {
            scheduleThumbPass();
            if (reorderActive_)
                updateReorderTarget(lastDragPos_);
        });

    //    加东西前先按式子算 —— QHBoxLayout 挤不下不报错，只会把最右端（计数）静默裁掉。
    auto *bar = new QHBoxLayout;
    bar_ = bar;
    bar->setSpacing(4);

    addBtn_ = theme::iconButton(QStringLiteral("add"),
                                ImageListPanel::tr("添加照片"), 36, 24);
    folderBtn_ = theme::iconButton(QStringLiteral("folder"),
                                   ImageListPanel::tr("添加文件夹里的照片"), 36, 24);
    removeBtn_ = theme::iconButton(QStringLiteral("remove"),
                                   ImageListPanel::tr("从列表移除选中"), 36, 24);
    removeBtn_->setToolTip(ImageListPanel::tr("从列表移除选中（Del）"));
    addBtn_->setProperty("big", true);
    folderBtn_->setProperty("big", true);
    removeBtn_->setProperty("big", true);
    bar->addWidget(addBtn_);
    bar->addWidget(folderBtn_);
    bar->addWidget(removeBtn_);
    bar->addSpacing(8);

    clearBtn_ = new QPushButton(ImageListPanel::tr("清除列表"));
    clearBtn_->setProperty("bigText", true);
    clearBtn_->setAccessibleName(ImageListPanel::tr("清除列表"));
    bar->addWidget(clearBtn_);
    bar->addStretch(1);

    count_ = new QLabel;
    count_->setObjectName(QStringLiteral("PhotoCount"));
    count_->setAccessibleName(ImageListPanel::tr("图片数量"));
    bar->addWidget(count_);
    root->addLayout(bar);

    connect(addBtn_, &QPushButton::clicked, this, &ImageListPanel::addFilesDialog);
    connect(folderBtn_, &QPushButton::clicked, this, &ImageListPanel::addFolderDialog);
    connect(removeBtn_, &QPushButton::clicked, this, &ImageListPanel::removeSelected);
    connect(clearBtn_, &QPushButton::clicked, this, &ImageListPanel::clearList);
    connect(viewBtn_, &QPushButton::clicked, this, &ImageListPanel::toggleViewMode);

    connect(list_, &QListWidget::itemSelectionChanged, this, [this] {
        if (!syncing_)
            syncCurrent();
    });

    // 键盘/程序化激活走 activated；鼠标双击在 viewport 的事件过滤器里直接按落点取条目，
    // 不依赖 itemDoubleClicked —— 大卡片下点标题/边距时那一路会偶发丢事件。
    connect(list_, &QListWidget::activated, this, [this](const QModelIndex &idx) {
        if (activationHandled_)
            return;
        const QString path = idx.isValid() ? idx.data(kPathRole).toString() : QString();
        if (!path.isEmpty())
            emit imageActivated(path);
    });

    connect(list_, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *hit = itemAtPoint(pos);
        if (!hit)
            return;
        const QString path = hit->data(kPathRole).toString();

        QMenu menu(list_);
        // QSS 圆角要真的裁掉四角，得让弹层背景透明（否则四角仍是方形白底）。
        menu.setAttribute(Qt::WA_TranslucentBackground);
        QAction *revealAct = menu.addAction(ImageListPanel::tr("在文件夹中显示"));
        QAction *deleteAct = menu.addAction(ImageListPanel::tr("从磁盘中删除文件"));

        const QAction *chosen = menu.exec(list_->viewport()->mapToGlobal(pos));
        if (chosen == revealAct) {
            ui::revealInExplorer(path);
        } else if (chosen == deleteAct) {
            const QString name = QFileInfo(path).fileName();
            if (QMessageBox::question(
                    this, ImageListPanel::tr("从磁盘中删除文件"),
                    ImageListPanel::tr("确定把「%1」移到回收站？\n列表里的这一项也会一起移除。")
                        .arg(name),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                != QMessageBox::Yes)
                return;
            // 走回收站而不是 QFile::remove：误删还能还原；删不掉就别动列表。
            if (!QFile::moveToTrash(path)) {
                QMessageBox::warning(this, ImageListPanel::tr("从磁盘中删除文件"),
                                     ImageListPanel::tr("「%1」没能移到回收站，文件仍在磁盘上。")
                                         .arg(name));
                return;
            }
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

void ImageListPanel::setDropForwarding(bool on)
{
    dropForward_ = on;
}

void ImageListPanel::setCanvasBackground(bool on)
{
    list_->setProperty("canvasBg", on);
    list_->style()->unpolish(list_);
    list_->style()->polish(list_);
    list_->viewport()->style()->unpolish(list_->viewport());
    list_->viewport()->style()->polish(list_->viewport());
    list_->update();
}

void ImageListPanel::setLargeCards(bool on)
{
    largeCards_ = on;
    applyViewMode();
}

void ImageListPanel::setReorderEnabled(bool on)
{
    reorderEnabled_ = on;
    if (largeCards_ && infoDelegate_) {
        auto *delegate = static_cast<InfoThumbDelegate *>(infoDelegate_);
        delegate->setReorderHint(on);
        delegate->setProperty("reorderHint", on);   // 门禁可读的开关镜像
    }
    cancelReorder();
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
    // 列表结构要变：拖放中的行号/条目指针立刻作废，先收干净再动。
    cancelReorder();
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
        auto *item = new QListWidgetItem(list_);
        item->setData(kPathRole, path);
        item->setData(kKeyRole, key);
        // 紧凑网格：单元里只有图片，标题挪进 tooltip（悬浮才显示，用户口径）；
        // 常规模式：文件名直接写在单元里；图像处理页的大卡片不弹悬浮提示。
        item->setText(compact_ ? QString() : info.fileName());
        if (!largeCards_) {
            item->setToolTip(compact_
                                 ? ImageListPanel::tr("%1\n大小：%2")
                                       .arg(info.fileName(), util::humanSize(info.size()))
                                 : ImageListPanel::tr("%1\n大小：%2")
                                       .arg(nativeFile(path), util::humanSize(info.size())));
        }
        if (statusColors_.contains(key)) {
            item->setForeground(statusColors_.value(key));
        } else {
            item->setForeground(QColor(theme::kText));
        }
        // 先挂占位图，真缩略图由 updateThumbWindow 只给可视条目补 ——
        // 这里绝不能逐个解码：几千张的目录会一次排满线程池，并把解码图全挂在条目上常驻。
        item->setIcon(thumbPlaceholder());
        item->setData(kThumbRole, ThumbNone);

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
    scheduleThumbPass();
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

    cancelReorder();
    const QString preview = image_;
    const int oldRow = list_->currentRow();
    syncing_ = true;
    for (const QString &path : paths) {
        // 状态色跟着条目走：删掉再重新加回来不该保留上次的处理结果色。
        statusColors_.remove(pathKey(path));
        dropCachedThumb(pathKey(path));
        if (QListWidgetItem *item = itemFor(path))
            delete list_->takeItem(list_->row(item));
    }
    restoreCurrentAfterRemoval(list_, preview, oldRow);
    syncing_ = false;

    syncImages();
    syncCount();
    syncEmptyHint();
    syncCurrent();
    scheduleThumbPass();
}

void ImageListPanel::clearList()
{
    if (list_->count() == 0)
        return;

    cancelReorder();
    syncing_ = true;
    statusColors_.clear();
    thumbCache_.clear();
    thumbOrder_.clear();
    list_->clear();
    syncing_ = false;

    syncImages();
    syncCount();
    syncEmptyHint();
    syncCurrent();
}

void ImageListPanel::refresh()
{
    cancelReorder();   // 可能正在删条目，拖放里的行号先作废
    const QString preview = image_;
    const int oldRow = list_->currentRow();
    syncing_ = true;
    for (int i = list_->count() - 1; i >= 0; --i) {
        const QString path = list_->item(i)->data(kPathRole).toString();
        if (!QFileInfo::exists(path)) {
            statusColors_.remove(pathKey(path));
            dropCachedThumb(pathKey(path));
            delete list_->takeItem(i);
        }
    }
    restoreCurrentAfterRemoval(list_, preview, oldRow);
    syncing_ = false;

    syncImages();
    syncCount();
    syncEmptyHint();
    syncCurrent();
    scheduleThumbPass();
}

void ImageListPanel::addFilesDialog()
{
    // 起点 = 上次成功打开的目录（含从「添加照片」对话框选的）→ 当前列表目录 → 家目录。
    const QString start = dialogStartDir(folder_);
    // 后缀真源 = algo::imageSuffixes()（ImageIO），别再手抄一份漂移
    QStringList patterns;
    for (const QString &s : algo::imageSuffixes())
        patterns << QStringLiteral("*.") + s;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, ImageListPanel::tr("添加照片"), start,
        ImageListPanel::tr("图片文件 (%1);;所有文件 (*)").arg(patterns.join(QLatin1Char(' '))));
    if (files.isEmpty())
        return;
    // 记住这次实际选图所在目录，两个添加对话框下次都从这里起步。
    writeLastOpenDir(QFileInfo(files.first()).absolutePath());
    addPaths(files);
}

void ImageListPanel::addFolderDialog()
{
    // 每次都弹选择框：上次打开过的目录只当起点，不直接载入 —— 否则第二次点这颗钮
    // 永远加的是同一个旧目录（去重后毫无反应），用户没法再选别的文件夹。
    const QString dir = QFileDialog::getExistingDirectory(
        this, ImageListPanel::tr("添加文件夹里的照片"), dialogStartDir(folder_));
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
    if (!on)
        cancelReorder();   // 跑批冻结时按下中的拖放必须收干净
    setEnabled(on);
    applyHeaderActions();
}

void ImageListPanel::setHeaderActionsEnabled(bool on)
{
    headerActionsEnabled_ = on;
    applyHeaderActions();
}

void ImageListPanel::applyHeaderActions()
{
    for (QPushButton *b : {addBtn_, folderBtn_, removeBtn_, clearBtn_, viewBtn_})
        if (b)
            b->setEnabled(headerActionsEnabled_);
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

// 底部工具条整体并入标题行（超分页把列表当底部横条用的口径）。
// ⚠️ 只支持一次到位：底部条从根布局拆掉，按键收成 24 见方扁平图标钮（inHead 钉高，
//    与「切换视图」同套几何），计数挪到行尾。不可逆 —— 没有页面需要来回切。
void ImageListPanel::setCompactToolbar(bool on)
{
    if (!on || compact_)
        return;
    compact_ = true;

    auto *root = qobject_cast<QVBoxLayout *>(layout());
    // 紧凑条只留「标题行 → 列表」一处间隙：压到 0，别在缩略图上方空一条。
    root->setSpacing(0);
    // 列表内边距按紧凑口径收掉（style.qss 的 [compact="true"] 规则）。
    list_->setProperty("compact", true);
    list_->style()->unpolish(list_);
    list_->style()->polish(list_);

    // 1) 底部条按键逐个摘出（布局收到 ChildRemoved 自动移除），同步收成标题行口径：
    //    28 见方 + 图标 24 + inHead/bigHead 钉高 + flatHead 无外轮廓（QSS，纯图标、悬停浅底）。
    const auto shrink = [](QPushButton *b) {
        b->setParent(nullptr);
        b->setProperty("big", QVariant());
        b->setProperty("bigText", QVariant());
        b->setProperty("iconOnly", true);
        b->setProperty("inHead", true);
    b->setProperty("flatHead", true);
    b->setProperty("bigHead", true);
    b->setIconSize(QSize(24, 24));
    b->setFixedSize(28, 28);
        b->style()->unpolish(b);
        b->style()->polish(b);
    };
    shrink(addBtn_);
    shrink(folderBtn_);
    shrink(removeBtn_);
    shrink(clearBtn_);
    // 紧凑条不带视图切换：按钮留在对象树里但不在标题行出现，普通页仍然用它切列表/网格。
    viewBtn_->hide();
    // 折叠键与其余四颗同款扁平图标钮，但用的是「图片」图标。
    // ⚠️ shrink 会先 setParent(nullptr)：此刻还是顶层窗口，绝不能在这里 setVisible(true)，
    // 否则启动瞬间闪出一个原生小窗（挂进布局后再统一显示，见 head 重建尾部）。
    shrink(foldBtn_);
    foldBtn_->setCheckable(true);
    foldBtn_->setChecked(compactCollapsed_);
    ui::paintMonoIconOnInteraction(foldBtn_, QStringLiteral("iosImage"), 24, true);
    connect(foldBtn_, &QPushButton::clicked, this, &ImageListPanel::toggleCompactCollapse);
    // 中间那对切换键比其余标题键大一号：按钮 32×30、图标 28px（QSS 用独立 objectName 钉 30px 高）。
    shrink(prevBtn_);
    shrink(nextBtn_);
    for (QPushButton *b : {prevBtn_, nextBtn_}) {
        b->setObjectName(QStringLiteral("PhotoListSwitch"));
        b->setIconSize(QSize(28, 28));
        b->setFixedSize(32, 30);
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
    ui::paintMonoIconOnInteraction(prevBtn_, QStringLiteral("iosChevronLeft"), 28);
    ui::paintMonoIconOnInteraction(nextBtn_, QStringLiteral("iosChevronRight"), 28);
    // 原按 24px 生成的图标重取 24px（Theme 缓存按尺寸分键），别拿旧位图缩小。
    ui::paintMonoIconOnInteraction(addBtn_, QStringLiteral("iosAdd"), 24);
    ui::paintMonoIconOnInteraction(folderBtn_, QStringLiteral("iosFolder"), 24);
    // 两枚图标按用户口径对调：删除拿圈叉、清空拿垃圾桶；辅助名与提示不动。
    ui::paintMonoIconOnInteraction(removeBtn_, QStringLiteral("iosClear"), 24);
    // 清除钮原来是文字钮，图标化后文字没了，提示挪进 tooltip（无障碍名「清除列表」不变，门禁按它定位）。
    clearBtn_->setText(QString());
    ui::paintMonoIconOnInteraction(clearBtn_, QStringLiteral("iosRemove"), 24);
    clearBtn_->setToolTip(ImageListPanel::tr("不删文件"));

    // 按键之间的白色竖线（用户口径：线本身就是个独立元素，加粗 2px、撑满整行上下两边，
    // 行高由它顶到 kCompactHeadHeight；按键 24 居中）。⚠️ 裸 QWidget 必带父与 objectName。
    const auto makeSep = [this] {
        auto *sep = new QWidget(this);
        sep->setObjectName(QStringLiteral("HeadSep"));
        sep->setFixedSize(2, kCompactHeadHeight);
        return sep;
    };

    count_->setParent(nullptr);
    root->removeItem(bar_);
    delete bar_;
    bar_ = nullptr;

    // 条目绘制换紧凑委托（铺满 + 大圆角），单元间隔交给 spacing；排布固定单行网格。
    list_->setItemDelegate(gridDelegate_);
    applyViewMode();

    // 2) 标题行重排：[标题][+ | 📁 | 🗑 | 🧹][弹性][折叠 · 上一张/下一张][弹性][计数]。
    //    折叠键挪到切换键前面（中间隔 8，加布局两侧 spacing 共 24），这对居中组由
    //    balanceSpacer 抵消左右按钮组宽度差，真正落在整行中线。
    QLayoutItem *it = nullptr;
    while ((it = head_->takeAt(0)) != nullptr)
        delete it;
    // 按键间隔放大（标题行默认 4 太挤，图标 20 后给足呼吸感；竖线两侧各 8）。
    head_->setSpacing(8);
    head_->addWidget(title_);
    head_->addWidget(addBtn_);
    head_->addWidget(makeSep());
    head_->addWidget(folderBtn_);
    head_->addWidget(makeSep());
    head_->addWidget(removeBtn_);
    head_->addWidget(makeSep());
    head_->addWidget(clearBtn_);
    head_->addStretch(1);
    leftStretchIdx_ = head_->count() - 1;
    head_->addWidget(foldBtn_);
    head_->addSpacing(8);
    head_->addWidget(prevBtn_);
    head_->addWidget(nextBtn_);
    head_->addStretch(1);
    rightStretchIdx_ = head_->count() - 1;
    head_->addWidget(scopeLabel_);
    head_->addWidget(scope_);
    head_->addWidget(count_);
    // 都挂进布局（有父了）再显示 —— 顶层状态下 show 会闪原生窗口（启动闪框 bug）。
    foldBtn_->setVisible(true);   // 构造时 hide() 过，加进布局不会自动取消显式隐藏
    prevBtn_->setVisible(true);
    nextBtn_->setVisible(true);
    balanceCompactHead();
}

void ImageListPanel::detachToolbarTo(QHBoxLayout *hostHead)
{
    if (!hostHead || toolbarDetached_)
        return;
    toolbarDetached_ = true;

    auto *root = qobject_cast<QVBoxLayout *>(layout());
    auto dress = [](QPushButton *b) {
        if (!b)
            return;
        b->setProperty("big", QVariant());
        b->setProperty("bigText", QVariant());
        b->setProperty("iconOnly", true);
        b->setProperty("inHead", true);
        b->setProperty("flatHead", true);
        b->setProperty("bigHead", true);
        b->setIconSize(QSize(24, 24));
        b->setFixedSize(28, 28);
        b->style()->unpolish(b);
        b->style()->polish(b);
    };
    auto shrink = [&dress](QPushButton *b) {
        if (!b)
            return;
        b->setParent(nullptr);
        dress(b);
    };
    // 底部工具条四颗 + 视图切换都收成标题行的扁平图标钮。
    shrink(addBtn_);
    shrink(folderBtn_);
    shrink(removeBtn_);
    shrink(clearBtn_);
    shrink(viewBtn_);
    // 上一张/下一张本来就在面板里，不先脱父（否则构造期冒顶层窗口），直接加进宿主页布局。
    // 尺寸照超分紧凑条那对：32×30 外框、28px 图标（比同排数据钮大一号，视线落在行中线）。
    dress(prevBtn_);
    dress(nextBtn_);
    for (QPushButton *b : {prevBtn_, nextBtn_}) {
        b->setObjectName(QStringLiteral("PhotoListSwitch"));
        b->setIconSize(QSize(28, 28));
        b->setFixedSize(32, 30);
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
    clearBtn_->setText(QString());
    clearBtn_->setToolTip(ImageListPanel::tr("不删文件"));
    ui::paintMonoIconOnInteraction(addBtn_, QStringLiteral("iosAdd"), 24);
    ui::paintMonoIconOnInteraction(folderBtn_, QStringLiteral("iosFolder"), 24);
    // 与紧凑条一致：两枚图标按用户口径对调，辅助名与提示不动。
    ui::paintMonoIconOnInteraction(removeBtn_, QStringLiteral("iosClear"), 24);
    ui::paintMonoIconOnInteraction(clearBtn_, QStringLiteral("iosRemove"), 24);
    ui::paintMonoIconOnInteraction(prevBtn_, QStringLiteral("iosChevronLeft"), 28);
    ui::paintMonoIconOnInteraction(nextBtn_, QStringLiteral("iosChevronRight"), 28);

    // 计数跟着标题行走（宿主页把这一行放在列表下方，计数落在行尾）：count_ 只留内部同步与上下张门控。
    count_->setParent(this);
    root->removeItem(bar_);
    delete bar_;
    bar_ = nullptr;

    auto makeSep = [this] {
        auto *w = new QWidget(this);
        w->setObjectName(QStringLiteral("HeadSep"));
        w->setFixedSize(2, theme::kTallPaneHead);
        return w;
    };
    hostHead->addWidget(title_);
    hostHead->addWidget(addBtn_);
    hostHead->addWidget(makeSep());
    hostHead->addWidget(folderBtn_);
    hostHead->addWidget(makeSep());
    hostHead->addWidget(removeBtn_);
    hostHead->addWidget(makeSep());
    hostHead_ = hostHead;
    hostHead->addWidget(clearBtn_);
    hostHead->addStretch(1);
    detachedLeftStretchIdx_ = hostHead->count() - 1;
    // 「切换视图」占超分紧凑条里折叠键的位置：落在两条弹性之间、紧挨上一张（中间隔 8）。
    hostHead->addWidget(viewBtn_);
    hostHead->addSpacing(8);
    hostHead->addWidget(prevBtn_);
    hostHead->addWidget(nextBtn_);
    hostHead->addStretch(1);
    detachedRightStretchIdx_ = hostHead->count() - 1;
    hostHead->addWidget(count_);
    // 都挂进布局后再显示，免得构造期冒出顶层窗口。
    prevBtn_->setVisible(true);
    nextBtn_->setVisible(true);
    count_->setVisible(true);
    // 宿主页的「＋」在列表下方（图像处理页），空态提示跟着改口径。
    emptyHint_->setText(ImageListPanel::tr("点下方「＋」添加照片"));
    // 中间组现在左右不等宽（切换视图在上一张左边），等分弹性会把整组居中、把切换键对挤偏；
    // 靠宿主行每次变宽/定稿重算一次 —— 构造期布局还没定稿，那里算出来的是过时几何。
    if (QWidget *host = hostHead->parentWidget())
        host->installEventFilter(this);
    // 宿主自己的按钮（例如「关闭预览」）可继续 addWidget 到末尾 —— 这里不替它占位。
}

void ImageListPanel::setViewMode(ViewMode mode)
{
    if (mode == viewMode_)
        return;
    viewMode_ = mode;
    writeViewMode(mode);   // 全局偏好：别的页面靠 showEvent 读回去对齐
    applyViewMode();
}

void ImageListPanel::balanceHeaderNav()
{
    // 用 isHidden 而不是 isVisible：宿主行还没显示时也要能算（isVisible 为假就永远轮不到定稿后的那一次）。
    if (!hostHead_ || detachedLeftStretchIdx_ < 1
        || detachedRightStretchIdx_ + 1 >= hostHead_->count()
        || prevBtn_->isHidden())
        return;
    QWidget *host = hostHead_->parentWidget();
    if (!host || prevBtn_->parentWidget() != host)
        return;
    const QMargins cm = hostHead_->contentsMargins();
    const int rowWidth = host->contentsRect().width() - cm.left() - cm.right();
    // 行几何还没按当前宽度排过（构造期）就别算 —— 那时上一张/下一张还是旧位置，算出来的是错的方向。
    // 布局的 geometry 是控件内容区整宽（自己再扣 contentsMargins 排子项），所以拿它比控件内容区。
    if (rowWidth <= 0 || hostHead_->geometry().width() != host->contentsRect().width())
        return;
    const int prevX = prevBtn_->x();
    const int nextRight = nextBtn_->x() + nextBtn_->width();
    if (nextRight <= prevX)
        return;
    QLayoutItem *leftItem = hostHead_->itemAt(detachedLeftStretchIdx_);
    QLayoutItem *rightItem = hostHead_->itemAt(detachedRightStretchIdx_);
    if (!leftItem || !rightItem)
        return;
    // 弹性当前实际占的像素：stretch 只是权重，权重和一旦不等于剩余空间，比例分配就会缩放它们。
    const int leftPx = leftItem->geometry().width();
    const int rightPx = rightItem->geometry().width();
    const int freePx = leftPx + rightPx;
    if (freePx <= 0)
        return;
    // 上一张/下一张的 x 是宿主控件坐标（含行左边距），行中线要换算回同一坐标系。
    const int rowCenter = cm.left() + rowWidth / 2;
    const int err = rowCenter - (prevX + nextRight) / 2;
    if (qAbs(err) <= 1)
        return;
    // 把权重和钉成真实剩余空间 —— 此后 stretch 就是像素数，左弹性直接取「当前像素 + 误差」。
    const int wantLeft = qBound(0, leftPx + err, freePx);
    if (wantLeft == hostHead_->stretch(detachedLeftStretchIdx_)
        && freePx - wantLeft == hostHead_->stretch(detachedRightStretchIdx_))
        return;
    hostHead_->setStretch(detachedLeftStretchIdx_, wantLeft);
    hostHead_->setStretch(detachedRightStretchIdx_, freePx - wantLeft);
    hostHead_->activate();
}

void ImageListPanel::balanceCompactHead()
{
    // 用 isHidden：页面未显示时也要按定稿几何重算，否则构造期那次之后永不重算。
    if (!compact_ || leftStretchIdx_ < 0 || rightStretchIdx_ < 0 || prevBtn_->isHidden())
        return;
    const QRect prevRect = prevBtn_->geometry();
    const QRect nextRect = nextBtn_->geometry();
    if (!prevRect.isValid() || !nextRect.isValid() || count_->isHidden())
        return;
    // stretch 是权重，取弹性 item 真实像素；从按钮间距反算会混进 spacing。
    QLayoutItem *leftItem = head_->itemAt(leftStretchIdx_);
    QLayoutItem *rightItem = head_->itemAt(rightStretchIdx_);
    if (!leftItem || !rightItem)
        return;
    const int leftPx = leftItem->geometry().width();
    const int rightPx = rightItem->geometry().width();
    const int freePx = leftPx + rightPx;
    if (freePx <= 0)
        return;
    const int rowCenter = width() / 2;
    // 与 balanceHeaderNav 同口径用 x()+width()；QRect::right() 是 inclusive 少 1px，切页会抖。
    const int nextRight = nextRect.x() + nextRect.width();
    const int err = rowCenter - (prevRect.x() + nextRight) / 2;
    if (err == 0)
        return;
    const int wantLeft = qBound(0, leftPx + err, freePx);
    if (wantLeft == head_->stretch(leftStretchIdx_)
        && freePx - wantLeft == head_->stretch(rightStretchIdx_))
        return;
    head_->setStretch(leftStretchIdx_, wantLeft);
    head_->setStretch(rightStretchIdx_, freePx - wantLeft);
    head_->activate();
}

void ImageListPanel::stepImage(int delta)
{
    const int n = list_->count();
    if (n < 2)
        return;
    QListWidgetItem *cur = list_->currentItem();
    const int from = cur ? list_->row(cur) : (delta > 0 ? -1 : 0);
    const int row = (from + delta + n) % n;
    QListWidgetItem *target = list_->item(row);
    if (!target)
        return;
    list_->setCurrentItem(target);
    list_->scrollTo(list_->indexFromItem(target), QAbstractItemView::EnsureVisible);
}

void ImageListPanel::toggleViewMode()
{
    setViewMode(viewMode_ == ViewMode::List ? ViewMode::Grid : ViewMode::List);
}

int ImageListPanel::compactStripHeight() const
{
    // 恰好装下一行：标题行 + 缩略图单元 + 列表边框 + 横滚条，
    // 再扣掉 QListView 内容上下各 1px 的余量 —— 视口正好 70px，不压缩图片。
    constexpr int kListFrame = 2;
    constexpr int kHorizontalScroll = 10 + 2;
    constexpr int kViewSlack = 2;
    return kCompactHeadHeight + kCompactGridCell.height()
           + kListFrame + kHorizontalScroll - kViewSlack;
}

int ImageListPanel::compactCollapsedHeight() const
{
    return kCompactHeadHeight;
}

void ImageListPanel::toggleCompactCollapse()
{
    if (!compact_)
        return;
    compactCollapsed_ = !compactCollapsed_;
    list_->setVisible(!compactCollapsed_);
    foldBtn_->setChecked(compactCollapsed_);
    foldBtn_->setToolTip(compactCollapsed_ ? ImageListPanel::tr("展开图片列表")
                                           : ImageListPanel::tr("折叠图片列表"));
    emit compactCollapseChanged(compactCollapsed_);
    // 展开时列表刚从隐藏变可见，没有视口 resize 事件可依，得自己补一趟。
    scheduleThumbPass();
}

void ImageListPanel::applyViewMode()
{
    // ⚠️ setViewMode(IconMode) 会把 Movement 改成 Free（图标可以拖着摆位）。
    //    本列表的条目顺序就是工作集顺序，不能被拖乱 —— 显式按回 Static。
    list_->setMovement(QListView::Static);
    // ⚠️ resizeMode 默认 Fixed = 只排一次版（构造时按默认 640×480 算），落到真实分栏宽度也不重排。
    list_->setResizeMode(QListView::Adjust);
    list_->setUniformItemSizes(true);
    list_->setAlternatingRowColors(!compact_ && viewMode_ == ViewMode::List);

    if (compact_) {
        // 紧凑条固定单行网格：不换行、从左到右，宽度超出就横向滚；无视图切换入口。
        list_->setViewMode(QListView::IconMode);
        list_->setFlow(QListView::LeftToRight);
        list_->setWrapping(false);
        list_->setIconSize(kCompactGridCell);
        list_->setWordWrap(false);
        list_->setTextElideMode(Qt::ElideNone);
        list_->setItemAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
        list_->setGridSize(QSize());
        list_->setSpacing(kCompactGridSpacing);
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        list_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scheduleThumbPass();
        return;
    }

    const bool grid = (viewMode_ == ViewMode::Grid);
    list_->setViewMode(grid ? QListView::IconMode : QListView::ListMode);
    list_->setFlow(grid ? QListView::LeftToRight : QListView::TopToBottom);
    list_->setWrapping(grid);
    if (largeCards_) {
        auto *delegate = static_cast<InfoThumbDelegate *>(infoDelegate_);
        delegate->setGrid(grid);
        list_->setItemDelegate(delegate);
        list_->setIconSize(grid ? kLargeGridIcon : kLargeRowIcon);
        list_->setGridSize(grid ? kLargeGridCell : QSize());
        list_->setWordWrap(false);   // 标题两行由委托绘制，不让视图再折行
        list_->setTextElideMode(Qt::ElideNone);
    } else {
        list_->setIconSize(grid ? kGridIcon : kRowIcon);
        list_->setGridSize(grid ? kGridCell : QSize());
        list_->setWordWrap(grid);
        list_->setTextElideMode(grid ? Qt::ElideNone : Qt::ElideMiddle);
    }
    list_->setItemAlignment(grid ? (Qt::AlignHCenter | Qt::AlignTop)
                                 : (Qt::AlignLeft | Qt::AlignVCenter));
    list_->setSpacing(0);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    syncViewButton();
    scheduleThumbPass();
}
void ImageListPanel::syncViewButton()
{
    const bool grid = (viewMode_ == ViewMode::Grid);
    ui::setMonoIconGlyph(viewBtn_, grid ? QStringLiteral("iosList") : QStringLiteral("iosGrid"));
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

QListWidgetItem *ImageListPanel::itemAtPoint(const QPoint &pos) const
{
    // 网格卡片本身就和命中框一样大，直接问视图。
    if (list_->viewMode() == QListView::IconMode)
        return list_->itemAt(pos);
    // 列表：整行都是可点/可拖/可右键区，但 QListView 的命中框只覆盖条目内容宽
    // （sizeHint 的 240），行右半边 itemAt 永远返回 null。用行内最左侧那一点探 y，
    // 再按行号取条目 —— 这一条同时修好「右半边按不下去」「右半边没落点线」「右半边右键无菜单」。
    const QModelIndex idx = list_->indexAt(QPoint(qMin(4, qMax(0, list_->viewport()->width() - 1)),
                                                  pos.y()));
    return idx.isValid() ? list_->item(idx.row()) : nullptr;
}

QListWidgetItem *ImageListPanel::itemForKey(const QString &key) const
{
    for (int i = 0; i < list_->count(); ++i) {
        QListWidgetItem *item = list_->item(i);
        if (item->data(kKeyRole).toString() == key)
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
    const bool canStep = list_->count() > 1;
    if (prevBtn_)
        prevBtn_->setEnabled(canStep);
    if (nextBtn_)
        nextBtn_->setEnabled(canStep);
}

void ImageListPanel::syncEmptyHint()
{
    const bool empty = list_->count() == 0;
    emptyHint_->setVisible(empty);
    if (empty)
        emptyHint_->setGeometry(list_->viewport()->rect());
}

QIcon ImageListPanel::thumbPlaceholder() const
{
    return theme::icon(QStringLiteral("image"), placeholderPx(compact_, viewMode_));
}

void ImageListPanel::scheduleThumbPass()
{
    // 单次、可合并：一次滚动会连发几十个 valueChanged，一趟扫完就够。
    if (thumbTimer_)
        thumbTimer_->start();
}

void ImageListPanel::releaseThumb(QListWidgetItem *item)
{
    item->setIcon(thumbPlaceholder());
    item->setData(kThumbRole, ThumbNone);
}

void ImageListPanel::dropCachedThumb(const QString &key)
{
    thumbCache_.remove(key);
    thumbOrder_.removeAll(key);
}

// 懒加载的唯一入口：算「该有缩略图」的区域，只给这个区域里的条目解码；
// 已经滑出去的条目把图标收回占位图 —— 常驻内存只跟可视条目数走，不跟目录大小走。
void ImageListPanel::updateThumbWindow()
{
    const int n = list_->count();
    // 面板没显示（页切走了）就不解码：没有可视条目可言，showEvent 会再扫一遍。
    if (n == 0 || !list_->isVisible()) {
        thumbWant_ = QRect();
        return;
    }

    // 预取只沿滚动方向留一屏：紧凑条是横滚，列表/网格是竖滚（网格 wrapping=true 也是竖滚）。
    const QRect view = list_->viewport()->rect();
    thumbWant_ = view;
    if (compact_)
        thumbWant_.adjust(-view.width(), 0, view.width(), 0);
    else
        thumbWant_.adjust(0, -view.height(), 0, view.height());

    // 视图模式变了（列表 26 / 网格 44 / 紧凑 120），占位字形要换尺寸 —— 不换的话大格里是糊的。
    const int px = placeholderPx(compact_, viewMode_);
    const bool pxChanged = (px != placeholderPx_);
    placeholderPx_ = px;

    for (int i = 0; i < n; ++i) {
        QListWidgetItem *item = list_->item(i);
        const int state = item->data(kThumbRole).toInt();
        const QRect rect = list_->visualRect(list_->indexFromItem(item));
        const bool wanted = !rect.isEmpty() && thumbWant_.intersects(rect);

        if (!wanted) {
            // 只收「已挂真图」的：请求在途（1）的留着，等它自己落地或落地时判掉。
            if (state == ThumbReady)
                releaseThumb(item);
            continue;
        }
        if (state != ThumbNone) {
            if (pxChanged && state != ThumbReady)
                item->setIcon(thumbPlaceholder());
            continue;
        }

        const QString path = item->data(kPathRole).toString();
        const QString key = pathKey(path);
        if (thumbCache_.contains(key)) {
            item->setIcon(thumbCache_.value(key));
            item->setData(kThumbRole, ThumbReady);
            continue;
        }
        item->setData(kThumbRole, ThumbLoading);
        requestThumb(path, key);
    }
}

void ImageListPanel::requestThumb(const QString &path, const QString &key)
{
    ui::requestThumbnail(path, kThumbDecode, this, [this, key](const QImage &thumb) {
        QListWidgetItem *item = itemForKey(key);
        const bool loading = item && item->data(kThumbRole).toInt() == ThumbLoading;

        if (thumb.isNull()) {
            // 坏图/不支持的格式：记成失败，否则每一趟扫描都会重试一次，变成请求风暴。
            if (loading)
                item->setData(kThumbRole, ThumbFailed);
            return;
        }

        // 条目已不在列表里（删了/清空/换目录）：别再往缓存塞回来。
        if (!loading)
            return;

        const QIcon icon(QPixmap::fromImage(thumb));
        if (!thumbCache_.contains(key)) {
            thumbCache_.insert(key, icon);
            thumbOrder_ << key;
        }
        // 缓存超上限就从最早入缓存的丢起（只增不减的话翻几个大目录就是几百 MB）。
        while (thumbOrder_.size() > kMaxCachedThumbs)
            thumbCache_.remove(thumbOrder_.takeFirst());

        // 落地时可能已经滑出预取区：只进缓存不挂条目，否则又变成「全量驻留」。
        const QRect rect = list_->visualRect(list_->indexFromItem(item));
        if (rect.isEmpty() || !thumbWant_.intersects(rect)) {
            item->setData(kThumbRole, ThumbNone);
            return;
        }
        item->setIcon(icon);
        item->setData(kThumbRole, ThumbReady);
    });
}

bool ImageListPanel::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == list_->viewport()) {
        if (event->type() == QEvent::Resize) {
            emptyHint_->setGeometry(list_->viewport()->rect());
            if (dropIndicator_)
                dropIndicator_->setGeometry(list_->viewport()->rect());
            // 视口一变，可视条目集合就变了（窗口拉宽/收窄、网格列数变化）。
            scheduleThumbPass();
        } else if (event->type() == QEvent::MouseButtonPress) {
            // 自计双击：两次按下落在同一张图上就打开。Qt 的 itemDoubleClicked 在大卡片
            // 点标题/留白时会偶发丢事件，这里不依赖它。
            auto *me = static_cast<QMouseEvent *>(event);
            if (reorderActive_ && me->button() == Qt::RightButton) {
                cancelReorder();   // 右键 = 放弃本次拖动，顺序原样退回
                return true;
            }
            if (me->button() == Qt::LeftButton) {
                const QPoint pos = me->position().toPoint();
                QListWidgetItem *hit = itemAtPoint(pos);
                const QString path = hit ? hit->data(kPathRole).toString() : QString();
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                if (!path.isEmpty() && path == lastDblPath_
                    && now - lastDblMs_ <= QApplication::doubleClickInterval()) {
                    cancelReorder();
                    lastDblPath_.clear();
                    activationHandled_ = true;
                    emit imageActivated(path);
                    QTimer::singleShot(0, this, [this] { activationHandled_ = false; });
                    return true;
                }
                cancelReorder();
                pressOnItem_ = reorderEnabled_ && isEnabled() && hit != nullptr;
                if (reorderEnabled_ && isEnabled() && hit) {
                    reorderItem_ = hit;
                    reorderPress_ = pos;
                    reorderTimer_->start();
                }
                if (!path.isEmpty()) {
                    lastDblPath_ = path;
                    lastDblMs_ = now;
                }
            }
        } else if (event->type() == QEvent::MouseMove) {
            auto *me = static_cast<QMouseEvent *>(event);
            const QPoint pos = me->position().toPoint();
            if (reorderActive_) {
                updateReorderTarget(pos);
                return true;
            }
            const bool held = me->buttons().testFlag(Qt::LeftButton);
            if (!held)
                pressOnItem_ = false;
            if (!held || !pressOnItem_)
                return false;
            // 图片上按下之后的 move 一律不交给 QListWidget：它会在 ExtendedSelection 下
            // 做跨图拉框连选，逐帧拆掉已选组（多选整组拖就退化成一张），并画出粘鼠标的矩形。
            const QRect pressRect = reorderItem_ && list_->row(reorderItem_) >= 0
                                        ? list_->visualRect(list_->indexFromItem(reorderItem_))
                                              .adjusted(-2, -2, 2, 2)
                                        : QRect();
            if (reorderTimer_->isActive()
                && (pos - reorderPress_).manhattanLength() > QApplication::startDragDistance()
                && !pressRect.contains(pos)) {
                // 越过阈值且离开按下项才起拖：只在自身区域里小幅移动当成普通按压，
                // 不弹拖影/淡出（否则松手像「鼠标粘住了一张卡」）。长按仍可原地起拖。
                reorderTimer_->stop();
                startReorder();
                if (reorderActive_) {
                    updateReorderTarget(pos);
                    return true;
                }
            }
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                if (reorderActive_) {
                    const QPoint pos = me->position().toPoint();
                    // 落在列表外 = 放弃拖放（系统拖放也是「拖出目标区就不接受」）。
                    if (list_->viewport()->rect().contains(pos))
                        finishReorder(pos);
                    else
                        cancelReorder();
                    return true;
                }
                reorderTimer_->stop();
                pressOnItem_ = false;
            }
        } else if (event->type() == QEvent::Leave) {
            // 按住还没到长按时把光标挪出列表：松手会落在别的控件上，这里永远收不到 ——
            // 计时器一响就起拖，等于留下一个抓不到释放的拖影。出界即撤销待起拖状态。
            if (reorderTimer_->isActive() && !reorderActive_)
                cancelReorder();
        } else if (event->type() == QEvent::MouseButtonDblClick) {
            if (activationHandled_)
                return true;
            auto *me = static_cast<QMouseEvent *>(event);
            if (QListWidgetItem *item = itemAtPoint(me->position().toPoint())) {
                const QString path = item->data(kPathRole).toString();
                if (!path.isEmpty()) {
                    activationHandled_ = true;
                    emit imageActivated(path);
                    QTimer::singleShot(0, this, [this] { activationHandled_ = false; });
                    return true;
                }
            }
        }
    } else if (obj == list_ && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (reorderActive_ && ke->key() == Qt::Key_Escape) {
            cancelReorder();
            return true;
        }
        // Del/Backspace = 移除选中（不动磁盘）；拖动排序中不接，删掉后 reorderItem_ 悬空。
        if (!reorderActive_ && (ke->key() == Qt::Key_Delete || ke->key() == Qt::Key_Backspace)
            && isEnabled() && headerActionsEnabled_ && !list_->selectedItems().isEmpty()) {
            removeSelected();
            return true;
        }
        // 拖拽的键盘替代：列表 Ctrl+↑/↓ 挪一行；网格 Ctrl+↑/↓ 挪一个可视行（跨列数），
        // Ctrl+←/→ 挪一格。两态都是「按眼睛看到的位置走」，不是永远只挪数组里的 1。
        const bool gridNav = list_->viewMode() == QListView::IconMode;
        const bool ctrlNav = (ke->modifiers() & Qt::ControlModifier)
            && (ke->key() == Qt::Key_Up || ke->key() == Qt::Key_Down
                || (gridNav && (ke->key() == Qt::Key_Left || ke->key() == Qt::Key_Right)));
        if (reorderEnabled_ && !reorderActive_ && isEnabled() && headerActionsEnabled_
            && ctrlNav) {
            QList<int> rows;
            for (QListWidgetItem *item : list_->selectedItems()) {
                const int row = list_->row(item);
                if (row >= 0)
                    rows << row;
            }
            std::sort(rows.begin(), rows.end());
            int step = 1;
            if (gridNav && ke->key() != Qt::Key_Left && ke->key() != Qt::Key_Right) {
                const int top = list_->visualRect(list_->model()->index(0, 0)).top();
                int cols = 0;
                for (int i = 0; i < list_->count(); ++i)
                    if (qAbs(list_->visualRect(list_->model()->index(i, 0)).top() - top) <= 2)
                        ++cols;
                step = qMax(1, cols);
            }
            const bool backward = ke->key() == Qt::Key_Up || ke->key() == Qt::Key_Left;
            if (!rows.isEmpty()) {
                const int insert = backward ? rows.first() - step : rows.last() + 1 + step;
                if (insert >= 0 && insert <= list_->count()) {
                    QListWidgetItem *anchor = list_->currentItem();
                    moveRowsTo(rows, insert, anchor);
                    if (anchor)
                        list_->scrollTo(list_->indexFromItem(anchor));
                }
            }
            return true;
        }
    } else if (hostHead_ && obj == hostHead_->parentWidget()
               && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        // 宿主标题行变宽/定稿后重算切换键对的中线。必须延到下一轮事件循环：Resize 到达时
        // 行内子控件还是旧几何（本轮布局尚未激活），当场算出来的是过时宽度。
        if (!balanceTimer_) {
            balanceTimer_ = new QTimer(this);
            balanceTimer_->setSingleShot(true);
            connect(balanceTimer_, &QTimer::timeout, this, &ImageListPanel::balanceHeaderNav);
        }
        balanceTimer_->start(0);
    }
    return QWidget::eventFilter(obj, event);
}

void ImageListPanel::startReorder()
{
    if (!reorderEnabled_ || !reorderItem_ || list_->row(reorderItem_) < 0)
        return;
    QWidget *vp = list_->viewport();
    // 这一次按下是拖的开始，不是双击的第一下：别让松手后的下一次点击被认成双击开预览。
    lastDblPath_.clear();

    const QRect itemRect = list_->visualRect(list_->indexFromItem(reorderItem_));
    // 拖影 = 条目快照。网格按卡片微微放大 4% 表示「被拿起」；列表一条本来就横贯面板，
    // 再放大只会被视口裁掉右半边，所以列表恒 1.0，靠投影和描边说「拿起来了」。
    // devicePixelRatio 必须两头一致，否则高分屏拖影放大一倍。
    const qreal dpr = vp->devicePixelRatioF();
    const bool grid = list_->viewMode() == QListView::IconMode;
    const qreal scale = grid ? 1.04 : 1.0;
    // 列表模式一行有上千像素宽，整行快照会变成横贯面板的怪东西 —— 只截「缩略图 + 一段
    // 文件名」的条（420 够看清名字，又明显比整行短）；网格模式本来就是一张卡。
    const QSize cap = grid ? QSize(200, 180) : QSize(420, 96);
    QRect grabRect = itemRect.intersected(vp->rect());   // 半露在视口外的条目不能截出空白拖影
    if (grabRect.isEmpty()) {
        cancelReorder();
        return;
    }
    grabRect.setWidth(qMin(grabRect.width(), qMax(60, vp->width() - 16)));
    grabRect.setWidth(qMin(grabRect.width(), qRound(cap.width() / scale)));
    grabRect.setHeight(qMin(grabRect.height(), qRound(cap.height() / scale)));
    if (!grid && grabRect.width() > 260)
        grabRect.setWidth(260);
    // 快照阶段临时把被拖条目切成空槽：按下时已经画上的淡蓝选中底/强调描边，
    // 原样 grab 会被搬进拖影，看成缩略图上凭空多出一块蓝矩形。
    QList<int> rows;
    for (QListWidgetItem *item : list_->selectedItems()) {
        const int row = list_->row(item);
        if (row >= 0)
            rows << row;
    }
    const int fromRow = list_->row(reorderItem_);
    if (!rows.contains(fromRow))
        rows << fromRow;
    std::sort(rows.begin(), rows.end());
    for (int row : rows)
        if (QListWidgetItem *item = list_->item(row))
            item->setData(kSnapshotRole, true);
    const QRect origin = list_->visualRect(list_->indexFromItem(reorderItem_));
    vp->repaint(origin);
    QPixmap snap = vp->grab(grabRect);
    for (int row : rows)
        if (QListWidgetItem *item = list_->item(row))
            item->setData(kSnapshotRole, false);
    vp->repaint(origin);
    if (snap.isNull()) {
        cancelReorder();
        return;
    }
    const QSize logical(qRound(grabRect.width() * scale), qRound(grabRect.height() * scale));
    snap = snap.scaled(QSize(qCeil(logical.width() * dpr), qCeil(logical.height() * dpr)),
                       Qt::KeepAspectRatio, Qt::SmoothTransformation);
    snap.setDevicePixelRatio(dpr);
    QPoint offset = reorderPress_ - grabRect.topLeft();
    offset.setX(qBound(0, offset.x(), grabRect.width()));
    offset.setY(qBound(0, offset.y(), grabRect.height()));
    // 抓手柄压在按下的那一点：拖影始终贴着光标，按下点在行右半边也不会跟光标分家。
    const QPoint hotspot(qRound(offset.x() * scale), qRound(offset.y() * scale));

    // 列表开了 ExtendedSelection：按在已选中的一张上要连整组一起搬，否则会出现
    // 「选了三张、只挪走一张」的哑巴行为。拖动期间条目不动，记指针即可。
    reorderItems_.clear();
    for (int row : rows)
        if (QListWidgetItem *item = list_->item(row))
            reorderItems_ << item;
    dropIndex_ = -1;

    if (!dragGhost_)
        dragGhost_ = new ReorderGhost(vp);
    dragGhost_->setSnapshot(snap, hotspot);
    dragGhost_->setCount(reorderItems_.size());
    dragGhost_->resize(logical + QSize(16, 16));
    dragGhost_->show();
    dragGhost_->raise();
    if (!dropIndicator_)
        dropIndicator_ = new ReorderIndicator(vp);
    dropIndicator_->setGeometry(vp->rect());
    dropIndicator_->clear();
    dropIndicator_->hide();
    for (QListWidgetItem *item : reorderItems_) {
        item->setData(kLiftRole, true);
        vp->update(list_->visualRect(list_->indexFromItem(item)));
    }
    vp->setCursor(Qt::ClosedHandCursor);
    vp->grabMouse();   // 拖出视口也能收到释放，不会把拖影卡在屏幕上
    if (reorderCancel_)
        reorderCancel_->setEnabled(true);
    reorderActive_ = true;
    // 起手只摆拖影，不画插入线：按下点还落在被拖项上，往哪插都等于原地。
    moveGhostTo(reorderPress_);
}

void ImageListPanel::moveGhostTo(const QPoint &pos) const
{
    QWidget *vp = list_->viewport();
    const QPoint hot = dragGhost_->hotspot();
    dragGhost_->move(QPoint(qBound(0, pos.x() - hot.x(),
                                   qMax(0, vp->width() - dragGhost_->width())),
                            qBound(0, pos.y() - hot.y(),
                                   qMax(0, vp->height() - dragGhost_->height()))));
}

QList<int> ImageListPanel::currentReorderRows() const
{
    QList<int> rows;
    rows.reserve(reorderItems_.size());
    for (QListWidgetItem *item : reorderItems_) {
        const int row = list_->row(item);
        if (row < 0)
            return {};   // 条目中途被外部改动：整组作废，宁可停手也别按错位的行号搬
        rows << row;
    }
    std::sort(rows.begin(), rows.end());
    return rows;
}

int ImageListPanel::insertIndexAt(const QPoint &pos) const
{
    // 两态同一条规矩：先取光标下的条目（空白区退回「离得最近的一条」，否则拖到列表
    // 末尾的空白处会莫名其妙什么都不发生），再按光标在条目上的方位定前/后。
    // 差异只在「方位」怎么读：列表按上下、网格按左右，网格行缝整行当落点。
    if (list_->count() == 0)
        return 0;
    const QRect first = list_->visualRect(list_->model()->index(0, 0));
    const QRect last = list_->visualRect(list_->model()->index(list_->count() - 1, 0));
    // 视口上/下方的大片空白是明确的「最前 / 最后」，别再就近挑一张卡把落点算到中间。
    if (pos.y() < first.top())
        return 0;
    if (pos.y() > last.bottom())
        return list_->count();

    QListWidgetItem *target = itemAtPoint(pos);
    if (!target && list_->count() > 0) {
        int bestRow = -1;
        qint64 bestDist = std::numeric_limits<qint64>::max();
        for (int i = 0; i < list_->count(); ++i) {
            const QRect r = list_->visualRect(list_->model()->index(i, 0));
            if (r.isEmpty())
                continue;
            const qint64 dx = qMax(0, qMax(r.left() - pos.x(), pos.x() - r.right()));
            const qint64 dy = qMax(0, qMax(r.top() - pos.y(), pos.y() - r.bottom()));
            const qint64 d = dx * dx + dy * dy;
            if (d < bestDist) {
                bestDist = d;
                bestRow = i;
            }
        }
        if (bestRow >= 0)
            target = list_->item(bestRow);
    }
    if (!target)
        return list_->count();

    int row = list_->row(target);
    const QRect rect = list_->visualRect(list_->model()->index(row, 0));
    bool after;
    if (list_->viewMode() != QListView::IconMode) {
        after = pos.y() > rect.center().y();
    } else if (pos.y() < rect.top() + 6) {
        after = false;
    } else if (pos.y() > rect.bottom() - 6) {
        // 光标落在卡片行的上/下缝时整行当落点：插到该行末张卡之后，不再按横坐标
        // 随机挑一张卡。列表态本来就是整行，两态都按「行」思考。
        while (row + 1 < list_->count()
               && qAbs(list_->visualRect(list_->model()->index(row + 1, 0)).top() - rect.top())
                      <= 2)
            ++row;
        after = true;
    } else {
        after = pos.x() > rect.center().x();
    }
    return row + (after ? 1 : 0);
}

bool ImageListPanel::moveWouldChange(const QList<int> &rows, int insert) const
{
    if (rows.isEmpty() || insert < 0 || insert > list_->count())
        return false;
    QSet<int> src;
    for (int row : rows)
        src.insert(row);
    QList<QListWidgetItem *> wanted;
    wanted.reserve(list_->count());
    for (int i = 0; i < list_->count(); ++i)
        if (!src.contains(i))
            wanted << list_->item(i);
    int removedBefore = 0;
    for (int row : rows)
        if (row < insert)
            ++removedBefore;
    const int dest = qBound(0, insert - removedBefore, wanted.size());
    for (int i = 0; i < rows.size(); ++i)
        wanted.insert(dest + i, list_->item(rows[i]));
    if (wanted.size() != list_->count())
        return false;
    for (int i = 0; i < wanted.size(); ++i)
        if (wanted[i] != list_->item(i))
            return true;
    return false;
}

void ImageListPanel::updateReorderTarget(const QPoint &pos)
{
    if (!reorderActive_)
        return;
    lastDragPos_ = pos;
    QWidget *vp = list_->viewport();
    moveGhostTo(pos);

    int dir = 0;
    if (pos.y() < kEdgeScrollPx)
        dir = -1;
    else if (pos.y() > vp->height() - kEdgeScrollPx)
        dir = 1;
    if (dir != edgeScrollDir_) {
        edgeScrollDir_ = dir;
        if (dir)
            edgeScrollTimer_->start();
        else
            edgeScrollTimer_->stop();
    }

    // 出界不画落点：界外松手 = 取消。边缘滚动仍照常（上面的 dir 已算好），拖到远处能继续滚。
    if (!vp->rect().contains(pos)) {
        dropIndex_ = -1;
        updateDropIndicator();
        return;
    }

    const QList<int> rows = currentReorderRows();
    if (rows.isEmpty()) {
        dropIndex_ = -1;
        updateDropIndicator();
        return;
    }
    const int insert = insertIndexAt(pos);
    // 连续多选时源行范围内是原地；非连续多选时那些位置反而是「把整组并到一起」的有效落点。
    dropIndex_ = moveWouldChange(rows, insert) ? insert : -1;
    updateDropIndicator();
}

void ImageListPanel::updateDropIndicator()
{
    if (!reorderActive_ || !dropIndicator_)
        return;
    const QRect vpRect = list_->viewport()->rect();
    if (dropIndex_ < 0 || dropIndex_ > list_->count()) {
        dropIndicator_->clear();
        dropIndicator_->hide();
        return;
    }

    QLineF line;
    if (list_->viewMode() != QListView::IconMode) {
        const int y = dropIndex_ == 0
                          ? list_->visualRect(list_->model()->index(0, 0)).top() - 1
                          : list_->visualRect(list_->model()->index(dropIndex_ - 1, 0)).bottom() + 1;
        line = QLineF(10, y, vpRect.width() - 10, y);
    } else {
        QRect prev;
        QRect next;
        if (dropIndex_ > 0)
            prev = list_->visualRect(list_->model()->index(dropIndex_ - 1, 0));
        if (dropIndex_ < list_->count())
            next = list_->visualRect(list_->model()->index(dropIndex_, 0));
        if (prev.isValid() && next.isValid() && qAbs(prev.top() - next.top()) <= 2) {
            const qreal x = (prev.right() + next.left()) / 2.0;
            line = QLineF(x, qMax(prev.top(), next.top()) + 6,
                          x, qMin(prev.bottom(), next.bottom()) - 6);
        } else {
            const int count = list_->count();
            const int anchor = dropIndex_ > 0 ? dropIndex_ - 1 : 0;
            const QRect base = list_->visualRect(list_->model()->index(anchor, 0));
            const auto sameRow = [this, &base](int row) {
                return qAbs(list_->visualRect(list_->model()->index(row, 0)).top() - base.top()) <= 2;
            };
            int first = anchor;
            while (first > 0 && sameRow(first - 1))
                --first;
            int last = anchor;
            while (last + 1 < count && sameRow(last + 1))
                ++last;
            const qreal y = dropIndex_ == count ? base.bottom() + 2
                            : dropIndex_ == 0   ? base.top() - 2
                                                : (base.bottom()
                                                   + list_->visualRect(list_->model()->index(dropIndex_, 0)).top())
                                                      / 2.0;
            const QRect left = list_->visualRect(list_->model()->index(first, 0));
            const QRect right = list_->visualRect(list_->model()->index(last, 0));
            line = QLineF(left.left() + 3, y, right.right() - 3, y);
        }
    }
    if (line.isNull()) {
        dropIndicator_->clear();
        dropIndicator_->hide();
        return;
    }
    line = QLineF(qBound(4.0, line.p1().x(), qMax(4.0, vpRect.width() - 4.0)),
                  qBound(4.0, line.p1().y(), qMax(4.0, vpRect.height() - 4.0)),
                  qBound(4.0, line.p2().x(), qMax(4.0, vpRect.width() - 4.0)),
                  qBound(4.0, line.p2().y(), qMax(4.0, vpRect.height() - 4.0)));
    dropIndicator_->setGeometry(vpRect);
    dropIndicator_->setLine(line);
    dropIndicator_->setProperty("dropIndex", dropIndex_);
    dropIndicator_->show();
    dropIndicator_->raise();
}

void ImageListPanel::finishReorder(const QPoint &pos)
{
    updateReorderTarget(pos);   // 最后一次落点：松手点可能与最后一次移动差几个像素
    const QList<int> rows = currentReorderRows();
    const int insert = dropIndex_;
    if (!rows.isEmpty() && insert >= 0)
        moveRowsTo(rows, insert, reorderItem_);   // 整次拖动只搬一次，信号只发一遍

    QWidget *vp = list_->viewport();
    if (dragGhost_)
        dragGhost_->hide();
    if (dropIndicator_) {
        dropIndicator_->clear();
        dropIndicator_->hide();
    }
    edgeScrollTimer_->stop();
    edgeScrollDir_ = 0;
    vp->unsetCursor();
    if (QWidget::mouseGrabber() == vp)
        vp->releaseMouse();
    if (reorderCancel_)
        reorderCancel_->setEnabled(false);
    clearLift();
    reorderActive_ = false;
    dropIndex_ = -1;
    reorderItems_.clear();
    reorderItem_ = nullptr;
    reorderPress_ = QPoint();
}

void ImageListPanel::moveRowsTo(const QList<int> &rows, int insert, QListWidgetItem *anchor)
{
    if (rows.isEmpty())
        return;

    // 连续多选的源行范围内是原地；非连续多选的那些位置反而是「整组并到一起」的有效落点。
    if (!moveWouldChange(rows, insert))
        return;

    QList<QListWidgetItem *> moving;
    for (int row : rows)
        if (QListWidgetItem *item = list_->item(row))
            moving << item;
    if (moving.size() != rows.size())
        return;   // 列表在中途被外部改过，宁可不挪也别把条目错位

    // insert 是「原列表里的插入点」；源行被抽走后要扣掉排在它前面的那些行。
    int removedBefore = 0;
    for (int row : rows)
        if (row < insert)
            ++removedBefore;
    const int dest = qBound(0, insert - removedBefore, list_->count() - rows.size());

    // takeItem 会把当前条目连同选中态一起抽走，itemSelectionChanged 会连发一串中间态
    // （宿主页据此重刷预览 = 一次肉眼可见的闪）。整段搬完再统一 sync 一次。
    const bool prevSyncing = syncing_;
    syncing_ = true;
    for (int i = rows.size() - 1; i >= 0; --i)
        list_->takeItem(rows[i]);
    for (int i = 0; i < moving.size(); ++i)
        list_->insertItem(dest + i, moving[i]);
    // 搬完这几张仍保持选中：接着搬/按 Del 才接得上，不用重新点一遍。
    // ⚠️ setCurrentItem 自带 ClearAndSelect，必须先钉当前项再把整组勾回来，否则只剩一张选中。
    list_->clearSelection();
    if (anchor && list_->row(anchor) >= 0)
        list_->setCurrentItem(anchor);
    for (QListWidgetItem *item : moving)
        item->setSelected(true);
    syncing_ = prevSyncing;

    syncImages();
    syncCurrent();
    // 拖动让位时条目只是换位，图标跟着条目走，不必重新扫缩略图（拖动中的滚动另有
    // valueChanged → scheduleThumbPass），少一次扫描就少一次缩略图回收/补挂的闪。
    if (!reorderActive_)
        scheduleThumbPass();
}

void ImageListPanel::clearLift()
{
    for (QListWidgetItem *item : reorderItems_)
        item->setData(kLiftRole, false);
    list_->viewport()->update();
}

void ImageListPanel::cancelReorder()
{
    if (reorderTimer_)
        reorderTimer_->stop();
    edgeScrollTimer_->stop();
    edgeScrollDir_ = 0;
    if (reorderCancel_)
        reorderCancel_->setEnabled(false);
    QWidget *vp = list_->viewport();
    if (QWidget::mouseGrabber() == vp)
        vp->releaseMouse();
    if (reorderActive_) {
        clearLift();   // 拖动期间条目没动过：取消只需收起拿起态
        if (dragGhost_)
            dragGhost_->hide();
        if (dropIndicator_) {
            dropIndicator_->clear();
            dropIndicator_->hide();
        }
    }
    // 按下时挂的「抓手」光标在这里统一收回 —— 不收的话，普通单击一次之后整个列表
    // 就一直挂着 OpenHand，看着像卡在拖放态。
    vp->unsetCursor();
    reorderActive_ = false;
    dropIndex_ = -1;
    reorderItems_.clear();
    reorderItem_ = nullptr;
    reorderPress_ = QPoint();
    pressOnItem_ = false;
}

// 拖入列表：默认接住并「拒绝」（2026-11-29 起，阻断向页面级拖放上传，光标显示禁止、
// 松手不加图；加图只走「添加照片 / 添加文件夹」按钮）。
// 宿主页要自己接管拖入时调 setDropForwarding(true)：光标改「可放下」，松手把路径从
// filesDropped 发出去，由页面决定怎么加 —— 不靠父链冒泡（Qt 不保证被忽略的拖放会继续上传）。
void ImageListPanel::dragEnterEvent(QDragEnterEvent *event)
{
    if (!event->mimeData()->hasUrls())
        return;
    event->setDropAction(dropForward_ ? Qt::CopyAction : Qt::IgnoreAction);
    event->accept();
}

void ImageListPanel::dropEvent(QDropEvent *event)
{
    if (!dropForward_ || !event->mimeData()->hasUrls()) {
        event->setDropAction(Qt::IgnoreAction);
        event->accept();
        return;
    }
    const QStringList files = algo::expandDropUrls(event->mimeData()->urls());
    event->acceptProposedAction();
    if (!files.isEmpty())
        emit filesDropped(files);
}

void ImageListPanel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    emptyHint_->setGeometry(list_->viewport()->rect());
    balanceCompactHead();
    balanceHeaderNav();
}

void ImageListPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 构造期的 resize 发生在 show() 之前，那时按钮还不可见；等本轮布局算完再校一次。
    QTimer::singleShot(0, this, [this] {
        balanceCompactHead();
        balanceHeaderNav();
    });
    // 布局偏好是全局的（config/app.ini）：在别的页面切换过之后，本页一显示就要跟上。
    // 只读不写 —— 值本来就一样，写回去纯属白碰一次磁盘。
    // ⚠️ 紧凑模式的单行/多行只在本面板内切，不吃也不写全局偏好。
    if (!compact_) {
        const ViewMode stored = readViewMode();
        if (stored != viewMode_) {
            viewMode_ = stored;
            applyViewMode();
        }
    }
    // 隐藏时缩略图被收回了（见 hideEvent），回来按当前视口重新补。
    scheduleThumbPass();
}

void ImageListPanel::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    cancelReorder();   // 切页时鼠标可能还按着，别让拖影留在列表里
    // 页面切走就回收全部条目缩略图：八个模块各有一份列表，全量驻留会按页数翻倍。
    // 缓存留着，切回来时可视条目直接从缓存填，不重新解码。
    for (int i = 0; i < list_->count(); ++i) {
        QListWidgetItem *item = list_->item(i);
        if (item->data(kThumbRole).toInt() == ThumbReady)
            releaseThumb(item);
    }
    // 在途请求落地时按这个区域判断要不要挂图；清空 = 一律只进缓存。
    thumbWant_ = QRect();
    if (thumbTimer_)
        thumbTimer_->stop();
}

