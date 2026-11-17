#include "features/superres/SuperRes.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace superres {

QVector<ModelSpec> upscaleModels()
{
    return {
        { "x4plus",   "RealESRGAN_x4plus.onnx",          4 },
        { "x2plus",   "RealESRGAN_x2plus.onnx",          2 },
        { "anime6b",  "RealESRGAN_x4plus_anime_6B.onnx", 4 },
        { "general",  "realesr-general-x4v3.onnx",       4 },
    };
}

const ModelSpec &modelByKey(const QString &key)
{
    static const QVector<ModelSpec> fallback = upscaleModels();
    for (const ModelSpec &m : fallback)
        if (key == QLatin1String(m.key))
            return m;
    return fallback.first();
}

// 背景移除可选模型（顺序即界面下拉顺序；key 存 config/superres.ini）。
// 全部落在 models/rembg/ 下（rembg = 抠图模型族，均由 danielgatis/rembg 托管）；默认 anime —— 白底白发的二次元图是通用模型的盲区。
// BiRefNet 两档为 FP16 常驻产物（下载脚本 FP32 下载→转 FP16→删原件）：FP32 原件在 8GB 级 GPU 上 DirectML 必 OOM。
// 静态表之外，用户可自行把 rembg releases 的独立抠图模型下载到 rembg/ 目录，由 scanExtraMattingModels 扫描并入下拉。
QVector<MattingModelSpec> mattingModels()
{
    return {
        { QStringLiteral("anime"),   QStringLiteral("isnet-anime.onnx"),       MattingKind::IsnetAnime },
        { QStringLiteral("general"), QStringLiteral("isnet-general-use.onnx"), MattingKind::IsnetGeneral },
        { QStringLiteral("light"),   QStringLiteral("u2netp.onnx"),            MattingKind::U2Net },
        { QStringLiteral("birefnet"),      QStringLiteral("BiRefNet-general-epoch_244_fp16.onnx"),           MattingKind::BiRefNet },
        { QStringLiteral("birefnet-tiny"), QStringLiteral("BiRefNet-general-bb_swin_v1_tiny-epoch_232_fp16.onnx"), MattingKind::BiRefNet },
    };
}

// 文件名 → 口径白名单（小写匹配，与 rembg 各 session 的预处理一一对应）：
//   u2net* / silueta*                    → U2Net（320² ImageNet）
//   *isnet-anime*                        → IsnetAnime（1024² 仅 /255）
//   *isnet*                              → IsnetGeneral（1024² (x-0.5)/1）
//   *birefnet* / bria*                   → BiRefNet（1024² ImageNet）
bool mattingKindForFile(const QString &fileName, MattingKind &kind)
{
    const QString n = fileName.toLower();
    if (n.startsWith(QLatin1String("u2net")) || n.startsWith(QLatin1String("silueta")))
        kind = MattingKind::U2Net;
    else if (n.contains(QLatin1String("isnet-anime")))
        kind = MattingKind::IsnetAnime;
    else if (n.contains(QLatin1String("isnet")))
        kind = MattingKind::IsnetGeneral;
    else if (n.contains(QLatin1String("birefnet")) || n.startsWith(QLatin1String("bria")))
        kind = MattingKind::BiRefNet;
    else
        return false;
    return true;
}

QVector<MattingModelSpec> scanExtraMattingModels(const QString &modelsRoot)
{
    QVector<MattingModelSpec> extras;
    const QFileInfoList onnx = QDir(modelsRoot + QStringLiteral("/rembg"))
                                   .entryInfoList({ QStringLiteral("*.onnx") }, QDir::Files, QDir::Name);
    for (const QFileInfo &fi : onnx) {
        MattingKind kind;
        if (!mattingKindForFile(fi.fileName(), kind))
            continue;   // 严格白名单：口径识别不了的模型不进下拉
        const auto statics = mattingModels();
        bool known = false;
        for (const MattingModelSpec &m : statics)
            known |= fi.fileName() == m.file;
        if (known)
            continue;
        extras.append({ QStringLiteral("u:") + fi.fileName(), fi.fileName(), kind });
    }
    return extras;
}

MattingModelSpec mattingModelByKey(const QString &key)
{
    const auto fallback = mattingModels();
    for (const MattingModelSpec &m : fallback)
        if (key == m.key)
            return m;
    if (key.startsWith(QLatin1String("u:"))) {
        const QString file = key.mid(2);
        MattingKind kind;
        if (mattingKindForFile(file, kind))
            return { key, file, kind };
    }
    return fallback.first();   // 未知 key（模型已被删等）静默回退到 anime
}

// 黑白上色可选模型（顺序即界面下拉顺序；key 存 config/superres.ini）。全部落在 models/colorize/ 下
//（目录名 colorize 即上色家族总称）。默认 ddcolor —— 效果细腻。
// ddcolor/tiny/deoldify/zhang 为 FP16 常驻产物（下载脚本 FP32 下载→转 FP16→删原件）；
// ddcolor-qcom 是 Qualcomm 官方 ONNX 导出（wavespeed/image-colorizer 转载，去 fp16 化为纯 fp32
// 常驻 —— 该导出的 fp16 体在 DML 上系统性绿移、CPU 上又踩 ORT LayerNorm 融合 bug，只有纯
// fp32 双 EP 数值一致），256² 输入比默认档 512² 快得多，见 inferGray 的会话边长自适应。
// 静态表之外，用户可自行把 Makistos/colorize models-v1 等来源的独立上色模型丢进 colorize/ 目录，
// 由 scanExtraColorizeModels 扫描并入下拉。
QVector<ColorizeModelSpec> colorizeModels()
{
    return {
        { QStringLiteral("ddcolor"),      QStringLiteral("ddcolor_modelscope.onnx"),    ColorizeKind::Ddcolor },
        { QStringLiteral("ddcolor-tiny"), QStringLiteral("ddcolor_tiny.onnx"),         ColorizeKind::Ddcolor },
        { QStringLiteral("ddcolor-qcom"), QStringLiteral("ddcolor_qcom_fp32.onnx"),    ColorizeKind::Ddcolor },
        { QStringLiteral("deoldify"),     QStringLiteral("deoldify_artistic_fp16.onnx"), ColorizeKind::Deoldify },
        { QStringLiteral("zhang"),        QStringLiteral("zhang_siggraph17_fp16.onnx"), ColorizeKind::Zhang },
    };
}

// 文件名 → 口径白名单（小写匹配，与三套预处理口径一一对应）：
//   *ddcolor*          → Ddcolor（512² 3 通道灰度 RGB）
//   *siggraph* / *eccv16* / zhang* → Zhang（256² 单通道 L，SIGGRAPH17 带 hint 输入）
//   *deoldify*         → Deoldify（动态尺寸 3 通道灰度 RGB）
bool colorizeKindForFile(const QString &fileName, ColorizeKind &kind)
{
    const QString n = fileName.toLower();
    if (n.contains(QLatin1String("ddcolor")))
        kind = ColorizeKind::Ddcolor;
    else if (n.contains(QLatin1String("deoldify")))
        kind = ColorizeKind::Deoldify;
    else if (n.contains(QLatin1String("siggraph")) || n.contains(QLatin1String("eccv16"))
             || n.startsWith(QLatin1String("zhang")))
        kind = ColorizeKind::Zhang;
    else
        return false;
    return true;
}

QVector<ColorizeModelSpec> scanExtraColorizeModels(const QString &modelsRoot)
{
    QVector<ColorizeModelSpec> extras;
    const QFileInfoList onnx = QDir(modelsRoot + QStringLiteral("/colorize"))
                                   .entryInfoList({ QStringLiteral("*.onnx") }, QDir::Files, QDir::Name);
    for (const QFileInfo &fi : onnx) {
        ColorizeKind kind;
        if (!colorizeKindForFile(fi.fileName(), kind))
            continue;   // 严格白名单：口径识别不了的模型不进下拉
        const auto statics = colorizeModels();
        bool known = false;
        for (const ColorizeModelSpec &m : statics)
            known |= fi.fileName() == m.file;
        if (known)
            continue;
        extras.append({ QStringLiteral("u:") + fi.fileName(), fi.fileName(), kind });
    }
    return extras;
}

ColorizeModelSpec colorizeModelByKey(const QString &key)
{
    const auto fallback = colorizeModels();
    for (const ColorizeModelSpec &m : fallback)
        if (key == m.key)
            return m;
    // 旧版 ini 存的是布尔档 "large"/"tiny"（colorModel 曾是 large/tiny 两项下拉），迁到新 key
    if (key == QLatin1String("large"))
        return fallback.first();
    if (key == QLatin1String("tiny")) {
        for (const ColorizeModelSpec &m : fallback)
            if (m.key == QLatin1String("ddcolor-tiny"))
                return m;
    }
    if (key.startsWith(QLatin1String("u:"))) {
        const QString file = key.mid(2);
        ColorizeKind kind;
        if (colorizeKindForFile(file, kind))
            return { key, file, kind };
    }
    return fallback.first();   // 未知 key（模型已被删等）静默回退到 ddcolor
}

Mode modeFromKey(const QString &key)
{
    if (key == QLatin1String("matting")) return Mode::Matting;
    if (key == QLatin1String("face"))    return Mode::FaceEnhance;
    if (key == QLatin1String("color"))   return Mode::Colorize;
    return Mode::Upscale;
}

QString defaultSuffix(Mode mode)
{
    switch (mode) {
    case Mode::Upscale:     return QStringLiteral("_x4");
    case Mode::Matting:     return QStringLiteral("_cut");
    case Mode::FaceEnhance: return QStringLiteral("_enhanced");
    case Mode::Colorize:    return QStringLiteral("_color");
    }
    return QStringLiteral("_out");
}

QString effectiveSuffix(const Params &p)
{
    if (p.mode == Mode::Upscale && p.passes >= 2)
        return QStringLiteral("_x16");
    return defaultSuffix(p.mode);
}

QString outputPathFor(const Params &p, const QString &input)
{
    QFileInfo fi(input);
    const QString suffix = p.suffix.isEmpty() ? effectiveSuffix(p) : p.suffix;
    const QString dir = (p.outputMode == 0 || p.outputDir.isEmpty())
                            ? fi.absolutePath() : p.outputDir;
    return dir + QLatin1Char('/') + fi.completeBaseName() + suffix + QStringLiteral(".png");
}

QStringList defaultModelRoots()
{
    const QString exeDir = QCoreApplication::applicationDirPath();
    return {
        exeDir + QStringLiteral("/data/superres/models"),
        exeDir + QStringLiteral("/../models"),
        exeDir + QStringLiteral("/../../models"),
        QDir::currentPath() + QStringLiteral("/models"),
    };
}

EngineEnv detectEngine(const QString &modelsRoot)
{
    EngineEnv env;
    env.modelsRoot = QDir::cleanPath(modelsRoot);

    const QString exeDir = QCoreApplication::applicationDirPath();
    if (!QFileInfo::exists(exeDir + QStringLiteral("/onnxruntime.dll"))
        || !QFileInfo::exists(exeDir + QStringLiteral("/DirectML.dll")))
        env.missing << "缺少 onnxruntime.dll / DirectML.dll（应在程序目录内）";

    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/rembg/isnet-anime.onnx")))
        env.missing << "缺少抠图模型 models/rembg/isnet-anime.onnx";
    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/face/GFPGANv1.4.onnx")))
        env.missing << "缺少人像增强模型 models/face/GFPGANv1.4.onnx";
    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/face/parsing_parsenet.onnx")))
        env.missing << "缺少人脸解析模型 models/face/parsing_parsenet.onnx";
    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/face/detection_Resnet50_Final.onnx")))
        env.missing << "缺少人脸检测模型 models/face/detection_Resnet50_Final.onnx";
    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/colorize/ddcolor_modelscope.onnx")))
        env.missing << "缺少上色模型 models/colorize/ddcolor_modelscope.onnx";
    const auto models = upscaleModels();
    for (const ModelSpec &m : models)
        if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/upscale/") + QLatin1String(m.file)))
            env.missing << QString::fromUtf8("缺少超分模型 models/upscale/%1").arg(QLatin1String(m.file));

    return env;
}

QString modelFileFor(const EngineEnv &env, const QString &key)
{
    return env.modelsRoot + QStringLiteral("/upscale/") + modelByKey(key).file;
}

QString mattingFileFor(const EngineEnv &env, const QString &key)
{
    return env.modelsRoot + QStringLiteral("/rembg/") + mattingModelByKey(key).file;
}

QString colorizeFileFor(const EngineEnv &env, const QString &key)
{
    return env.modelsRoot + QStringLiteral("/colorize/") + colorizeModelByKey(key).file;
}

} // namespace superres
