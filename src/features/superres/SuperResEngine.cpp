#include "features/superres/SuperResEngine.h"

#include "features/superres/Onnx.h"
#include "features/superres/Pipelines.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

#include <memory>

namespace superres {

namespace {
// 会话缓存键：模型/设备变了就重建（界面改参数后下次跑批生效）
QString cacheKey(const Params &p)
{
    return p.modelKey + QLatin1Char('|') + p.device + QLatin1Char('|')
        + (p.colorLarge ? QStringLiteral("L") : QStringLiteral("T"));
}
} // namespace

class Engine::Context
{
public:
    std::unique_ptr<Upscaler> upscaler;      // 超分 & 人像增强背景
    std::unique_ptr<OnnxSession> u2net;
    std::unique_ptr<OnnxSession> ddcolor;
    std::unique_ptr<OnnxSession> det;
    std::unique_ptr<OnnxSession> parse;
    std::unique_ptr<OnnxSession> gfpgan;
    QString key;
};

Engine::Engine(QObject *parent)
    : QObject(parent)
{
}

Engine::~Engine()
{
    cancel();
}

void Engine::start(const EngineEnv &env, const Params &params, const QStringList &files)
{
    if (running_)
        return;
    if (!OnnxSession::loadRuntime(QCoreApplication::applicationDirPath())) {
        emit logLine(OnnxSession::lastError());
        emit allFinished(0, int(files.size()), false);
        return;
    }
    env_ = env;
    params_ = params;
    files_ = files;
    index_ = -1;
    okCount_ = 0;
    failCount_ = 0;
    cancel_ = false;
    running_ = true;
    if (!context_ || context_->key != cacheKey(params_))
        context_.reset();   // 参数变化 → 下一轮 processOne 重建会话
    runNext();
}

void Engine::cancel()
{
    cancel_ = true;
}

void Engine::runNext()
{
    ++index_;
    if (index_ >= files_.size()) {
        const bool cancelled = cancel_;
        const int ok = okCount_;
        const int fail = failCount_;
        running_ = false;
        emit allFinished(ok, fail, cancelled);
        return;
    }

    emit fileStarted(index_, files_.size(), files_.at(index_));
    emit fileProgress(0);
    lastMessage_.clear();
    lastOutPath_.clear();
    fileTimer_.start();

    watcher_ = new QFutureWatcher<bool>(this);
    connect(watcher_, &QFutureWatcher<bool>::finished, this, &Engine::onFileDone);
    const int idx = index_;
    watcher_->setFuture(QtConcurrent::run([this, idx] { processOne(idx); return true; }));
}

void Engine::ensureContext()
{
    if (context_ && context_->key == cacheKey(params_))
        return;
    context_ = std::make_unique<Context>();
    context_->key = cacheKey(params_);
}

bool Engine::processOne(int index)
{
    const QString input = files_.at(index);
    const QString output = outputPathFor(params_, input);
    if (!params_.outputDir.isEmpty())
        QDir().mkpath(params_.outputDir);

    const int totalPasses = (params_.mode == Mode::Upscale) ? std::max(1, params_.passes) : 1;
    int pass = 0;
    const Progress progress{[this, &pass, totalPasses](int done, int total) -> bool {
        if (cancel_)
            return true;
        const double frac = (double(pass) + (total ? double(done) / total : 0.0)) / totalPasses;
        emit fileProgress(int(frac * 100.0));
        return false;
    }};

    QString error;
    QImage output_image;
    bool ok = false;

    ensureContext();
    switch (params_.mode) {
    case Mode::Upscale: {
        if (!context_->upscaler) {
            const ModelSpec &m = modelByKey(params_.modelKey);
            context_->upscaler = std::make_unique<Upscaler>(
                modelFileFor(env_, params_.modelKey), m.scale, params_.tile, params_.padding,
                params_.device);
        }
        QImage in(input);
        for (pass = 0; pass < totalPasses && !cancel_; ++pass) {
            int tiles = 0;
            if (!context_->upscaler->run(in, output_image, progress, tiles)) {
                error = context_->upscaler->error();
                return false;
            }
            in = output_image;   // 16x = 同一 4x 模型连续推理两遍
        }
        if (cancel_)
            return false;
        ok = true;
        break;
    }
    case Mode::Matting: {
        if (!context_->u2net)
            context_->u2net = std::make_unique<OnnxSession>();
        // removeBackground 内部自建会话（轻量模型，创建开销可忽略）
        ok = removeBackground(env_.modelsRoot + QStringLiteral("/matting/u2netp.onnx"),
                              QImage(input), output_image,
                              params_.mattingSoft ? 0 : 127, params_.device, error, progress);
        break;
    }
    case Mode::FaceEnhance: {
        FaceResult fr;
        ok = enhanceFaces(env_.modelsRoot, QImage(input), fr, params_.enhanceBgUpscale,
                          params_.device, modelFileFor(env_, params_.modelKey), progress, error);
        if (ok)
            output_image = fr.image;
        break;
    }
    case Mode::Colorize: {
        ok = colorize(env_.modelsRoot + QStringLiteral("/ddcolor/ddcolor_modelscope.onnx"),
                      QImage(input), output_image, params_.device, error);
        break;
    }
    }

    if (ok) {
        ok = output_image.save(output);
        if (!ok)
            error = QCoreApplication::translate("superres::Engine", "写入输出文件失败: %1").arg(output);
    }
    lastMessage_ = ok ? QCoreApplication::translate("superres::Engine", "完成")
                      : (cancel_ ? QCoreApplication::translate("superres::Engine", "已取消")
                                 : error);
    lastOutPath_ = ok ? output : QString();
    lastSeconds_ = fileTimer_.elapsed() / 1000.0;
    if (ok)
        ++okCount_;
    else
        ++failCount_;
    emit fileProgress(100);
    return ok;
}

void Engine::onFileDone()
{
    if (watcher_) {
        watcher_->deleteLater();
        watcher_ = nullptr;
    }
    const bool ok = !lastOutPath_.isEmpty();
    emit fileFinished(index_, ok, lastMessage_, lastOutPath_, lastSeconds_);
    runNext();
}

} // namespace superres
