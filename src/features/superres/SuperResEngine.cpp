#include "features/superres/SuperResEngine.h"

#include "core/io/ImageIO.h"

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
// 会话缓存键：模型/设备/切片参数/上色模型变了就重建。Upscaler 构造时把 tile/padding
// 一起带进键；上色模型 key 现在真实选择模型文件，同样必须进键。
QString cacheKey(const Params &p)
{
    return p.modelKey + QLatin1Char('|') + p.device + QLatin1Char('|')
        + QStringLiteral("t%1|p%2|%3").arg(p.tile).arg(p.padding).arg(p.colorModelKey);
}
} // namespace

class Engine::Context
{
public:
    std::unique_ptr<Upscaler> upscaler;
    QString key;
};

Engine::Engine(QObject *parent)
    : QObject(parent)
{
}

Engine::~Engine()
{
    // ⚠️ 只 cancel() 不够：取消在 tile 边界才检查，单次 Run() 可跑几秒，而工作 lambda 捕获裸 this
    cancel();
    if (watcher_ && watcher_->isRunning())
        watcher_->waitForFinished();
}

void Engine::start(const EngineEnv &env, const Params &params, const QStringList &files,
                   bool saveOutput)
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
    saveOutput_ = saveOutput;
    index_ = -1;
    okCount_ = 0;
    failCount_ = 0;
    cancel_ = false;
    running_ = true;
    if (!context_ || context_->key != cacheKey(params_))
        context_.reset();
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
    if (saveOutput_ && !params_.outputDir.isEmpty())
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

    try {
        [&] {
            ensureContext();
            switch (params_.mode) {
            case Mode::Upscale: {
                if (!context_->upscaler) {
                    const ModelSpec &m = modelByKey(params_.modelKey);
                    context_->upscaler = std::make_unique<Upscaler>(
                        modelFileFor(env_, params_.modelKey), m.scale, params_.tile, params_.padding,
                        params_.device);
                }
                QImage in = algo::loadImage(input);
                // ⚠️ 别在这里 return：失败/取消也要落到底部统一记账（failCount_/lastSeconds_/fileProgress(100)），
                //    提前 return 会以「失败：」（无原因）收场、结尾汇总少计一次。
                for (pass = 0; pass < totalPasses && !cancel_; ++pass) {
                    int tiles = 0;
                    if (!context_->upscaler->run(in, output_image, progress, tiles)) {
                        error = context_->upscaler->error();
                        break;
                    }
                    in = output_image;   // 16x = 同一 4x 模型连续推理两遍
                }
                ok = !cancel_ && error.isEmpty();
                break;   // 失败/取消都落到底部的统一记账，别在这里 return
            }
            case Mode::Matting: {
                // 档位接真实模型（口径同上色档位）：缺文件直接报错，不静默回退。
                // anime 默认 —— 白底白发的二次元图是通用模型的盲区（会把主体当背景吃掉）。
                const MattingModelSpec m = mattingModelByKey(params_.mattingModelKey);
                const QString matPath = mattingFileFor(env_, params_.mattingModelKey);
                if (!QFileInfo::exists(matPath)) {
                    ok = false;
                    // "u:" 前缀 = 用户自下载的本地模型：给「放哪」的指引而不是跑下载脚本
                    if (params_.mattingModelKey.startsWith(QLatin1String("u:")))
                        error = QStringLiteral("缺少抠图模型 %1，请将下载的 .onnx 放入模型目录的 "
                                               "rembg 文件夹（可在「抠图模型」下拉点「打开模型文件夹」）")
                                    .arg(QDir::toNativeSeparators(matPath));
                    else
                        error = QStringLiteral("缺少抠图模型 models/rembg/%1，"
                                               "请执行 bash tools/superres/download_models.sh 下载")
                                    .arg(m.file);
                    break;
                }
                ok = removeBackground(matPath, m.kind, algo::loadImage(input), output_image,
                                      params_.mattingSoft ? 0 : 127, params_.device, error, progress);
                break;
            }
            case Mode::FaceEnhance: {
                FaceResult fr;
                ok = enhanceFaces(env_.modelsRoot, algo::loadImage(input), fr, params_.enhanceBgUpscale,
                                  params_.device, modelFileFor(env_, params_.modelKey), progress, error);
                if (ok)
                    output_image = fr.image;
                break;
            }
            case Mode::Colorize: {
                // 档位接真实模型（口径同抠图档位）：缺文件直接报错，不静默回退默认档
                //（那等于档位是摆设）。
                const ColorizeModelSpec m = colorizeModelByKey(params_.colorModelKey);
                const QString colPath = colorizeFileFor(env_, params_.colorModelKey);
                if (!QFileInfo::exists(colPath)) {
                    ok = false;
                    // "u:" 前缀 = 用户自下载的本地模型：给「放哪」的指引而不是跑下载脚本
                    if (params_.colorModelKey.startsWith(QLatin1String("u:")))
                        error = QStringLiteral("缺少上色模型 %1，请将下载的 .onnx 放入模型目录的 "
                                               "colorize 文件夹（可在「上色模型」下拉点「打开模型文件夹」）")
                                    .arg(QDir::toNativeSeparators(colPath));
                    else
                        error = QStringLiteral("缺少上色模型 models/colorize/%1，"
                                               "请执行 bash tools/superres/download_models.sh 下载")
                                    .arg(m.file);
                    break;
                }
                ok = colorize(colPath, m.kind, algo::loadImage(input), output_image,
                              params_.device, error);
                break;
            }
            }
        }();
    } catch (const std::bad_alloc &) {
        ok = false;
        error = "内存不足：图像或参数过大";
    } catch (const std::exception &e) {
        ok = false;
        error = QString::fromUtf8("处理失败: %1").arg(QString::fromUtf8(e.what()));
    } catch (...) {
        ok = false;
        error = "处理失败: 未知异常";
    }

    if (ok) {
        if (saveOutput_)
            ok = output_image.save(output);
        if (!ok)
            error = QString::fromUtf8("写入输出文件失败: %1").arg(output);
    }
    lastMessage_ = ok ? "完成"
                      : (cancel_ ? "已取消"
                                 : error);
    // 不保存也算成功：ok 单独记账，别再从 outPath 反推（不保存时 outPath 为空是正常的）。
    lastOk_ = ok;
    lastOutPath_ = (ok && saveOutput_) ? output : QString();
    lastImage_ = ok ? output_image : QImage();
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
    const bool ok = lastOk_;
    emit fileFinished(index_, ok, lastMessage_, lastOutPath_, lastSeconds_, lastImage_);
    runNext();
}

} // namespace superres
