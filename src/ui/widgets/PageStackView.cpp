#include "ui/widgets/PageStackView.h"

#include "ui/Theme.h"

#include <QCache>
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>

namespace {

// 页与页之间的空隙、左右留边、页码行高（多页时每页上方画「第 N / M 页」小字）
constexpr int kGap = 10;
constexpr int kSideMargin = 12;
constexpr int kPageLabelH = 18;
// 缩放缓存字节上限（900 宽的 A4 页 ~4.5MB ⇒ 约 55 页；QCache 超限自动逐出）
constexpr int kScaleCacheBytes = 256 << 20;

} // namespace

// 内容自绘控件：把每一页缩放到视口宽、上下堆叠；paintEvent 只画可视范围内的页。
class PageStackView::Stack final : public QWidget
{
public:
    explicit Stack(PageStackView *view)
        : view_(view)
    {
        setObjectName(QStringLiteral("PageStack"));
        cache_.setMaxCost(kScaleCacheBytes);
    }

    void setImages(const QVector<QImage> &pages)
    {
        pages_ = pages;
        cache_.clear();
        updateHeight();
        update();
    }

    // 第 i 页缩到宽 w 后的高度（页码行 + 图 + 页间空隙）
    int scaledPageH(int i, int w) const
    {
        const QImage &img = pages_.at(i);
        return qMax(1, int(qint64(img.height()) * w / qMax(1, img.width())));
    }

    int blockH(int i, int w) const
    {
        const int label = pages_.size() > 1 ? kPageLabelH + 4 : 0;
        return label + scaledPageH(i, w) + kGap;
    }

    int targetWidth() const
    {
        return qMax(1, view_->viewport()->width() - 2 * kSideMargin);
    }

    void updateHeight()
    {
        const int w = targetWidth();
        int h = 0;
        for (int i = 0; i < pages_.size(); ++i)
            h += blockH(i, w);
        if (minimumHeight() != h)
            setMinimumHeight(h);   // setWidgetResizable(true) 拉满宽度；高度自己定
    }

protected:
    void resizeEvent(QResizeEvent *e) override
    {
        // 宽度变了（窗口缩放/滚动条出现消失）→ 缓存按宽度整体作废、高度重算
        if (e->size().width() != lastWidth_) {
            lastWidth_ = e->size().width();
            cache_.clear();
            updateHeight();
        }
        QWidget::resizeEvent(e);
    }

    void paintEvent(QPaintEvent *e) override
    {
        QPainter p(this);
        p.fillRect(e->rect(), QColor(Theme::kCanvasBg));
        if (pages_.isEmpty())
            return;

        const int w = targetWidth();
        const bool multi = pages_.size() > 1;
        const int labelH = multi ? kPageLabelH + 4 : 0;
        int y = kGap;
        p.setFont(font());
        for (int i = 0; i < pages_.size(); ++i) {
            const int block = blockH(i, w);
            if (y + block >= e->rect().top() && y <= e->rect().bottom()) {
                if (multi) {
                    // 页码小字（替代原「页码下拉框」的页序信息）
                    p.setPen(QColor(Theme::kTextMuted));
                    p.drawText(QRect(kSideMargin, y, w, kPageLabelH),
                               Qt::AlignLeft | Qt::AlignVCenter,
                               QObject::tr("第 %1 / %2 页").arg(i + 1).arg(pages_.size()));
                }
                const QRect ir(kSideMargin, y + labelH, w, scaledPageH(i, w));
                // 透明纸（透明背景.png）垫棋盘格，与 ImageCanvas 同款
                if (pages_.at(i).hasAlphaChannel()) {
                    static const QPixmap checkerTile = [] {
                        QPixmap pm(20, 20);
                        pm.fill(QColor(Theme::kCheckerLight));
                        QPainter t(&pm);
                        t.fillRect(0, 0, 10, 10, QColor(Theme::kCheckerDark));
                        t.fillRect(10, 10, 10, 10, QColor(Theme::kCheckerDark));
                        t.end();
                        return pm;
                    }();
                    p.fillRect(ir, QBrush(checkerTile));
                }
                p.drawPixmap(ir, scaled(i, w));
                p.setPen(QColor(Theme::kBorderStrong));
                p.drawRect(ir);
            }
            y += block;
        }
    }

private:
    // 缩放页位图（可视页现算 + 缓存；QCache 按字节成本自动逐出）
    QPixmap scaled(int i, int w)
    {
        if (const QPixmap *hit = cache_.object(i))
            return *hit;
        const QImage &img = pages_.at(i);
        QPixmap pm = QPixmap::fromImage(
            img.scaledToWidth(w, Qt::SmoothTransformation));
        cache_.insert(i, new QPixmap(pm), int(pm.width() * pm.height() * 4));
        return pm;
    }

    PageStackView *view_ = nullptr;
    QVector<QImage> pages_;
    QCache<int, QPixmap> cache_;
    int lastWidth_ = 0;
};

PageStackView::PageStackView(QWidget *parent)
    : QScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setObjectName(QStringLiteral("PageStackView"));
    stack_ = new Stack(this);
    setWidget(stack_);
}

void PageStackView::setImages(const QVector<QImage> &images)
{
    stack_->setImages(images);
}

void PageStackView::setInfoTip(const QString &tip)
{
    setToolTip(tip);
    viewport()->setToolTip(tip);
    stack_->setToolTip(tip);
}
