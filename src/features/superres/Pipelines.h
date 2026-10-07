#pragma once

#include "features/superres/SuperRes.h"

#include <QImage>
#include <QSize>
#include <QString>

#include <functional>

#include "features/superres/SuperResImg.h"

namespace superres {

// 四条推理管线（对 QImage 进、QImage 出），是 Python 引擎四条管线的逐一移植：
//   upscale    切片超分（tile/padding/无缝拼接，见 docs/superres/02 §3）
//   matting    u2net 抠图 → 透明 PNG
//   colorize   DDColor 上色（Lab 管线）
//   face       GFPGAN 人像增强（检测→对齐→修复→解析掩膜贴回），可选背景超分
// 进度回调 progress(done, total)，取消由 canceled() 返回 true 时尽快中止。

struct Progress {
    std::function<bool(int, int)> tile;     // 返回 true = 已取消
};

// ---- 公共：读取 QImage 为三通道 float 平面（RGB 或 BGR，值域 0..1 或 0..255 由调用方定）----
std::vector<Plane> imageToPlanes(const QImage &image, bool bgr, double scale = 1.0);

// ---- 超分 ----
struct UpscaleResult {
    QImage image;
    int tiles = 0;
    double seconds = 0;
};
class OnnxSession;
class Upscaler
{
public:
    ~Upscaler();
    // modelFile: FP16 ONNX；scale: 2/4；tile/padding 同 Python 引擎默认
    explicit Upscaler(const QString &modelFile, int scale, int tile = 256, int padding = 32,
                      const QString &device = "auto");
    bool ok() const { return ok_; }
    const QString &error() const { return error_; }
    // canceled: 每完成一个 tile 查询一次；为真时立刻中止并返回 false
    bool run(const QImage &input, QImage &output, const Progress &progress, int &tiles);

private:
    OnnxSession *session_ = nullptr;   // unique_ptr 规避头文件依赖，见 .cpp
    QString error_;
    bool ok_ = false;
    int scale_ = 4;
    int tile_ = 256;
    int padding_ = 32;
};

// ---- 抠图 ----
bool removeBackground(const QString &u2netpPath, const QImage &input, QImage &output,
                      int threshold, const QString &device, QString &error,
                      const Progress &progress = {});

// ---- 上色 ----
bool colorize(const QString &ddcolorPath, const QImage &input, QImage &output,
              const QString &device, QString &error);

// ---- 人像增强 ----
struct FaceResult {
    QImage image;
    int faces = 0;
};
bool enhanceFaces(const QString &modelsDir, const QImage &input, FaceResult &result,
                  bool bgUpscale2x, const QString &device, const QString &upscaleModelFile,
                  const Progress &progress, QString &error);

} // namespace superres
