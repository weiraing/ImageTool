#pragma once

// 超分模块的**界面唯一门面**：页面只 include 本头（引擎 + 管线 API + 设备枚举一次给齐），
// 不许直接 include infer/OnnxSession.h 或 Pipelines.h —— 会话机制挡在 probeDevice 后面。
// 设备枚举/优先级本身在 infer/ 层（多模块共用），这里只是转出口。
#include "infer/DeviceNames.h"
#include "infer/DevicePlan.h"
#include "infer/GpuAdapters.h"
#include "features/superres/Pipelines.h"
#include "features/superres/SuperRes.h"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <memory>

template<typename T> class QFutureWatcher;
class QTimer;

namespace superres {

// —— 设备探测（界面唯一入口，挡住 OnnxSession 的会话机制）——

// 进程级装运行时（幂等）：加载 onnxruntime.dll 并解析 API 表；dll 与 exe 同目录。
// 哪里要用哪里补（构造期调会把 +17MB 模块拉进进程，见 SuperResPage 构造注释）。
bool ensureRuntimeLoaded();

// 一次性设备探测会话的结果（探测线程内建会话，探完即销毁）。
struct DeviceProbeResult {
    bool created = false;    // 会话是否建起来
    bool dmlActive = false;  // 真跑在 DML 上（created 但回退 CPU 时为 false）
    QString error;           // 会话创建失败原因
    QString dmlError;        // GPU 路径失败 / 回退原因（created 但未跑在 GPU 上时才有内容）
    QString usedDevice;      // 实际落到的设备（显卡名或 "CPU"）
    QString usedEp;          // 实际 EP："DirectML" / "CPU"
};

// 在**调用线程**建一次性探测会话（页面从工作线程调）：modelPath + 设备串 → 真跑 DML 与否 + 原因。
DeviceProbeResult probeDevice(const QString &modelPath, const QString &device);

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
    // outPath 已删：引擎只出图不落盘（保存口径在页面「保存结果」= outputPathFor + saveProductImage）。
    void fileStarted(int index, int total, const QString &path);
    void fileProgress(int percent);
    // original = 本次输入的原图（processOne 里本就驻留的 QImage 共享传出），
    // 页面对比态直接用，不再重新解码一遍原图。
    void fileFinished(int index, bool ok, const QString &message,
                      double seconds, const QImage &image, const QImage &original);
    void allFinished(int okCount, int failCount, bool cancelled);
    void logLine(const QString &line);
    // 超分会话冷启动：true = 正在建会话（显示加载提示），false = 会话就绪（回推理进度）。
    // 只对真正重建会话的一次 emit；命中进程级缓存时不发，避免进度文案闪烁。
    void modelLoading(bool loading);

private:
    void runNext();
    bool processOne(int index);            // 工作线程内执行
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
    QTimer *idleSweep_ = nullptr;   // 定时丢掉超过空闲窗口的模型会话
    QString lastMessage_;
    bool lastOk_ = false;       // processOne 的成败记账
    QImage lastImage_;          // 成功时的产物（隐式共享，随 fileFinished 带给页面）
    QImage lastInputImage_;     // 本次输入原图（同上，免页面二次解码）
    double lastSeconds_ = 0;
    QElapsedTimer fileTimer_;
};

} // namespace superres
