#include "features/superres/Onnx.h"

#include "features/superres/GpuAdapters.h"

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

uint16_t floatToHalf(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    const uint16_t sign = uint16_t((bits >> 16) & 0x8000);
    const uint32_t expBits = (bits >> 23) & 0xFF;
    uint32_t mant = bits & 0x007FFFFF;
    int32_t exp;
    if (expBits == 0xFF) return uint16_t(sign | 0x7C00);
    if (expBits == 0) {
        if (mant == 0) return sign;
        exp = -25;
    } else {
        exp = int32_t(expBits) - 127 + 15;
    }
    if (exp >= 31) return uint16_t(sign | 0x7C00);
    if (exp <= 0) {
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
    // env_ 是本实例私有的，release() 刻意不动它（同一实例换模型重建会话用）；
    // 真正销毁才回收，否则界面探测 GPU 临时建的每个会话都漏一个 OrtEnv。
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
    dml_ = false;
    dmlAdapterIndex_ = -1;
    dmlError_.clear();
    if (!g_api) {
        error_ = lastError();
        return false;
    }

    if (!env_) {
        OrtStatus *st = g_api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "superres", &env_);
        if (st) { ortStatusCheck(st, error_, "CreateEnv"); return false; }
    }

    const std::wstring wide = QDir::toNativeSeparators(modelPath).toStdWString();
    OrtStatus *st = nullptr;

    // 每块都用一份新的 SessionOptions：DML EP 追加失败后不能在原 options 上重试（二次追加返回同一条错）。
    // 顺序由 dmlCandidates 给：点名的只有一块；"dml" 是推荐那块 + 其余硬件适配器兜底。
    if (device != QStringLiteral("cpu")) {
        auto appendDml = reinterpret_cast<OrtStatus *(*)(OrtSessionOptions *, int)>(
            reinterpret_cast<void *>(
                ::GetProcAddress(g_dll, "OrtSessionOptionsAppendExecutionProvider_DML")));
        if (appendDml) {
            const QVector<int> candidates = dmlCandidates(device);
            for (int adapterId : candidates) {
                OrtSessionOptions *opts = nullptr;
                st = g_api->CreateSessionOptions(&opts);
                if (st) { ortStatusCheck(st, error_, "CreateSessionOptions"); return false; }
                g_api->SetIntraOpNumThreads(opts, 1);   // GPU 路径下多线程无益

                OrtStatus *dmlSt = appendDml(opts, adapterId);
                if (dmlSt) {
                    // 这块卡建不了 DML 设备（驱动缺失 / 软件适配器 / 显存不足）→ 换下一块
                    if (dmlError_.isEmpty())
                        dmlError_ = QStringLiteral("DirectML 适配器 %1：%2")
                                        .arg(adapterId)
                                        .arg(QLatin1String(g_api->GetErrorMessage(dmlSt)));
                    g_api->ReleaseStatus(dmlSt);
                    g_api->ReleaseSessionOptions(opts);
                    continue;
                }
                st = g_api->CreateSession(env_, wide.c_str(), opts, &session_);
                g_api->ReleaseSessionOptions(opts);
                if (st) {
                    // 个别模型（如 DDColor 的 transformer 段）DML 图融合失败 → 换下一块 / 落 CPU
                    if (dmlError_.isEmpty())
                        dmlError_ = QString::fromLatin1(g_api->GetErrorMessage(st));
                    g_api->ReleaseStatus(st);
                    session_ = nullptr;
                    continue;
                }
                dml_ = true;
                dmlAdapterIndex_ = adapterId;
                break;
            }
        }
    }

    if (!dml_) {
        OrtSessionOptions *opts = nullptr;
        st = g_api->CreateSessionOptions(&opts);
        if (st) { ortStatusCheck(st, error_, "CreateSessionOptions"); return false; }
        st = g_api->SetIntraOpNumThreads(opts, int(std::thread::hardware_concurrency()));
        if (st) g_api->ReleaseStatus(st);
        // 禁用 CPU BFC arena：它只增不减，会把单次推理的激活峰值留成会话常驻内存
        //（实测 DDColor 一次推理后 arena 驻留 ~2.7GB，远大于权重本身）。会话现在跨
        // 运行缓存（见 Pipelines.cpp 的 SessionCache），驻留必须收紧；偶发推理下
        // 逐次堆分配的性能损失可忽略（与 FillModel cpuRt 同口径）。
        st = g_api->DisableCpuMemArena(opts);
        if (st) ortStatusCheck(st, error_, "DisableCpuMemArena");
        st = g_api->CreateSession(env_, wide.c_str(), opts, &session_);
        g_api->ReleaseSessionOptions(opts);
        if (st) { ortStatusCheck(st, error_, "CreateSession"); return false; }
    }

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
        {
            size_t dimCount = 0;
            g_api->GetDimensionsCount(tensorInfo, &dimCount);
            std::vector<int64_t> inShape(dimCount);
            g_api->GetDimensions(tensorInfo, inShape.data(), dimCount);
            // 只认 NCHW 四维的固定 H/W（上色族的口径）；动态维或维数不符记 0，调用方走自家默认
            if (inShape.size() == 4 && inShape[2] > 0 && inShape[3] > 0) {
                inputH_ = int(inShape[2]);
                inputW_ = int(inShape[3]);
            }
        }
        g_api->ReleaseTypeInfo(typeInfo);
    }

    if (!memInfo_) {
        st = g_api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memInfo_);
        if (st) { ortStatusCheck(st, error_, "CreateCpuMemoryInfo"); return false; }
    }
    return true;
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

namespace {

// IEEE 754 half → float（runMulti / runGeneric 两个推理出口共用；含非规格化 / Inf / NaN）
float halfToFloat(uint16_t h)
{
    const uint32_t sign = uint32_t(h & 0x8000) << 16;
    const uint32_t exp = (h >> 10) & 0x1F;
    const uint32_t mant = h & 0x3FF;
    uint32_t bits;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            uint32_t m = mant;
            int e = -14;
            while (!(m & 0x400)) { m <<= 1; --e; }
            const float v = std::ldexp(float((m & 0x3FF) | 0x400), e - 10);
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
    return v;
}

} // namespace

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
    if (st) {
        ortStatusCheck(st, error_, "Run");
        // Run 失败时 outValues 里可能有部分已就绪的输出，一个都不能漏（GPU/设备内存）
        for (OrtValue *v : outValues)
            if (v)
                g_api->ReleaseValue(v);
        return false;
    }

    outputs.resize(outCount);
    for (size_t i = 0; i < outCount; ++i) {
        OrtTensorTypeAndShapeInfo *outInfo = nullptr;
        st = g_api->GetTensorTypeAndShape(outValues[i], &outInfo);
        if (st) {
            ortStatusCheck(st, error_, "GetTensorTypeAndShape");
            for (size_t k = i; k < outCount; ++k)
                if (outValues[k])
                    g_api->ReleaseValue(outValues[k]);
            return false;
        }
        size_t dimCount = 0;
        g_api->GetDimensionsCount(outInfo, &dimCount);
        std::vector<int64_t> outShape(dimCount);
        g_api->GetDimensions(outInfo, outShape.data(), dimCount);
        ONNXTensorElementDataType outType = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
        g_api->GetTensorElementType(outInfo, &outType);
        g_api->ReleaseTensorTypeAndShapeInfo(outInfo);

        // ⚠️ 动态维（-1）必须拒掉：size_t(-1) 乘进 outElems 会回绕，后面的 assign 按
        size_t outElems = 1;
        for (int64_t d : outShape) {
            if (d <= 0) {
                error_ = QStringLiteral("OnnxSession::runMulti: 输出张量含动态维，无法确定元素数");
                for (size_t k = i; k < outCount; ++k)
                    if (outValues[k])
                        g_api->ReleaseValue(outValues[k]);
                return false;
            }
            outElems *= size_t(d);
        }

        float *outData = nullptr;
        if (outType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            st = g_api->GetTensorMutableData(outValues[i], reinterpret_cast<void **>(&outData));
            if (st) {
                ortStatusCheck(st, error_, "GetTensorMutableData");
                for (size_t k = i; k < outCount; ++k)
                    if (outValues[k])
                        g_api->ReleaseValue(outValues[k]);
                return false;
            }
            outputs[i].assign(outData, outData + outElems);
        } else if (outType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
            uint16_t *half = nullptr;
            st = g_api->GetTensorMutableData(outValues[i], reinterpret_cast<void **>(&half));
            if (st) {
                ortStatusCheck(st, error_, "GetTensorMutableData");
                for (size_t k = i; k < outCount; ++k)
                    if (outValues[k])
                        g_api->ReleaseValue(outValues[k]);
                return false;
            }
            outputs[i].resize(outElems);
            for (size_t k = 0; k < outElems; ++k)
                outputs[i][k] = halfToFloat(half[k]);
        } else {
            error_ = QStringLiteral("不支持的输出类型: %1").arg(int(outType));
            for (size_t k = i; k < outCount; ++k)
                if (outValues[k])
                    g_api->ReleaseValue(outValues[k]);
            return false;
        }
        g_api->ReleaseValue(outValues[i]);
    }
    return true;
}


namespace {

size_t dtypeBytes(int dtype)
{
    switch (dtype) {
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT:   return 4;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: return 2;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE:  return 8;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64:   return 8;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32:   return 4;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16:   return 2;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL:    return 1;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16:  return 2;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT32:  return 4;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT64:  return 8;
    default:                                    return 0;
    }
}

size_t elemCountOf(const std::vector<int64_t> &shape)
{
    size_t n = 1;
    for (int64_t d : shape) n *= size_t(d > 0 ? d : 1);
    return n;
}

} // namespace

// fp16 常驻图的多输入喂入编码（runMulti 的自动转码逻辑抽出供 runGeneric 调用方复用）
std::vector<uint16_t> OnnxSession::halfEncode(const std::vector<float> &data)
{
    std::vector<uint16_t> out(data.size());
    for (size_t i = 0; i < data.size(); ++i)
        out[i] = floatToHalf(data[i]);
    return out;
}

bool OnnxSession::runGeneric(const std::vector<TensorDesc> &inputs,
                             const std::vector<std::string> &wantOutputs,
                             std::vector<std::vector<float>> &outputs)
{
    error_.clear();
    if (!session_) {
        error_ = QStringLiteral("session 未创建");
        return false;
    }
    if (inputs.empty()) {
        error_ = QStringLiteral("runGeneric: 没有输入");
        return false;
    }

    std::vector<OrtValue *> inValues;
    std::vector<const char *> inNames;
    inValues.reserve(inputs.size());
    inNames.reserve(inputs.size());
    bool ok = true;
    for (const TensorDesc &t : inputs) {
        const size_t bytes = elemCountOf(t.shape) * dtypeBytes(t.dtype);
        if (!t.data || bytes == 0) {
            error_ = QStringLiteral("runGeneric: 输入 %1 的 dtype/数据不合法")
                         .arg(QLatin1String(t.name.c_str()));
            ok = false;
            break;
        }
        OrtValue *v = nullptr;
        OrtStatus *st = g_api->CreateTensorWithDataAsOrtValue(
            memInfo_, const_cast<void *>(t.data), bytes,
            const_cast<int64_t *>(t.shape.data()), t.shape.size(),
            ONNXTensorElementDataType(t.dtype), &v);
        if (st) { ortStatusCheck(st, error_, "CreateTensorWithDataAsOrtValue"); ok = false; break; }
        inValues.push_back(v);
        inNames.push_back(t.name.c_str());
    }
    if (!ok) {
        for (OrtValue *v : inValues) g_api->ReleaseValue(v);
        return false;
    }

    std::vector<std::string> nameStore;
    std::vector<const char *> outNames;
    if (!wantOutputs.empty()) {
        nameStore = wantOutputs;
    } else {
        size_t outCount = 0;
        g_api->SessionGetOutputCount(session_, &outCount);
        OrtAllocator *allocator = nullptr;
        OrtStatus *st = g_api->GetAllocatorWithDefaultOptions(&allocator);
        if (st) { ortStatusCheck(st, error_, "GetAllocatorWithDefaultOptions"); ok = false; }
        nameStore.reserve(outCount);
        for (size_t i = 0; ok && i < outCount; ++i) {
            char *name = nullptr;
            st = g_api->SessionGetOutputName(session_, i, allocator, &name);
            if (st) { ortStatusCheck(st, error_, "SessionGetOutputName"); ok = false; break; }
            nameStore.push_back(name);
            g_api->AllocatorFree(allocator, name);
        }
    }
    if (!ok) {
        for (OrtValue *v : inValues) g_api->ReleaseValue(v);
        return false;
    }
    outNames.reserve(nameStore.size());
    for (const std::string &s : nameStore) outNames.push_back(s.c_str());

    std::vector<OrtValue *> outValues(outNames.size(), nullptr);
    OrtStatus *st = g_api->Run(session_, nullptr, inNames.data(), inValues.data(), inValues.size(),
                               outNames.data(), outNames.size(), outValues.data());
    for (OrtValue *v : inValues) g_api->ReleaseValue(v);
    if (st) { ortStatusCheck(st, error_, "Run"); return false; }

    outputs.resize(outValues.size());
    ok = true;
    for (size_t i = 0; ok && i < outValues.size(); ++i) {
        OrtTensorTypeAndShapeInfo *outInfo = nullptr;
        st = g_api->GetTensorTypeAndShape(outValues[i], &outInfo);
        if (st) { ortStatusCheck(st, error_, "GetTensorTypeAndShape"); ok = false; break; }
        size_t dimCount = 0;
        g_api->GetDimensionsCount(outInfo, &dimCount);
        std::vector<int64_t> outShape(dimCount);
        g_api->GetDimensions(outInfo, outShape.data(), dimCount);
        ONNXTensorElementDataType outType = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
        g_api->GetTensorElementType(outInfo, &outType);
        g_api->ReleaseTensorTypeAndShapeInfo(outInfo);

        const size_t n = elemCountOf(outShape);
        void *raw = nullptr;
        st = g_api->GetTensorMutableData(outValues[i], &raw);
        if (st) { ortStatusCheck(st, error_, "GetTensorMutableData"); ok = false; break; }
        std::vector<float> &dst = outputs[i];
        dst.resize(n);
        switch (outType) {
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT:
            memcpy(dst.data(), raw, n * sizeof(float));
            break;
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: {
            const uint16_t *h = static_cast<const uint16_t *>(raw);
            for (size_t k = 0; k < n; ++k)
                dst[k] = halfToFloat(h[k]);
            break;
        }
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8: {
            const uint8_t *p = static_cast<const uint8_t *>(raw);
            for (size_t k = 0; k < n; ++k) dst[k] = float(p[k]);
            break;
        }
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8: {
            const int8_t *p = static_cast<const int8_t *>(raw);
            for (size_t k = 0; k < n; ++k) dst[k] = float(p[k]);
            break;
        }
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32: {
            const int32_t *p = static_cast<const int32_t *>(raw);
            for (size_t k = 0; k < n; ++k) dst[k] = float(p[k]);
            break;
        }
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64: {
            const int64_t *p = static_cast<const int64_t *>(raw);
            for (size_t k = 0; k < n; ++k) dst[k] = float(p[k]);
            break;
        }
        case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL: {
            const uint8_t *p = static_cast<const uint8_t *>(raw);
            for (size_t k = 0; k < n; ++k) dst[k] = p[k] ? 1.0f : 0.0f;
            break;
        }
        default:
            error_ = QStringLiteral("runGeneric: 不支持的输出类型 %1").arg(int(outType));
            ok = false;
            break;
        }
    }
    for (OrtValue *v : outValues)
        if (v) g_api->ReleaseValue(v);
    return ok;
}

} // namespace superres
