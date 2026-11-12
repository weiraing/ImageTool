#pragma once

#include "features/superres/SuperRes.h"

#include <QElapsedTimer>
#include <QImage>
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

    void start(const EngineEnv &env, const Params &params, const QStringList &files,
               bool saveOutput = true);
    void cancel();

signals:
    void fileStarted(int index, int total, const QString &path);
    void fileProgress(int percent);
    void fileFinished(int index, bool ok, const QString &message, const QString &outPath,
                      double seconds, const QImage &image);
    void allFinished(int okCount, int failCount, bool cancelled);
    void logLine(const QString &line);

private:
    void runNext();
    bool processOne(int index);            // 工作线程内执行
    void ensureContext();
    void onFileDone();                     // watcher 回调（主线程）

    EngineEnv env_;
    Params params_;
    QStringList files_;
    int index_ = -1;
    int okCount_ = 0;
    int failCount_ = 0;
    std::atomic_bool cancel_{false};
    std::atomic_bool running_{false};
    bool saveOutput_ = true;    // 「自动保存」开关：false = 结果只进预览对比，不写任何文件
    QFutureWatcher<bool> *watcher_ = nullptr;
    QString lastMessage_;
    QString lastOutPath_;
    bool lastOk_ = false;       // processOne 的成败记账（不保存的成功 outPath 为空，别再反推）
    QImage lastImage_;          // 成功时的产物（隐式共享，随 fileFinished 带给页面）
    double lastSeconds_ = 0;
    QElapsedTimer fileTimer_;
    class Context;
    std::unique_ptr<Context> context_;
};

} // namespace superres
