#pragma once

#include <QImage>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QVector>

#include <memory>

namespace infer { class OnnxSession; }

namespace edit {

// 「智能笔」推理引擎 = 点提示分割，两个后端按模型文件自动选择：
//   Sam2      —— models/sam/ 有 sam2_encoder.onnx + sam2_decoder.onnx（SAM 2.1 Hiera-tiny，
//                1024×1024 拉伸 + ImageNet 归一化，浮点坐标不取整，解码器出 256×256 logits）；
//   MobileSam —— 否则回落 mobile_sam_preprocess.onnx + mobile_sam.onnx
//                （对齐原版 Sam.dll 配方：拉伸 1024×720、RGB、截断取整）。
// ⚠️⚠️ 两个后端都永远只取 masks 第 0 片，不是 argmax(iou)；全部调用在同一个后台线程，本类不加锁。
class SamEngine
{
public:
    SamEngine();
    ~SamEngine();
    SamEngine(const SamEngine &) = delete;
    SamEngine &operator=(const SamEngine &) = delete;

    static constexpr int kModelW = 1024;
    static constexpr int kModelH = 720;
    static constexpr int kSam2Size = 1024;   // SAM2 输入是正方形 1024×1024

    // 加载 models/sam/ 下的两个 onnx（SAM2 优先，MobileSAM 回落）。失败时 error() 给出原因。
    bool load(const QString &modelDir);
    bool ready() const;
    const QString &error() const { return error_; }

    // 给图像编码。**同步**跑一次编码器（本机 CPU 约 0.5 s），调用方负责放后台线程。
    // 同一张图（cacheKey 相同且尺寸一致）重复调用会直接复用上次的 embedding。
    bool setImage(const QImage &img);

    QImage segment(const QVector<QPoint> &pts, const QVector<int> &labels);

    // 丢弃当前图的特征驻留（向量 swap 真还内存）；下次 setImage 会重编码。
    void releaseCache();
    // 连会话一起释放（切走编辑页时用）。模型目录不记在本类里 —— 下次点击时调用方
    // 照旧走 ready() 判空 → load(modelDir) 重建，交互路径不变。
    void releaseSessions();

private:
    enum class Backend { MobileSam, Sam2 };

    std::unique_ptr<infer::OnnxSession> enc_;
    std::unique_ptr<infer::OnnxSession> dec_;

    QSize srcSize_;
    qint64 srcKey_ = 0;
    float scaleX_ = 1.0f;        // 原图 x → 模型 x（= 模型边宽 / W，与原版 ctx->0xc0 同义）
    float scaleY_ = 1.0f;        // 原图 y → 模型 y（= 模型边高 / H，与原版 ctx->0xc4 同义）

    Backend backend_ = Backend::MobileSam;
    bool encFp16_ = false;              // 两段模型各自探测，fp16 图 I/O 也要 fp16
    bool decFp16_ = false;
    std::vector<float> embedding_;
    // SAM2 解码器还要吃两张高分辨率特征（MobileSAM 用不到）
    std::vector<float> highRes0_;
    std::vector<float> highRes1_;

    QString error_;
};

} // namespace edit
