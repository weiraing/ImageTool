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
        exeDir + QStringLiteral("/data/superres/models"),      // 发布布局（data/ 用户数据树）
        exeDir + QStringLiteral("/../models"),                 // 开发布局（build/ 在仓库根下）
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
        env.missing << QCoreApplication::translate(
            "SuperRes", "缺少 onnxruntime.dll / DirectML.dll（应在程序目录内）");

    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/matting/u2netp.onnx")))
        env.missing << QCoreApplication::translate("SuperRes", "缺少抠图模型 models/matting/u2netp.onnx");
    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/face/GFPGANv1.4.onnx")))
        env.missing << QCoreApplication::translate("SuperRes", "缺少人像增强模型 models/face/GFPGANv1.4.onnx");
    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/face/parsing_parsenet.onnx")))
        env.missing << QCoreApplication::translate("SuperRes", "缺少人脸解析模型 models/face/parsing_parsenet.onnx");
    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/face/detection_Resnet50_Final.onnx")))
        env.missing << QCoreApplication::translate("SuperRes", "缺少人脸检测模型 models/face/detection_Resnet50_Final.onnx");
    if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/ddcolor/ddcolor_modelscope.onnx")))
        env.missing << QCoreApplication::translate("SuperRes", "缺少上色模型 models/ddcolor/ddcolor_modelscope.onnx");
    const auto models = upscaleModels();
    for (const ModelSpec &m : models)
        if (!QFileInfo::exists(env.modelsRoot + QStringLiteral("/onnx/") + QLatin1String(m.file)))
            env.missing << QCoreApplication::translate("SuperRes", "缺少超分模型 models/onnx/%1").arg(QLatin1String(m.file));

    return env;
}

QString modelFileFor(const EngineEnv &env, const QString &key)
{
    return env.modelsRoot + QStringLiteral("/onnx/") + modelByKey(key).file;
}

} // namespace superres
