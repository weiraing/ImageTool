#pragma once

// 张量口径层：元素类型宽度、形状元素数、fp16 编解码、OrtValue → float 数组的解码。
// 只做「字节与数值」的换算，不认识任何模型；推理出口（OnnxSession）与上层共用这一份。

#include <QString>

#include <cstdint>
#include <vector>

struct OrtApi;
struct OrtValue;

namespace infer {

// ONNXTensorElementDataType 的窄投影：上层不必 include 第三方 ORT 头就能填 TensorDesc。
constexpr int kDtypeFloat = 1;
constexpr int kDtypeUint8 = 2;
constexpr int kDtypeInt8 = 3;
constexpr int kDtypeInt32 = 6;
constexpr int kDtypeInt64 = 7;
constexpr int kDtypeFloat16 = 10;

// 单个元素的字节数；0 = 不支持的类型。
size_t dtypeBytes(int dtype);

// 喂入用：形状里的动态维（<=0）按 1 计（ORT 会按实际数据校验，这里只算字节数）。
size_t elemCountForFeed(const std::vector<int64_t> &shape);

// 输出用：动态维直接报错 —— size_t(-1) 乘进去会回绕，产出「尺寸错但成功」的结果。
bool elemCountForOutput(const std::vector<int64_t> &shape, size_t *count, QString *error);

uint16_t floatToHalf(float value);
float halfToFloat(uint16_t half);
std::vector<uint16_t> halfEncode(const std::vector<float> &data);

// OrtValue（CPU 内存，已 Run 出）→ float 数组。整型 / bool / fp16 逐元素转换。
// 动态维与不支持的类型都返回 false 并写 error，不产出半成品。
bool decodeOutput(const OrtApi *api, OrtValue *value, std::vector<float> &out, QString *error);

} // namespace infer
