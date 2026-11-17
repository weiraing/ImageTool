#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace superres {


// 处理模式（顺序即界面上拉框的顺序；值存 config/superres.ini）
enum class Mode {
    Upscale = 0,
    Matting,
    FaceEnhance,
    Colorize
};

struct ModelSpec {
    const char *key;
    const char *file;
    int scale;
};

QVector<ModelSpec> upscaleModels();
const ModelSpec &modelByKey(const QString &key);

Mode modeFromKey(const QString &key);

// 抠图模型的四套输入口径（rembg 各 session 的 predict 同此四分）：
//   U2Net        —— u2netp（u2net 系），320² 输入，ImageNet 均值方差归一
//   IsnetAnime   —— isnet-anime（二次元特化，白发白底线稿不丢），1024² 输入，仅 /255
//   IsnetGeneral —— isnet-general-use（通用照片），1024² 输入，(x-0.5)/1
//   BiRefNet     —— BiRefNet 全族 / bria-rmbg（rembg 托管的第三代），1024² 输入，ImageNet 归一
enum class MattingKind { U2Net, IsnetAnime, IsnetGeneral, BiRefNet };

struct MattingModelSpec {
    QString key;
    QString file;       // models/rembg/ 下文件名
    MattingKind kind;
};

// 抠图文件名 → 口径（白名单）：文件名可识别才返回 true，识别不了不进下拉（口径猜错=结果异常且无提示）。
bool mattingKindForFile(const QString &fileName, MattingKind &kind);

QVector<MattingModelSpec> mattingModels();
// 静态表之外的本地模型（modelsRoot/rembg/*.onnx 逐个走 mattingKindForFile 白名单），key 为 "u:<文件名>"。
QVector<MattingModelSpec> scanExtraMattingModels(const QString &modelsRoot);
MattingModelSpec mattingModelByKey(const QString &key);

// 上色模型的 3 套输入/输出口径（归一化均已烘焙进导出的 ONNX 图，输入按字面喂即可）：
//   Ddcolor  —— DDColor 全族，3 通道灰度 RGB [0,1]，输出两平面 ab；边长按会话输入定
//               （自家导出 512²、Qualcomm 官方导出 256²，动态尺寸回落 512²）
//   Zhang    —— Zhang SIGGRAPH17（经典上色，Makistos/colorize 重导出），256² 输入，
//               单通道 L [0,100]，输入名 "L"；SIGGRAPH17 导出多 hint_ab/hint_mask 两个
//               输入（无提示点时全零），输出 1×2×256² ab（Tanh×110 已烘焙）
//   Deoldify —— DeOldify artistic（老照片色彩浓郁），动态尺寸（须 16 的倍数，取 512²），
//               3 通道灰度 RGB [0,1]，输入名 "gray"，输出 1×3×H×W RGB [0,1]（转 Lab 取 ab）
enum class ColorizeKind { Ddcolor, Zhang, Deoldify };

struct ColorizeModelSpec {
    QString key;
    QString file;       // models/colorize/ 下文件名
    ColorizeKind kind;
};

// 上色文件名 → 口径（白名单）：文件名可识别才返回 true，识别不了不进下拉（口径猜错=结果异常且无提示）。
bool colorizeKindForFile(const QString &fileName, ColorizeKind &kind);

QVector<ColorizeModelSpec> colorizeModels();
// 静态表之外的本地模型（modelsRoot/colorize/*.onnx 逐个走 colorizeKindForFile 白名单），key 为 "u:<文件名>"。
QVector<ColorizeModelSpec> scanExtraColorizeModels(const QString &modelsRoot);
ColorizeModelSpec colorizeModelByKey(const QString &key);

struct Params {
    Mode mode = Mode::Upscale;
    QString modelKey = QStringLiteral("x4plus");
    QString mattingModelKey = QStringLiteral("anime");
    QString colorModelKey = QStringLiteral("ddcolor");
    bool enhanceBgUpscale = false;
    int passes = 1;
    bool mattingSoft = false;
    QString device = QStringLiteral("dml");
    int tile = 256;
    int padding = 32;
    QString suffix;
    int outputMode = 0;
    QString outputDir;
};

QString defaultSuffix(Mode mode);
QString effectiveSuffix(const Params &p);
QString outputPathFor(const Params &p, const QString &input);

struct EngineEnv {
    QString modelsRoot;
    QStringList missing;  // 非空 = 尚未就绪的原因（人类可读）
    bool ready() const { return missing.isEmpty(); }
};

QStringList defaultModelRoots();
EngineEnv detectEngine(const QString &modelsRoot);
QString modelFileFor(const EngineEnv &env, const QString &key);
QString mattingFileFor(const EngineEnv &env, const QString &key);
QString colorizeFileFor(const EngineEnv &env, const QString &key);

} // namespace superres
