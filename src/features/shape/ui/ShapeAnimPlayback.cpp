#include "features/shape/ShapeAuto.h"
#include "features/shape/ShapeMask.h"
#include "features/shape/ShapeRender.h"
#include "features/shape/ui/ShapeAnimPlayback.h"

#include "core/io/ImageIO.h"

#include <QPainter>
#include <QRect>
#include <QTimer>

#include <cmath>

namespace shapeui {

using shapecollage::BgKind;
using shapecollage::ShapeKind;

namespace {

// 「观赏布局动画」的回放节奏（原版反汇编）：目标间隔初值 66ms、每轮 ×0.95、轮数上限 150。
// ⚠️ 回放**不能用固定间隔**：必须每帧按 k 重设；定时器要 PreciseTimer（CoarseTimer ~15ms 粒度会抹平后段）。
constexpr int kAnimFirstIntervalMs = 66;
constexpr double kAnimIntervalDecay = 0.95;

// ⚠️⚠️ 间隔**地板**：原版帧周期 = max(66·0.95^k, 渲染耗时)，它每轮渲染整张拼贴 ≈20ms 把后段
//   显式补 17ms 地板回到 ≈1960ms。⚠️ 这是对齐观感的补偿，不是反汇编常量。
constexpr int kAnimMinIntervalMs = 17;

// 进度条口径：计算阶段占前 kAnimBarLoadMax 段，回放帧占剩下的 —— 点击即 0%，成品落地才 100%。
constexpr int kAnimBarLoadMax = 20;

// 回放小图最长边。150 张 × 192² × 4B ≈ 22MB 上限，且预览里照片本就百来像素，再大看不出差别。
constexpr int kAnimThumbMax = 192;

} // namespace

int ShapeAnimPlayback::intervalFor(int k)
{
    const double iv = kAnimFirstIntervalMs * std::pow(kAnimIntervalDecay, double(k));
    return qMax(kAnimMinIntervalMs, qRound(iv));
}

ShapeAnimPlayback::ShapeAnimPlayback(QObject *parent)
    : QObject(parent)
{
    // ⚠️ 定时器构造期建好、只 start/stop —— 播放期间要能被析构与 onRun() 随时停掉，临时对象容易漏。
    timer_ = new QTimer(this);
    // ⚠️ 必须 PreciseTimer：后段间隔会掉到 1ms 量级，CoarseTimer 的 ~15ms 粒度会把它们抹平。
    timer_->setTimerType(Qt::PreciseTimer);
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &ShapeAnimPlayback::step);
}

qint64 ShapeAnimPlayback::nowMs() const
{
    if (clock_)
        return clock_();
    return clockTimer_.isValid() ? clockTimer_.elapsed() : 0;
}

// 备底 + 小图 + 冻结参数。两条路径（边算边播 / 算完再放）共用。
void ShapeAnimPlayback::prepare(const QStringList &paths, const QSize &collageSize)
{
    params_ = hooks_.params ? hooks_.params() : shapecollage::Params{};   // 冻结：回放期间不受滑块影响

    int want = 0;
    {
        // 边框 / 阴影的基准长度 = **照片尺寸**（拼贴像素），与 renderCollage 同口径；自动项要先 resolveAuto。
        const shapecollage::Params pr = shapecollage::resolveAuto(
            params_, paths.size(), shapecollage::representativePhotoAspect(paths),
            shapecollage::representativePhotoLongEdge(paths));
        photoPx_ = qMax(1.0, double(shapecollage::unitToPx(pr.photoSize, pr.photoUnit)));
        want = qBound(1, pr.countAll ? paths.size() : pr.count, 20000);
    }

    const QSize view = hooks_.viewSize ? hooks_.viewSize() : QSize(1, 1);
    const double sx = double(qMax(1, view.width())) / qMax(1, collageSize.width());
    const double sy = double(qMax(1, view.height())) / qMax(1, collageSize.height());
    scale_ = qBound(0.05, qMin(sx, sy), 4.0);
    const QSize frSize(qMax(2, qRound(collageSize.width() * scale_)),
                       qMax(2, qRound(collageSize.height() * scale_)));

    base_ = QImage(frSize, QImage::Format_ARGB32_Premultiplied);
    base_.fill(Qt::transparent);
    {
        QPainter pt(&base_);
        pt.setRenderHint(QPainter::Antialiasing, true);
        pt.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QRect all(0, 0, frSize.width(), frSize.height());

        switch (params_.bg) {
        case BgKind::Color:
            base_.fill(params_.bgColor);
            break;
        case BgKind::Transparent: {
            // 棋盘格 = 「透明」的通用画法（与「外观 · 预览」小样同一套）
            constexpr int kCell = 8;
            for (int y = 0; y < frSize.height(); y += kCell)
                for (int x = 0; x < frSize.width(); x += kCell)
                    pt.fillRect(QRect(x, y, kCell, kCell),
                                ((x / kCell + y / kCell) % 2) ? QColor(214, 214, 214)
                                                              : QColor(246, 246, 246));
            break;
        }
        case BgKind::Photo: {
            // 照片底图铺满：与成品 / 剪影判据层**共用同一实现**（从前自己写一份，动画末帧与最终图差一丝丝）。
            if (params_.bgPhotoPath.isEmpty()) {
                pt.fillRect(all, QColor(226, 226, 226));
            } else {
                shapecollage::paintBackgroundPhoto(pt, frSize, params_.bgPhotoPath);
            }
            break;
        }
        }

        // 形状剪影：勾上时压一层 8% 黑影，提示照片会往哪儿聚。长方形/格没有轮廓；
        // 勾「锯齿边界」时形状根本不参与，画剪影只会误导。⚠️ **只是提示**，不兼任逐帧裁切的掩膜。
        if (params_.shapeSilhouette && params_.shape != ShapeKind::Rect
            && params_.shape != ShapeKind::Grid && !params_.jagged) {
            const QImage mask = shapecollage::buildShapeMask(params_, frSize);
            if (!mask.isNull()) {
                QImage clip(frSize, QImage::Format_ARGB32_Premultiplied);
                clip.fill(Qt::transparent);
                for (int y = 0; y < frSize.height(); ++y) {
                    const uchar *m = mask.constScanLine(y);
                    QRgb *a = reinterpret_cast<QRgb *>(clip.scanLine(y));
                    for (int x = 0; x < frSize.width(); ++x)
                        a[x] = qRgba(0, 0, 0, m[x]);
                }
                pt.setOpacity(0.08);
                pt.drawImage(0, 0, clip);
                pt.setOpacity(1.0);
            }
        }
    }

    thumbs_.clear();
    if (!paths.isEmpty() && want > 0) {
        const int n = qMin(want, paths.size());
        thumbs_.resize(paths.size());
        for (int i = 0; i < n; ++i)
            thumbs_[i] = algo::loadThumbnail(paths[i], QSize(kAnimThumbMax, kAnimThumbMax));
    }
}

void ShapeAnimPlayback::beginStream(const QStringList &paths, const QSize &collageSize)
{
    streaming_ = true;
    workerDone_ = false;
    busy_ = true;
    frames_.clear();
    framePct_.clear();
    index_ = -1;
    lastShowMs_ = 0;
    expectedSize_ = collageSize;
    if (!clock_)
        clockTimer_.start();
    prepare(paths, collageSize);
    // ⚠️ 点击即先把**底**（背景 + 剪影）铺到画布：算法还要一两秒，画布不能空着 —— 原版也是立刻出底色。
    if (hooks_.showImage && !base_.isNull())
        hooks_.showImage(base_);
    if (hooks_.resetProgress)
        hooks_.resetProgress();
}

void ShapeAnimPlayback::pushFrame(const QVector<shapecollage::Placement> &frame, int pct)
{
    if (!streaming_)
        return;
    frames_.append(frame);
    framePct_.append(pct);
    step();
}

void ShapeAnimPlayback::setLoadProgress(int v)
{
    if (!streaming_ || index_ >= 0)
        return;
    if (hooks_.raiseProgress)
        hooks_.raiseProgress(kAnimBarLoadMax * qBound(0, v, 100) / 100);
}

void ShapeAnimPlayback::playReplay(const QVector<QVector<shapecollage::Placement>> &frames,
                                   const QVector<int> &framePct, const QStringList &paths,
                                   const QSize &collageSize)
{
    if (frames.size() < 2) {
        if (hooks_.showImage)
            hooks_.showImage(hooks_.finalImage ? hooks_.finalImage() : QImage());
        return;
    }
    busy_ = true;
    streaming_ = false;
    prepare(paths, collageSize);

    frames_ = frames;
    framePct_ = framePct;
    workerDone_ = true;
    if (hooks_.resetProgress)
        hooks_.resetProgress();
    if (hooks_.raiseProgress)
        hooks_.raiseProgress(kAnimBarLoadMax);
    index_ = -1;
    lastShowMs_ = 0;
    if (!clock_)
        clockTimer_.start();
    step();   // 第 0 帧立刻出，否则要等一个间隔才从上一张成品切过去
}

void ShapeAnimPlayback::markWorkerDone()
{
    workerDone_ = true;
    step();
}

void ShapeAnimPlayback::stop(bool showFinal)
{
    if (timer_)
        timer_->stop();
    const bool owned = busy_;
    busy_ = false;
    streaming_ = false;
    workerDone_ = false;
    frames_.clear();
    framePct_.clear();
    base_ = QImage();
    thumbs_.clear();
    index_ = -1;
    if (showFinal && hooks_.showImage) {
        const QImage f = hooks_.finalImage ? hooks_.finalImage() : QImage();
        if (!f.isNull())
            hooks_.showImage(f);
    }
    if (owned && hooks_.setBusy)
        hooks_.setBusy(false);
}

void ShapeAnimPlayback::abortStream()
{
    if (timer_)
        timer_->stop();
    streaming_ = false;
    busy_ = false;
}

void ShapeAnimPlayback::haltTimer()
{
    if (timer_)
        timer_->stop();
}

// 回放推进器（两条路径共用）：帧到得**比节拍快**（常态）⇒ 严格按原版节拍放，整段 ≈1960ms；
void ShapeAnimPlayback::step()
{
    if (frames_.isEmpty()) {
        // 边算边播时第一帧可能还没到；算法已收工却一帧都没有 ⇒ 直接落成品，别把 busy 挂在半空。
        if (workerDone_)
            stop(true);
        return;
    }
    // ⚠️ 每次进来都要**把该放的帧放掉、再排下一次**：帧到得比节拍快时只放一帧就 return 会让动画停在半路。
    for (;;) {
        const int next = index_ + 1;
        if (next >= frames_.size()) {
            if (workerDone_)
                stop(true);
            return;
        }
        const qint64 now = nowMs();
        const qint64 due = (index_ < 0) ? 0 : lastShowMs_ + intervalFor(index_);
        if (now < due) {
            if (timer_)
                timer_->start(int(due - now));
            return;
        }
        index_ = next;
        if (hooks_.showImage)
            hooks_.showImage(renderFrame(frames_[next]));
        if (hooks_.raiseProgress) {
            const int pct = qBound(0, framePct_.value(next, 0), 100);
            hooks_.raiseProgress(kAnimBarLoadMax + (100 - kAnimBarLoadMax) * pct / 100);
        }
        lastShowMs_ = now;
    }
}

QImage ShapeAnimPlayback::renderFrame(const QVector<shapecollage::Placement> &pl) const
{
    // 绘制口径已收进引擎（`shapecollage::renderFrame`）：成品与回放共用一份「阴影 + 边框 + 本体」。
    return shapecollage::renderFrame(base_, pl, thumbs_, params_, photoPx_, scale_);
}

} // namespace shapeui
