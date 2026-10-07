#pragma once

#include "features/superres/SuperRes.h"

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <memory>

template<typename T> class QFutureWatcher;

namespace superres {

// 逐文件跑批执行器（进程内，QtConcurrent 线程池）：一个文件一个任务，
// 单文件失败不拖垮队列；取消在管线内每个 tile 边界检查。
class Engine : public QObject
{
    Q_OBJECT

public:
    explicit Engine(QObject *parent = nullptr);
    ~Engine() override;

    bool running() const { return running_; }

    void start(const EngineEnv &env, const Params &params, const QStringList &files);
    void cancel();

signals:
    void fileStarted(int index, int total, const QString &path);
    void fileProgress(int percent);   // 当前文件内的进度（0-100）
    void fileFinished(int index, bool ok, const QString &message, const QString &outPath,
                      double seconds);
    void allFinished(int okCount, int failCount, bool cancelled);
    void logLine(const QString &line);

private:
    void runNext();
    bool processOne(int index);            // 工作线程内执行
    void ensureContext();                  // 惰性创建/复用模型会话
    void onFileDone();                     // watcher 回调（主线程）

    EngineEnv env_;
    Params params_;
    QStringList files_;
    int index_ = -1;
    int okCount_ = 0;
    int failCount_ = 0;
    std::atomic_bool cancel_{false};
    std::atomic_bool running_{false};
    QFutureWatcher<bool> *watcher_ = nullptr;
    QString lastMessage_;
    QString lastOutPath_;
    double lastSeconds_ = 0;
    QElapsedTimer fileTimer_;
    class Context;
    std::unique_ptr<Context> context_;
};

} // namespace superres
