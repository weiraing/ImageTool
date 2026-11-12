#include "features/idphoto/ui/SkinRegionDialog.h"

#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QFrame>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace idui {

namespace {

// 有效的套索至少要圈住这么大（图像像素）：防止误触一下也算一个区。
constexpr int kMinSpan = 4;

// 原版 TAntLine 的常量（见 CUT32.md）：一段蚂蚁线 5px、相位在 2×5=10 内循环、TTimer.Interval = 100。
constexpr int kAntRun = 5;
constexpr int kAntPhaseMax = kAntRun * 2;
constexpr int kAntIntervalMs = 100;

// 安全阀：原版点表无上限（且每加一点都要 O(n) 扫全表去重）；这里只和末点比，
constexpr int kMaxPoints = 100000;

} // namespace

// 逐指令复刻原版 TAntLine（详见 CUT32.md）：按下停表+擦旧痕+清点表、移动钳到图内、Bresenham 逐像素铺段、AddPoint 把该像素写成 255−原色（拖拽中 = 反色实线，用 CompositionMode...
// ⚠️ 原版不自动闭合、不填充（只建 mask 给算法用）；旧实现的「白色虚线+半透明蓝填充」是自创，已撤。
class LassoView : public QWidget
{
    Q_OBJECT

public:
    explicit LassoView(const QImage &img, QWidget *parent = nullptr)
        : QWidget(parent)
        , img_(img)
    {
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setMinimumSize(320, 240);
        setAutoFillBackground(true);
        QPalette pal = palette();
        pal.setColor(QPalette::Window, QColor(240, 241, 243));
        setPalette(pal);

        antTimer_ = new QTimer(this);
        antTimer_->setInterval(kAntIntervalMs);
        // 原版 0x5da8f4：`incw [+0x4c]`，等于 2×[+0x38] 时归零
        connect(antTimer_, &QTimer::timeout, this, &LassoView::tickAnts);
    }

    QPolygonF region() const { return region_; }
    bool hasRegion() const { return has_; }
    int trailPointCount() const { return pts_.size(); }
    bool antsRunning() const { return antTimer_ && antTimer_->isActive(); }
    void freezeAnts()
    {
        stopAnts();
        phase_ = 0;
        update();
    }
    void tickAnts()
    {
        phase_ = (phase_ + 1) % kAntPhaseMax;
        update();
    }

    void setRegion(const QPolygonF &r)
    {
        resetTrail();
        if (r.size() >= 3) {
            pts_.reserve(r.size());
            for (const QPointF &p : r)
                appendPixel(int(std::floor(p.x())), int(std::floor(p.y())));
            has_ = pts_.size() >= 3;
        }
        if (has_) {
            syncRegion();
            startAnts();
        }
        update();
        emit regionChanged(region_, has_, false);
    }

    void stopAnts()
    {
        if (antTimer_)
            antTimer_->stop();
    }

    // 原版 0x5db394：套索完成 → 校正结果 Blit 回画布。结果图与源图同尺寸，蚂蚁线坐标通用。
    void setResultImage(const QImage &r)
    {
        result_ = r;
        showingResult_ = true;
        update();
    }

    void revertToSource()
    {
        showingResult_ = false;
        update();
    }

    QSize sizeHint() const override { return QSize(604, 604); }

signals:
    void regionChanged(const QPolygonF &r, bool has, bool fromLasso);

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), palette().window());
        const QImage &shown = showingResult_ ? result_ : img_;
        if (shown.isNull()) {
            p.setPen(QColor(95, 100, 108));
            p.drawText(rect(), Qt::AlignCenter, LassoView::tr("没有图像"));
            return;
        }
        const double s = std::min(double(width()) / shown.width(), double(height()) / shown.height());
        const double dw = shown.width() * s;
        const double dh = shown.height() * s;
        dst_ = QRectF((width() - dw) / 2.0, (height() - dh) / 2.0, dw, dh);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(dst_, shown);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);

        if (pts_.size() < 2)
            return;

        if (dragging_) {
            // 原版 0x5d9f60 每加一点就把该像素写成 255-原色 ⇒ 拖拽中是「反色实线」。
            QPolygonF wp;
            wp.reserve(pts_.size());
            for (const QPoint &ip : pts_)
                wp << toWidget(QPointF(ip));
            p.setCompositionMode(QPainter::CompositionMode_Difference);
            p.setPen(QPen(QColor(255, 255, 255), 1.0));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(wp);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            return;
        }

        paintAnts(p);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (img_.isNull() || e->button() != Qt::LeftButton)
            return;
        revertToSource();                   // 原版：擦痕迹=写回存色 ⇒ 新套索画在未校正的原图上
        resetTrail();
        dragging_ = true;
        last_ = clampToImage(e->position());
        appendPixel(last_.x(), last_.y());
        update();
        emit regionChanged(region_, false, false);
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!dragging_ || img_.isNull())
            return;
        const QPoint p = clampToImage(e->position());
        if (p == last_)
            return;
        lineTo(p.x(), p.y());               // 原版 0x5da074：逐像素铺开这一小段
        last_ = p;
        update();
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (!dragging_ || e->button() != Qt::LeftButton)
            return;
        dragging_ = false;
        if (pts_.size() >= 3) {
            const QRectF bb = boundingRect();
            if (bb.width() >= kMinSpan && bb.height() >= kMinSpan) {
                syncRegion();
                has_ = true;
                startAnts();                // 原版：MouseUp 才开 100ms 定时器
            } else {
                has_ = false;               // 痕迹留着（同原版），但不算有效区
                region_ = QPolygonF();
            }
        } else {
            has_ = false;
            region_ = QPolygonF();
        }
        update();
        emit regionChanged(region_, has_, has_);
    }

private:
    // 原版 0x5d9f60：去重后入点表。原版还会顺手存下该点原色（供复位时写回）；
    // 我们不改原图，所以只存坐标。
    void appendPixel(int x, int y)
    {
        if (!pts_.isEmpty() && pts_.constLast() == QPoint(x, y))
            return;
        if (pts_.size() >= kMaxPoints)
            return;
        pts_ << QPoint(x, y);
    }

    // 原版 0x5da074：把 last_ → (x1,y1) 这一段按 Bresenham 逐像素铺开。
    void lineTo(int x1, int y1)
    {
        int x0 = last_.x();
        int y0 = last_.y();
        const int dx = std::abs(x1 - x0);
        const int dy = std::abs(y1 - y0);
        const int sx = x0 < x1 ? 1 : -1;
        const int sy = y0 < y1 ? 1 : -1;
        int err = dx - dy;
        while (x0 != x1 || y0 != y1) {
            const int e2 = 2 * err;
            if (e2 > -dy) {
                err -= dy;
                x0 += sx;
            }
            if (e2 < dx) {
                err += dx;
                y0 += sy;
            }
            appendPixel(x0, y0);
        }
    }

    // 原版 0x5dad38：停表 + 相位归零 + 清点表（原版还会把存色写回图像 ⇒ 痕迹消失）。
    void resetTrail()
    {
        stopAnts();
        phase_ = 0;
        pts_.clear();
        region_ = QPolygonF();
        has_ = false;
    }

    void startAnts()
    {
        phase_ = 0;
        if (antTimer_ && pts_.size() >= 2)
            antTimer_->start();
    }

    void syncRegion()
    {
        region_ = QPolygonF();
        region_.reserve(pts_.size());
        for (const QPoint &p : pts_)
            region_ << QPointF(p);
    }

    QRectF boundingRect() const
    {
        if (pts_.isEmpty())
            return QRectF();
        int minX = pts_.first().x();
        int maxX = minX;
        int minY = pts_.first().y();
        int maxY = minY;
        for (const QPoint &p : pts_) {
            minX = std::min(minX, p.x());
            maxX = std::max(maxX, p.x());
            minY = std::min(minY, p.y());
            maxY = std::max(maxY, p.y());
        }
        return QRectF(minX, minY, maxX - minX + 1, maxY - minY + 1);
    }

    // 原版 0x5da7dc：从相位处起旋转遍历点表，每 5 点一组，黑 / 白交替。
    void paintAnts(QPainter &p) const
    {
        const int n = pts_.size();
        if (n < 2)
            return;
        // 原版第一段从 `phase` 扫到 count-1，第二段从 `phase-1` 回到 0 ⇒ 起点 = min(phase, n-1)
        int i = std::min(phase_, n - 1);

        QPainterPath black;
        QPainterPath white;
        bool runStart = true;
        for (int k = 0; k < n; ++k) {
            const QPointF w = toWidget(QPointF(pts_.at(i)));
            const bool blackRun = ((k / kAntRun) % 2) == 0;   // 原版 on 初值 = 1 ⇒ 第一组黑
            QPainterPath &path = blackRun ? black : white;
            if (runStart) {
                path.moveTo(w);                                // 换组 ⇒ 断开（原版是逐像素上色）
                runStart = false;
            } else {
                path.lineTo(w);
            }
            if ((k + 1) % kAntRun == 0)
                runStart = true;
            i = (i + 1) % n;
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0), 1.0));                  // 原版 0x4086bc(0,0,0)
        p.drawPath(black);
        p.setPen(QPen(QColor(255, 255, 255), 1.0));            // 原版 0x4086bc(255,255,255)
        p.drawPath(white);
    }

    // 原版 0x5da970：`Max(X,0)` 再 `Min(X, W-1)`
    QPoint clampToImage(const QPointF &widgetPos) const
    {
        const QPointF ip = toImage(widgetPos);
        const int x = std::clamp(int(std::floor(ip.x())), 0, std::max(0, img_.width() - 1));
        const int y = std::clamp(int(std::floor(ip.y())), 0, std::max(0, img_.height() - 1));
        return QPoint(x, y);
    }

    QPointF toImage(const QPointF &widgetPos) const
    {
        if (dst_.isEmpty())
            return QPointF(0, 0);
        return QPointF((widgetPos.x() - dst_.left()) / dst_.width() * img_.width(),
                       (widgetPos.y() - dst_.top()) / dst_.height() * img_.height());
    }

    QPointF toWidget(const QPointF &imgPos) const
    {
        if (img_.isNull() || dst_.isEmpty())
            return QPointF(0, 0);
        return QPointF(dst_.left() + imgPos.x() / img_.width() * dst_.width(),
                       dst_.top() + imgPos.y() / img_.height() * dst_.height());
    }

    QImage img_;
    QImage result_;
    bool showingResult_ = false;
    mutable QRectF dst_;
    QVector<QPoint> pts_;      // 图像坐标，Bresenham 密集（原版 [+0xc] 点表）
    QPolygonF region_;         // 对外区域（不闭合，同原版）
    bool has_ = false;
    bool dragging_ = false;
    QPoint last_;              // 原版 [+0x44]/[+0x48]
    int phase_ = 0;            // 原版 [+0x4c]
    QTimer *antTimer_ = nullptr;
};


SkinRegionDialog::SkinRegionDialog(const QImage &image, const algo::SkinParams &target,
                                   QWidget *parent)
    : QDialog(parent)
    // 测量/校正算法要求 ARGB32；无 alpha 的 PNG/JPG 解码出来是 RGB32，不转的话
    // measureRegionMean 恒定失败 ⇒ 每次套索都弹「选中区域过小」。
    , image_(image.convertToFormat(QImage::Format_ARGB32))
    , target_(target)
{
    setWindowTitle(SkinRegionDialog::tr("基于肤色优化"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto *headRow = new QHBoxLayout;
    headRow->setObjectName(QStringLiteral("SkinRegionHeadRow"));
    headRow->setSpacing(8);
    auto *tip = new QLabel(SkinRegionDialog::tr("按住左键圈出脸部肤色区域，松开即预览优化效果"), this);
    tip->setObjectName(QStringLiteral("Lbl_Tip"));
    tip->setStyleSheet(QStringLiteral("color:#5F646C;font-size:12px;"));
    headRow->addWidget(tip);
    headRow->addStretch(1);
    statusLbl_ = new QLabel(this);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    statusLbl_->setStyleSheet(QStringLiteral("color:#9AA0A8;font-size:11px;"));
    headRow->addWidget(statusLbl_);
    auto *tool = new QLabel(SkinRegionDialog::tr("套索工具"), this);
    tool->setObjectName(QStringLiteral("Lbl_Tool"));
    tool->setStyleSheet(QStringLiteral(
        "background:#E9F0FE;color:#2F6FEB;border-radius:4px;"
        "padding:2px 8px;font-size:11px;font-weight:600;"));
    headRow->addWidget(tool);
    root->addLayout(headRow);

    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("ScrollArea_Detail"));
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignCenter);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea#ScrollArea_Detail{border:1px solid #D2D4D9;border-radius:6px;"
        "background:#F0F1F3;}"));
    scroll->viewport()->setStyleSheet(QStringLiteral("background:#F0F1F3;"));
    view_ = new LassoView(image_);
    view_->setObjectName(QStringLiteral("Img_SkinRegion"));
    scroll->setWidget(view_);
    root->addWidget(scroll, 1);

    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("OpsSep"));
    sep->setFrameShape(QFrame::HLine);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QStringLiteral(
        "QFrame#OpsSep{background:#E4E5E8;border:0;min-height:1px;max-height:1px;}"));
    root->addWidget(sep);

    auto *btnRow = new QHBoxLayout;
    btnRow->setObjectName(QStringLiteral("SkinRegionOpsRow"));
    btnRow->setSpacing(6);
    const QString btnStyle = QStringLiteral(
        "QPushButton{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:3px 8px;min-height:20px;}"
        "QPushButton:hover{border-color:#2F6FEB;color:#1E5AD6;}"
        "QPushButton:pressed{background:#E9F0FE;}"
        "QPushButton:disabled{color:#9AA0A8;background:#F0F1F3;border-color:#E4E5E8;}");
    auto *clearBtn = new QPushButton(SkinRegionDialog::tr("清除区域"), this);
    clearBtn->setObjectName(QStringLiteral("Btn_Clear"));
    clearBtn->setToolTip(SkinRegionDialog::tr("清掉已圈的肤色测量区"));
    clearBtn->setStyleSheet(btnStyle + QStringLiteral(
        "QPushButton#Btn_Clear{border-color:transparent;background:transparent;color:#5F646C;}"
        "QPushButton#Btn_Clear:hover{border-color:#D2D4D9;background:#FFFFFF;color:#1E5AD6;}"
        "QPushButton#Btn_Clear:pressed{background:#E9F0FE;}"));
    btnRow->addWidget(clearBtn);
    btnRow->addStretch(1);
    auto *cancel = new QPushButton(SkinRegionDialog::tr("取  消"), this);
    cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    cancel->setStyleSheet(btnStyle);
    okBtn_ = new QPushButton(SkinRegionDialog::tr("确  定"), this);
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setStyleSheet(QStringLiteral(
        "QPushButton#Btn_Ok{background:#2F6FEB;color:#FFFFFF;border:1px solid #2F6FEB;"
        "border-radius:5px;padding:3px 12px;min-height:20px;font-weight:600;}"
        "QPushButton#Btn_Ok:hover{background:#1E5AD6;border-color:#1E5AD6;}"
        "QPushButton#Btn_Ok:pressed{background:#1747B0;border-color:#1747B0;}"
        "QPushButton#Btn_Ok:disabled{background:#E4E5E8;color:#9AA0A8;"
        "border-color:#E4E5E8;}"));
    okBtn_->setEnabled(false);
    okBtn_->setDefault(true);
    btnRow->addWidget(cancel);
    btnRow->addWidget(okBtn_);
    root->addLayout(btnRow);

    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(clearBtn, &QPushButton::clicked, this, [this] {
        view_->setRegion({});
        emit regionCleared();
    });
    connect(view_, &LassoView::regionChanged, this, &SkinRegionDialog::onCanvasRegion);
    // 原版「确定」= `0x5dad38(0)`（停表 + 擦掉痕迹 + 清点表）；对话框关掉后不该再走动画。
    connect(this, &QDialog::finished, this, [this] { view_->stopAnts(); });

    syncStatus();
    resize(480, 640);
}

void SkinRegionDialog::setRegion(const QPolygonF &r)
{
    view_->setRegion(r);
}

int SkinRegionDialog::trailPointCount() const
{
    return view_->trailPointCount();
}

bool SkinRegionDialog::antsRunning() const
{
    return view_->antsRunning();
}

void SkinRegionDialog::freezeAntsForGate()
{
    view_->freezeAnts();
}

void SkinRegionDialog::tickAntsForGate()
{
    view_->tickAnts();
}

void SkinRegionDialog::syncStatus()
{
    if (statusLbl_) {
        statusLbl_->setText(has_ ? SkinRegionDialog::tr("已圈选 · 可确定")
                                 : SkinRegionDialog::tr("尚未圈选"));
    }
}

void SkinRegionDialog::onCanvasRegion(const QPolygonF &r, bool has, bool fromLasso)
{
    region_ = r;
    has_ = has;
    if (has && fromLasso && !previewing_) {
        // 原版 0x5db204：套索一完成就地应用校正（亮度曲线 → 自动色阶 → 目标肤色曲线），
        // 结果 Blit 回画布 —— 用户当场看到效果，不用等确定。
        previewing_ = true;
        const algo::RegionMean m = algo::measureRegionMean(image_, {r});
        if (!m.ok) {
            // 原版失败路径：ShowMessage「选中区域过小」+ 复位点表 + 确定保持禁用
            QMessageBox::warning(this, SkinRegionDialog::tr("基于肤色优化"),
                                 SkinRegionDialog::tr("选中区域过小，请重新选择!"));
            view_->revertToSource();
            view_->setRegion({});
            region_ = {};
            has_ = false;
        } else {
            result_ = algo::applySkinCorrect(image_, target_, {r});
            view_->setResultImage(result_);
        }
        previewing_ = false;
    } else if (!has) {
        view_->revertToSource();
    }
    okBtn_->setEnabled(has_);
    syncStatus();
    emit regionChanged(has_);
}

} // namespace idui

// LassoView 的 Q_OBJECT 在 .cpp 里 ⇒ AUTOMOC 生成的是 <文件名>.moc，必须在末尾 include
#include "SkinRegionDialog.moc"
