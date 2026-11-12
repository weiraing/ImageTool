#pragma once

#include <QImage>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QVector>

#include <memory>

namespace superres { class OnnxSession; }

namespace edit {

// 「智能笔」推理引擎 = MobileSAM 点提示分割（对齐原版 Sam.dll 配方：拉伸 1024×720、RGB、截断取整）。
// ⚠️⚠️ 永远只取 masks 第 0 片，不是 argmax(iou)；全部调用在同一个后台线程，本类不加锁。
class SamEngine
{
public:
    SamEngine();
    ~SamEngine();
    SamEngine(const SamEngine &) = delete;
    SamEngine &operator=(const SamEngine &) = delete;

    static constexpr int kModelW = 1024;
    static constexpr int kModelH = 720;

    // 加载 models/sam/ 下的两个 onnx。失败时 error() 给出原因。
    bool load(const QString &modelDir);
    bool ready() const;
    const QString &error() const { return error_; }

    // 给图像编码。**同步**跑一次编码器（本机 CPU 约 0.5 s），调用方负责放后台线程。
    // 同一张图（cacheKey 相同且尺寸一致）重复调用会直接复用上次的 embedding。
    bool setImage(const QImage &img);

    QImage segment(const QVector<QPoint> &pts, const QVector<int> &labels);

private:
    std::unique_ptr<superres::OnnxSession> enc_;
    std::unique_ptr<superres::OnnxSession> dec_;

    QSize srcSize_;
    qint64 srcKey_ = 0;
    float scaleX_ = 1.0f;        // 原图 x → 模型 x（= kModelW / W，与原版 ctx->0xc0 同义）
    float scaleY_ = 1.0f;        // 原图 y → 模型 y（= kModelH / H，与原版 ctx->0xc4 同义）

    std::vector<float> embedding_;

    QString error_;
};

} // namespace edit
