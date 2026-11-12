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

struct Params {
    Mode mode = Mode::Upscale;
    QString modelKey = QStringLiteral("x4plus");
    bool colorLarge = true;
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

} // namespace superres
