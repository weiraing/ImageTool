#include "features/superres/ui/SuperResPage.h"

#include "features/edit/Sam.h"   // 智能笔引擎（析构要完整类型）
#include "ui/widgets/CompareCanvas.h"
#include "ui/widgets/RunOverlay.h"

#include <QPointer>
#include <QThreadPool>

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
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QSettings>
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
#include <QRadioButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QShortcut>
#include <QSignalBlocker>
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

#include <mutex>

using namespace superres;

namespace {

// 本地（用户自下载）抠图模型项的口径提示 —— 文件名白名单分类出来的口径写进 tooltip。
QString mattingKindTip(superres::MattingKind kind)
{
    switch (kind) {
    case MattingKind::U2Net:        return SuperResPage::tr("320² ImageNet");
    case MattingKind::IsnetAnime:   return SuperResPage::tr("1024²，仅 /255");
    case MattingKind::IsnetGeneral: return SuperResPage::tr("1024²，(x-0.5) 归一");
    case MattingKind::BiRefNet:     return SuperResPage::tr("1024² ImageNet");
    case MattingKind::Rmbg2:        return SuperResPage::tr("1024² ImageNet");
    case MattingKind::Toonout:      return SuperResPage::tr("1024² ImageNet");
    case MattingKind::Modnet:       return SuperResPage::tr("512 长边保比，[-1,1]");
    case MattingKind::Ben2:         return SuperResPage::tr("1024² ImageNet");
    }
    return {};
}

// 形状三钮里选中的那枚 → 画布形状（三钮恒一选中；圆形 / 都没选中时都按圆形）。
CompareCanvas::EditShape shapeFromButtons(const QAbstractButton *square, const QAbstractButton *smart)
{
    if (square && square->isChecked())
        return CompareCanvas::EditShape::Square;
    if (smart && smart->isChecked())
        return CompareCanvas::EditShape::SmartPen;
    return CompareCanvas::EditShape::Circle;
}

} // namespace


QString SuperResPage::modelLabel(const QString &key)
{
    if (key == QLatin1String("x4plus"))  return SuperResPage::tr("照片 4x（x4plus）");
    if (key == QLatin1String("x2plus"))  return SuperResPage::tr("照片 2x（x2plus）");
    if (key == QLatin1String("anime6b")) return SuperResPage::tr("动漫 4x（x4plus-anime）");
    if (key == QLatin1String("hatgan"))  return SuperResPage::tr("细节增强 4x（HAT·慢）");
    return SuperResPage::tr("通用 4x（general·快）");
}

QString SuperResPage::mattingModelLabel(const QString &key)
{
    if (key == QLatin1String("general"))         return SuperResPage::tr("通用照片（isnet-general）");
    if (key == QLatin1String("light"))           return SuperResPage::tr("轻量快速（u2netp）");
    if (key == QLatin1String("birefnet"))        return SuperResPage::tr("通用高质量（BiRefNet）");
    if (key == QLatin1String("birefnet-tiny"))   return SuperResPage::tr("通用轻量（BiRefNet-tiny）");
    if (key == QLatin1String("birefnet-lite-matting")) return SuperResPage::tr("发丝精修（BiRefNet-lite Matting）");
    if (key == QLatin1String("birefnet-toonout")) return SuperResPage::tr("动画专精（BiRefNet-ToonOut）");
    if (key == QLatin1String("rmbg2-fp16"))      return SuperResPage::tr("商用抠图（Bria RMBG-2.0 FP16）");
    if (key == QLatin1String("modnet"))          return SuperResPage::tr("人像精修（MODNet 照片）");
    if (key == QLatin1String("ben2"))            return SuperResPage::tr("万物抠图（BEN2 Base）");
    return SuperResPage::tr("二次元（isnet-anime）");
}

QString SuperResPage::mattingModelTip(const QString &key)
{
    if (key == QLatin1String("general"))
        return SuperResPage::tr("1024²，照片优先");
    if (key == QLatin1String("light"))
        return SuperResPage::tr("320² 最快，精度有限");
    if (key == QLatin1String("birefnet"))
        return SuperResPage::tr("发丝边缘最佳");
    if (key == QLatin1String("birefnet-tiny"))
        return SuperResPage::tr("1/4 体积轻量版");
    if (key == QLatin1String("birefnet-lite-matting"))
        return SuperResPage::tr("官方 matting 微调，发丝/半透明边缘更准");
    if (key == QLatin1String("birefnet-toonout"))
        return SuperResPage::tr("动画/插画背景去除，470MB");
    if (key == QLatin1String("rmbg2-fp16"))
        return SuperResPage::tr("514MB，显存更省（非商用）");
    if (key == QLatin1String("modnet"))
        return SuperResPage::tr("人像照片精修，512 长边保比");
    if (key == QLatin1String("ben2"))
        return SuperResPage::tr("万物分割，物体/发丝边缘佳");
    if (key.startsWith(QLatin1String("u:"))) {
        MattingKind kind;
        if (mattingKindForFile(key.mid(2), kind))
            return mattingKindTip(kind);
    }
    return SuperResPage::tr("白底白发不丢主体");
}

QString SuperResPage::colorizeModelLabel(const QString &key)
{
    if (key == QLatin1String("ddcolor-tiny"))
        return SuperResPage::tr("轻量快速（DDColor-tiny）");
    if (key == QLatin1String("ddcolor-qcom"))
        return SuperResPage::tr("官方轻量（DDColor-qcom）");
    if (key == QLatin1String("deoldify"))
        return SuperResPage::tr("老照片浓郁（DeOldify）");
    return SuperResPage::tr("细腻默认（DDColor）");
}

QString SuperResPage::colorizeModelTip(const QString &key)
{
    if (key == QLatin1String("ddcolor-tiny"))
        return SuperResPage::tr("快，效果略逊默认");
    if (key == QLatin1String("ddcolor-qcom"))
        return SuperResPage::tr("256² 快档，效果接近");
    if (key == QLatin1String("deoldify"))
        return SuperResPage::tr("老照片色彩浓郁");
    if (key.startsWith(QLatin1String("u:"))) {
        ColorizeKind kind;
        if (colorizeKindForFile(key.mid(2), kind)) {
            if (kind == ColorizeKind::Deoldify)
                return SuperResPage::tr("灰度 RGB 直喂");
            return SuperResPage::tr("512² 灰度 RGB");
        }
    }
    return SuperResPage::tr("细腻自然");
}

// 抠图下拉重建：静态常驻档 + modelsRoot/rembg/ 扫描出的本地模型（严格白名单）。
// 每次弹出下拉前都会重跑（见 eventFilter）—— 用户把新下载的 .onnx 丢进 rembg/ 后重开下拉即见，无需重启。
// 重建全程 QSignalBlocker，选中项按 key 尽量保持（模型被删等丢失时回落到第 0 项，与 ini 未知 key 同语义）。
void SuperResPage::repopulateMattingCombo()
{
    const QString keep = mattingModel_->currentData().toString();
    QSignalBlocker blocker(mattingModel_);
    mattingModel_->clear();
    for (const MattingModelSpec &m : mattingModels()) {
        mattingModel_->addItem(mattingModelLabel(m.key), m.key);
        mattingModel_->setItemData(mattingModel_->count() - 1, mattingModelTip(m.key),
                                   Qt::ToolTipRole);
    }
    const auto extras = scanExtraMattingModels(engineDir_);
    if (!extras.isEmpty()) {
        mattingModel_->insertSeparator(mattingModel_->count());
        for (const MattingModelSpec &m : extras) {
            mattingModel_->addItem(QFileInfo(m.file).completeBaseName(), m.key);
            mattingModel_->setItemData(mattingModel_->count() - 1, mattingModelTip(m.key),
                                       Qt::ToolTipRole);
        }
    }
    const int idx = mattingModel_->findData(keep);
    mattingModel_->setCurrentIndex(idx >= 0 ? idx : 0);
}

// 上色下拉重建：与 repopulateMattingCombo 同构 —— 静态常驻档 + colorize/ 本地模型白名单扫描，
// 每次弹出前经 eventFilter 重跑（用户把新下载的 .onnx 丢进 colorize/ 后重开下拉即见，无需重启）。
void SuperResPage::repopulateColorizeCombo()
{
    const QString keep = colorModel_->currentData().toString();
    QSignalBlocker blocker(colorModel_);
    colorModel_->clear();
    for (const ColorizeModelSpec &m : colorizeModels()) {
        colorModel_->addItem(colorizeModelLabel(m.key), m.key);
        colorModel_->setItemData(colorModel_->count() - 1, colorizeModelTip(m.key),
                                 Qt::ToolTipRole);
    }
    const auto extras = scanExtraColorizeModels(engineDir_);
    if (!extras.isEmpty()) {
        colorModel_->insertSeparator(colorModel_->count());
        for (const ColorizeModelSpec &m : extras) {
            colorModel_->addItem(QFileInfo(m.file).completeBaseName(), m.key);
            colorModel_->setItemData(colorModel_->count() - 1, colorizeModelTip(m.key),
                                     Qt::ToolTipRole);
        }
    }
    const int idx = colorModel_->findData(keep);
    colorModel_->setCurrentIndex(idx >= 0 ? idx : 0);
}

bool SuperResPage::eventFilter(QObject *watched, QEvent *event)
{
    // 弹出前一刻重扫本地模型目录（press 在 showPopup 之前到，重建不影响本次弹出）
    if (event->type() == QEvent::MouseButtonPress) {
        if (watched == mattingModel_)
            repopulateMattingCombo();
        else if (watched == colorModel_)
            repopulateColorizeCombo();
    }
    return SidebarPage::eventFilter(watched, event);
}

SuperResPage::SuperResPage(QWidget *parent)
    : SidebarPage(SuperResPage::tr("图像超分与增强"), parent)
    , binder_(QStringLiteral("superres"))
{
    setShellModule(binder_.module());
    engine_ = new Engine(this);

    buildParamPages();
    buildActions();
    buildWorkArea();
    wireSignals();

    binder_.bindValue("mode",
                      [this]() -> QVariant { return modeKeyFromUi(); },
                      [this](const QVariant &v) { setModeKey(v.toString()); });
    binder_.bind("model", model_);
    binder_.bind("matModel", mattingModel_);
    binder_.bind("bgUpscale", bgUpscale_);
    binder_.bind("x16", x16_);
    binder_.bindValue("edgeMode",
                      [this]() -> QVariant {
                          return edgeSoft_->isChecked() ? QStringLiteral("soft")
                                                        : QStringLiteral("bin");
                      },
                      [this](const QVariant &v) {
                          const bool soft = v.toString() == QLatin1String("soft");
                          const QSignalBlocker b1(edgeBin_), b2(edgeSoft_);
                          edgeBin_->setChecked(!soft);
                          edgeSoft_->setChecked(soft);
                      });
    binder_.bind("colorModel", colorModel_);
    binder_.bind("quality", quality_);
    binder_.bind("device", device_);
    binder_.bind("tile", tile_);
    binder_.bind("padding", padding_);
    binder_.bindPath("engineRoot", &engineDir_);

    binder_.captureDefaults();
    binder_.apply(binder_.load());
    const auto modelsOk = [](const QString &dir) {
        return QFileInfo::exists(dir + QStringLiteral("/rembg/isnet-anime.onnx"));
    };
    if (!modelsOk(engineDir_)) {
        const auto roots = defaultModelRoots();
        for (const QString &r : roots) {
            if (modelsOk(r)) {
                engineDir_ = r;
                break;
            }
        }
    }
    // engineDir_ 定位后再扫一遍本地模型 —— ini 里存的 "u:<文件名>" key 此时才可能命中。
    // 不再走 binder_.load()（会把 fallback 修正过的 engineDir_ 冲回 ini 原值）；键在 [module] 组下，带组名直读。
    repopulateMattingCombo();
    const QString savedMat = mattingModelByKey(appconfig::settings(binder_.module())
        .value(binder_.module() + QStringLiteral("/matModel")).toString()).key;
    const int savedIdx = mattingModel_->findData(savedMat);
    if (savedIdx >= 0)
        mattingModel_->setCurrentIndex(savedIdx);
    // 上色下拉同理：engineDir_ 定位后再扫本地模型并回填 ini 里存的 key（可能是 "u:<文件名>"）。
    // 旧 ini 存的是布尔档 "large"/"tiny" —— 过一遍 colorizeModelByKey 迁成新 key 再回填
    //（引擎侧同走此映射，UI 不迁会出现「界面显示默认档、实际跑 tiny」的口径分裂）。
    repopulateColorizeCombo();
    const QString savedColor = colorizeModelByKey(
        appconfig::settings(binder_.module())
            .value(binder_.module() + QStringLiteral("/colorModel")).toString()).key;
    const int savedColorIdx = colorModel_->findData(savedColor);
    if (savedColorIdx >= 0)
        colorModel_->setCurrentIndex(savedColorIdx);
    syncEngineButton();
    syncModeVisibility();
    refreshEnv();
}

SuperResPage::~SuperResPage() = default;

void SuperResPage::onPageDeactivated()
{
    // 在途分割正攥着 samLock_ 时别动引擎；下一轮编辑会因 gen 不符重建原图与特征。
    std::unique_lock<std::mutex> lock(*samLock_, std::try_to_lock);
    if (lock.owns_lock()) {
        samImage_ = QImage();
        samImageGen_ = -1;
        if (sam_)
            sam_->releaseCache();
    }
    if (engine_ && !engine_->running())
        superres::releaseIdleSessions();
}

void SuperResPage::saveSettings()
{
    binder_.save();
}

void SuperResPage::wireSignals()
{
    setBatchTargets({runBtn_, saveBtn_, resetAction()}, files_);

    // 参数落盘：统一 300ms 防抖 + 退出兜底（本页没有预览防抖，控件回调只 touchParams()）
    setupParamSaving();

    // 会话预热：参数停手 400ms 后在后台建当前模式的会话，点运行时零等待。
    warmupTimer_ = new QTimer(this);
    warmupTimer_->setSingleShot(true);
    connect(warmupTimer_, &QTimer::timeout, this, &SuperResPage::doWarmup);

    connect(runBtn_, &QPushButton::clicked, this, &SuperResPage::onRun);
    connect(saveBtn_, &QPushButton::clicked, this, &SuperResPage::onSaveResult);
    // 遮罩上的「停止」→ 引擎取消（tile 边界检查后落 allFinished(cancelled)，页脚照常汇总）。
    connect(runOverlay_, &RunOverlay::stopRequested, this, [this] { engine_->cancel(); });


    connect(modeGroup_, &QButtonGroup::buttonClicked, this, [this] {
        touchParams();
        syncModeVisibility();
        scheduleWarmup();
    });
    connect(model_, &QComboBox::currentIndexChanged, this, [this] {
        touchParams();
        syncOutputHint();   // 倍率随模型变（_x2/_x4），示例行跟着换
        // 固定输入档（HAT）的说明挂在项上，收起状态只能靠下拉自己的提示露出
        model_->setToolTip(model_->itemData(model_->currentIndex(), Qt::ToolTipRole).toString());
        scheduleWarmup();
    });
    // 抠图/上色下拉：换档记参并预热会话（本地模型项经 eventFilter 重扫并入）
    connect(mattingModel_, &QComboBox::currentIndexChanged, this, [this] {
        touchParams();
        scheduleWarmup();
    });
    connect(colorModel_, &QComboBox::currentIndexChanged, this, [this] {
        touchParams();
        scheduleWarmup();
    });
    connect(device_, &QComboBox::currentIndexChanged, this, [this] {
        // deviceSync_：探测结果回写选中项时不要存 ini，否则「暂时没探到 GPU」
        if (!deviceSync_) {
            touchParams();
            scheduleWarmup();
        }
        updateEnvLabel();
    });
    connect(tile_, &QSpinBox::valueChanged, this, [this] {
        touchParams();
        scheduleWarmup();
    });
    connect(padding_, &QSpinBox::valueChanged, this, [this] {
        touchParams();
        scheduleWarmup();
    });
    connect(bgUpscale_, &QCheckBox::toggled, this, [this] { touchParams(); });
    connect(x16_, &QCheckBox::toggled, this, [this] {
        touchParams();
        syncOutputHint();   // 二次放大 → 倍率平方（_x4/_x16），示例行跟着换
    });
    connect(edgeModeGroup_, &QButtonGroup::idClicked, this, [this] { touchParams(); });
    connect(engineDirBtn_, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(
            this, SuperResPage::tr("选择模型目录"), engineDir_);
        if (dir.isEmpty())
            return;
        engineDir_ = dir;
        binder_.setPath("engineRoot", engineDir_);
        binder_.save();
        syncEngineButton();
        refreshEnv();
        dmlProbeStarted_ = true;
        startDeviceProbe();   // 换了模型目录，DML 可用性要按新模型重探
    });

    connect(files_, &ImageListPanel::imagesChanged, this, &SuperResPage::onImagesChanged);
    connect(files_, &ImageListPanel::imageChanged, this, [this](const QString &path) {
        if (!engine_->running())
            showPreview(path);
    });

    // 处理进度只进预览遮罩（Upscayl progress-bar.tsx 口径）：单张只给百分数。
    connect(engine_, &Engine::fileStarted, this, [this](int index, int total, const QString &path) {
        Q_UNUSED(index);
        Q_UNUSED(total);
        inputPath_ = path;   // 完成后与产物配对进对比态
        runOverlay_->setText(SuperResPage::tr("%1%").arg(0));
    });
    // 会话冷启动可能要好几秒：这段把遮罩文案换成「正在加载模型」，就绪后回到进度。
    // 命中进程级缓存时不发这个信号，文案不会闪（onRun 已先给了加载提示，随后 fileStarted 覆盖）。
    connect(engine_, &Engine::modelLoading, this, [this](bool loading) {
        if (loading)
            runOverlay_->setText(SuperResPage::tr("正在加载模型与引擎…"));
        else
            runOverlay_->setText(SuperResPage::tr("%1%").arg(0));
    });
    connect(engine_, &Engine::fileProgress, this, [this](int percent) {
        runOverlay_->setText(SuperResPage::tr("%1%").arg(percent));
    });
    connect(engine_, &Engine::fileFinished, this,
            [this](int index, bool ok, const QString &message, double seconds, const QImage &image,
                   const QImage &original) {
        Q_UNUSED(index);
        Q_UNUSED(seconds);
        if (ok) {
            lastResultImage_ = image;   // 产物留一手，给「保存结果」按钮落盘用
            lastOriginal_ = original;   // 退出编辑回对比态要用同一张原图
            saveBtn_->setEnabled(true);
            // 每张完成即进对比态（Upscayl 口径：原图 + 产物，透镜/滑块随开关）。
            // 原图由引擎共享传出（processOne 里本就驻留），不再重新解码一遍原图。
            if (!image.isNull())
                canvas_->showCompare(original, image);
            syncEditButtons();   // 产物就位：编辑方法钮解锁
        } else {
            setStatusText(SuperResPage::tr("失败：%1").arg(message), message);
        }
    });
    connect(engine_, &Engine::allFinished, this,
            [this](int okCount, int failCount, bool cancelled) {
        setBatchRunning(false);
        runOverlay_->end();
        // setBatchRunning(false) 会把一次性按钮无脑点亮，这里按「还有没有可存的产物」校正回来。
        saveBtn_->setEnabled(!lastResultImage_.isNull());
        // 跑完把「模型实际跑在哪块卡上」写进状态行：多显卡机器上用户最想确认的就是这一条。
        QString devInfo;
        const QString used = infer::lastUsedDevice();
        if (!used.isEmpty())
            devInfo = QStringLiteral(" · ") + used + QStringLiteral(" · ")
                      + infer::lastUsedEp();
        setStatusText(SuperResPage::tr("%1：成功 %2 · 失败 %3")
                          .arg(cancelled ? SuperResPage::tr("已取消") : SuperResPage::tr("完成"))
                          .arg(okCount).arg(failCount) + devInfo);
        // 一张都没成功（全失败 / 刚开始就取消）：回退到输入图预览，别留着旧产物。
        if (!canvas_->comparing() && !inputPath_.isEmpty())
            showPreview(inputPath_);
        // 一轮跑完就把模型会话放掉；下一轮再建，空闲窗口内也可由定时清扫回收。
        superres::releaseIdleSessions();
        updateEnvLabel();   // 「上次推理」那行跟着刷新（模型实际跑在哪块卡上）
    });
    connect(engine_, &Engine::logLine, this, [this](const QString &line) {
        setStatusText(line);
    });

    // 编辑画笔：基类只发笔段（图像自然坐标），alpha 改写在画布自己的编辑态里
    // （笔色透明 → 内建白笔不落痕，落点全部走 applyEditStroke）。
    connect(canvas_, &ImageCanvas::brushStroke, canvas_, &CompareCanvas::applyEditStroke);
    connect(brushSizeSlider_, &QSlider::valueChanged, this, [this](int v) {
        brushSizeValueLabel_->setText(SuperResPage::tr("%1 px").arg(v));
        canvas_->setEditBrushRadius(v);
    });
    // 画布滚轮调笔刷半径 → 反馈到尺寸滑杆（屏幕像素口径，同滑杆一个量）。
    connect(canvas_, &CompareCanvas::editScreenRadiusChanged, brushSizeSlider_, &QSlider::setValue);
    connect(maskViewCheck_, &QCheckBox::toggled, canvas_, &CompareCanvas::setEditMaskView);
    // 撤销 / 重做（bgsub 同款 8 步历史）：可用性跟着画布的历史栈走。
    connect(undoBtn_, &QAbstractButton::clicked, this, [this] { canvas_->undoEdit(); });
    connect(redoBtn_, &QAbstractButton::clicked, this, [this] { canvas_->redoEdit(); });
    // 「确定」= 完成编辑：退掉方法钮（toggled 信号走 onEditMethodToggled → exitCanvasEdit，
    // editedResult 提交进 lastResultImage_ 并回对比态）。没进编辑态时按钮置灰点不到。
    connect(confirmEditBtn_, &QAbstractButton::clicked, this, [this] {
        if (eraseBtn_ && eraseBtn_->isChecked())
            eraseBtn_->setChecked(false);
        else if (restoreBtn_ && restoreBtn_->isChecked())
            restoreBtn_->setChecked(false);
    });
    connect(canvas_, &CompareCanvas::editHistoryChanged, this, &SuperResPage::syncEditButtons);
    // 方法钮接线（互斥/进编辑态/E·R 快捷键响应全在 onEditMethodToggled——曾漏 connect
    // 导致编辑进不去、画布停在对比态抢鼠标）。
    connect(eraseBtn_, &QAbstractButton::toggled, this, &SuperResPage::onEditMethodToggled);
    connect(restoreBtn_, &QAbstractButton::toggled, this, &SuperResPage::onEditMethodToggled);
    // 形状三钮（圆 / 方 / 智能笔）的互斥与画布同步全在 onEditShapeToggled。
    for (QAbstractButton *b : {circleBtn_, squareBtn_, smartPenBtn_})
        connect(b, &QAbstractButton::toggled, this, &SuperResPage::onEditShapeToggled);
    // 智能笔：画布落点 → 后台分割；没有可减结果的负点只在状态栏提一句。
    connect(canvas_, &CompareCanvas::smartPenTriggered, this, &SuperResPage::onSmartPenTriggered);
    connect(canvas_, &CompareCanvas::smartPenOrphanNegative, this, [this] {
        setStatusText(SuperResPage::tr("右键用来减掉上一次智能笔结果里多余的部分，先左键点一个主体"));
    });
    // E / R 快捷键切擦除/复原（bgsub 网站同款键位）。
    auto *scE = new QShortcut(QKeySequence(Qt::Key_E), this);
    scE->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scE, &QShortcut::activated, this, [this] {
        if (eraseBtn_->isEnabled())
            eraseBtn_->setChecked(true);
    });
    auto *scR = new QShortcut(QKeySequence(Qt::Key_R), this);
    scR->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scR, &QShortcut::activated, this, [this] {
        if (restoreBtn_->isEnabled())
            restoreBtn_->setChecked(true);
    });
    // Ctrl+Z / Ctrl+Y：编辑态的撤销/重做（bgsub 网站同款键位）。
    auto *scUndo = new QShortcut(QKeySequence(QKeySequence::Undo), this);
    scUndo->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scUndo, &QShortcut::activated, this, [this] {
        if (canvas_->editing())
            canvas_->undoEdit();
    });
    auto *scRedo = new QShortcut(QKeySequence(QKeySequence::Redo), this);
    scRedo->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scRedo, &QShortcut::activated, this, [this] {
        if (canvas_->editing())
            canvas_->redoEdit();
    });
    syncEditButtons();
}

QString SuperResPage::modeKeyFromUi() const
{
    const QAbstractButton *b = modeGroup_ ? modeGroup_->checkedButton() : nullptr;
    return b ? b->property("modeKey").toString() : QStringLiteral("upscale");
}

void SuperResPage::setModeKey(const QString &key)
{
    const QList<QAbstractButton *> buttons = modeGroup_->buttons();
    for (QAbstractButton *b : buttons) {
        if (b->property("modeKey").toString() == key) {
            if (!b->isChecked())
                b->setChecked(true);
            return;
        }
    }
    buttons.first()->setChecked(true);
}

void SuperResPage::syncModeVisibility()
{
    const Mode mode = modeFromKey(modeKeyFromUi());
    const bool isUpscale = (mode == Mode::Upscale);
    upscaleModelRow_->setVisible(isUpscale);
    x16Row_->setVisible(isUpscale);
    bgUpscaleRow_->setVisible(mode == Mode::FaceEnhance);
    colorModelRow_->setVisible(mode == Mode::Colorize);
    mattingModelRow_->setVisible(mode == Mode::Matting);
    edgeModeRow_->setVisible(mode == Mode::Matting);
    if (bgRow_)
        bgRow_->setVisible(mode == Mode::Matting);
    if (bgLabel_)                       // 标签是同布局里的独立 QLabel，得跟着一起藏
        bgLabel_->setVisible(mode == Mode::Matting);
    editCard_->setVisible(mode == Mode::Matting);
    if (editHeadRow_)
        editHeadRow_->setVisible(mode == Mode::Matting);   // 撤销/重做/确定随编辑卡同显隐
    tileRow_->setVisible(isUpscale);
    paddingRow_->setVisible(isUpscale);

    // 离开抠图模式退掉编辑态（钮回弹、画布回对比态）；背景保留。回弹不看画布是否在编辑：两者可能已脱节。
    if (mode != Mode::Matting) {
        if (eraseBtn_)
            eraseBtn_->setChecked(false);
        if (restoreBtn_)
            restoreBtn_->setChecked(false);
        exitCanvasEdit();
    }

    syncOutputHint();
}

// 输出卡示例行：命名真源与 outputPathFor 同一套（productSuffix/productExt），两处共用才不会各说各话。
void SuperResPage::syncOutputHint()
{
    const Params p = currentParams();
    const QString example = SuperResPage::tr("a.png → a%1%2")
                                .arg(productSuffix(p), productExt(p));
    outHint_->setText(example);
    outHint_->setToolTip(
        SuperResPage::tr("保存时默认建议：%1（可另选位置与文件名）").arg(example));
}

void SuperResPage::setStatusText(const QString &text, const QString &tip)
{
    auto *mw = qobject_cast<QMainWindow *>(window());
    if (!mw || text.isEmpty())
        return;
    mw->statusBar()->showMessage(tip.isEmpty() ? text : text + QStringLiteral("  ") + tip, 8000);
}

// ---- 编辑卡（bgsub 网站同款）------------------------------------------------

// 视图切换三钮：勾选态换白图标（accent 底上保持可读）。
void SuperResPage::syncViewModeIcons()
{
    if (lensBtn_)
        lensBtn_->setIcon(theme::icon(QStringLiteral("lens"), 20,
                                      lensBtn_->isChecked() ? QColor(Qt::white)
                                                            : QColor(theme::kText)));
    if (sliderBtn_)
        sliderBtn_->setIcon(theme::icon(QStringLiteral("slider"), 20,
                                        sliderBtn_->isChecked() ? QColor(Qt::white)
                                                                : QColor(theme::kText)));
    if (sideBtn_)
        sideBtn_->setIcon(theme::icon(QStringLiteral("sideView"), 20,
                                      sideBtn_->isChecked() ? QColor(Qt::white)
                                                            : QColor(theme::kText)));
}

void SuperResPage::syncEditButtons()
{
    const bool hasResult = !lastResultImage_.isNull();
    // 无产物就没有编辑态：方法钮不许残留勾选，否则再点它只是取消勾选、编辑进不去。
    if (!hasResult) {
        for (QAbstractButton *b : {eraseBtn_, restoreBtn_}) {
            if (!b || !b->isChecked())
                continue;
            const QSignalBlocker block(b);
            b->setChecked(false);
        }
    }
    if (eraseBtn_) {
        eraseBtn_->setEnabled(hasResult);
        eraseBtn_->setIcon(theme::icon(QStringLiteral("eraser"), 28,
                                       eraseBtn_->isChecked() ? QColor(Qt::white)
                                                              : QColor(theme::kText)));
    }
    if (restoreBtn_) {
        restoreBtn_->setEnabled(hasResult);
        restoreBtn_->setIcon(theme::icon(QStringLiteral("brush"), 28,
                                         restoreBtn_->isChecked() ? QColor(Qt::white)
                                                                  : QColor(theme::kText)));
    }
    const auto shapeIcon = [](bool circle, const QColor &c) {
        QPixmap pm(18, 18);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        if (circle)
            p.drawEllipse(2, 2, 14, 14);
        else
            p.drawRect(2, 2, 14, 14);
        p.end();
        return QIcon(pm);
    };
    if (circleBtn_)
        circleBtn_->setIcon(shapeIcon(true, circleBtn_->isChecked() ? QColor(Qt::white)
                                                                    : QColor(theme::kText)));
    if (squareBtn_)
        squareBtn_->setIcon(shapeIcon(false, squareBtn_->isChecked() ? QColor(Qt::white)
                                                                     : QColor(theme::kText)));
    if (smartPenBtn_)
        smartPenBtn_->setIcon(theme::icon(QStringLiteral("selSmartPen"), 18,
                                          smartPenBtn_->isChecked() ? QColor(Qt::white)
                                                                    : QColor(theme::kText)));
    // 历史按钮：可用性跟画布的历史栈走（没进编辑态就都不可用）。
    const bool canUndo = canvas_ && canvas_->canUndoEdit();
    const bool canRedo = canvas_ && canvas_->canRedoEdit();
    if (undoBtn_) {
        undoBtn_->setEnabled(canUndo);
        undoBtn_->setToolTip(canUndo ? SuperResPage::tr("Ctrl+Z")
                                     : SuperResPage::tr("无可撤销"));
    }
    if (redoBtn_) {
        redoBtn_->setEnabled(canRedo);
        redoBtn_->setToolTip(canRedo ? SuperResPage::tr("Ctrl+Y")
                                     : SuperResPage::tr("无可重做"));
    }
    const bool editing = canvas_ && canvas_->editing();
    if (confirmEditBtn_) {
        confirmEditBtn_->setEnabled(editing);
        confirmEditBtn_->setToolTip(editing ? SuperResPage::tr("完成编辑，回到对比预览")
                                            : SuperResPage::tr("未进入编辑"));
    }
    // 进/出编辑的所有路径都会经画布的 editHistoryChanged 走到这里：换一轮就把上一轮迟到的分割结果
    // 作废（editGeneration_），退出时放掉喂 SAM 的原图副本（12MP 的 RGB888 有 36MB）。
    if (editing != editActive_) {
        editActive_ = editing;
        ++editGeneration_;
        if (!editing)
            samImage_ = QImage();
    }
    syncEditParamsEnabled();
}

// 形状/尺寸/掩膜仅在选中擦除或复原后可设置——未选方法时画布不接笔刷，放这些参数无意义。
// 背景已移到「处理设置」卡，是抠图通用参数，不随编辑方法置灰。
void SuperResPage::syncEditParamsEnabled()
{
    const bool methodOn = (eraseBtn_ && eraseBtn_->isChecked())
                       || (restoreBtn_ && restoreBtn_->isChecked());
    if (circleBtn_)
        circleBtn_->setEnabled(methodOn);
    if (squareBtn_)
        squareBtn_->setEnabled(methodOn);
    // 智能笔另要 models/sam/ 的模型：没装就置灰，原因写在 tooltip 里。
    if (smartPenBtn_) {
        smartPenBtn_->setEnabled(methodOn && !samDir_.isEmpty());
        smartPenBtn_->setToolTip(samDir_.isEmpty()
                                     ? SuperResPage::tr("缺少 models/sam/ 下的智能笔模型")
                                     : SuperResPage::tr("点主体整块处理，右键减选区"));
    }
    // 尺寸 = 笔刷半径，智能笔用不上：选中智能笔时置灰。
    const bool brushOn = methodOn && !(smartPenBtn_ && smartPenBtn_->isChecked());
    if (brushSizeSlider_)
        brushSizeSlider_->setEnabled(brushOn);
    if (brushSizeValueLabel_)
        brushSizeValueLabel_->setEnabled(brushOn);
    if (maskViewCheck_)
        maskViewCheck_->setEnabled(methodOn);
    if (maskAlphaSlider_)
        maskAlphaSlider_->setEnabled(methodOn);
    if (maskAlphaValueLabel_)
        maskAlphaValueLabel_->setEnabled(methodOn);
}

void SuperResPage::onEditMethodToggled()
{
    auto *b = qobject_cast<QAbstractButton *>(sender());
    if (b && b->isChecked()) {
        // 互斥：另一枚退下（点击已勾选的那枚 = 退出编辑）。
        QAbstractButton *other = (b == eraseBtn_) ? restoreBtn_ : eraseBtn_;
        if (other && other->isChecked()) {
            other->blockSignals(true);
            other->setChecked(false);
            other->blockSignals(false);
        }
    }
    syncEditButtons();
    if ((eraseBtn_ && eraseBtn_->isChecked()) || (restoreBtn_ && restoreBtn_->isChecked())) {
        // 编辑态视图切换钮暂时不生效（退出编辑恢复）：画布鼠标专供笔刷，
        // 视图模式下分割线拖动/透镜跟随会跟涂改抢事件。
        setViewSwitchEnabled(false);
        if (!canvas_->editing())
            enterCanvasEdit();
        canvas_->setEditMethod(eraseBtn_->isChecked()
                                   ? CompareCanvas::EditMethod::Erase
                                   : CompareCanvas::EditMethod::Restore);
        setStatusText(eraseBtn_->isChecked() ? SuperResPage::tr("编辑：擦除（E）")
                                             : SuperResPage::tr("编辑：复原（R）"));
    } else {
        setViewSwitchEnabled(true);
        exitCanvasEdit();
    }
}

// 编辑态把视图切换三钮（透镜 / 滑块 / 分屏）按住：画布鼠标专供笔刷。
void SuperResPage::setViewSwitchEnabled(bool on)
{
    for (QAbstractButton *vb : {static_cast<QAbstractButton *>(lensBtn_),
                                static_cast<QAbstractButton *>(sliderBtn_),
                                static_cast<QAbstractButton *>(sideBtn_)}) {
        if (vb)
            vb->setEnabled(on);
    }
}

// 形状三钮（圆 / 方 / 智能笔）：互斥 + 同步画布；sender 的 editShape 属性给出形状值。
void SuperResPage::onEditShapeToggled()
{
    auto *b = qobject_cast<QAbstractButton *>(sender());
    if (!b)
        return;
    // 三者恒一选中：点已选中的那枚只是回弹，不许全灭（画布始终得有一个当前形状）。
    if (!b->isChecked()) {
        const QSignalBlocker block(b);
        b->setChecked(true);
        return;
    }
    for (QAbstractButton *other : {circleBtn_, squareBtn_, smartPenBtn_}) {
        if (other && other != b && other->isChecked()) {
            const QSignalBlocker block(other);
            other->setChecked(false);
        }
    }
    if (canvas_) {
        const auto shape = static_cast<CompareCanvas::EditShape>(b->property("editShape").toInt());
        canvas_->setEditShape(shape);
        if (shape == CompareCanvas::EditShape::SmartPen && canvas_->editing())
            setStatusText(SuperResPage::tr("智能笔：左键点主体，右键减去多余的部分"));
    }
    syncEditButtons();
}

// 背景色块选中态回填：无效色高亮浅/深棋盘格、命中预设高亮该块、其余高亮自定义。
void SuperResPage::syncBgSwatches()
{
    using namespace superresBackdrop;
    int hit = bgColor_.isValid() ? kPresetCount : -1 - (bgDarkChecker_ ? 1 : 0);
    if (bgColor_.isValid() && bgColor_.alpha() == 255) {
        for (int i = 0; i < kPresetCount; ++i)
            if ((bgColor_.rgb() & 0xFFFFFF) == (QRgb(kPresets[i].rgb) & 0xFFFFFF)) {
                hit = i;
                break;
            }
    }
    for (int i = 0; i < bgSwatches_.size(); ++i) {
        const bool on = i < kCheckerCount ? hit == -1 - i
                      : i == kCustomIndex ? hit == kPresetCount
                                          : hit == i - kCheckerCount;
        QPushButton *sw = bgSwatches_.at(i);
        sw->setChecked(on);
        if (i < kCheckerCount) {
            const QColor base = i == 0 ? QColor(theme::kCheckerLight)
                                       : QColor(theme::kCheckerDeepLight);
            sw->setStyleSheet(
                QStringLiteral("QPushButton{background:%1;border:%2px solid %3;border-radius:4px;}")
                    .arg(base.name(), QString::number(on ? 2 : 1),
                         QColor(on ? theme::kAccent : theme::kBorderStrong).name()));
        } else if (i == kCustomIndex) {
            sw->setStyleSheet(cardSwatchStyle(QRgb(0), false, on));
        } else {
            sw->setStyleSheet(cardSwatchStyle(QRgb(kPresets[i - kCheckerCount].rgb), true, on));
        }
    }
}

// 背景色块点击：0/1 = 浅/深透明棋盘格 / 2..6 = 预设 / 7 = 自定义取色器。
void SuperResPage::onBgClicked(int idx)
{
    using namespace superresBackdrop;
    if (idx < kCheckerCount) {
        bgColor_ = QColor();
        bgDarkChecker_ = idx == 1;
    } else if (idx < kCustomIndex) {
        bgColor_ = QColor(QRgb(kPresets[idx - kCheckerCount].rgb));
        bgColor_.setAlpha(255);
        bgDarkChecker_ = false;
    } else {
        const QColor picked = ColorPickerDialog::getColor(
            bgColor_.isValid() ? bgColor_ : QColor(Qt::white), this,
            SuperResPage::tr("选择抠图背景色"));
        if (!picked.isValid())
            return;   // 取消不赋值，回填选中态恢复高亮
        bgColor_ = picked;
        bgDarkChecker_ = false;
    }
    syncBgSwatches();
    if (canvas_)
        canvas_->setMattingBackdrop(bgColor_, bgDarkChecker_);   // 对比态/编辑态共用
}

void SuperResPage::enterCanvasEdit()
{
    if (lastResultImage_.isNull() || !canvas_)
        return;
    // 原图一起给画布：复原的像素源 + 掩膜红色叠加的底图（bgsub 的 srcImage）。
    canvas_->enterEdit(lastResultImage_, lastOriginal_);
    canvas_->setMattingBackdrop(bgColor_, bgDarkChecker_);
    canvas_->setBrushMode(true);
    // 笔色透明：内建白笔不落痕，真正改 alpha 的落点全在 applyEditStroke。
    canvas_->setBrushColor(Qt::transparent);
    canvas_->setEditBrushRadius(brushSizeSlider_ ? brushSizeSlider_->value()
                                          : CompareCanvas::kEditRadiusDefault);
    canvas_->setEditShape(shapeFromButtons(squareBtn_, smartPenBtn_));
    canvas_->setEditMaskTransparency(maskAlpha_);
    // 掩膜视图是卡上的会话态：画布退出编辑会清掉，重进按勾选框回填。
    canvas_->setEditMaskView(maskViewCheck_ && maskViewCheck_->isChecked());
    syncEditButtons();   // 「确定」可用性跟编辑态走；onEditMethodToggled 里那次同步发生在进编辑前
}

void SuperResPage::exitCanvasEdit()
{
    if (!canvas_ || !canvas_->editing())
        return;
    lastResultImage_ = canvas_->editedResult();
    canvas_->setBrushMode(false);
    canvas_->exitEdit();
    canvas_->showCompare(lastOriginal_, lastResultImage_);
    saveBtn_->setEnabled(true);
    syncEditButtons();   // 同上：退出编辑后「确定」要立刻置灰
}

// 换图/重跑：旧产物作废，编辑态连同涂改一起丢掉（不提交），方法钮必须回弹。
void SuperResPage::dropCanvasEdit()
{
    for (QAbstractButton *b : {eraseBtn_, restoreBtn_}) {
        if (!b)
            continue;
        const QSignalBlocker block(b);   // 挡掉 onEditMethodToggled：这里不提交涂改
        b->setChecked(false);
    }
    if (canvas_ && canvas_->editing()) {
        canvas_->setBrushMode(false);
        canvas_->exitEdit();
    }
    setViewSwitchEnabled(true);
    syncEditButtons();
}

// 智能笔模型目录：本页模型目录（engineDir_）下的 sam/ 优先，再扫默认候选根。
// SAM2 两件（sam2_encoder/sam2_decoder）与 MobileSAM 两件（mobile_sam/mobile_sam_preprocess）
// 任一组齐全即可用，口径同编辑页 EditPage::samModelDir；都不齐全返回空（智能笔钮置灰）。
QString SuperResPage::samModelDir() const
{
    QStringList roots;
    if (!engineDir_.isEmpty())
        roots << engineDir_;
    for (const QString &r : superres::defaultModelRoots())
        if (!roots.contains(r))
            roots << r;
    for (const QString &r : roots) {
        const QString dir = r + QStringLiteral("/sam");
        const QFileInfo sam2(dir + QStringLiteral("/sam2_encoder.onnx"));
        const QFileInfo sam2Dec(dir + QStringLiteral("/sam2_decoder.onnx"));
        const QFileInfo mobile(dir + QStringLiteral("/mobile_sam.onnx"));
        const QFileInfo mobilePre(dir + QStringLiteral("/mobile_sam_preprocess.onnx"));
        if ((sam2.exists() && sam2Dec.exists()) || (mobile.exists() && mobilePre.exists()))
            return dir;
    }
    return {};
}

// 智能笔落点 → 后台跑一次分割。口径同编辑页：引擎用 shared_ptr 捕获（页面可能先析构），工作线程里
// 一次都不碰页面成员；回到主线程先核对还在同一轮编辑里（editGeneration_），迟到的结果直接丢。
void SuperResPage::onSmartPenTriggered(const QVector<QPoint> &pts, const QVector<int> &labels)
{
    if (samDir_.isEmpty()) {
        canvas_->cancelSmartPrompt();
        setStatusText(SuperResPage::tr("找不到智能笔模型：把 sam2_encoder.onnx 与 sam2_decoder.onnx "
                                       "（或 mobile_sam.onnx 与 mobile_sam_preprocess.onnx）放进 models/sam/"));
        return;
    }
    if (!sam_)
        sam_ = std::make_shared<edit::SamEngine>();
    // 本轮编辑第一次用到才转一份 RGB888 原图，之后反复传同一张 QImage：引擎按 cacheKey 认出同一张图，
    // 就不重复编码（每次现转都会得到新 cacheKey，缓存永远不命中）。
    if (samImage_.isNull() || samImageGen_ != editGeneration_) {
        samImage_ = canvas_->editSource().convertToFormat(QImage::Format_RGB888);
        samImageGen_ = editGeneration_;
    }

    const std::shared_ptr<edit::SamEngine> engine = sam_;
    const std::shared_ptr<std::mutex> lock = samLock_;
    const QImage base = samImage_;
    const QString dir = samDir_;
    QPointer<SuperResPage> guard(this);
    const int gen = editGeneration_;
    const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
    setStatusText(SuperResPage::tr("智能笔分割中…"));
    (void)QtConcurrent::run([guard, engine, lock, dir, base, pts, labels, gen, t0] {
        QString why;
        QImage mask;
        {
            const std::lock_guard<std::mutex> held(*lock);   // 引擎串行用，理由见头文件 samLock_
            // 引擎第一次用才读模型，之后复用；setImage 在同一张图上复用 embedding。
            if (!engine->ready() && !engine->load(dir))
                why = engine->error();
            if (why.isEmpty() && !engine->setImage(base))
                why = engine->error();
            if (why.isEmpty()) {
                mask = engine->segment(pts, labels);
                if (mask.isNull())
                    why = engine->error();
            }
        }
        if (!guard)
            return;
        const qint64 ms = QDateTime::currentMSecsSinceEpoch() - t0;
        // 投递给 qApp 而不是 guard：页面没了这份结果也就没人接。
        QMetaObject::invokeMethod(qApp, [guard, mask, why, gen, ms] {
            if (!guard)
                return;
            if (guard->editGeneration_ != gen)
                return;   // 已经不是那一轮编辑了，画布早就不在等这个结果
            if (mask.isNull()) {
                guard->canvas_->cancelSmartPrompt();
                guard->setStatusText(SuperResPage::tr("智能笔没算出来：%1").arg(why));
                return;
            }
            switch (guard->canvas_->applyEditRegion(mask)) {
            case CompareCanvas::RegionResult::Applied:
                guard->setStatusText(SuperResPage::tr("智能笔已更新  ·  用时 %1 ms").arg(ms));
                break;
            case CompareCanvas::RegionResult::Empty:
                guard->setStatusText(SuperResPage::tr("这里没圈出东西，换个位置点"));
                break;
            case CompareCanvas::RegionResult::Stale:
                guard->setStatusText(SuperResPage::tr("等结果时编辑动过，这一下作废"));
                break;
            }
        }, Qt::QueuedConnection);
    });
}

// 「模型目录」按钮：文字 = 目录名末段（窄卡片放不下整条路径），tooltip = 完整路径 + 目录里该有什么。
// 空目录时退化成一句引导语 —— 按钮上写着一串斜杠比「没选」更难懂。
void SuperResPage::syncEngineButton()
{
    if (!engineDirBtn_)
        return;
    const QString name = QFileInfo(engineDir_).fileName();
    if (name.isEmpty()) {
        engineDirBtn_->setText(SuperResPage::tr("选择模型目录"));
        engineDirBtn_->setToolTip(SuperResPage::tr("选择模型根目录"));
        return;
    }
    engineDirBtn_->setText(SuperResPage::tr("模型目录：%1").arg(name));
    engineDirBtn_->setToolTip(QDir::toNativeSeparators(engineDir_));
}


void SuperResPage::onImagesChanged()
{
    if (engine_->running())
        return;
    const int count = files_->currentImages().size();
    setStatusText(count > 0
                      ? SuperResPage::tr("列表内 %1 张图片，只处理当前选中的那张").arg(count)
                      : SuperResPage::tr("列表里还没有图片"));
}

void SuperResPage::showPreview(const QString &path)
{
    // 画布切回原图（换图浏览/新一轮处理开始），旧产物不能再存，编辑态连同涂改一起丢掉。
    dropCanvasEdit();
    lastResultImage_ = QImage();
    saveBtn_->setEnabled(false);
    // 空路径必须走一次 showSingle(空图)：清空列表后画布要跟着空，不能留着上一张。
    // 后台解码（DocCleanPage 同口径）：全分辨率原图同步解码 0.5~2s，切图浏览会冻住；
    // 非空路径解码期间用 showSingle(当前帧) 保留上一张（顺手退对比/编辑态），别摆空态投放区。
    // 迟到落地按路径比对作废。
    previewPending_ = path;
    if (!path.isEmpty() && canvas_->hasImage())
        canvas_->showSingle(canvas_->image());
    else
        canvas_->showSingle(QImage());
    syncEditButtons();
    const QPointer<SuperResPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QImage img = algo::loadImage(path);
        QMetaObject::invokeMethod(qApp, [self, path, img] {
            if (!self || self->previewPending_ != path)
                return;   // 期间用户已经点了别的图，迟到的这份作废
            self->previewPending_.clear();
            self->canvas_->showSingle(img);
        }, Qt::QueuedConnection);
    });
}

int SuperResPage::passesFromUi() const
{
    return (modeFromKey(modeKeyFromUi()) == Mode::Upscale && x16_->isChecked())
               ? 2 : 1;
}

Params SuperResPage::currentParams() const
{
    Params p;
    p.mode = modeFromKey(modeKeyFromUi());
    p.modelKey = model_->currentData().toString();
    p.mattingModelKey = mattingModel_->currentData().toString();
    p.colorModelKey = colorModel_->currentData().toString();
    p.enhanceBgUpscale = bgUpscale_->isChecked();
    p.passes = passesFromUi();
    p.mattingSoft = edgeSoft_->isChecked();
    p.device = device_->currentData().toString();
    p.tile = tile_->value();
    p.padding = padding_->value();
    p.quality = quality_->value();
    return p;
}

void SuperResPage::onRun()
{
    if (engine_->running())
        return;
    const EngineEnv env = detectEngine(engineDir_);
    if (!env.ready()) {
        refreshEnv();
        setStatusText(SuperResPage::tr("引擎未就绪：缺少 %1 项").arg(env.missing.size()),
                      envTip_);
        return;
    }
    const QString cur = files_->currentImage();
    if (cur.isEmpty()) {
        setStatusText(SuperResPage::tr("左侧没有选中图片"));
        return;
    }

    // 编辑态先退掉（方法钮回弹）：新结果出来前不允许在旧产物上继续涂改。
    eraseBtn_->setChecked(false);
    restoreBtn_->setChecked(false);
    exitCanvasEdit();
    const Params params = currentParams();
    inputPath_ = cur;
    showPreview(cur);

    setBatchRunning(true);
    // 引擎建会话要好几秒：遮罩先给一句「在干嘛」，别让人以为卡住了（Upscayl 的 "Hold on..."）。
    runOverlay_->begin();
    runOverlay_->setText(SuperResPage::tr("正在加载引擎与模型…"));
    engine_->start(env, params, { cur });
}

// 「保存结果」：弹文件对话框，默认建议路径沿用原图旁的命名口径；编码仍走 saveProductImage。
void SuperResPage::onSaveResult()
{
    if (lastResultImage_.isNull() || inputPath_.isEmpty())
        return;
    // 编辑态保存的是涂改后的产物（擦除/复原已直接写进画布里的图）；
    // 选了纯色背景则在落盘瞬间合成，棋盘格（浅/深）都保持透明。
    QImage out = lastResultImage_;
    if (canvas_ && canvas_->editing())
        out = canvas_->editedResult();
    if (bgColor_.isValid() && out.hasAlphaChannel()) {
        QImage flat(out.size(), QImage::Format_RGB32);
        flat.fill(bgColor_);
        QPainter pm(&flat);
        pm.drawImage(0, 0, out);
        pm.end();
        out = flat;
    }
    const Params p = currentParams();
    const QString suggested = outputPathFor(p, inputPath_);
    const QString pngFilter = SuperResPage::tr("PNG 图片 (*.png)");
    const QString filters = p.mode == Mode::Matting
                                ? pngFilter
                                : SuperResPage::tr("JPG 图片 (*.jpg)")
                                      + QStringLiteral(";;") + pngFilter;
    const QString path = QFileDialog::getSaveFileName(
        this, SuperResPage::tr("保存结果"), suggested, filters);
    if (path.isEmpty())
        return;

    const QString shown = QDir::toNativeSeparators(path);
    if (saveProductImage(p, out, path))
        setStatusText(SuperResPage::tr("已保存：%1").arg(shown), path);
    else
        setStatusText(SuperResPage::tr("保存失败：%1").arg(shown), path);
}

void SuperResPage::onResetParams()
{
    if (binder_.reset(this, SuperResPage::tr("图像超分与增强"))) {
        syncEngineButton();
        syncModeVisibility();       // 模式行可见性 + 质量滑块可用性 + 示例行
        refreshEnv();
    }
}

