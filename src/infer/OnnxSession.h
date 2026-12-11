#pragma once

// 会话层：一次 ONNX 推理会话的生命周期 —— 按设备优先级逐档建会话、推理出口、运行期降档。
// 分工：运行时 dll 归 OrtRuntime，张量换算归 OrtTensor，设备规划归 DevicePlan；
// 本类只做「把会话建起来、把数据喂进去、把结果取出来」。

#include "infer/OrtTensor.h"

#include <QString>
#include <QStringList>

#include <string>
#include <vector>

struct OrtApi;
struct OrtEnv;
struct OrtSession;
struct OrtSessionOptions;
struct OrtMemoryInfo;
struct OrtValue;

namespace infer {

class OnnxSession
{
public:
    // ---- 进程级运行时（转调 OrtRuntime；调用方不必知道运行时层）----
    // 主 dll：DML 版 onnxruntime.dll，CPU / DML 都走它。
    static bool loadRuntime(const QString &dllDir);
    static QString lastError();
    // 建会话前备好运行时（幂等）：只需主 dll。
    static bool prepareRuntime(const QString &dllDir);

    OnnxSession() = default;
    ~OnnxSession();
    OnnxSession(const OnnxSession &) = delete;
    OnnxSession &operator=(const OnnxSession &) = delete;

    // 创建会话。device 走 DevicePlan 的设备串（"auto"/"dgpu"/"igpu"/"cpu"/
    // "dml"/"dml:<显卡名>"）：按偏好排候选序列逐档试。
    // 某档建会话失败（驱动缺失 / 显存不足 / 图融合不上）就换下一档，全失败才报错。
    bool create(const QString &modelPath, const QString &device);
    bool ok() const { return session_ != nullptr; }

    // 最近一次失败的原因（返回值拷贝，不指向线程局部状态）：
    // create 失败 → 建会话的报错（留在对象上）；否则是**本线程**最近一次 run 的报错（成功即清空）。
    // ⚠️ 会话可能被多个线程共用（Pipelines.cpp 的会话缓存明确允许），run 的报错不能放成员上 ——
    // 那会被并发读写，也会被别的线程一次成功的推理冲掉，所以按线程各记各的。
    QString error() const;

    // 本次会话最终**真的**跑在 GPU 上（create 成功但回退 CPU 时为 false）。
    // 界面用它探测「GPU 到底能不能用」：建一个 dml 会话再看这个标志。
    bool dmlActive() const { return dml_; }
    bool gpuActive() const { return dml_; }

    // 本会话实际落到的设备与 EP：显卡名（或 "CPU"）与 "DirectML" / "CPU"。
    const QString &usedDevice() const { return usedDevice_; }
    const QString &usedEp() const { return usedEp_; }

    // GPU 路径失败的原因（dmlActive() 为 false 时才有内容）：
    // 运行时未加载 / 追加 EP 失败 / 建会话失败（个别模型的图融合不上）。界面探测直接当 tooltip。
    const QString &gpuError() const { return gpuError_; }

    // ---- 推理出口 ----
    // 单输入 float、取第 0 个输出（超分 / 上色 / 抠图族的口径）。
    bool run(const std::vector<float> &input, const std::vector<int64_t> &shape,
             std::vector<float> &output);
    bool runMulti(const std::vector<float> &input, const std::vector<int64_t> &shape,
                  std::vector<std::vector<float>> &outputs);

    struct TensorDesc {
        std::string name;
        std::vector<int64_t> shape;
        int dtype = kDtypeFloat;
        const void *data = nullptr;
    };
    // TensorDesc.dtype 用的常量（ONNXTensorElementDataType 的窄投影）：上层不必再 include
    // 第三方 ORT 头就能填 TensorDesc。
    static constexpr int kDtypeFloat = infer::kDtypeFloat;
    static constexpr int kDtypeUint8 = infer::kDtypeUint8;
    static constexpr int kDtypeInt8 = infer::kDtypeInt8;
    static constexpr int kDtypeInt32 = infer::kDtypeInt32;
    static constexpr int kDtypeInt64 = infer::kDtypeInt64;
    static constexpr int kDtypeFloat16 = infer::kDtypeFloat16;

    // wantOutputs 为空 = 取模型全部输出。每个输出都转成 float（整型 / bool / fp16 逐元素转换）。
    // ⚠️ 只按需取输出：SAM 的 masks 11.8 MB，白拿 low_res_masks 会多拷一份。
    bool runGeneric(const std::vector<TensorDesc> &inputs,
                    const std::vector<std::string> &wantOutputs,
                    std::vector<std::vector<float>> &outputs);

    // ---- 故障回退版 ----
    // 推理失败且当前在 GPU 上 → 按候选序列降到下一档设备重建会话再跑一次（最多降到 CPU）。
    // ⚠️ 会重建本对象的会话，只能在**独占**该会话的线程里调（会话缓存允许共享，见 error()）。
    // 降级后 usedDevice()/usedEp() 跟着变，调用方可据此提示「已回退到 CPU」。
    bool runMultiWithFallback(const std::vector<float> &input, const std::vector<int64_t> &shape,
                              std::vector<std::vector<float>> &outputs);
    bool runGenericWithFallback(const std::vector<TensorDesc> &inputs,
                                const std::vector<std::string> &wantOutputs,
                                std::vector<std::vector<float>> &outputs);

    // fp16 常驻图（fp16-onnx 转换后 I/O 也是 fp16）的输入口径探测：runMulti 会自动转码，
    // runGeneric 不会 —— 多输入模型（如智能笔 SAM2 的四路输入）须按会话口径手动编码。
    bool inputFp16() const { return inputDtype_ == kDtypeFloat16; }
    static std::vector<uint16_t> halfEncode(const std::vector<float> &data);

    // 输入 H/W（固定尺寸模型才非 0，动态尺寸为 0）：上色推理按它定推理边长
    //（DDColor 自家导出 512²，Qualcomm 官方导出 256²）。
    int inputH() const { return inputH_; }
    int inputW() const { return inputW_; }

private:
    void release();
    bool createWithOpt(const QString &modelPath, const QString &device, int optLevel);
    // 从候选游标开始逐档建会话：成功即把游标推到下一档（供故障回退用）。
    bool openNextCandidate();
    // 两档会话构建。intraThreads / 关 CPU arena 的差异都收在 newOptions 里。
    bool buildCpuSession();
    bool buildDmlSession(const QString &modelPath, int adapterId);
    // 统一建 SessionOptions：图优化档 + intra-op 线程数 +（CPU 档）关 BFC arena。失败返回 nullptr。
    OrtSessionOptions *newOptions(int intraThreads, bool disableArena);
    // 查输入名 / 输出名 / 输入 dtype 与固定 H/W（一次查齐缓存，run 时不再往返）。
    bool finishCreate();
    // 按候选序列降到下一档设备重建会话（GPU 推理中途失败时用）。无下一档 → false。
    bool demote();

    const OrtApi *api_ = nullptr;
    OrtEnv *env_ = nullptr;
    OrtSession *session_ = nullptr;
    OrtMemoryInfo *memInfo_ = nullptr;
    QString error_;                      // create 的报错（只在建会话时写，那时会话还没被共享）
    std::string inputName_;              // 第 0 个输入名（runMulti 用；runGeneric 自带名字）
    // create 时一次查齐全部输出名（切片式推理一次跑几百个 tile，原先每 tile 都走
    // SessionGetOutputCount + SessionGetOutputName + allocator 三连查，纯白付）
    std::vector<std::string> outputNames_;
    int inputDtype_ = kDtypeFloat;
    int inputH_ = 0;
    int inputW_ = 0;
    bool dml_ = false;
    QString gpuError_;                   // GPU 路径失败原因（回退 CPU 时留给界面看）
    // 建会话用的原始参数与候选序列：故障回退要按同一份模型/图优化档往下重建。
    QString modelPath_;
    int optLevel_ = 0;
    QStringList candidates_;
    int cursor_ = 0;
    QString usedDevice_ = QStringLiteral("CPU");
    QString usedEp_ = QStringLiteral("CPU");
};

} // namespace infer
