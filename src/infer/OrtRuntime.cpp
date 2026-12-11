#include "infer/OrtRuntime.h"

#include <QDir>
#include <QFileInfo>

#include <mutex>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

#include "onnxruntime_c_api.h"

namespace infer {

namespace {

// 加载与「改 DLL 搜索目录」共用同一把锁：后者是进程级状态，并发进来会互相踩。
std::mutex g_runtimeMutex;

// 搜索目录守卫（调用方已持 g_runtimeMutex）。
class ScopedDllDir
{
public:
    explicit ScopedDllDir(const QString &dir)
    {
        savedLen_ = ::GetDllDirectoryW(260, saved_);
        ::SetDllDirectoryW(reinterpret_cast<const wchar_t *>(
            QDir::toNativeSeparators(dir).utf16()));
    }
    ~ScopedDllDir() { ::SetDllDirectoryW(savedLen_ ? saved_ : nullptr); }
    ScopedDllDir(const ScopedDllDir &) = delete;
    ScopedDllDir &operator=(const ScopedDllDir &) = delete;

private:
    wchar_t saved_[260] = {};
    unsigned long savedLen_ = 0;
};

void *loadModule(const QString &dllPath)
{
    return ::LoadLibraryW(reinterpret_cast<const wchar_t *>(
        QDir::toNativeSeparators(dllPath).utf16()));
}

void *findSymbol(void *dll, const char *name)
{
    return dll ? reinterpret_cast<void *>(::GetProcAddress(static_cast<HMODULE>(dll), name))
               : nullptr;
}

} // namespace

OrtRuntime &OrtRuntime::main()
{
    static OrtRuntime rt;
    return rt;
}

bool OrtRuntime::load(const QString &dllPath, const QString &label)
{
    std::lock_guard<std::mutex> lock(g_runtimeMutex);
    if (api_)
        return true;
    label_ = label;
    if (!QFileInfo::exists(dllPath)) {
        error_ = QStringLiteral("找不到 %1").arg(dllPath);
        return false;
    }
    const QString dir = QFileInfo(dllPath).absolutePath();
    ScopedDllDir dirScope(dir);
    dll_ = loadModule(dllPath);
    if (!dll_) {
        error_ = QStringLiteral("加载 %1 失败（错误码 %2）").arg(label).arg(::GetLastError());
        return false;
    }
    using GetApiBaseFn = const OrtApiBase *(*)();
    auto getBase = reinterpret_cast<GetApiBaseFn>(findSymbol(dll_, "OrtGetApiBase"));
    if (!getBase) {
        error_ = QStringLiteral("%1 缺少 OrtGetApiBase 导出").arg(label);
        return false;
    }
    api_ = getBase()->GetApi(ORT_API_VERSION);
    if (!api_) {
        error_ = QStringLiteral("%1 的 ONNX Runtime API 版本不匹配（需要 %2）")
                     .arg(label).arg(ORT_API_VERSION);
        return false;
    }
    error_.clear();
    return true;
}

bool OrtRuntime::loaded() const
{
    std::lock_guard<std::mutex> lock(g_runtimeMutex);
    return api_ != nullptr;
}

QString OrtRuntime::error() const
{
    std::lock_guard<std::mutex> lock(g_runtimeMutex);
    if (!error_.isEmpty())
        return error_;
    return label_.isEmpty() ? QStringLiteral("运行时尚未加载")
                            : QStringLiteral("%1 尚未加载").arg(label_);
}

OrtStatus *OrtRuntime::appendDml(OrtSessionOptions *opts, int adapterId, bool *symbolMissing) const
{
    using AppendFn = OrtStatus *(*)(OrtSessionOptions *, int);
    auto fn = reinterpret_cast<AppendFn>(
        findSymbol(dll_, "OrtSessionOptionsAppendExecutionProvider_DML"));
    if (symbolMissing)
        *symbolMissing = (fn == nullptr);
    return fn ? fn(opts, adapterId) : nullptr;
}

} // namespace infer
