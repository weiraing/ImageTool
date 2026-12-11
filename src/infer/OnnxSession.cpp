#include "infer/OnnxSession.h"

#include "infer/DevicePlan.h"
#include "infer/GpuAdapters.h"
#include "infer/OrtRuntime.h"
#include "infer/OrtTensor.h"

#include <QDir>
#include <QFileInfo>
#include <QString>

#include <thread>

#include "onnxruntime_c_api.h"

namespace infer {

namespace {

// 会话可能被多个线程共用（Pipelines 的会话缓存明确允许），run 的报错不能放成员上 ——
// 那会被并发读写，也会被别的线程一次成功的推理冲掉，所以按线程各记各的。
thread_local QString g_runError;

// 设备串 → 候选序列：本机显卡列表现取（带缓存，很便宜）。
QStringList candidatesFor(const QString &device)
{
    return deviceCandidates(gpuAdapters(), device);
}

void statusText(const OrtApi *api, OrtStatus *status, QString *error, const char *what)
{
    if (!status)
        return;
    if (error)
        *error = QStringLiteral("%1: %2")
                     .arg(QLatin1String(what), QLatin1String(api->GetErrorMessage(status)));
    api->ReleaseStatus(status);
}

void releaseValues(const OrtApi *api, const std::vector<OrtValue *> &values)
{
    for (OrtValue *v : values) {
        if (v)
            api->ReleaseValue(v);
    }
}

// "dml:<完整显卡名>" → DXGI 适配器序号（DirectML 的 device_id）。找不到 = -1。
int adapterIdOf(const QString &candidate)
{
    const QVector<GpuAdapter> &list = gpuAdapters();
    const int pos = adapterIndexByName(list, candidate.mid(4));
    return pos >= 0 ? list.at(pos).index : -1;
}

// 官方 FP16 档在 ORT_ENABLE_ALL 下融合崩（rank-0 fp16 常量 + LayerNorm），先失败再重试会
// heap corruption，所以直接 EXTENDED。Lite Matting 同为 fp16 权重的 Swin 图，一并走 EXTENDED。
int optLevelFor(const QString &modelPath)
{
    const QString name = QFileInfo(modelPath).fileName();
    if (name == QStringLiteral("bria-rmbg-2.0_fp16.onnx")
        || name == QStringLiteral("birefnet-lite-matting-fp16.onnx"))
        return ORT_ENABLE_EXTENDED;
    return ORT_ENABLE_ALL;
}

} // namespace

// ---- 进程级运行时（转调 OrtRuntime） ----

bool OnnxSession::loadRuntime(const QString &dllDir)
{
    return OrtRuntime::main().load(dllDir + QStringLiteral("/onnxruntime.dll"),
                                   QStringLiteral("onnxruntime.dll"));
}

QString OnnxSession::lastError()
{
    return OrtRuntime::main().error();
}

bool OnnxSession::prepareRuntime(const QString &dllDir)
{
    return loadRuntime(dllDir);
}

// ---- 生命周期 ----

OnnxSession::~OnnxSession()
{
    release();
    // env_ 是本实例私有的，release() 刻意不动它（同一实例换候选重建会话要用）；
    // 真正销毁才回收，否则界面探测 GPU 临时建的每个会话都漏一个 OrtEnv。
    if (env_) {
        api_->ReleaseEnv(env_);
        env_ = nullptr;
    }
}

void OnnxSession::release()
{
    if (api_) {
        if (memInfo_)
            api_->ReleaseMemoryInfo(memInfo_);
        if (session_)
            api_->ReleaseSession(session_);
    }
    memInfo_ = nullptr;
    session_ = nullptr;
    // 缓存与元数据都跟着会话走：重建会话必须重查，否则新会话会带着上一个模型的输入口径
    outputNames_.clear();
    inputName_.clear();
    inputDtype_ = kDtypeFloat;
    inputH_ = 0;
    inputW_ = 0;
}

QString OnnxSession::error() const
{
    // create 失败时对象上的报错更对症（这时 run 还没发生过）；否则是本线程最近一次 run 的报错
    return error_.isEmpty() ? g_runError : error_;
}

bool OnnxSession::create(const QString &modelPath, const QString &device)
{
    return createWithOpt(modelPath, device, optLevelFor(modelPath));
}

bool OnnxSession::createWithOpt(const QString &modelPath, const QString &device, int optLevel)
{
    modelPath_ = modelPath;
    optLevel_ = optLevel;
    candidates_ = candidatesFor(device);
    cursor_ = 0;
    return openNextCandidate();
}

// 逐档建会话。候选序列末尾恒为 "cpu"，所以「GPU 全部不可用」最终一定落到 CPU 上跑，
// 而不是把整次推理判死。
bool OnnxSession::openNextCandidate()
{
    error_.clear();
    dml_ = false;
    gpuError_.clear();
    QString firstFail;
    for (; cursor_ < candidates_.size(); ++cursor_) {
        const QString cand = candidates_.at(cursor_);
        const OrtApi *wantApi = OrtRuntime::main().api();
        if (!wantApi) {
            if (gpuError_.isEmpty())
                gpuError_ = OrtRuntime::main().error();
            if (firstFail.isEmpty())
                firstFail = gpuError_;
            continue;
        }
        release();
        api_ = wantApi;
        error_.clear();          // 每档各记各的：成功那档不该带着上一档的失败串

        if (!env_) {
            OrtStatus *st = api_->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "imtool", &env_);
            if (st) {
                statusText(api_, st, &error_, "CreateEnv");
                continue;
            }
        }

        bool built = false;
        if (cand == QStringLiteral("cpu")) {
            built = buildCpuSession();
        } else {
            const int adapterId = adapterIdOf(cand);
            // 点名的卡已经不在（换机 / BIOS 关核显）：这档直接跳过，交给后面的候选
            if (adapterId >= 0)
                built = buildDmlSession(modelPath_, adapterId);
        }
        if (!built) {
            if (firstFail.isEmpty())
                firstFail = error_;
            continue;
        }
        if (!finishCreate()) {
            if (firstFail.isEmpty())
                firstFail = error_;
            release();
            continue;
        }
        ++cursor_;                       // 下一档从更低的设备开始（故障回退用）
        reportDeviceUse(usedDevice_, usedEp_);
        return true;
    }
    if (error_.isEmpty())
        error_ = firstFail.isEmpty() ? QStringLiteral("没有可用的推理设备") : firstFail;
    return false;
}

OrtSessionOptions *OnnxSession::newOptions(int intraThreads, bool disableArena)
{
    OrtSessionOptions *opts = nullptr;
    OrtStatus *st = api_->CreateSessionOptions(&opts);
    if (st) {
        statusText(api_, st, &error_, "CreateSessionOptions");
        return nullptr;
    }
    st = api_->SetSessionGraphOptimizationLevel(opts,
                                                static_cast<GraphOptimizationLevel>(optLevel_));
    if (st)
        api_->ReleaseStatus(st);
    st = api_->SetIntraOpNumThreads(opts, intraThreads);
    if (st)
        api_->ReleaseStatus(st);
    if (disableArena) {
        // 禁用 CPU BFC arena：它只增不减，会把单次推理的激活峰值留成会话常驻内存
        //（实测 DDColor 一次推理后 arena 驻留 ~2.7GB，远大于权重本身）。会话跨运行缓存
        //（见 Pipelines.cpp 的 SessionCache），驻留必须收紧；偶发推理下逐次堆分配可忽略。
        // 关不掉只是少一层优化，照常建会话 —— 别把这条状态记进 error_。
        st = api_->DisableCpuMemArena(opts);
        if (st)
            api_->ReleaseStatus(st);
    }
    return opts;
}

bool OnnxSession::buildCpuSession()
{
    OrtSessionOptions *opts = newOptions(int(std::thread::hardware_concurrency()), true);
    if (!opts)
        return false;
    const std::wstring wide = QDir::toNativeSeparators(modelPath_).toStdWString();
    OrtStatus *st = api_->CreateSession(env_, wide.c_str(), opts, &session_);
    api_->ReleaseSessionOptions(opts);
    if (st) {
        statusText(api_, st, &error_, "CreateSession");
        session_ = nullptr;   // ORT 融合失败可能留下半初始化句柄，勿在 release 里释放
        return false;
    }
    usedDevice_ = QStringLiteral("CPU");
    usedEp_ = QStringLiteral("CPU");
    return true;
}

bool OnnxSession::buildDmlSession(const QString &modelPath, int adapterId)
{
    // 每块都用一份新的 SessionOptions：DML EP 追加失败后不能在原 options 上重试（二次追加返回同一条错）。
    OrtSessionOptions *opts = newOptions(1, false);   // GPU 路径下多线程无益
    if (!opts)
        return false;
    bool missing = false;
    OrtStatus *dmlSt = OrtRuntime::main().appendDml(opts, adapterId, &missing);
    if (missing) {
        error_ = QStringLiteral("onnxruntime.dll 缺少 DirectML EP 导出");
        api_->ReleaseSessionOptions(opts);
        return false;
    }
    if (dmlSt) {
        // 这块卡建不了 DML 设备（驱动缺失 / 软件适配器 / 显存不足）→ 换下一块
        if (gpuError_.isEmpty())
            gpuError_ = QStringLiteral("DirectML 适配器 %1：%2")
                            .arg(adapterId)
                            .arg(QLatin1String(api_->GetErrorMessage(dmlSt)));
        api_->ReleaseStatus(dmlSt);
        api_->ReleaseSessionOptions(opts);
        return false;
    }
    const std::wstring wide = QDir::toNativeSeparators(modelPath).toStdWString();
    OrtStatus *st = api_->CreateSession(env_, wide.c_str(), opts, &session_);
    api_->ReleaseSessionOptions(opts);
    if (st) {
        // 个别模型（如 DDColor 的 transformer 段）DML 图融合失败 → 换下一块 / 落 CPU
        if (gpuError_.isEmpty())
            gpuError_ = QLatin1String(api_->GetErrorMessage(st));
        api_->ReleaseStatus(st);
        session_ = nullptr;
        return false;
    }
    dml_ = true;
    usedEp_ = QStringLiteral("DirectML");
    usedDevice_ = adapterNameByIndex(gpuAdapters(), adapterId);
    return true;
}

bool OnnxSession::finishCreate()
{
    OrtAllocator *allocator = nullptr;
    OrtStatus *st = api_->GetAllocatorWithDefaultOptions(&allocator);
    if (st) {
        statusText(api_, st, &error_, "GetAllocatorWithDefaultOptions");
        return false;
    }

    // 第 0 个输入名只给 runMulti 用（单输入口径）；runGeneric 自带输入名
    char *name = nullptr;
    st = api_->SessionGetInputName(session_, 0, allocator, &name);
    if (st) {
        statusText(api_, st, &error_, "SessionGetInputName");
        return false;
    }
    inputName_ = name;
    api_->AllocatorFree(allocator, name);

    size_t outCount = 0;
    api_->SessionGetOutputCount(session_, &outCount);
    outputNames_.clear();
    outputNames_.reserve(outCount);
    for (size_t i = 0; i < outCount; ++i) {
        st = api_->SessionGetOutputName(session_, i, allocator, &name);
        if (st) {
            statusText(api_, st, &error_, "SessionGetOutputName");
            return false;
        }
        outputNames_.emplace_back(name);
        api_->AllocatorFree(allocator, name);
    }

    OrtTypeInfo *typeInfo = nullptr;
    st = api_->SessionGetInputTypeInfo(session_, 0, &typeInfo);
    if (st) {
        statusText(api_, st, &error_, "SessionGetInputTypeInfo");
        return false;
    }
    const OrtTensorTypeAndShapeInfo *tensorInfo = nullptr;
    st = api_->CastTypeInfoToTensorInfo(typeInfo, &tensorInfo);
    if (st || !tensorInfo) {
        statusText(api_, st, &error_, "CastTypeInfoToTensorInfo");
        if (typeInfo)
            api_->ReleaseTypeInfo(typeInfo);
        return false;
    }
    ONNXTensorElementDataType dtype = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
    api_->GetTensorElementType(tensorInfo, &dtype);
    inputDtype_ = int(dtype);
    inputH_ = 0;
    inputW_ = 0;
    {
        size_t dimCount = 0;
        api_->GetDimensionsCount(tensorInfo, &dimCount);
        std::vector<int64_t> inShape(dimCount);
        if (dimCount)
            api_->GetDimensions(tensorInfo, inShape.data(), dimCount);
        // 只认 NCHW 四维的固定 H/W（上色族的口径）；动态维或维数不符记 0，调用方走自家默认
        if (inShape.size() == 4 && inShape[2] > 0 && inShape[3] > 0) {
            inputH_ = int(inShape[2]);
            inputW_ = int(inShape[3]);
        }
    }
    api_->ReleaseTypeInfo(typeInfo);

    if (!memInfo_) {
        st = api_->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memInfo_);
        if (st) {
            statusText(api_, st, &error_, "CreateCpuMemoryInfo");
            return false;
        }
    }
    return true;
}

bool OnnxSession::demote()
{
    if (cursor_ >= candidates_.size())
        return false;
    return openNextCandidate();
}

// ---- 推理出口 ----

bool OnnxSession::run(const std::vector<float> &input, const std::vector<int64_t> &shape,
                      std::vector<float> &output)
{
    std::vector<std::vector<float>> outputs;
    if (!runMulti(input, shape, outputs) || outputs.empty())
        return false;
    output = std::move(outputs[0]);
    return true;
}

bool OnnxSession::runMulti(const std::vector<float> &input, const std::vector<int64_t> &shape,
                           std::vector<std::vector<float>> &outputs)
{
    QString &err = g_runError;
    err.clear();
    if (!session_) {
        err = QStringLiteral("session 未创建");
        return false;
    }

    const bool fp16 = (inputDtype_ == kDtypeFloat16);
    std::vector<uint16_t> halfData;
    const void *dataPtr = input.data();
    if (fp16) {
        halfData = halfEncode(input);
        dataPtr = halfData.data();
    }
    const size_t bytes = input.size() * (fp16 ? sizeof(uint16_t) : sizeof(float));

    OrtValue *inValue = nullptr;
    OrtStatus *st = api_->CreateTensorWithDataAsOrtValue(
        memInfo_, const_cast<void *>(dataPtr), bytes,
        const_cast<int64_t *>(shape.data()), shape.size(),
        ONNXTensorElementDataType(fp16 ? kDtypeFloat16 : kDtypeFloat), &inValue);
    if (st) {
        statusText(api_, st, &err, "CreateTensorWithDataAsOrtValue");
        return false;
    }

    std::vector<const char *> outNames;
    outNames.reserve(outputNames_.size());
    for (const std::string &s : outputNames_)
        outNames.push_back(s.c_str());
    std::vector<OrtValue *> outValues(outNames.size(), nullptr);
    const char *inNamePtr = inputName_.c_str();
    st = api_->Run(session_, nullptr, &inNamePtr, &inValue, 1,
                   outNames.data(), outNames.size(), outValues.data());
    api_->ReleaseValue(inValue);
    if (st) {
        statusText(api_, st, &err, "Run");
        releaseValues(api_, outValues);   // Run 失败时也可能有部分输出已就绪
        return false;
    }

    outputs.resize(outValues.size());
    bool ok = true;
    for (size_t i = 0; ok && i < outValues.size(); ++i) {
        QString why;
        ok = decodeOutput(api_, outValues[i], outputs[i], &why);
        if (!ok)
            err = why;
    }
    releaseValues(api_, outValues);
    if (!ok)
        outputs.clear();
    return ok;
}

std::vector<uint16_t> OnnxSession::halfEncode(const std::vector<float> &data)
{
    return infer::halfEncode(data);
}

bool OnnxSession::runGeneric(const std::vector<TensorDesc> &inputs,
                             const std::vector<std::string> &wantOutputs,
                             std::vector<std::vector<float>> &outputs)
{
    QString &err = g_runError;
    err.clear();
    if (!session_) {
        err = QStringLiteral("session 未创建");
        return false;
    }
    if (inputs.empty()) {
        err = QStringLiteral("runGeneric: 没有输入");
        return false;
    }

    std::vector<OrtValue *> inValues;
    std::vector<const char *> inNames;
    inValues.reserve(inputs.size());
    inNames.reserve(inputs.size());
    for (const TensorDesc &t : inputs) {
        const size_t bytes = elemCountForFeed(t.shape) * dtypeBytes(t.dtype);
        if (!t.data || bytes == 0) {
            err = QStringLiteral("runGeneric: 输入 %1 的 dtype/数据不合法")
                      .arg(QLatin1String(t.name.c_str()));
            releaseValues(api_, inValues);
            return false;
        }
        OrtValue *v = nullptr;
        OrtStatus *st = api_->CreateTensorWithDataAsOrtValue(
            memInfo_, const_cast<void *>(t.data), bytes,
            const_cast<int64_t *>(t.shape.data()), t.shape.size(),
            ONNXTensorElementDataType(t.dtype), &v);
        if (st) {
            statusText(api_, st, &err, "CreateTensorWithDataAsOrtValue");
            releaseValues(api_, inValues);
            return false;
        }
        inValues.push_back(v);
        inNames.push_back(t.name.c_str());
    }

    // 输出名：wantOutputs 为空 = 模型全部输出（用 create 时缓存的，不再重查一遍）
    const std::vector<std::string> nameStore = wantOutputs.empty() ? outputNames_ : wantOutputs;
    if (nameStore.empty()) {
        err = QStringLiteral("runGeneric: 模型没有输出");
        releaseValues(api_, inValues);
        return false;
    }
    std::vector<const char *> outNames;
    outNames.reserve(nameStore.size());
    for (const std::string &s : nameStore)
        outNames.push_back(s.c_str());

    std::vector<OrtValue *> outValues(outNames.size(), nullptr);
    OrtStatus *st = api_->Run(session_, nullptr, inNames.data(), inValues.data(), inValues.size(),
                              outNames.data(), outNames.size(), outValues.data());
    releaseValues(api_, inValues);
    if (st) {
        statusText(api_, st, &err, "Run");
        releaseValues(api_, outValues);
        return false;
    }

    outputs.resize(outValues.size());
    bool ok = true;
    for (size_t i = 0; ok && i < outValues.size(); ++i) {
        QString why;
        ok = decodeOutput(api_, outValues[i], outputs[i], &why);
        if (!ok)
            err = why;
    }
    releaseValues(api_, outValues);
    if (!ok)
        outputs.clear();
    return ok;
}

bool OnnxSession::runMultiWithFallback(const std::vector<float> &input,
                                       const std::vector<int64_t> &shape,
                                       std::vector<std::vector<float>> &outputs)
{
    if (runMulti(input, shape, outputs))
        return true;
    if (!gpuActive())
        return false;
    // 降档失败时 error_ 里是「降档也建不起来」的原因，比首次 Run 的报错更对症 —— 不必回写。
    if (!demote())
        return false;
    return runMulti(input, shape, outputs);
}

bool OnnxSession::runGenericWithFallback(const std::vector<TensorDesc> &inputs,
                                         const std::vector<std::string> &wantOutputs,
                                         std::vector<std::vector<float>> &outputs)
{
    if (runGeneric(inputs, wantOutputs, outputs))
        return true;
    if (!gpuActive())
        return false;
    if (!demote())
        return false;
    return runGeneric(inputs, wantOutputs, outputs);
}

} // namespace infer
