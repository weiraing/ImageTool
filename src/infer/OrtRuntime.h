#pragma once

// ONNX Runtime 的 dll 句柄层：主 dll 的加载、OrtApi 与 DirectML EP 追加符号。
// 进程级单例，与会话无关。

#include <QString>

struct OrtApi;
struct OrtSessionOptions;
struct OrtStatus;

namespace infer {

class OrtRuntime
{
public:
    static OrtRuntime &main();     // onnxruntime.dll（NuGet DirectML 版），CPU / DML 都走它

    // 加载并解析 OrtGetApiBase。线程安全，重复调用只加载一次。
    bool load(const QString &dllPath, const QString &label);
    bool loaded() const;
    const OrtApi *api() const { return api_; }
    // 未加载时返回「<名字>尚未加载」，否则是最近一次加载失败的原因。
    QString error() const;

    // 追加 DirectML EP。*symbolMissing 置 true 表示 dll 里没有该导出（未加载也会如此）；
    // 否则返回 OrtStatus，Ok 时为 nullptr（调用方负责 ReleaseStatus）。
    // 这是唯一的 GetProcAddress 入口，别在别处再手转函数指针。
    OrtStatus *appendDml(OrtSessionOptions *opts, int adapterId, bool *symbolMissing) const;

private:
    OrtRuntime() = default;
    OrtRuntime(const OrtRuntime &) = delete;
    OrtRuntime &operator=(const OrtRuntime &) = delete;

    const OrtApi *api_ = nullptr;
    void *dll_ = nullptr;
    QString label_;
    QString error_;
};

} // namespace infer
