#include "features/superres/ui/SuperResPage.h"

#include "ui/widgets/CompareCanvas.h"
#include "ui/widgets/RunOverlay.h"

#include "core/io/ImageIO.h"
#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ParamCard.h"
#include "ui/ImageCanvas.h"
#include "ui/widgets/ColorPickerDialog.h"
#include "ui/SwatchStyle.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QComboBox>
#include <QCursor>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QSettings>
#include <QSignalBlocker>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPainter>
#include <QPalette>
#include <QApplication>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QToolButton>
#include <QVBoxLayout>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

using namespace superres;
using namespace infer;

// 超分页「引擎环境 + 设备枚举/探测/预热」域：自 SuperResPage.cpp 分片拆出。
// 设备下拉的置灰委托与角色常量只服务本片，随片入驻匿名 ns。UI 仍经 SuperResEngine 门面（ensureRuntimeLoaded/probeDevice）。
#include "features/superres/ui/SuperResPageKit.h"


void SuperResPage::refreshEnv()
{
    // engineDir_ 是模型目录的唯一真源（按钮只显示它，bindPath 只读写它），不从别处回读。
    // ⚠️ 这里不 ensureRuntimeLoaded：构造期会调 refreshEnv，把 onnxruntime.dll 拉进进程（+17MB 模块
    //    + 运行时堆）只是为了让「引擎就绪」标签查模型目录。dll 的加载挪到真正要建会话的
    //    startDeviceProbe / onRun（ensureRuntimeLoaded 幂等，哪里要用哪里补）。
    const EngineEnv env = detectEngine(engineDir_);
    envReady_ = env.ready();
    envTip_ = envReady_ ? QDir::toNativeSeparators(env.modelsRoot)
                        : env.missing.join(QStringLiteral("；"));
    updateEnvLabel();
    // 智能笔模型跟着同一个模型目录走（<模型目录>/sam/）：目录一换，智能笔钮的可用性要跟着变。
    samDir_ = samModelDir();
    // 模型没了而智能笔还选着：退回圆形 —— 按钮已置灰，再让它占着「当前形状」没有意义。
    if (samDir_.isEmpty() && smartPenBtn_ && smartPenBtn_->isChecked()) {
        const QSignalBlocker blockSmart(smartPenBtn_);
        const QSignalBlocker blockCircle(circleBtn_);
        smartPenBtn_->setChecked(false);
        circleBtn_->setChecked(true);
        if (canvas_)
            canvas_->setEditShape(CompareCanvas::EditShape::Circle);
    }
    syncEditButtons();
}

// 设备探测会为每块显卡建 ORT 会话、拉入 DirectML/D3D12 依赖链（启动时约 +114MB 映射、
// +266MB 峰值），所以推迟到用户首次真正切到本页时才做；启动不碰 DML。

void SuperResPage::showEvent(QShowEvent *event)
{
    SidebarPage::showEvent(event);
    if (!dmlProbeStarted_) {
        dmlProbeStarted_ = true;
        startDeviceProbe();
    }
    scheduleWarmup();                // 进页即预热当前模式会话
}

// 探测用的模型：优先最小的抠图模型（纯卷积，DML 一定吃得下）；
// 建会话成败即「能否跑 DirectML」，比查 dll 导出靠谱（有 dll 不等于有 DX12 显卡）。

QString SuperResPage::probeModelPath(const EngineEnv &env) const
{
    const QStringList candidates = {
        env.modelsRoot + QStringLiteral("/rembg/u2netp.onnx"),
        modelFileFor(env, model_->currentData().toString()),
    };
    for (const QString &path : candidates) {
        if (QFileInfo::exists(path))
            return path;
    }
    return {};
}

// 枚举本机显卡 → 下拉项。**必须在 binder_.apply() 之前**建好：ParamBinder 靠 findData()
// 回填上次的选择，表里没有那一项就只能回落到第 0 项（用户的选择会静默丢失）。
// 顺序即设备优先级：自动（独显 → 核显 → CPU）→ 仅独显 / 仅核显 → 逐块显卡 → CPU。
void SuperResPage::buildDeviceCombo()
{
    QVector<GpuAdapter> hw;
    for (const GpuAdapter &a : gpuAdapters()) {
        if (!a.software)
            hw.append(a);
    }
    const int recommended = preferredAdapterIndex(hw);

    // 文案口径：GPU（显卡名）/ CPU（型号）；收起态省略显示，弹层按未省略的完整文案撑开。
    const QFontMetrics fm(device_->font());
    QStringList fullLabels;
    const auto label = [&fm, &fullLabels](const QString &full) {
        fullLabels << full;
        return fm.elidedText(full, Qt::ElideRight, kDeviceLabelPx);
    };
    const auto addItem = [this](const QString &text, const QString &key, const QString &tip) {
        device_->addItem(text, key);
        deviceTips_.insert(key, tip);
        device_->setItemData(device_->count() - 1, tip, Qt::ToolTipRole);
    };

    // 自动档排最前：默认值，也是「换机不用改设置」的那一档（落盘值 "auto"）。
    addItem(label(SuperResPage::tr("自动（优先独显）")), QStringLiteral("auto"),
            SuperResPage::tr("独显 → 核显 → CPU 逐档尝试"));

    // 偏好档：本机没有该类显卡时置灰（原因进 tooltip），选了也不至于静默落 CPU。
    int discreteCount = 0;
    int integratedCount = 0;
    for (const GpuAdapter &a : hw)
        (a.discrete ? discreteCount : integratedCount) += 1;
    const auto addPreference = [&](DevicePreference pref, const QString &text) {
        const int count = pref == DevicePreference::Discrete ? discreteCount : integratedCount;
        const QString key = preferenceKey(pref);
        addItem(label(text), key,
                count > 0 ? SuperResPage::tr("只在这类显卡里挑，全不可用回 CPU")
                          : SuperResPage::tr("本机没有%1，已跳过")
                                .arg(pref == DevicePreference::Discrete ? SuperResPage::tr("独显")
                                                                       : SuperResPage::tr("核显")));
        if (count == 0)
            deviceStructBlocked_.insert(key, deviceTips_.value(key));
    };
    addPreference(DevicePreference::Discrete, SuperResPage::tr("仅独显"));
    addPreference(DevicePreference::Integrated, SuperResPage::tr("仅核显"));

    // 逐块显卡（独显按显存降序在前，核显在后）：点名某块 = 只用它，失败落 CPU。
    for (int i : adaptersByPreference(hw, DevicePreference::Auto)) {
        const GpuAdapter &a = hw.at(i);
        const QString key = adapterDeviceKey(a);
        const QString kind = a.discrete ? SuperResPage::tr("独显") : SuperResPage::tr("核显");
        QString tip = a.name + QLatin1Char('\n')
                      + SuperResPage::tr("%1 · DirectML · 专用显存 %2 MB")
                            .arg(kind).arg(a.dedicatedVram / (1024 * 1024));
        if (i == recommended)
            tip += QLatin1Char('\n') + SuperResPage::tr("综合最强的一块");
        addItem(label(SuperResPage::tr("GPU（%1）").arg(displayName(a.name))), key, tip);
        // 身份（设备串）永远是完整显卡名：显示名会被截短，键不能跟着变
        device_->setItemData(device_->count() - 1, key, kDeviceProbeRole);
    }
    // CPU 这一档也带型号（括号里就是型号，不再写「型号：」）：多卡机器上「CPU」单独一个词看不出是哪颗处理器。
    const QString cpu = cpuDisplayName();
    addItem(label(cpu.isEmpty() ? QStringLiteral("CPU")
                                : SuperResPage::tr("CPU（%1）").arg(cpu)),
            QStringLiteral("cpu"), SuperResPage::tr("强制 CPU 推理"));

    device_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    device_->setMinimumWidth(120);
    // 默认选中「自动」：出厂默认值机器无关，换机/插拔显卡都不用改设置。
    const int autoItem = device_->findData(QStringLiteral("auto"));
    if (autoItem >= 0)
        device_->setCurrentIndex(autoItem);

    // 弹层宽度贴合未省略的完整文案（同 ParamCard::hugContents 口径，36 = 箭头+内边距+边框）。
    if (QAbstractItemView *view = device_->view()) {
        int w = 0;
        for (const QString &s : fullLabels)
            w = qMax(w, fm.horizontalAdvance(s));
        view->setMinimumWidth(w + 36);
    }
}

// 设备串可用吗：没探过 = 未知（当可用，别在启动那两秒把 GPU 显示成灰的）；
// 本机根本没有该类显卡的偏好档恒不可用。
bool SuperResPage::deviceUsable(const QString &device) const
{
    if (deviceStructBlocked_.contains(device))
        return false;
    return !dmlProbed_ || !deviceBlocked_.contains(device);
}

void SuperResPage::startDeviceProbe()
{
    if (probeWatcher_) {
        probePending_ = true;
        return;
    }
    if (engine_->running())
        return;                  // 跑批中别抢显存，等下一次刷新（换目录 / 参数重置）

    // 探测要在工作线程里建 ORT 会话：进页即装运行时（幂等）。启动不进本页就不加载。
    ensureRuntimeLoaded();
    const EngineEnv env = detectEngine(engineDir_);
    const QString model = probeModelPath(env);
    if (probeRoot_ != env.modelsRoot) {
        probeRoot_ = env.modelsRoot;
        probeDone_.clear();
        deviceBlocked_.clear();
        dmlProbed_ = false;
    }
    if (model.isEmpty()) {
        // 连模型都没有 → 无法验证，不置灰（没验过≠不可用），只把原因放进提示。
        dmlProbed_ = false;
        deviceBlocked_.clear();
        probeUnavailableNote_ = SuperResPage::tr("模型文件不存在，无法检测 GPU");
        refreshDeviceUi();
        return;
    }
    probeUnavailableNote_.clear();

    // 只探还没探过的设备串：每块卡建一次会话即可，不必每次进页面重来。
    // ⚠️ 只探点名的显卡项（"dml:<显卡名>"）：自动/偏好档是汇总档，可用性由这几项推出来。
    QVector<QPair<QString, QString>> pending;
    for (int i = 0; i < device_->count(); ++i) {
        const QString key = device_->itemData(i).toString();
        if (!key.startsWith(QLatin1String("dml:")) || probeDone_.contains(key))
            continue;
        QString probe = device_->itemData(i, kDeviceProbeRole).toString();
        if (probe.isEmpty())
            probe = key;
        pending.append(qMakePair(key, probe));
    }
    if (pending.isEmpty()) {
        refreshDeviceUi();
        return;
    }

    dmlProbed_ = false;
    refreshDeviceUi();

    probe_ = QSharedPointer<DeviceProbe>::create();
    const QSharedPointer<DeviceProbe> result = probe_;
    auto *watcher = new QFutureWatcher<void>(this);
    probeWatcher_ = watcher;
    connect(watcher, &QFutureWatcher<void>::finished, this,
            [this, watcher] { onDeviceProbeDone(watcher); });
    watcher->setFuture(QtConcurrent::run([model, pending, result] {
        for (const QPair<QString, QString> &p : pending) {
            const DeviceProbeResult r = probeDevice(model, p.second);  // 只在探测线程里建会话，探完即销毁
            DeviceProbeItem item;
            item.key = p.first;
            item.probe = p.second;
            item.ok = r.created && r.dmlActive;
            if (!r.created) {
                item.detail = r.error;
            } else if (!item.ok) {
                item.detail = r.dmlError.isEmpty()
                                  ? "GPU 会话创建后回退到了 CPU（显卡不支持或显存不足）"
                                  : r.dmlError;
            }
            result->items.append(item);
        }
    }));
}

void SuperResPage::onDeviceProbeDone(QFutureWatcher<void> *watcher)
{
    if (!watcher || watcher != probeWatcher_)
        return;                  // 旧任务迟到的 finished（同一时刻只留一个探测，理论上不会）
    probeWatcher_ = nullptr;
    watcher->deleteLater();
    if (probe_) {
        for (const DeviceProbeItem &item : probe_->items) {
            probeDone_.insert(item.key);
            if (item.ok) {
                deviceBlocked_.remove(item.key);
            } else {
                deviceBlocked_.insert(item.key, item.detail);
            }
        }
        probe_.clear();
    }
    dmlProbed_ = true;
    refreshDeviceUi();
    if (probePending_) {
        probePending_ = false;
        startDeviceProbe();
    }
}

// 参数变化后防抖预热：会话命中缓存后点运行零等待（冷启动 color 9s / face 11s 的加速关键）。
void SuperResPage::scheduleWarmup()
{
    if (!envReady_ || !engine_ || engine_->running() || !warmupTimer_)
        return;
    warmupTimer_->start(400);
}

void SuperResPage::doWarmup()
{
    if (!envReady_ || !engine_ || engine_->running())
        return;
    const Params p = currentParams();
    const EngineEnv env = detectEngine(engineDir_);
    if (!env.ready())
        return;
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7")
                            .arg(QString::number(int(p.mode)), p.modelKey, p.mattingModelKey,
                                 p.colorModelKey, p.device).arg(p.tile).arg(p.padding);
    if (key == warmupKey_)
        return;                      // 参数没变，会话已在缓存里
    warmupKey_ = key;

    if (warmupWatcher_) {            // 上一次预热还没建完：等它结束（互斥锁会串行）
        warmupPending_ = true;
        return;
    }
    auto *watcher = new QFutureWatcher<void>(this);
    warmupWatcher_ = watcher;
    connect(watcher, &QFutureWatcher<void>::finished, this, [this, watcher] {
        if (watcher == warmupWatcher_) {
            warmupWatcher_ = nullptr;
            watcher->deleteLater();
        }
        if (warmupPending_) {
            warmupPending_ = false;
            doWarmup();
        }
    });
    watcher->setFuture(QtConcurrent::run([env, p] {
        QString ignored;
        warmupModels(env, p, &ignored);
    }));
}

void SuperResPage::refreshDeviceUi()
{
    if (auto *model = qobject_cast<QStandardItemModel *>(device_->model())) {
        for (int i = 0; i < device_->count(); ++i) {
            const QString dev = device_->itemData(i).toString();
            // 自动/偏好档没有「自己的」显卡，可用性由 deviceUsable 汇总（见下）
            const bool isGpuItem = dev.startsWith(QLatin1String("dml:"));
            QStandardItem *item = model->item(i);
            if (!item)
                continue;
            bool blocked = deviceStructBlocked_.contains(dev);
            if (!blocked && isGpuItem)
                blocked = dmlProbed_ && deviceBlocked_.contains(dev);
            Qt::ItemFlags flags = item->flags();
            if (blocked)
                flags &= ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            else
                flags |= Qt::ItemIsEnabled | Qt::ItemIsSelectable;
            item->setFlags(flags);
            // 悬停说明：不可用给原因；还在探测就说在探测（此时不禁用）
            if (deviceStructBlocked_.contains(dev))
                item->setData(deviceStructBlocked_.value(dev), Qt::ToolTipRole);
            else if (blocked)
                item->setData(SuperResPage::tr("不可用：%1").arg(deviceBlocked_.value(dev)),
                              Qt::ToolTipRole);
            else if (!dmlProbed_ && isGpuItem)
                item->setData(probeUnavailableNote_.isEmpty() ? SuperResPage::tr("正在检测 GPU 可用性…")
                                                   : probeUnavailableNote_,
                              Qt::ToolTipRole);
            else
                item->setData(deviceTips_.value(dev), Qt::ToolTipRole);
        }
    }

    const QString current = device_->currentData().toString();
    if (!deviceUsable(current)) {
        // 选中的那档不可用（本机没这类卡 / 探测判死）：先退回「自动」（它会自己跳过坏卡），再退 CPU。
        int fallback = device_->findData(QStringLiteral("auto"));
        if (fallback < 0)
            fallback = device_->findData(QStringLiteral("cpu"));
        if (fallback >= 0) {
            deviceSync_ = true;
            device_->setCurrentIndex(fallback);
            deviceSync_ = false;
        }
    }

    const QString now = device_->currentData().toString();
    if (deviceUsable(now)) {
        device_->setToolTip(SuperResPage::tr("失败自动降到下一档，最后回 CPU"));
    } else {
        device_->setToolTip(SuperResPage::tr("不可用：%1").arg(
            deviceBlocked_.value(now, SuperResPage::tr("未检测到 DirectML GPU"))));
    }
    updateEnvLabel();
}

// 选中的档位到底会不会跑在 GPU 上：点名项看自己，汇总档（自动/仅独显/仅核显）看本机有没有可用显卡。
bool SuperResPage::deviceRunsOnGpu(const QString &device) const
{
    if (device == QStringLiteral("cpu"))
        return false;
    if (device.startsWith(QLatin1String("dml:")))
        return deviceUsable(device);
    for (int i = 0; i < device_->count(); ++i) {
        const QString dev = device_->itemData(i).toString();
        if (dev.startsWith(QLatin1String("dml:")) && deviceUsable(dev))
            return true;
    }
    return false;
}

void SuperResPage::updateEnvLabel()
{
    if (!envReady_) {
        envStatusLabel_->setText(SuperResPage::tr("尚未就绪（悬停查看）"));
        envStatusLabel_->setToolTip(envTip_);
        return;
    }
    const QString dev = device_->currentData().toString();
    const bool gpu = deviceRunsOnGpu(dev);
    envStatusLabel_->setText(SuperResPage::tr("引擎就绪 · %1")
                           .arg(!dmlProbed_ ? SuperResPage::tr("检测 GPU…")
                                            : (gpu ? SuperResPage::tr("GPU 推理")
                                                   : SuperResPage::tr("CPU 推理"))));
    QString tip = envTip_;
    // 「模型实际跑在哪」：最近一次建会话的结果（每个模型可以各自落在不同设备上）
    const QString used = lastUsedDevice();
    if (!used.isEmpty())
        tip += QStringLiteral("\n") + SuperResPage::tr("上次推理：%1 · %2").arg(used, lastUsedEp());
    if (dmlProbed_ && !deviceBlocked_.value(dev).isEmpty())
        tip += QStringLiteral("\n") + SuperResPage::tr("GPU 不可用：%1").arg(deviceBlocked_.value(dev));
    envStatusLabel_->setToolTip(tip);
}
