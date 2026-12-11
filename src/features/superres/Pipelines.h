#pragma once

#include "features/superres/SuperRes.h"

#include <QImage>
#include <QString>

#include <functional>
#include <memory>

#include "features/superres/SuperResImg.h"

namespace infer { class OnnxSession; }

namespace superres {


struct Progress {
    std::function<bool(int, int)> tile;
};

// 子段进度折算：把子管线的 0..total 映射进 [lo,hi]（父口径 0..100），
// 多段串联/递归回退时进度只增不退。
inline Progress subProgress(const Progress &parent, int lo, int hi)
{
    if (!parent.tile)
        return {};
    return Progress{[parent, lo, hi](int done, int total) {
        const double f = total > 0 ? double(done) / double(total) : 0.0;
        return parent.tile(lo + int(f * (hi - lo)), 100);
    }};
}

std::vector<Plane> imageToPlanes(const QImage &image, bool bgr, double scale = 1.0);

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
    // run 的两个并行内层（行间零依赖，经 runRows 摊到多核）：拆出来让 run 只留编排。
    // packTile：把一片 tile 从源图行直读打包成 CHW float；writeTile：预测平面就地 clamp 转 uchar 写回输出。
    void packTile(const QImage &rgb, bool src32, int stride,
                  int ty0, int tx0, int th, int tw, std::vector<float> &tileArr) const;
    void writeTile(const std::vector<float> &pred, QImage &result, int sh,
                   int x, int y, int padT, int padB, int padL, int padR, int th, int tw) const;

    std::unique_ptr<infer::OnnxSession> session_;   // 头里只有前向声明，析构留在 .cpp
    QString error_;
    bool ok_ = false;
    int scale_ = 4;
    int tile_ = 256;
    int padding_ = 32;
};

std::shared_ptr<Upscaler> acquireUpscaler(const QString &modelFile, int scale, int tile,
                                          int padding, const QString &device, bool *created,
                                          QString *error,
                                          const std::function<void(bool)> &onLoad = {});

bool removeBackground(const QString &modelPath, MattingKind kind, const QImage &input,
                      QImage &output, int threshold, const QString &device, QString &error,
                      const Progress &progress = {});

// 黑白照上色（两套口径见 SuperRes.h 的 ColorizeKind 注释）：灰度入 → ab 出，
// ab 双线性放大回原尺寸后与原图 L 合成，原清晰度不受模型工作分辨率拖累。
bool colorize(const QString &modelPath, ColorizeKind kind, const QImage &input, QImage &output,
              const QString &device, QString &error, const Progress &progress = {});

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

// 预热当前模式的会话（进页/改参数时在工作线程调），点运行时直接命中缓存。
void warmupModels(const EngineEnv &env, const Params &params, QString *error);

// 离开模块 / 一轮批处理结束时把空闲会话缓存整个放掉（正在用的 shared_ptr 不受影响）。
void releaseIdleSessions();
// 定时清扫：只丢超过空闲窗口的项，不打断正在跑的推理。
void sweepIdleSessions();
int cachedSessionCountForGate();
constexpr qint64 kSessionIdleTimeoutMs = 60 * 1000;

} // namespace superres
