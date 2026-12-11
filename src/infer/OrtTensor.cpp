#include "infer/OrtTensor.h"

#include <cstring>
#include <cmath>

#include "onnxruntime_c_api.h"

namespace infer {

namespace {

void setError(QString *error, const QString &msg)
{
    if (error)
        *error = msg;
}

} // namespace

size_t dtypeBytes(int dtype)
{
    switch (dtype) {
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT32:  return 4;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16:  return 2;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT64:  return 8;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8:
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL:    return 1;
    default:                                    return 0;
    }
}

size_t elemCountForFeed(const std::vector<int64_t> &shape)
{
    size_t n = 1;
    for (int64_t d : shape)
        n *= size_t(d > 0 ? d : 1);
    return n;
}

bool elemCountForOutput(const std::vector<int64_t> &shape, size_t *count, QString *error)
{
    size_t n = 1;
    for (int64_t d : shape) {
        if (d <= 0) {
            setError(error, QStringLiteral("输出张量含动态维，无法确定元素数"));
            return false;
        }
        n *= size_t(d);
    }
    *count = n;
    return true;
}

uint16_t floatToHalf(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    const uint16_t sign = uint16_t((bits >> 16) & 0x8000);
    const uint32_t expBits = (bits >> 23) & 0xFF;
    uint32_t mant = bits & 0x007FFFFF;
    int32_t exp;
    if (expBits == 0xFF)
        return uint16_t(sign | 0x7C00 | (mant ? 0x0200 : 0));   // Inf / NaN（NaN 带上静默位，别变成 Inf）
    if (expBits == 0) {
        if (mant == 0)
            return sign;
        exp = -25;
    } else {
        exp = int32_t(expBits) - 127 + 15;
    }
    if (exp >= 31)
        return uint16_t(sign | 0x7C00);
    if (exp <= 0) {
        if (exp < -10)
            return sign;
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
            while (!(m & 0x400)) {
                m <<= 1;
                --e;
            }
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

std::vector<uint16_t> halfEncode(const std::vector<float> &data)
{
    std::vector<uint16_t> out(data.size());
    for (size_t i = 0; i < data.size(); ++i)
        out[i] = floatToHalf(data[i]);
    return out;
}

bool decodeOutput(const OrtApi *api, OrtValue *value, std::vector<float> &out, QString *error)
{
    OrtTensorTypeAndShapeInfo *info = nullptr;
    OrtStatus *st = api->GetTensorTypeAndShape(value, &info);
    if (st) {
        setError(error, QStringLiteral("GetTensorTypeAndShape: %1")
                            .arg(QLatin1String(api->GetErrorMessage(st))));
        api->ReleaseStatus(st);
        return false;
    }
    size_t dimCount = 0;
    api->GetDimensionsCount(info, &dimCount);
    std::vector<int64_t> shape(dimCount);
    if (dimCount)
        api->GetDimensions(info, shape.data(), dimCount);
    ONNXTensorElementDataType type = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
    api->GetTensorElementType(info, &type);
    api->ReleaseTensorTypeAndShapeInfo(info);

    size_t n = 0;
    if (!elemCountForOutput(shape, &n, error))
        return false;

    void *raw = nullptr;
    st = api->GetTensorMutableData(value, &raw);
    if (st) {
        setError(error, QStringLiteral("GetTensorMutableData: %1")
                            .arg(QLatin1String(api->GetErrorMessage(st))));
        api->ReleaseStatus(st);
        return false;
    }

    out.resize(n);
    switch (type) {
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT:
        memcpy(out.data(), raw, n * sizeof(float));
        return true;
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: {
        const uint16_t *p = static_cast<const uint16_t *>(raw);
        for (size_t i = 0; i < n; ++i)
            out[i] = halfToFloat(p[i]);
        return true;
    }
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8: {
        const uint8_t *p = static_cast<const uint8_t *>(raw);
        for (size_t i = 0; i < n; ++i)
            out[i] = float(p[i]);
        return true;
    }
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8: {
        const int8_t *p = static_cast<const int8_t *>(raw);
        for (size_t i = 0; i < n; ++i)
            out[i] = float(p[i]);
        return true;
    }
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32: {
        const int32_t *p = static_cast<const int32_t *>(raw);
        for (size_t i = 0; i < n; ++i)
            out[i] = float(p[i]);
        return true;
    }
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64: {
        const int64_t *p = static_cast<const int64_t *>(raw);
        for (size_t i = 0; i < n; ++i)
            out[i] = float(p[i]);
        return true;
    }
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE: {
        const double *p = static_cast<const double *>(raw);
        for (size_t i = 0; i < n; ++i)
            out[i] = float(p[i]);
        return true;
    }
    case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL: {
        const uint8_t *p = static_cast<const uint8_t *>(raw);
        for (size_t i = 0; i < n; ++i)
            out[i] = p[i] ? 1.0f : 0.0f;
        return true;
    }
    default:
        out.clear();
        setError(error, QStringLiteral("不支持的输出张量类型 %1").arg(int(type)));
        return false;
    }
}

} // namespace infer
