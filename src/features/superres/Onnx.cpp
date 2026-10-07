#include "features/superres/Onnx.h"

#include <QDir>
#include <QFileInfo>
#include <QString>

#include <windows.h>

#include <cstring>
#include <cmath>
#include <thread>

#include "onnxruntime_c_api.h"

namespace superres {

namespace {

const OrtApi *g_api = nullptr;
QString g_lastError;
HMODULE g_dll = nullptr;

// fp32 → fp16（IEEE half，round-to-nearest-even）
uint16_t floatToHalf(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    const uint16_t sign = uint16_t((bits >> 16) & 0x8000);
    const uint32_t expBits = (bits >> 23) & 0xFF;
    uint32_t mant = bits & 0x007FFFFF;
    int32_t exp;
    if (expBits == 0xFF) return uint16_t(sign | 0x7C00);   // inf/nan
    if (expBits == 0) {
        if (mant == 0) return sign;
        // 非规格化 float，本管线不会遇到；按最近可表示值处理
        exp = -25;
    } else {
        exp = int32_t(expBits) - 127 + 15;
    }
    if (exp >= 31) return uint16_t(sign | 0x7C00);         // 溢出 → inf
    if (exp <= 0) {                                        // 非规格化 half
        if (exp < -10) return sign;
        mant |= 0x00800000;
        const int shift = int(14 - exp);
        uint16_t half = uint16_t(mant >> shift);
        const uint32_t rem = mant & ((1u << shift) - 1);
        if (rem > (1u << (shift - 1)) || (rem == (1u << (shift - 1)) && (half & 1)))
            ++half;
        return uint16_t(sign | half);
    }
    uint16_t half = uint16_t(sign | (uint32_t(exp) << 10) | (mant >> 13));
    const uint32_t rem = mant & 0x1FFF;
    if (rem > 0x1000 || (rem == 0x1000 && (half & 1)))
        ++half;   // 舍入进位（本管线的量级下不会翻越指数边界）
    return half;
}

void ortStatusCheck(OrtStatus *status, QString &error, const char *what)
{
    if (status) {
        const char *msg = g_api->GetErrorMessage(status);
        error = QStringLiteral("%1: %2").arg(QLatin1String(what), QLatin1String(msg));
        g_api->ReleaseStatus(status);
    }
}

} // namespace

bool OnnxSession::loadRuntime(const QString &dllDir)
{
    if (g_api)
        return true;
    const QString dll = dllDir + QStringLiteral("/onnxruntime.dll");
    if (!QFileInfo::exists(dll)) {
        g_lastError = QStringLiteral("找不到 %1").arg(dll);
        return false;
    }
    // 先显式带路径加载，之后依赖同目录的 DirectML.dll
    g_dll = ::LoadLibraryW(reinterpret_cast<const wchar_t *>(
        QDir::toNativeSeparators(dll).utf16()));
    if (!g_dll) {
        g_lastError = QStringLiteral("加载 onnxruntime.dll 失败（错误码 %1）").arg(::GetLastError());
        return false;
    }
    // ⚠️ GetProcAddress 返回 FARPROC（long long (*)()），直接 reinterpret_cast 到别的
    //    函数指针类型会触发 -Wcast-function-type；先过一道 void* 就干净了（惯用法）。
    auto getBase = reinterpret_cast<const OrtApiBase *(*)()>(
        reinterpret_cast<void *>(::GetProcAddress(g_dll, "OrtGetApiBase")));
    if (!getBase) {
        g_lastError = QStringLiteral("onnxruntime.dll 缺少 OrtGetApiBase 导出");
        return false;
    }
    g_api = getBase()->GetApi(ORT_API_VERSION);
    if (!g_api) {
        g_lastError = QStringLiteral("ONNX Runtime API 版本不匹配（需要 %1）").arg(ORT_API_VERSION);
        return false;
    }
    return true;
}

const QString &OnnxSession::lastError()
{
    if (g_lastError.isEmpty())
        g_lastError = QStringLiteral("onnxruntime.dll 尚未加载");
    return g_lastError;
}

OnnxSession::~OnnxSession()
{
    release();
    // env_ 是本实例私有的（见 create()），release() 里刻意不动它 ——
    // 那是给「同一实例换模型重建会话」用的。真正销毁时才回收，否则每 new 一个
    // OnnxSession（界面探测 GPU 就会临时建一个）都漏一个 OrtEnv。
    if (env_) {
        g_api->ReleaseEnv(env_);
        env_ = nullptr;
    }
}

void OnnxSession::release()
{
    if (memInfo_) g_api->ReleaseMemoryInfo(memInfo_);
    if (session_) g_api->ReleaseSession(session_);
    memInfo_ = nullptr;
    session_ = nullptr;
}

bool OnnxSession::create(const QString &modelPath, const QString &device)
{
    release();
    error_.clear();
    if (!g_api) {
        error_ = lastError();
        return false;
    }

    if (!env_) {
        OrtStatus *st = g_api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "superres", &env_);
        if (st) { ortStatusCheck(st, error_, "CreateEnv"); return false; }
    }

    OrtSessionOptions *opts = nullptr;
    OrtStatus *st = g_api->CreateSessionOptions(&opts);
    if (st) { ortStatusCheck(st, error_, "CreateSessionOptions"); return false; }
    g_api->SetIntraOpNumThreads(opts, 1);   // GPU 路径下多线程无益；CPU 模式瓶颈也不在切片外

    dml_ = false;
    if (device != QStringLiteral("cpu")) {
        auto appendDml = reinterpret_cast<OrtStatus *(*)(OrtSessionOptions *, int)>(
            reinterpret_cast<void *>(
                ::GetProcAddress(g_dll, "OrtSessionOptionsAppendExecutionProvider_DML")));
        if (appendDml) {
            OrtStatus *dmlSt = appendDml(opts, 0);
            if (dmlSt) {
                g_api->ReleaseStatus(dmlSt);   // 无 DML（核显驱动缺失等）→ 回退 CPU
                dml_ = false;
            } else {
                dml_ = true;
            }
        }
    }
    if (!dml_) {
        st = g_api->SetIntraOpNumThreads(opts, int(std::thread::hardware_concurrency()));
        if (st) g_api->ReleaseStatus(st);
    }

    const std::wstring wide = QDir::toNativeSeparators(modelPath).toStdWString();
    st = g_api->CreateSession(env_, wide.c_str(), opts, &session_);
    if (st && dml_) {
        // 个别模型（如 DDColor 的 transformer 段）DML 图融合失败 → 回退 CPU 重建
        g_api->ReleaseStatus(st);
        g_api->ReleaseSessionOptions(opts);
        dml_ = false;
        st = g_api->CreateSessionOptions(&opts);
        if (st) { ortStatusCheck(st, error_, "CreateSessionOptions"); return false; }
        g_api->SetIntraOpNumThreads(opts, int(std::thread::hardware_concurrency()));
        st = g_api->CreateSession(env_, wide.c_str(), opts, &session_);
    }
    g_api->ReleaseSessionOptions(opts);
    if (st) { ortStatusCheck(st, error_, "CreateSession"); return false; }

    // 输入输出名（session 持有字符串本体，这里拷贝）
    size_t count = 0;
    g_api->SessionGetInputCount(session_, &count);
    {
        OrtAllocator *allocator = nullptr;
        st = g_api->GetAllocatorWithDefaultOptions(&allocator);
        if (st) { ortStatusCheck(st, error_, "GetAllocatorWithDefaultOptions"); return false; }
        char *name = nullptr;
        st = g_api->SessionGetInputName(session_, 0, allocator, &name);
        if (st) { ortStatusCheck(st, error_, "SessionGetInputName"); return false; }
        inputName_ = name;
        g_api->AllocatorFree(allocator, name);
        st = g_api->SessionGetOutputName(session_, 0, allocator, &name);
        if (st) { ortStatusCheck(st, error_, "SessionGetOutputName"); return false; }
        outputName_ = name;
        g_api->AllocatorFree(allocator, name);

        OrtTypeInfo *typeInfo = nullptr;
        st = g_api->SessionGetInputTypeInfo(session_, 0, &typeInfo);
        if (st) { ortStatusCheck(st, error_, "SessionGetInputTypeInfo"); return false; }
        const OrtTensorTypeAndShapeInfo *tensorInfo = nullptr;
        st = g_api->CastTypeInfoToTensorInfo(typeInfo, &tensorInfo);
        if (st || !tensorInfo) { ortStatusCheck(st, error_, "CastTypeInfoToTensorInfo"); if (typeInfo) g_api->ReleaseTypeInfo(typeInfo); return false; }
        ONNXTensorElementDataType dtype = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
        g_api->GetTensorElementType(tensorInfo, &dtype);
        inputDtype_ = int(dtype);
        g_api->ReleaseTypeInfo(typeInfo);
    }

    if (!memInfo_) {
        st = g_api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memInfo_);
        if (st) { ortStatusCheck(st, error_, "CreateCpuMemoryInfo"); return false; }
    }
    return true;
}

int OnnxSession::inputDtype() const
{
    return inputDtype_;
}

std::vector<int64_t> OnnxSession::inputShape() const
{
    std::vector<int64_t> shape;
    OrtTypeInfo *typeInfo = nullptr;
    if (g_api->SessionGetInputTypeInfo(session_, 0, &typeInfo) != nullptr || !typeInfo)
        return shape;
    const OrtTensorTypeAndShapeInfo *tensorInfo = nullptr;
    if (g_api->CastTypeInfoToTensorInfo(typeInfo, &tensorInfo) == nullptr && tensorInfo) {
        size_t dimCount = 0;
        g_api->GetDimensionsCount(tensorInfo, &dimCount);
        shape.resize(dimCount);
        g_api->GetDimensions(tensorInfo, shape.data(), dimCount);
    }
    g_api->ReleaseTypeInfo(typeInfo);
    return shape;
}

bool OnnxSession::run(const std::vector<float> &input, const std::vector<int64_t> &shape,
                      std::vector<float> &output)
{
    std::vector<std::vector<float>> outputs;
    if (!runMulti(input, shape, outputs))
        return false;
    output = std::move(outputs[0]);
    return true;
}

bool OnnxSession::runMulti(const std::vector<float> &input, const std::vector<int64_t> &shape,
                           std::vector<std::vector<float>> &outputs)
{
    error_.clear();
    if (!session_) {
        error_ = QStringLiteral("session 未创建");
        return false;
    }

    const bool fp16 = inputDtype_ == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
    const size_t elemCount = input.size();
    const size_t bytes = elemCount * (fp16 ? sizeof(uint16_t) : sizeof(float));

    std::vector<uint16_t> halfData;
    const void *dataPtr = nullptr;
    if (fp16) {
        halfData.resize(elemCount);
        for (size_t i = 0; i < elemCount; ++i)
            halfData[i] = floatToHalf(input[i]);
        dataPtr = halfData.data();
    } else {
        dataPtr = input.data();
    }

    OrtValue *inValue = nullptr;
    OrtStatus *st = g_api->CreateTensorWithDataAsOrtValue(
        memInfo_, const_cast<void *>(dataPtr), bytes,
        const_cast<int64_t *>(shape.data()), shape.size(),
        ONNXTensorElementDataType(fp16 ? ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16
                                       : ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT),
        &inValue);
    if (st) { ortStatusCheck(st, error_, "CreateTensorWithDataAsOrtValue"); return false; }

    // 输出名列表（session 持有字符串本体）
    size_t outCount = 0;
    g_api->SessionGetOutputCount(session_, &outCount);
    OrtAllocator *allocator = nullptr;
    st = g_api->GetAllocatorWithDefaultOptions(&allocator);
    if (st) { ortStatusCheck(st, error_, "GetAllocatorWithDefaultOptions"); g_api->ReleaseValue(inValue); return false; }
    std::vector<const char *> outNames;
    std::vector<std::string> outNameStore;
    outNameStore.reserve(outCount);     // ⚠️ 预留：vector 增长会搬移 SSO 字符串，
    outNames.reserve(outCount);         //    早先取的 c_str() 会悬空（踩过）
    for (size_t i = 0; i < outCount; ++i) {
        char *name = nullptr;
        st = g_api->SessionGetOutputName(session_, i, allocator, &name);
        if (st) { ortStatusCheck(st, error_, "SessionGetOutputName"); g_api->ReleaseValue(inValue); return false; }
        outNameStore.push_back(name);
        g_api->AllocatorFree(allocator, name);
        outNames.push_back(outNameStore.back().c_str());
    }

    std::vector<OrtValue *> outValues(outCount, nullptr);
    const char *inNamePtr = inputName_.c_str();
    st = g_api->Run(session_, nullptr, &inNamePtr, &inValue, 1,
                    outNames.data(), outCount, outValues.data());
    g_api->ReleaseValue(inValue);
    if (st) { ortStatusCheck(st, error_, "Run"); return false; }

    outputs.resize(outCount);
    for (size_t i = 0; i < outCount; ++i) {
        OrtTensorTypeAndShapeInfo *outInfo = nullptr;
        st = g_api->GetTensorTypeAndShape(outValues[i], &outInfo);
        if (st) { ortStatusCheck(st, error_, "GetTensorTypeAndShape"); g_api->ReleaseValue(outValues[i]); return false; }
        size_t dimCount = 0;
        g_api->GetDimensionsCount(outInfo, &dimCount);
        std::vector<int64_t> outShape(dimCount);
        g_api->GetDimensions(outInfo, outShape.data(), dimCount);
        ONNXTensorElementDataType outType = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
        g_api->GetTensorElementType(outInfo, &outType);
        g_api->ReleaseTensorTypeAndShapeInfo(outInfo);

        size_t outElems = 1;
        for (int64_t d : outShape) outElems *= size_t(d);

        float *outData = nullptr;
        if (outType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            st = g_api->GetTensorMutableData(outValues[i], reinterpret_cast<void **>(&outData));
            if (st) { ortStatusCheck(st, error_, "GetTensorMutableData"); g_api->ReleaseValue(outValues[i]); return false; }
            outputs[i].assign(outData, outData + outElems);
        } else if (outType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
            uint16_t *half = nullptr;
            st = g_api->GetTensorMutableData(outValues[i], reinterpret_cast<void **>(&half));
            if (st) { ortStatusCheck(st, error_, "GetTensorMutableData"); g_api->ReleaseValue(outValues[i]); return false; }
            outputs[i].resize(outElems);
            for (size_t k = 0; k < outElems; ++k) {
                const uint16_t h = half[k];
                const uint32_t sign = uint32_t(h & 0x8000) << 16;
                const uint32_t exp = (h >> 10) & 0x1F;
                const uint32_t mant = h & 0x3FF;
                uint32_t bits;
                if (exp == 0) {
                    if (mant == 0) bits = sign;
                    else {
                        uint32_t m = mant;
                        int e = -14;
                        while (!(m & 0x400)) { m <<= 1; --e; }
                        m &= 0x3FF;
                        const float v = std::ldexp(float(m | 0x400), e - 10);
                        bits = 0;
                        memcpy(&bits, &v, 4);
                        bits |= sign;
                    }
                } else if (exp == 0x1F) {
                    bits = sign | 0x7F800000 | (mant << 13);
                } else {
                    bits = sign | ((exp - 15 + 127) << 23) | (mant << 13);
                }
                float v;
                memcpy(&v, &bits, 4);
                outputs[i][k] = v;
            }
        } else {
            error_ = QStringLiteral("不支持的输出类型: %1").arg(int(outType));
            g_api->ReleaseValue(outValues[i]);
            return false;
        }
        g_api->ReleaseValue(outValues[i]);
    }
    return true;
}

} // namespace superres
