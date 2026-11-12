#pragma once

// 「后台任务句柄」—— 把一个后台任务的 QFuture + QFutureWatcher + 协作式取消标志收成一个对象。
//    页面 setOnFinished 后回调里直接 result() 即可。取消是协作式（共享原子标志后台自行轮询）；start*/onFinished 都在 UI 线程。

#include <QFuture>
#include <QFutureWatcher>
#include <QSharedPointer>

#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <functional>
#include <utility>

namespace ui {

template <class T>
class BackgroundJob
{
public:
    using CancelFlag = QSharedPointer<std::atomic_bool>;

    BackgroundJob()
    {
        QObject::connect(&watcher_, &QFutureWatcher<T>::finished, &watcher_, [this] {
            if (future_.isFinished() && onFinished_)
                onFinished_();
        });
    }

    BackgroundJob(const BackgroundJob &) = delete;
    BackgroundJob &operator=(const BackgroundJob &) = delete;

    // 任务完成（且确实是**当前**那个任务）时回调；传 nullptr 可摘掉（页面析构时用）。
    void setOnFinished(std::function<void()> cb) { onFinished_ = std::move(cb); }

    template <class Fn>
    void start(Fn fn)
    {
        launch([fn = std::move(fn)]() mutable { return fn(); });
    }

    template <class Fn>
    void startCancellable(Fn fn)
    {
        cancel_ = CancelFlag::create(false);
        const CancelFlag flag = cancel_;
        launch([fn = std::move(fn), flag]() mutable { return fn(flag); });
    }

    bool isFinished() const { return future_.isFinished(); }
    int resultCount() const { return future_.resultCount(); }
    T result() const { return future_.result(); }

    bool cancelled() const { return cancel_ && cancel_->load(); }
    void requestCancel()
    {
        if (cancel_)
            cancel_->store(true);
    }

    // 等当前任务收尾（页面析构时用：别让后台任务活得比页面久）。
    void waitForFinished()
    {
        if (!future_.isFinished())
            watcher_.waitForFinished();
    }

private:
    template <class Fn>
    void launch(Fn fn)
    {
        future_ = QtConcurrent::run(std::move(fn));
        watcher_.setFuture(future_);
    }

    QFuture<T> future_;
    QFutureWatcher<T> watcher_;   // 值成员：随 BackgroundJob 一起析构
    CancelFlag cancel_;
    std::function<void()> onFinished_;
};

} // namespace ui
