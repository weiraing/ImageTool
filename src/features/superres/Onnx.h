#pragma once

#include <QString>
#include <vector>

struct OrtApi;
struct OrtEnv;
struct OrtSession;
struct OrtSessionOptions;
struct OrtMemoryInfo;
struct OrtValue;

namespace superres {

class OnnxSession
{
public:
    // 进程级初始化：加载 dll 并解析 OrtGetApiBase。失败时 lastError 给出原因。
    static bool loadRuntime(const QString &dllDir);
    static const QString &lastError();

    OnnxSession() = default;
    ~OnnxSession();
    OnnxSession(const OnnxSession &) = delete;
    OnnxSession &operator=(const OnnxSession &) = delete;

    // 创建会话。device: "cpu" 只用 CPU；其余先按 GpuAdapters 的候选序列试 DML（多显卡机器上
    // 会逐块试，见 dmlCandidates），全失败即回退 CPU。
    bool create(const QString &modelPath, const QString &device);
    bool ok() const { return session_ != nullptr; }
    const QString &error() const { return error_; }

    // 本次会话最终**真的**跑在 DML 上（create 成功但回退 CPU 时为 false）。
    // 界面用它探测「GPU 到底能不能用」：建一个 dml 会话再看这个标志。
    bool dmlActive() const { return dml_; }

    // GPU 路径失败的原因（dmlActive() 为 false 时才有内容）：
    // 追加 DML EP 失败 / 建会话失败（个别模型的图融合不上）。界面探测直接把它当 tooltip。
    const QString &dmlError() const { return dmlError_; }

    bool run(const std::vector<float> &input, const std::vector<int64_t> &shape,
             std::vector<float> &output);

    bool runMulti(const std::vector<float> &input, const std::vector<int64_t> &shape,
                  std::vector<std::vector<float>> &outputs);

    struct TensorDesc {
        std::string name;
        std::vector<int64_t> shape;
        int dtype = 1;
        const void *data = nullptr;
    };
    // wantOutputs 为空 = 取模型全部输出。每个输出都转成 float（整型输出逐元素转换）。
    // ⚠️ 只按需取输出：SAM 的 masks 11.8 MB，白拿 low_res_masks 会多拷一份。
    bool runGeneric(const std::vector<TensorDesc> &inputs,
                    const std::vector<std::string> &wantOutputs,
                    std::vector<std::vector<float>> &outputs);

private:
    void release();
    OrtEnv *env_ = nullptr;
    OrtSession *session_ = nullptr;
    OrtMemoryInfo *memInfo_ = nullptr;
    QString error_;
    std::string inputName_;
    std::string outputName_;
    int inputDtype_ = 1;
    bool dml_ = false;
    int dmlAdapterIndex_ = -1;
    QString dmlError_;                   // GPU 路径失败原因（回退 CPU 时留给界面看）
};

} // namespace superres
