#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace superres {

// 图像超分与增强：SuperImage 复刻模块的引擎侧定义（纯 C++，ONNX Runtime）。
//
// 推理由本模块内嵌完成（Pipelines.h）：切片超分 / 抠图 / 人像增强 / 上色，
// ONNX Runtime 通过 C API 从 exe 目录加载 onnxruntime.dll（DirectML EP）。
// 本文件只保留：模型清单、路径探测（modelsRoot）、输出路径推导。

// 处理模式（顺序即界面上拉框的顺序；值存 config/superres.ini）
enum class Mode {
    Upscale = 0,     // AI 超分放大
    Matting,         // 背景移除（抠图）
    FaceEnhance,     // 人像增强（GFPGAN）
    Colorize         // 黑白照上色（DDColor）
};

// 超分模型清单（key 存 ini；file 在 <modelsRoot>/onnx/ 下，均为 FP16 ONNX）。
// 下拉显示的文案在 SuperResPage::modelLabel()（key → tr），算法层不存中文。
struct ModelSpec {
    const char *key;
    const char *file;
    int scale;           // 放大倍数
};

QVector<ModelSpec> upscaleModels();
const ModelSpec &modelByKey(const QString &key);
Mode modeFromKey(const QString &key);   // "upscale"/"matting"/"face"/"color" → Mode

struct Params {
    Mode mode = Mode::Upscale;
    QString modelKey = QStringLiteral("x4plus");   // 超分模型（upscaleModels 的 key）
    bool colorLarge = true;                        // 上色模型：true=large(效果最好) false=tiny
    bool enhanceBgUpscale = false;                 // 人像增强时背景同步 2x 超分
    int passes = 1;                                // 超分遍数：2 = 二次放大至 16x（4x 模型跑两遍）
    bool mattingSoft = false;                      // 抠图边缘：false=二值化(默认) true=软边缘
    QString device = QStringLiteral("dml");        // dml(默认) | cpu（"auto" 是历史值，等同 dml）
    int tile = 256;                                // 切片尺寸
    int padding = 32;                              // 切片重叠：32 时切片结果与整图推理 p99=0
    QString suffix;                                // 输出文件名后缀；空 = defaultSuffix(mode)
    int outputMode = 0;                            // 0 = 源目录重命名（outputDir 忽略）1 = 指定路径
    QString outputDir;                             // 仅 outputMode == 1 时生效；空 = 与输入同目录
};

QString defaultSuffix(Mode mode);
QString effectiveSuffix(const Params &p);   // 16x 时超分默认后缀变为 _x16
QString outputPathFor(const Params &p, const QString &input);

// ---- 运行环境探测 ----
struct EngineEnv {
    QString modelsRoot;   // 模型目录（<仓库>/models 或 <exe>/data/superres/models）
    QStringList missing;  // 非空 = 尚未就绪的原因（人类可读）
    bool ready() const { return missing.isEmpty(); }
};

// 候选模型目录：可执行文件位置向上找两级 + 工作目录（开发/发布两种布局都能命中）
QStringList defaultModelRoots();
EngineEnv detectEngine(const QString &modelsRoot);
QString modelFileFor(const EngineEnv &env, const QString &key);

} // namespace superres
