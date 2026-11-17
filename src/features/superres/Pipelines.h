#pragma once

#include "features/superres/SuperRes.h"

#include <QImage>
#include <QString>

#include <functional>

#include "features/superres/SuperResImg.h"

namespace superres {


struct Progress {
    std::function<bool(int, int)> tile;
};

std::vector<Plane> imageToPlanes(const QImage &image, bool bgr, double scale = 1.0);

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
    explicit Upscaler(const QString &modelFile, int scale, int tile = 256, int padding = 32,
                      const QString &device = "auto");
    bool ok() const { return ok_; }
    const QString &error() const { return error_; }
    bool run(const QImage &input, QImage &output, const Progress &progress, int &tiles);

private:
    OnnxSession *session_ = nullptr;   // unique_ptr 规避头文件依赖，见 .cpp
    QString error_;
    bool ok_ = false;
    int scale_ = 4;
    int tile_ = 256;
    int padding_ = 32;
};

bool removeBackground(const QString &modelPath, MattingKind kind, const QImage &input,
                      QImage &output, int threshold, const QString &device, QString &error,
                      const Progress &progress = {});

// 黑白照上色（三套口径见 SuperRes.h 的 ColorizeKind 注释）：灰度入 → ab 出，
// ab 双线性放大回原尺寸后与原图 L 合成，原清晰度不受模型工作分辨率拖累。
bool colorize(const QString &modelPath, ColorizeKind kind, const QImage &input, QImage &output,
              const QString &device, QString &error);

struct FaceResult {
    QImage image;
    int faces = 0;
};
bool enhanceFaces(const QString &modelsDir, const QImage &input, FaceResult &result,
                  bool bgUpscale2x, const QString &device, const QString &upscaleModelFile,
                  const Progress &progress, QString &error);

// 证件照「自动倾斜矫正」的眼线角来源（原版 ASM 眼线的等效件）；points 空 = 没检到脸。
// 人脸三件套同口径强制 CPU（DirectML 上静默产出错误结果，见 enhanceFaces 内注）。
struct FaceLandmarks {
    std::vector<std::array<double, 2>> points;
};
bool detectFaceLandmarks(const QString &modelsDir, const QImage &input,
                         FaceLandmarks &result, QString &error);

} // namespace superres
