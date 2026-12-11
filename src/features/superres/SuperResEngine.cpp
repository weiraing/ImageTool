#include "features/superres/SuperResEngine.h"

#include "core/io/ImageIO.h"

#include "infer/OnnxSession.h"
#include "features/superres/Pipelines.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <memory>

namespace superres {

bool ensureRuntimeLoaded()
{
    return infer::OnnxSession::loadRuntime(QCoreApplication::applicationDirPath());
}

DeviceProbeResult probeDevice(const QString &modelPath, const QString &device)
{
    infer::OnnxSession session;   // 只在调用线程里活着，探完即销毁
    DeviceProbeResult p;
    p.created = session.create(modelPath, device);
    p.dmlActive = p.created && session.dmlActive();
    p.usedDevice = session.usedDevice();
    p.usedEp = session.usedEp();
    if (!p.created)
        p.error = session.error();
    else if (!p.dmlActive)
        p.dmlError = session.gpuError();
    return p;
}

Engine::Engine(QObject *parent)
    : QObject(parent)
{
    idleSweep_ = new QTimer(this);
    idleSweep_->setInterval(15 * 1000);
    connect(idleSweep_, &QTimer::timeout, this, [] { sweepIdleSessions(); });
    idleSweep_->start();
}

Engine::~Engine()
{
    // ⚠️ 只 cancel() 不够：取消在 tile 边界才检查，单次 Run() 可跑几秒，而工作 lambda 捕获裸 this
    cancel();
    if (watcher_ && watcher_->isRunning())
        watcher_->waitForFinished();
}

void Engine::start(const EngineEnv &env, const Params &params, const QStringList &files)
{
    if (running_)
        return;
    if (!infer::OnnxSession::loadRuntime(QCoreApplication::applicationDirPath())) {
        emit logLine(infer::OnnxSession::lastError());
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
    fileTimer_.start();

    watcher_ = new QFutureWatcher<bool>(this);
    connect(watcher_, &QFutureWatcher<bool>::finished, this, &Engine::onFileDone);
    const int idx = index_;
    watcher_->setFuture(QtConcurrent::run([this, idx] { processOne(idx); return true; }));
}

bool Engine::processOne(int index)
{
    const QString input = files_.at(index);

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
    QImage originalImage;
    bool ok = false;

    try {
        [&] {
            // 四个模式都要一次全图解码：统一在这里解码，原图经 fileFinished 共享传回
            // 页面（对比态直接用），省页面再解码一遍原图的时间与峰值内存。
            const QImage inputImg = algo::loadImage(input);
            originalImage = inputImg;
            switch (params_.mode) {
            case Mode::Upscale: {
                const ModelSpec &m = modelByKey(params_.modelKey);
                const QString modelPath = modelFileFor(env_, params_.modelKey);
                // 可选档（HAT）缺文件时给「放哪 / 怎么下」，别把 ORT 的建会话报错直接甩给用户
                if (!QFileInfo::exists(modelPath)) {
                    error = QStringLiteral("缺少超分模型 %1，请放入模型目录的 upscale 文件夹，"
                                           "或执行 bash tools/superres/download_models.sh 下载")
                                .arg(QDir::toNativeSeparators(modelPath));
                    break;
                }
                std::shared_ptr<Upscaler> up = acquireUpscaler(
                    modelPath, m.scale, params_.tile, params_.padding,
                    params_.device, nullptr, &error,
                    [this](bool loading) { emit modelLoading(loading); });
                if (!up)
                    break;
                QImage in = inputImg;
                // ⚠️ 别在这里 return：失败/取消也要落到底部统一记账（failCount_/lastSeconds_/fileProgress(100)），
                //    提前 return 会以「失败：」（无原因）收场、结尾汇总少计一次。
                for (pass = 0; pass < totalPasses && !cancel_; ++pass) {
                    int tiles = 0;
                    if (!up->run(in, output_image, progress, tiles)) {
                        error = up->error();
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
                                               "rembg 文件夹")
                                    .arg(QDir::toNativeSeparators(matPath));
                    else
                        error = QStringLiteral("缺少抠图模型 models/rembg/%1，"
                                               "请执行 bash tools/superres/download_models.sh 下载")
                                    .arg(m.file);
                    break;
                }
                ok = removeBackground(matPath, m.kind, inputImg, output_image,
                                      params_.mattingSoft ? 0 : 127, params_.device, error, progress);
                break;
            }
            case Mode::FaceEnhance: {
                FaceResult fr;
                ok = enhanceFaces(env_.modelsRoot, inputImg, fr, params_.enhanceBgUpscale,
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
                                               "colorize 文件夹")
                                    .arg(QDir::toNativeSeparators(colPath));
                    else
                        error = QStringLiteral("缺少上色模型 models/colorize/%1，"
                                               "请执行 bash tools/superres/download_models.sh 下载")
                                    .arg(m.file);
                    break;
                }
                ok = colorize(colPath, m.kind, inputImg, output_image,
                              params_.device, error, progress);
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

    // 引擎只出图不落盘：保存口径收口在页面「保存结果」（outputPathFor + saveProductImage）。
    lastMessage_ = ok ? "完成"
                      : (cancel_ ? "已取消"
                                 : error);
    lastOk_ = ok;
    lastImage_ = ok ? output_image : QImage();
    lastInputImage_ = ok ? originalImage : QImage();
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
    emit fileFinished(index_, ok, lastMessage_, lastSeconds_, lastImage_, lastInputImage_);
    // 结果已经随信号交给页面（各自持一份隐式共享），引擎别再攥到下一轮/退出。
    lastImage_ = QImage();
    lastInputImage_ = QImage();
    runNext();
}

} // namespace superres
