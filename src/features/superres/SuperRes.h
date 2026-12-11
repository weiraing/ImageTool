#pragma once

#include <QImage>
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
    bool optional = false;   // 缺文件不算「引擎未就绪」，按需下载的扩展档
    int fixedInput = 0;      // 固定输入边长（0=动态）：界面提示用，实际以会话口径为准
};

QVector<ModelSpec> upscaleModels();
const ModelSpec &modelByKey(const QString &key);

Mode modeFromKey(const QString &key);

// 抠图模型的输入口径（与各模型官方预处理一一对应）：
//   U2Net        —— u2net / u2netp（u2net 系），320² 输入，ImageNet 均值方差归一
//   IsnetAnime   —— isnet-anime（二次元特化，白发白底线稿不丢），1024² 输入，仅 /255
//   IsnetGeneral —— isnet-general-use，1024² 拉伸，(x-0.5)/1
//   BiRefNet     —— BiRefNet 全族（rembg 托管第三代），1024² 输入，ImageNet 归一 + 外部 sigmoid
//   Rmbg2        —— bria-rmbg-2.0_fp16，1024² 输入，ImageNet 归一；图内末节点已 Sigmoid，勿二次 sigmoid
//   Toonout      —— BiRefNet-ToonOut（动画背景去除微调），1024² 输入，ImageNet 归一；图内末节点已 Sigmoid
//   Modnet       —— MODNet（官方人像抠图），长边 512、保比例并向下取 32 倍数；(x/255-0.5)/0.5，
//                   图内末节点已 Sigmoid；输出就是最终 alpha，勿再 min-max/sigmoid
//   Ben2         —— BEN2 Base（PramaLLC/BEN2，万物分割），1024² 拉伸，ImageNet 归一（同官方 BEN2.py）；
//                   fp16 权重混合图、输出 fp16（runMulti 已转 float），图内末节点已 Sigmoid，勿二次 sigmoid
enum class MattingKind { U2Net, IsnetAnime, IsnetGeneral, BiRefNet, Rmbg2, Toonout, Modnet, Ben2 };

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

// 上色模型的 2 套输入/输出口径（归一化均已烘焙进导出的 ONNX 图，输入按字面喂即可）：
//   Ddcolor  —— DDColor 全族，3 通道灰度 RGB [0,1]，输出两平面 ab；边长按会话输入定
//               （自家导出 512²、Qualcomm 官方导出 256²，动态尺寸回落 512²）
//   Deoldify —— DeOldify artistic（老照片色彩浓郁），动态尺寸（须 16 的倍数，取 512²），
//               3 通道灰度 RGB [0,1]，输入名 "gray"，输出 1×3×H×W RGB [0,1]（转 Lab 取 ab）
enum class ColorizeKind { Ddcolor, Deoldify };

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
    // 推理设备：auto = 独显 → 核显 → CPU（旧 ini 里的 "dml" 按 auto 解释，见 DevicePlan）。
    QString device = QStringLiteral("auto");
    int tile = 256;
    int padding = 32;
    int quality = 90;   // JPG 保存质量（抠图产物恒 PNG，不消费它）
};

// 产物命名真源：一律写在原图所在目录，文件名 = 原图名_功能.后缀。
// 功能段：超分带倍率（_x4/_x2/_x16，随模型倍数与「二次放大」走），其余沿用
// _cut（抠图）/ _enhanced（人像增强）/ _color（上色）；同名再落盘时后缀追加序号。
QString productSuffix(const Params &p);
QString productExt(const Params &p);   // ".jpg"；抠图产物带透明通道，恒 ".png"
QString outputPathFor(const Params &p, const QString &input);   // 已做过同名避让
bool saveProductImage(const Params &p, const QImage &img, const QString &path);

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
