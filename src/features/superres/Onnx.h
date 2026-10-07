#pragma once

#include <QString>
#include <QStringList>
#include <vector>

struct OrtApi;
struct OrtEnv;
struct OrtSession;
struct OrtSessionOptions;
struct OrtMemoryInfo;
struct OrtValue;

namespace superres {

// ONNX Runtime 的最小封装：运行时从 exe 目录加载 onnxruntime.dll，
// 只取 OrtGetApiBase 一个符号（C API 稳定 ABI，MinGW 下无需链接 MSVC 导入库），
// 其余全部走 OrtApi 结构体里的函数指针。
//
// 会话按 device 优先级创建：DML（DirectML，任意 DX12 GPU）→ CPU。
// 张量 I/O 统一转成 float：模型是 FP16（输入/输出 float16 位型）时由本类转换。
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

    // 创建会话。device: "auto"/"dml" → 先试 DML；"cpu" 只用 CPU。
    // ⚠️ "auto" 与 "dml" 走的是**同一条路**（DML 失败即内部回退 CPU），只是语义叫法不同。
    bool create(const QString &modelPath, const QString &device);
    bool ok() const { return session_ != nullptr; }
    const QString &error() const { return error_; }

    // 本次会话最终**真的**跑在 DML 上（create 成功但回退 CPU 时为 false）。
    // 界面用它探测「GPU 到底能不能用」：建一个 dml 会话再看这个标志。
    bool dmlActive() const { return dml_; }

    // 输入/输出元信息
    int inputDtype() const;          // ONNX_TENSOR_ELEMENT_DATA_TYPE_*
    std::vector<int64_t> inputShape() const;

    // 单输入单输出推理。inputShape 为 [N,C,H,W]（H/W 可为模型固定值）。
    // 输出拷贝为 fp32（模型 fp16 时逐元素转换）。
    bool run(const std::vector<float> &input, const std::vector<int64_t> &shape,
             std::vector<float> &output);

    // 单输入多输出版本（人脸检测模型：bbox/cls/landm 三个输出）
    bool runMulti(const std::vector<float> &input, const std::vector<int64_t> &shape,
                  std::vector<std::vector<float>> &outputs);

private:
    void release();
    OrtEnv *env_ = nullptr;              // 进程级共享，由首个会话创建
    OrtSession *session_ = nullptr;
    OrtMemoryInfo *memInfo_ = nullptr;
    QString error_;
    std::string inputName_;
    std::string outputName_;
    int inputDtype_ = 1;                 // FLOAT
    bool dml_ = false;
};

} // namespace superres
