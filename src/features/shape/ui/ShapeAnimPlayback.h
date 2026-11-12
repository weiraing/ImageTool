#pragma once

#include "features/shape/ShapeCollage.h"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QStringList>
#include <QVector>

#include <functional>

class QTimer;

namespace shapeui {

// 「观赏布局动画」的**回放机件** —— 从 ShapePage 抽出的状态 + 节拍 + 逐帧渲染。
// 两条路径共用同一套机件：边算边播（出厂口径，点击就备底、每算出一帧推一帧）与算完再放（playReplay）。
// 与页面解耦：读写全走 Hooks（页面注入），**时钟可注入** ⇒ 回放策略可离线门禁（tools/animgate.cpp）。
class ShapeAnimPlayback : public QObject
{
    Q_OBJECT

public:
    struct Hooks {
        std::function<shapecollage::Params()> params;    // 冻结参数来源（= ShapePage::paramsFromUi）
        std::function<QSize()> viewSize;
        std::function<QImage()> finalImage;
        std::function<void(const QImage &)> showImage;
        std::function<void()> resetProgress;
        std::function<void(int)> raiseProgress;
        std::function<void(bool)> setBusy;
    };

    explicit ShapeAnimPlayback(QObject *parent = nullptr);

    void setHooks(Hooks hooks) { hooks_ = std::move(hooks); }
    // 注入假时钟（毫秒，门禁用）；不设则用内部 QElapsedTimer（begin 时 start）。
    void setClock(std::function<qint64()> clock) { clock_ = std::move(clock); }

    void beginStream(const QStringList &paths, const QSize &collageSize);
    // 工作线程推来一帧（已切回 UI 线程）：入队并按节拍推进。
    void pushFrame(const QVector<shapecollage::Placement> &frame, int pct);
    void setLoadProgress(int v);
    void playReplay(const QVector<QVector<shapecollage::Placement>> &frames,
                    const QVector<int> &framePct, const QStringList &paths,
                    const QSize &collageSize);
    void markWorkerDone();
    void stop(bool showFinal);
    void abortStream();
    // 只停定时器（析构期先停，防野指针）。
    void haltTimer();

    bool streaming() const { return streaming_; }
    bool workerDone() const { return workerDone_; }
    bool active() const { return !frames_.isEmpty(); }
    QSize expectedSize() const { return expectedSize_; }
    int shownIndex() const { return index_; }

    // 第 k 帧显示完后要等多久才显示第 k+1 帧（原版节拍 66·0.95^k + 17ms 地板）。
    static int intervalFor(int k);

    // 把一帧 placements 渲染成预览尺寸的图（供 step 与门禁直接调用）。
    QImage renderFrame(const QVector<shapecollage::Placement> &pl) const;

public slots:
    // 节拍回调（定时器触发；门禁也可手动驱动 —— 配合假时钟）。
    void step();

private:
    void prepare(const QStringList &paths, const QSize &collageSize);
    qint64 nowMs() const;

    Hooks hooks_;
    std::function<qint64()> clock_;

    QVector<QVector<shapecollage::Placement>> frames_;
    QVector<int> framePct_;
    QImage base_;
    QVector<QImage> thumbs_;     // 按 Placement::imageIndex 缓存的照片小图
    shapecollage::Params params_;   // 回放期间**冻结**的参数
    double photoPx_ = 1.0;
    double scale_ = 1.0;
    int index_ = -1;
    bool streaming_ = false;
    bool workerDone_ = false;
    QSize expectedSize_;
    bool busy_ = false;

    QElapsedTimer clockTimer_;
    qint64 lastShowMs_ = 0;
    QTimer *timer_ = nullptr;
};

} // namespace shapeui
