#include "features/docclean/ui/DocCleanPage.h"

#include "ui/Theme.h"
#include "core/image/Filters.h"
#include "core/config/AppConfig.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include "features/docclean/DocDetect.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/FolderTreePanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QTransform>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <algorithm>

namespace {

// 状态点配色（未处理/已处理/已保存）走 Theme 调色板 —— 原来这里写死三个色值，
// 图例 HTML 里又抄一遍，主题一改两处不会跟着动。
QString statusColorHtml(int status)
{
    const char *name = status == 2 ? Theme::kSuccess
                     : status == 1 ? Theme::kWarning
                                   : Theme::kText;
    return QStringLiteral("<span style='color:%1'>●</span>").arg(QLatin1String(name));
}

// 把「旋转 → 反色 → 裁切 → 四点校正」串成一条链。
// 预览（buildDisplay / buildBase）与后台批量线程都走它 —— 这段以前在页面里和批量
// lambda 里各写了一份，改一处忘一处就会「预览看着对、导出却是另一回事」。
QImage applyItemEdits(const QImage &src, int rotate, bool inverted, const QRectF &crop,
                      const QPolygonF &quad, const algo::DocParams &p)
{
    QImage img = src;
    if (img.isNull())
        return img;
    if (rotate)
        img = img.transformed(QTransform().rotate(90.0 * rotate));
    if (inverted)
        img = algo::invert(img);
    if (!crop.isEmpty()) {
        img = p.cropMode == algo::CropMode::LeaveBlank
                  ? algo::cropRectLeaveBlank(img, crop, p.bgColor)
                  : algo::cropRect(img, crop);
    }
    if (quad.size() == 4) {
        img = algo::perspectiveCorrect(img, quad);
    } else if (p.autoTransform && p.autoDetectCorners) {
        // 「自动检测」负责找出四角，「透视校正」负责套用变形 —— 两者同时勾选才自动校正
        const QPolygonF q =
            algo::detectCorners(img, algo::DetectOptions{p.fastCornerDetect, p.cornerSigma});
        if (q.size() == 4)
            img = algo::perspectiveCorrect(img, q);
    }
    return img;
}

// 输出文件命名：<目录>/<前缀><原名><后缀>.<扩展名>
// 扩展名规则：保持原格式 → 沿用源扩展名（透明输出强制 png，jpeg 归一成 jpg）；
//             规格化输出 → 「透明输出 or 格式选 PNG」为 png，否则 jpg。
// 同样由单张保存与批量线程共用（以前是两份手抄，且判据一个写 ==0 一个写 !=1）。
QString buildOutputPath(const QString &dir, const QString &srcPath, const algo::DocParams &p,
                        bool pngFormat, const QString &prefix, const QString &suffix)
{
    const QFileInfo info(srcPath);
    QString ext;
    if (p.paper == algo::PaperSize::Original) {
        ext = info.suffix().toLower();
        if (p.transparentOn)
            ext = QStringLiteral("png");
        if (ext == QLatin1String("jpeg"))
            ext = QStringLiteral("jpg");
    } else {
        ext = (p.transparentOn || pngFormat) ? QStringLiteral("png") : QStringLiteral("jpg");
    }
    return dir + QLatin1Char('/') + prefix + info.completeBaseName() + suffix + QLatin1Char('.')
           + ext;
}

} // namespace

DocCleanPage::DocCleanPage(QWidget *parent)
    : WorkbenchPage(DocCleanPage::tr("文档漂白与矫正"), parent)
{
    setShellModule(binder_.module());
    buildWorkArea();
    buildParamPages();
    buildActions();

    // ---------- 预览调度 ----------
    connect(&previewWatcher_, &QFutureWatcher<QImage>::finished, this, [this] {
        // 迟到的旧任务通知：watcher 已被换成新任务，此刻读 result() 会阻塞等新任务 —— 跳过
        if (!previewJob_.isFinished())
            return;
        if (previewPending_) {
            // 这轮跑的期间参数又变了：中间结果直接丢弃，用最新参数补跑一轮
            previewPending_ = false;
            previewRunning_ = false;
            schedulePreview();
            return;
        }
        previewRunning_ = false;
        if (previewJob_.resultCount() == 0)
            return;
        const QImage out = previewJob_.result();
        if (!out.isNull() && !curPath_.isEmpty()) {
            resCanvas_->setImage(out);
            if (params_.paper == algo::PaperSize::Original)
                resCanvas_->setDpi(out.dotsPerMeterX() > 0
                                       ? int(out.dotsPerMeterX() * 0.0254 / 1000.0 + 0.5) : 96);
        }
    });

    setupParamDebounce(120);
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        schedulePreview();
        // 「改动停手即保存」：挂在这个防抖上，被强杀 / 崩溃也不会丢参数
        saveSettings();
    });

    // ---------- 连接 ----------
    connect(files_, &FolderTreePanel::imageChanged, this, &DocCleanPage::onImageChanged);
    connect(files_, &FolderTreePanel::imagesChanged, this, &DocCleanPage::onImagesChanged);
    connect(files_, &FolderTreePanel::folderChanged, this, [this](const QString &dir) {
        if (dir.isEmpty())
            canvasBar_->setInfo(QString());   // 空串 = 回到构造时给的提示
    });
    // 「适应窗口 / 1:1」已挪到两个画布窗格各自的标题行右端（CanvasPane）——
    // 每个窗格控制自己那张图，比原来「工具条上按一下两张一起动」更符合直觉；
    // 「2× / 标尺 / 滚轮反转」三个入口取消。
    connect(resCanvas_, &ImageCanvas::doubleClicked, this, &DocCleanPage::onOverwriteOriginal);

    // Esc 中断批量
    auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, this, &DocCleanPage::onBatchStop);

    // ---------- 参数持久化 ----------
    // 绑定表：key 与 ini 字段一一对应。出厂默认值来自 binder_.captureDefaults()，
    // 所以上面每个控件都显式设了初值（setValue / setChecked / setCurrentIndex）。
    binder_.bind("contrast", contrast_);
    binder_.bind("gamma", gamma_);
    binder_.bind("autoQuant", autoQuant_);
    binder_.bind("sharpen", sharpen_);
    binder_.bind("grayEnh", grayEnh_);
    binder_.bind("grayEnhStrength", grayEnhStrength_);
    binder_.bind("reduceNoise", reduceNoise_);
    binder_.bind("reduceNoiseStrength", reduceNoiseStrength_);
    binder_.bind("bleachOn", bleachOn_);
    binder_.bind("bleachMode", bleachMode_);
    binder_.bind("bleachAlgo", bleachAlgo_);
    binder_.bind("strength", strength_);
    binder_.bind("depth", depth_);
    binder_.bind("colorThreshold", colorThr_);
    binder_.bind("autoDetect", autoDetect_);
    binder_.bind("autoTransform", autoTransform_);
    binder_.bind("fastDetect", fastDetect_);
    binder_.bind("cornerSigma", cornerSigma_);
    binder_.bind("cropMode", cropMode_);
    binder_.bind("despeckle", despeckle_);
    binder_.bind("despeckleRadius", despeckleRadius_);
    binder_.bind("replaceBg", replaceBg_);
    binder_.bind("bgTol", bgTol_);
    binder_.bind("transparent", transparent_);
    binder_.bind("transThreshold", transThreshold_);
    binder_.bind("darken", darken_);
    // 背景色没有对应控件（由调色板对话框改）→ 用一对回调接入
    binder_.bindValue("bgColor",
                      [this] { return QVariant::fromValue<uint>(bgColor_); },
                      [this](const QVariant &v) {
                          bgColor_ = v.toUInt();
                          params_.bgColor = bgColor_;
                          bgColorBtn_->setText(QColor(bgColor_).name());
                      });
    binder_.bind("paper", paper_);
    binder_.bind("landscape", landscape_);
    binder_.bind("dpi", dpi_);
    binder_.bind("snapDpi", snapDpi_);
    binder_.bind("outFormat", outFormat_);
    binder_.bind("quality", quality_);
    binder_.bind("prefix", prefix_);
    binder_.bind("suffix", suffix_);
    binder_.bind("autoSave", autoSave_);
    // 输出目录属于「用户选的路径」而不是参数 → 重置时保留
    binder_.bindPath("outDir", &outDir_);

    // 先抓一份出厂默认值，再读 config/docclean.ini（参数存在软件运行目录下，便携）
    binder_.captureDefaults();
    loadSettings();
}

// ---------------------------------------------------------------- 参数持久化
//
// 参数存进软件运行目录下的 config/docclean.ini（便携、可整包拷走），不写注册表。
// 绑定表与出厂默认值都在构造函数里交给 ParamBinder。

// ---------------------------------------------------------------- 四区构建

void DocCleanPage::buildWorkArea()
{
    // ---------- ④ 下方工作区：左目录树 + 双画布 ----------
    files_ = new FolderTreePanel;
    setFilePanel(files_);
    files_->setLegend(DocCleanPage::tr("%1未处理 %2已处理 %3已保存")
                          .arg(statusColorHtml(0), statusColorHtml(1), statusColorHtml(2)));

    // 双画布
    auto *center = new QWidget;
    auto *centerBox = new QVBoxLayout(center);
    centerBox->setContentsMargins(0, 0, 0, 0);
    centerBox->setSpacing(8);

    srcCanvas_ = new ImageCanvas;
    resCanvas_ = new ImageCanvas;
    srcCanvas_->setObjectName(QStringLiteral("SrcCanvas"));
    resCanvas_->setObjectName(QStringLiteral("ResCanvas"));
    // 「漂白结果」装的是产物：空态不给「点击或拖入图片」入口（那是在邀请一个没意义的动作）
    resCanvas_->setDropZoneEnabled(false);

    auto *canvasSplit = new QSplitter(Qt::Horizontal);
    canvasSplit->setChildrenCollapsible(false);
    canvasSplit->setHandleWidth(8);
    canvasSplit->addWidget(makeCanvasPane(DocCleanPage::tr("原图 / 处理基底"), srcCanvas_));
    auto *resPane = makeCanvasPane(DocCleanPage::tr("漂白结果"), resCanvas_);
    canvasSplit->addWidget(resPane);
    // 进度条宿主：与「批量压缩」「马赛克拼图」一样放在结果窗格标题行右端
    progress_ = resPane->progressBar();
    progress_->setRange(0, 100);
    canvasSplit->setSizes({560, 560});
    centerBox->addWidget(canvasSplit, 1);

    canvasBar_ = new CanvasInfoBar(DocCleanPage::tr("在左侧目录树中选择图片"));
    centerBox->addWidget(canvasBar_);

    workArea()->addWidget(makeSplitter({files_, center}, {0, 1}, {270, 910}, QStringLiteral("workspace")), 1);
}

void DocCleanPage::buildParamPages()
{
    // ---------- ② 上方参数控制区 ----------
    // ==== 分区① 调整矫正（原「常用」+「预处理」+「矫正裁切」合并，相似功能同卡片）====
    addParamPage(DocCleanPage::tr("调整矫正"));
    buildToneCard();
    buildBleachCard();
    buildCorrectionCard();
    // ==== 分区② 后处理与输出 ====
    // 3 张卡片：行数接近（5 / 3+说明 / 3+说明），每行都占满卡片宽度。
    addParamPage(DocCleanPage::tr("后处理与输出"));
    buildPostCard();
    buildOutputCard();
    buildFileCard();
    params()->selectFirst();   // 建页过程中当前分区会跟到最后一次 addPage，复位到第一个
}

// 「图像调整」卡：旋转/反色 + 对比度/伽马 + 自动色阶/锐化/灰度增强/降噪
void DocCleanPage::buildToneCard()
{
    auto *card = params()->addCard(DocCleanPage::tr("图像调整"), 176);
    auto *rotL = Theme::iconButton(QStringLiteral("rotateL"), DocCleanPage::tr("左旋 90°"), 24);
    auto *rotR = Theme::iconButton(QStringLiteral("rotateR"), DocCleanPage::tr("右旋 90°"), 24);
    auto *invBtn = Theme::iconButton(QStringLiteral("invert"), DocCleanPage::tr("反色"), 24);
    // 一行三个动作按钮 → 三等分铺满整行（用户确认「按钮行也等分」）。
    // iconButton 默认 setFixedSize(24,24)，这里放开宽度（只锁高度），交给 addEvenRow 均分。
    for (auto *b : {rotL, rotR, invBtn}) {
        b->setMinimumWidth(0);
        b->setMaximumWidth(QWIDGETSIZE_MAX);
        b->setFixedHeight(24);
    }
    card->addEvenRow({rotL, rotR, invBtn}, 5);

    // 对比度 | 伽马：默认一行两个滑动条
    const auto tone = card->addSliderPair(
        DocCleanPage::tr("对比度"), -100, 100, 0,
        [this](int v) { params_.contrast = v; onParamChanged(); },
        DocCleanPage::tr("伽马"), 2, 50, 10,
        [this](int v) { params_.gamma = v / 10.0; onParamChanged(); },
        1.0, 10.0);
    contrast_ = tone.sliderA;
    gamma_ = tone.sliderB;
    contrast_->setToolTip(DocCleanPage::tr("整体对比度，负值变柔、正值变硬"));
    gamma_->setToolTip(DocCleanPage::tr("伽马值 0.2–5.0，越大中间调越亮"));

    autoQuant_ = ParamCard::makeCheck(DocCleanPage::tr("自动色阶"), DocCleanPage::tr("按百分位重新拉伸出黑白场"));
    sharpen_ = new QCheckBox(DocCleanPage::tr("锐化"));
    {
        // 一行两个复选框 → 左右各一半
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(autoQuant_);
        halves.second->addWidget(sharpen_);
    }

    // 灰度增强 ☐ + 滑块 | 降噪 ☐ + 滑块：复选框兼作标签与开关，一行两组、左右各一半
    grayEnh_ = ParamCard::makeCheck(DocCleanPage::tr("灰度增强"), DocCleanPage::tr("转灰后做 S 形对比拉伸，灰字更实"));
    reduceNoise_ = ParamCard::makeCheck(DocCleanPage::tr("降噪"), DocCleanPage::tr("3×3 中值滤波，压掉纸张颗粒噪点"));

    const auto noise = card->addSliderPairWith(
        grayEnh_, 0, 100, 50,
        [this](int v) { params_.grayEnhanceStrength = v; onParamChanged(); },
        reduceNoise_, 0, 100, 30,
        [this](int v) { params_.reduceNoiseStrength = v; onParamChanged(); });
    grayEnhStrength_ = noise.sliderA;
    reduceNoiseStrength_ = noise.sliderB;
    grayEnhStrength_->setAccessibleName(DocCleanPage::tr("灰度增强强度"));
    grayEnhStrength_->setToolTip(DocCleanPage::tr("勾选「灰度增强」后才生效"));
    reduceNoiseStrength_->setAccessibleName(DocCleanPage::tr("降噪强度"));
    reduceNoiseStrength_->setToolTip(DocCleanPage::tr("勾选「降噪」后才生效"));

    connect(rotL, &QPushButton::clicked, this, &DocCleanPage::onRotateLeft);
    connect(rotR, &QPushButton::clicked, this, &DocCleanPage::onRotateRight);
    connect(invBtn, &QPushButton::clicked, this, &DocCleanPage::onInvert);
    connect(autoQuant_, &QCheckBox::toggled, this,
            [this](bool on) { params_.autoQuantize = on; onParamChanged(); });
    connect(sharpen_, &QCheckBox::toggled, this,
            [this](bool on) { params_.sharpenOn = on; onParamChanged(); });
    connect(grayEnh_, &QCheckBox::toggled, this,
            [this](bool on) { params_.grayEnhanceOn = on; onParamChanged(); });
    connect(reduceNoise_, &QCheckBox::toggled, this,
            [this](bool on) { params_.reduceNoiseOn = on; onParamChanged(); });
}

// 「漂白」卡：开关/方式/算法 + 强度/深度/彩色保留 + 三档强度预设
void DocCleanPage::buildBleachCard()
{
    auto *card = params()->addCard(DocCleanPage::tr("漂白"), 176);
    bleachOn_ = new QCheckBox(DocCleanPage::tr("启用漂白"));
    bleachOn_->setChecked(true);
    bleachMode_ = new QComboBox;
    bleachMode_->addItems({DocCleanPage::tr("黑白"), DocCleanPage::tr("彩色")});
    bleachMode_->setAccessibleName(DocCleanPage::tr("漂白方式"));
    bleachMode_->setToolTip(DocCleanPage::tr("彩色模式保留红蓝笔迹与公章"));
    ParamCard::hugContents(bleachMode_);
    // 「开关 + 方式 + 算法」压成一行 —— 三者都是漂白**模式**选择，属同类项，
    // 排在同一行后卡片由 5 行降到 4 行，整行卡片高度随之下降约一整行。
    // ⚠️ 下拉框宽度取决于**最长条目**：原来的「自适应阈值」会把这行顶破（实测超约 11px），
    //    缩成「自适应」，完整解释放 tooltip（全项目约定：条目要短）。
    bleachAlgo_ = new QComboBox;
    bleachAlgo_->addItems({DocCleanPage::tr("实时"), DocCleanPage::tr("快速"),
                           DocCleanPage::tr("自适应")});
    bleachAlgo_->setAccessibleName(DocCleanPage::tr("算法"));
    bleachAlgo_->setToolTip(DocCleanPage::tr("实时=均值背景除法，快速=中值背景除法，自适应=局部阈值"));
    ParamCard::hugContents(bleachAlgo_);
    // 「启用漂白 + 方式 + 算法」= 一行三个参数值 → 三组等分整行（各占 1/3）。
    // 第一组就是复选框本身（兼作名称），故名称传空串；addEvenLabeledRow 会跳过空标签。
    card->addEvenLabeledRow({QString(), DocCleanPage::tr("方式"), DocCleanPage::tr("算法")},
                            {bleachOn_, bleachMode_, bleachAlgo_});

    strength_ = card->addSlider(DocCleanPage::tr("强度"), 0, 100, 60,
                                [this](int v) { params_.strength = v; onParamChanged(); }).slider;
    strength_->setToolTip(DocCleanPage::tr("背景白化的力度：越大底纹除得越干净，黑白场拉得也越开"));

    // 深度 | 彩色保留：默认一行两个滑动条
    const auto detail = card->addSliderPair(
        DocCleanPage::tr("深度"), 0, 100, 60,
        [this](int v) { params_.depth = v; onParamChanged(); },
        DocCleanPage::tr("彩色保留"), 0, 100, 35,
        [this](int v) { params_.colorThreshold = v; onParamChanged(); });
    depth_ = detail.sliderA;
    colorThr_ = detail.sliderB;
    depth_->setToolTip(DocCleanPage::tr("字迹压黑的力度：越大中间调越暗"));
    colorThr_->setToolTip(DocCleanPage::tr("彩色方式下，饱和度高于此值的像素保留原色（笔迹、公章）"));

    // 强度/深度三档快捷预设（对应参考软件的 小/中/大 跨度量与深度量）
    auto *presetLabel = new QLabel(DocCleanPage::tr("强度预设"));   // 按文字宽度自适应
    auto *presetS = new QPushButton(DocCleanPage::tr("小"));
    auto *presetM = new QPushButton(DocCleanPage::tr("中"));
    auto *presetL = new QPushButton(DocCleanPage::tr("大"));
    for (auto *b : {presetS, presetM, presetL})
        b->setCursor(Qt::PointingHandCursor);
    presetS->setToolTip(DocCleanPage::tr("轻度漂白：强度 30 / 深度 30（浅底纹）"));
    presetM->setToolTip(DocCleanPage::tr("中度漂白：强度 60 / 深度 60（默认）"));
    presetL->setToolTip(DocCleanPage::tr("重度漂白：强度 90 / 深度 90（深底纹、阴影）"));
    // 名称 + 三个等分按钮：名称按内容定宽，「小/中/大」平分整行剩余宽度（用户确认「按钮行也等分」）
    {
        auto *row = card->addRowLayout(4);
        row->addWidget(presetLabel);
        for (auto *b : {presetS, presetM, presetL}) {
            b->setSizePolicy(QSizePolicy::Ignored, b->sizePolicy().verticalPolicy());
            row->addWidget(b, 1);
        }
    }
    const auto applyPreset = [this](int v) {
        if (strength_)
            strength_->setValue(v);
        if (depth_)
            depth_->setValue(v);
    };
    connect(presetS, &QPushButton::clicked, this, [applyPreset] { applyPreset(30); });
    connect(presetM, &QPushButton::clicked, this, [applyPreset] { applyPreset(60); });
    connect(presetL, &QPushButton::clicked, this, [applyPreset] { applyPreset(90); });

    connect(bleachOn_, &QCheckBox::toggled, this,
            [this](bool on) { params_.bleachOn = on; onParamChanged(); });
    connect(bleachMode_, &QComboBox::currentIndexChanged, this, [this](int i) {
        params_.bleachMode = i == 0 ? algo::BleachMode::BlackWhite : algo::BleachMode::Color;
        onParamChanged();
    });
    connect(bleachAlgo_, &QComboBox::currentIndexChanged, this, [this](int i) {
        params_.bleachAlgo = algo::BleachAlgo(i);
        onParamChanged();
    });
}

// 「矫正与裁切」卡：四角检测/四点校正/八点裁切/清除选区 + 各自参数
void DocCleanPage::buildCorrectionCard()
{
    // 四个「选区工具」按钮功能同类、外观同类 → **连成一个 2×2 工具块**，
    // 中间不再夹参数行；各自的参数（自动检测/透视校正/快速、平滑 σ、裁切方式）统一排在下方。
    // （一行塞 4 个放不下：按钮 padding 2px 8px + 15px 图标 + 4 字 ≈ 84px，4 个需 351px，
    //   而 3 张卡片时内容区只有约 303px。）
    auto *card = params()->addCard(DocCleanPage::tr("矫正与裁切"), 176);
    detectBtn_ = Theme::glyphButton(QStringLiteral("corners"), DocCleanPage::tr("四角检测"),
                                    DocCleanPage::tr("自动找出纸张四角并画在原图上，之后可手动拖动微调"));
    correctBtn_ = Theme::glyphButton(QStringLiteral("check"), DocCleanPage::tr("四点校正"),
                                     DocCleanPage::tr("按当前四角做透视校正；四角还没定时先点「四角检测」"));
    cropBtn_ = Theme::glyphButton(QStringLiteral("crop"), DocCleanPage::tr("八点裁切"));
    cropBtn_->setCheckable(true);
    cropBtn_->setToolTip(DocCleanPage::tr("在原图上拖动 8 个控制点"));
    auto *resetBtn = Theme::glyphButton(QStringLiteral("undo"), DocCleanPage::tr("清除选区"),
                                        DocCleanPage::tr("清掉已定的四角与裁切点，回到未选区状态"));
    // 上一行＝自动矫正（四角检测 / 四点校正），下一行＝手动选区（八点裁切 / 清除选区）
    card->addEvenRow({detectBtn_, correctBtn_}, 5);
    card->addEvenRow({cropBtn_, resetBtn}, 5);

    // ---------- 以下是上面这些工具的参数 ----------
    autoDetect_ = new QCheckBox(DocCleanPage::tr("自动检测"));
    autoDetect_->setChecked(true);
    autoDetect_->setToolTip(DocCleanPage::tr("处理时若未指定四点则自动检测边界"));
    autoTransform_ = ParamCard::makeCheck(DocCleanPage::tr("透视校正"), DocCleanPage::tr("处理时自动做一次透视校正"));
    fastDetect_ = new QCheckBox(DocCleanPage::tr("快速"));
    fastDetect_->setChecked(true);
    fastDetect_->setToolTip(DocCleanPage::tr("先把图缩到 480px 再检测，快但精度略低；不勾则用 960px 精检测"));
    // 一行三个参数 → 均分三等份（与上面两行 50/50 的工具按钮成网格）
    card->addEvenRow({autoDetect_, autoTransform_, fastDetect_}, 10);

    // 「平滑 σ」与「裁切方式」压成一行：两者都是上面那些工具的参数（同类项），
    // 合并后卡片由 5 行降到 4 行。滑块用 appendSlider 塞进自定义行，占据剩余宽度。
    cropMode_ = new QComboBox;
    cropMode_->addItems({DocCleanPage::tr("切除"), DocCleanPage::tr("留白")});
    cropMode_->setAccessibleName(DocCleanPage::tr("裁切方式"));
    cropMode_->setToolTip(DocCleanPage::tr("切除 = 输出尺寸变小；留白 = 保持原尺寸，切掉的部位补白"));
    ParamCard::hugContents(cropMode_);
    {
        // 「平滑 σ + 裁切方式」= 一行两个参数值 → 左右各占 50%（滑块吃掉本半栏剩余宽度）
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(new QLabel(DocCleanPage::tr("平滑 σ")));
        // 四角检测平滑强度（对应参考软件的 ConersDetectSigma）
        cornerSigma_ = card->appendSlider(halves.first, 5, 30, 18,
                                          [this](int v) { params_.cornerSigma = v / 10.0; },
                                          10.0).slider;
        cornerSigma_->setToolTip(DocCleanPage::tr("四角检测前先做平滑（0.5~3.0）：越大越抗纸张纹理与噪点，\n"
                                                  "越小越能保留细微边界"));
        halves.second->addWidget(new QLabel(DocCleanPage::tr("裁切方式")));
        halves.second->addWidget(cropMode_);
    }

    connect(detectBtn_, &QPushButton::clicked, this, &DocCleanPage::onDetectCorners);
    connect(correctBtn_, &QPushButton::clicked, this, &DocCleanPage::onApplyCorrect);
    connect(autoDetect_, &QCheckBox::toggled, this,
            [this](bool on) { params_.autoDetectCorners = on; onParamChanged(); });
    connect(autoTransform_, &QCheckBox::toggled, this,
            [this](bool on) { params_.autoTransform = on; onParamChanged(); });
    connect(fastDetect_, &QCheckBox::toggled, this,
            [this](bool on) { params_.fastCornerDetect = on; onParamChanged(); });
    connect(cropBtn_, &QPushButton::toggled, this, [this](bool) { onCropToggle(); });
    connect(resetBtn, &QPushButton::clicked, this, &DocCleanPage::onQuadReset);
    connect(cropMode_, &QComboBox::currentIndexChanged, this, [this](int i) {
        params_.cropMode = i == 0 ? algo::CropMode::Clip : algo::CropMode::LeaveBlank;
        applyCurrentToCanvas();
    });
}

// 「图像后处理」卡：去麻点/换背景/透明 PNG 三行开关 + 背景色/灰度加黑
void DocCleanPage::buildPostCard()
{
    auto *card = params()->addCard(DocCleanPage::tr("图像后处理"), 176);

    // 行序遵循「UI 相似的东西必须相邻」：三行「☐ + 滑块」形态完全一致的开关连成一块，
    // 两行纯参数（背景色 / 灰度加黑）排在开关块之后。原来是「开关 / 参数」交替
    // （☐去麻点 → 灰度加黑 → ☐换背景 → 背景色 → ☐透明 PNG），开关被隔断、左边缘呈锯齿。

    // 去麻点 ☐ + 半径滑块（复选框当名称，滑块紧跟名称 —— 不再拉平到 72px 名称列）
    despeckle_ = ParamCard::makeCheck(DocCleanPage::tr("去麻点"), DocCleanPage::tr("抹掉孤立的深色小点"));
    despeckleRadius_ = card->addSliderWith(despeckle_, 1, 4, 2,
                                           [this](int v) {
                                               params_.despeckleRadius = v;
                                               onParamChanged();
                                           }).slider;
    despeckleRadius_->setAccessibleName(DocCleanPage::tr("去麻点半径"));
    despeckleRadius_->setToolTip(DocCleanPage::tr("多大的点算麻点（1~4），勾选「去麻点」后生效"));

    // 换背景 ☐ + 容差滑块
    replaceBg_ = ParamCard::makeCheck(DocCleanPage::tr("换背景"), DocCleanPage::tr("把接近白色的背景替换成指定颜色"));
    bgTol_ = card->addSliderWith(replaceBg_, 1, 100, 20,
                                 [this](int v) { params_.bgTolerance = v; onParamChanged(); }).slider;
    bgTol_->setAccessibleName(DocCleanPage::tr("背景容差"));
    bgTol_->setToolTip(DocCleanPage::tr("多大色差还算背景：越大被换掉的越多，太大会吃掉浅色字迹"));

    // 透明 PNG ☐ + 透明阈值滑块
    transparent_ = ParamCard::makeCheck(DocCleanPage::tr("透明 PNG"), DocCleanPage::tr("把漂白后的白底变成透明"));
    transThreshold_ = card->addSliderWith(transparent_, 200, 255, 240,
                                          [this](int v) {
                                              params_.transparentThreshold = v;
                                              onParamChanged();
                                          }).slider;
    transThreshold_->setAccessibleName(DocCleanPage::tr("透明阈值"));
    transThreshold_->setToolTip(DocCleanPage::tr("亮于该阈值的像素变为全透明"));

    // ---------- 以上三行是开关，以下是一行纯参数 ----------
    // 背景色（「换背景」的参数，紧跟开关块）+ 灰度加黑（无开关的独立参数）压成一行。
    // ⚠️ 这一合并是必须的：QTabWidget 的高度取**所有页 sizeHint 的最大值**，
    //    本卡片原本 5 行（hint 170）会把「调整矫正」页的卡片行一起撑高到 175。
    bgColorBtn_ = new QPushButton(QColor(bgColor_).name());
    bgColorBtn_->setAccessibleName(DocCleanPage::tr("背景颜色"));
    bgColorBtn_->setToolTip(DocCleanPage::tr("选择替换后的背景颜色"));
    bgColorBtn_->setFixedWidth(68);
    {
        // 「背景色 + 灰度加黑」= 一行两个参数值 → 左右各占 50%
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(new QLabel(DocCleanPage::tr("背景色")));   // 按文字宽度自适应
        halves.first->addWidget(bgColorBtn_);
        halves.first->addStretch(1);   // 色块按钮固定宽，余量留在本半栏末尾
        halves.second->addWidget(new QLabel(DocCleanPage::tr("灰度加黑")));
        // 灰度加黑（0 即不加深）
        darken_ = card->appendSlider(halves.second, 0, 100, 0,
                                     [this](int v) { params_.darken = v; onParamChanged(); }).slider;
        darken_->setToolTip(DocCleanPage::tr("把浅灰字迹压深"));
    }

    connect(despeckle_, &QCheckBox::toggled, this,
            [this](bool on) { params_.despeckleOn = on; onParamChanged(); });
    connect(replaceBg_, &QCheckBox::toggled, this,
            [this](bool on) { params_.replaceBgOn = on; onParamChanged(); });
    connect(transparent_, &QCheckBox::toggled, this,
            [this](bool on) { params_.transparentOn = on; onParamChanged(); });
    connect(bgColorBtn_, &QPushButton::clicked, this, &DocCleanPage::onPickBgColor);
}

// 「输出规格」卡：页面规格/DPI + 格式/质量
void DocCleanPage::buildOutputCard()
{
    auto *card = params()->addCard(DocCleanPage::tr("输出规格"), 176);
    // 行1：规格 + 横向；行2：DPI + 对齐标准 DPI；行3：格式 + 质量；行4：说明
    // 三行都是「一行两个参数」→ 用 addHalfRow 保证左右各占 50%
    paper_ = new QComboBox;
    paper_->addItems({DocCleanPage::tr("按原图"), DocCleanPage::tr("A4 规格化"),
                      DocCleanPage::tr("B5 规格化")});
    paper_->setAccessibleName(DocCleanPage::tr("页面规格"));
    paper_->setToolTip(DocCleanPage::tr("按原图＝保留原尺寸；A4/B5＝按 DPI 规格化并居中"));
    ParamCard::hugContents(paper_);
    landscape_ = new QCheckBox(DocCleanPage::tr("横向"));
    {
        const auto halves = card->addHalfRow(8);
        auto *paperLabel = new QLabel(DocCleanPage::tr("规格"));   // 名称按文字宽度自适应
        halves.first->addWidget(paperLabel);
        halves.first->addWidget(paper_);
        halves.first->addStretch(1);
        halves.second->addWidget(landscape_);
    }

    dpi_ = new QSpinBox;
    dpi_->setRange(72, 1200);
    dpi_->setValue(300);
    dpi_->setAccessibleName(DocCleanPage::tr("输出 DPI"));
    ParamCard::hugSpin(dpi_);   // 上限 1200 是 4 位数，写死 62 会把末位裁掉
    snapDpi_ = ParamCard::makeCheck(
        DocCleanPage::tr("对齐标准 DPI"),
        DocCleanPage::tr("把分辨率吸附到 72/96/150/300/600/1200/1440/2880"));
    {
        const auto halves = card->addHalfRow(8);
        auto *dpiLabel = new QLabel(QStringLiteral("DPI"));
        halves.first->addWidget(dpiLabel);
        halves.first->addWidget(dpi_);
        halves.first->addStretch(1);
        halves.second->addWidget(snapDpi_);
    }

    // 行3：格式 + 质量（与文件命名分开：这里是图像本身的规格）
    outFormat_ = new QComboBox;
    outFormat_->addItems({QStringLiteral("PNG"), QStringLiteral("JPG")});
    outFormat_->setAccessibleName(DocCleanPage::tr("输出格式"));
    outFormat_->setToolTip(DocCleanPage::tr("规格化输出格式（按原图输出时沿用原扩展名）"));
    ParamCard::hugContents(outFormat_);
    quality_ = new QSlider(Qt::Horizontal);
    quality_->setRange(40, 100);
    quality_->setValue(92);
    quality_->setAccessibleName(DocCleanPage::tr("输出质量"));
    quality_->setToolTip(DocCleanPage::tr("只对 JPG 输出生效；PNG 无损，不受这个滑块影响"));
    qualityValue_ = new QLabel(QStringLiteral("92"));
    qualityValue_->setObjectName(QStringLiteral("Hint"));
    qualityValue_->setFixedWidth(24);
    qualityValue_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    {
        const auto halves = card->addHalfRow(8);
        auto *formatLabel = new QLabel(DocCleanPage::tr("格式"));
        halves.first->addWidget(formatLabel);
        halves.first->addWidget(outFormat_);
        halves.first->addStretch(1);

        auto *qualityLabel = new QLabel(DocCleanPage::tr("质量"));
        halves.second->addWidget(qualityLabel);
        halves.second->addWidget(quality_, 1);
        halves.second->addWidget(qualityValue_);
    }

    connect(paper_, &QComboBox::currentIndexChanged, this, [this](int i) {
        params_.paper = algo::PaperSize(i);
        onParamChanged();
    });
    connect(landscape_, &QCheckBox::toggled, this,
            [this](bool on) { params_.landscape = on; onParamChanged(); });
    connect(dpi_, &QSpinBox::valueChanged, this,
            [this](int v) { params_.dpi = v; onParamChanged(); });
    connect(snapDpi_, &QCheckBox::toggled, this,
            [this](bool on) { params_.snapDpi = on; onParamChanged(); });
    connect(quality_, &QSlider::valueChanged, this, [this](int v) {
        if (qualityValue_)
            qualityValue_->setText(QString::number(v));
        params_.outputQuality = v;
        onParamChanged();   // 走防抖：既刷新预览，也把参数落盘
    });
    // 输出格式只影响保存，不参与预览 → 同样走防抖，保证被强杀也不丢
    connect(outFormat_, &QComboBox::currentIndexChanged, this, [this] { onParamChanged(); });

    card->addHint(DocCleanPage::tr("「按原图」保留原尺寸 / DPI / EXIF；\n"
                                 "A4、B5 规格化并居中。"));
}

// 「文件输出」卡：前缀/后缀 + 自动保存 + 输出目录
void DocCleanPage::buildFileCard()
{
    auto *card = params()->addCard(DocCleanPage::tr("文件输出"), 176);
    // 行1：输出方式；行2：前缀 + 后缀；行3：自动保存；行4：输出目录；行5：实时说明
    // 「输出方式」三件套（方式下拉 / 目录按钮跟随 / 实时示例说明）照批量压缩页的模板：
    // 结果写到哪里在卡片上**用具体文件名写出来**，而不是让用户背「前缀 + 原名 + 后缀」的公式。
    outMode_ = card->addComboRow(DocCleanPage::tr("输出方式"),
                                 {DocCleanPage::tr("子目录"),
                                  DocCleanPage::tr("原路径重命名"),
                                  DocCleanPage::tr("指定路径")});
    // 出厂默认「子目录」：结果落在源图旁的「漂白输出」里，原图与源目录都不动。
    outMode_->setToolTip(DocCleanPage::tr(
        "结果写到哪里：\n"
        "· 子目录 —— 写到源图所在目录下的「漂白输出」，原图不动；\n"
        "· 原路径重命名 —— 写在源图所在目录，文件名 = 原名 + 后缀（已带该后缀的会被跳过）；\n"
        "· 指定路径 —— 写到下面选的目录，未选时按「子目录」处理。"));

    prefix_ = new QLineEdit;
    prefix_->setPlaceholderText(DocCleanPage::tr("（空）"));
    prefix_->setAccessibleName(DocCleanPage::tr("文件名前缀"));
    suffix_ = new QLineEdit(DocCleanPage::tr("_漂白"));
    suffix_->setAccessibleName(DocCleanPage::tr("文件名后缀"));
    card->addPairRow(DocCleanPage::tr("前缀"), prefix_, DocCleanPage::tr("后缀"), suffix_);
    // 命名只影响保存，不参与预览 → 走防抖，既刷新也落盘；说明行要立即跟着变
    connect(prefix_, &QLineEdit::textChanged, this, [this] {
        updateOutputHint();
        onParamChanged();
    });
    connect(suffix_, &QLineEdit::textChanged, this, [this] {
        updateOutputHint();
        onParamChanged();
    });
    connect(outMode_, &QComboBox::currentIndexChanged, this, [this] {
        refreshOutDirButton();
        updateOutputHint();
        onParamChanged();
    });

    // 名字跟着操作区按钮走：按钮已由「一键处理」改名为「开始处理」
    // 这个开关与「保存」按钮效果相同（都是落盘），只是触发时机不同 → 提示里写明
    autoSave_ = new QCheckBox(DocCleanPage::tr("处理后自动保存"));
    autoSave_->setToolTip(DocCleanPage::tr("勾选后点「开始处理」会顺手写入输出目录（等效于点「保存」）；\n"
                                           "不勾选则「开始处理」只刷新预览，要落盘得单独点「保存」"));
    card->addInlineRow({autoSave_}, 0);

    outDirBtn_ = Theme::glyphButton(QStringLiteral("folder"),
                                    DocCleanPage::tr("输出目录：漂白输出"));
    outDirBtn_->setAccessibleName(DocCleanPage::tr("输出目录"));
    outDirBtn_->setToolTip(DocCleanPage::tr("仅「指定路径」可用；未指定时输出到源图旁的「漂白输出」"));
    card->addWidget(outDirBtn_);

    // 实时说明行（objectName=Hint）：三种方式各写一句、≤16 汉字不折行，口径同批量压缩页
    outputHint_ = new QLabel;
    outputHint_->setObjectName(QStringLiteral("Hint"));
    outputHint_->setWordWrap(true);
    card->addWidget(outputHint_);

    connect(outDirBtn_, &QPushButton::clicked, this, &DocCleanPage::onPickOutDir);
}


void DocCleanPage::buildActions()
{
    // ---------- ③ 右上操作区（挂在参数卡片行最右侧，与卡片等高）----------
    // 「一键处理」与「批量处理」原本是两个按钮，但走的是**同一条流水线**
    // （自动检测四角 → 透视校正 → 漂白 → 输出），只是作用对象不同，属于功能重复。
    // 合并为「范围 + 开始处理」：范围决定处理当前图片还是当前目录全部。
    range_ = new QComboBox;
    range_->addItems({DocCleanPage::tr("当前图片"), DocCleanPage::tr("当前目录全部")});
    range_->setAccessibleName(DocCleanPage::tr("处理范围"));
    range_->setToolTip(DocCleanPage::tr("「当前图片」只处理并预览选中的那张，勾了「处理后自动保存」才写盘；\n"
                                        "「当前目录全部」批量处理并保存目录内的所有图片"));
    ParamCard::hugContents(range_);
    {
        // 必须插在按钮之前（addAction 也插在末尾弹性项前，调用顺序即自上而下的顺序）
        auto *rowWidget = new QWidget;
        // 裸 QWidget 会命中全局 `QWidget { background: {{window}} }`，在白色操作面板上
        // 显出一条窗口灰的横带（与上下按钮底色明显不同）→ 标成 ActionRow，样式表里刷成透明底
        rowWidget->setObjectName(QStringLiteral("ActionRow"));
        auto *lay = new QHBoxLayout(rowWidget);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(4);
        lay->addWidget(new QLabel(DocCleanPage::tr("范围")));
        lay->addWidget(range_);
        lay->addStretch(1);
        addActionWidget(rowWidget);
    }

    // 「开始处理」与「保存」的分工（文案层面必须说清，否则看起来像重复功能）：
    //   开始处理 = 处理 + 预览（范围＝当前图片时不写盘，除非勾了「处理后自动保存」）
    //   保存     = 只落盘（不检测四角、不刷新预览）
    // 两者都是本模块的「主操作」→ 用强调色按钮（accent=true）与次级动作区分开。
    runBtn_ = addAction(DocCleanPage::tr("开始处理"), QStringLiteral("run"),
                        DocCleanPage::tr("按「范围」跑一遍流水线（检测四角 → 透视校正 → 漂白）并刷新预览。\n"
                                         "是否写盘由「范围」和「处理后自动保存」决定。"),
                        true);

    // 「打印 | 保存」并排一行（左打印、右保存）：两个都是「单张动作」，
    // 合到一行既省纵向空间，也把「辅助动作 / 落盘动作」摆在同一层。
    auto *printBtn = Theme::glyphButton(QStringLiteral("print"), DocCleanPage::tr("打印"),
                                        DocCleanPage::tr("居中打印当前漂白结果"));
    saveBtn_ = Theme::accentButton(QStringLiteral("save"), DocCleanPage::tr("保存"),
                                   DocCleanPage::tr("把当前图片按当前参数写入输出目录（不检测四角、不刷新预览）"));
    {
        auto *row = new QWidget;
        // 裸 QWidget 会命中全局 `QWidget { background: {{window}} }`，在白色操作面板上
        // 显出一条窗口灰的横带 → 标成 ActionRow，样式表里刷成透明底
        row->setObjectName(QStringLiteral("ActionRow"));
        auto *lay = new QHBoxLayout(row);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(6);
        for (QPushButton *b : {printBtn, saveBtn_}) {
            b->setCursor(Qt::PointingHandCursor);
            b->setMinimumHeight(24);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }
        lay->addWidget(printBtn, 1);
        lay->addWidget(saveBtn_, 1);
        addActionWidget(row);
    }

    // 不提供「停止」按钮（与「批量压缩」「手写模拟」「马赛克拼图」一致）：
    // 中断批量处理仍保留 **Esc 快捷键**（见下方 QShortcut），只是不再占一个按钮位。
    addResetAction(DocCleanPage::tr("把「调整矫正 / 后处理与输出」两页的参数恢复为软件初始值。\n"
                                    "处理范围与输出目录会保留。"));

    // 单张动作（含「开始处理」）：批量运行期间必须一起禁用，否则会与后台线程写同一个输出文件
    setBatchTargets(progress_, {runBtn_, saveBtn_, printBtn, resetAction()}, files_);

    connect(runBtn_, &QPushButton::clicked, this, &DocCleanPage::onRun);
    connect(saveBtn_, &QPushButton::clicked, this, &DocCleanPage::onSaveOne);
    connect(printBtn, &QPushButton::clicked, this, &DocCleanPage::onPrint);
}

void DocCleanPage::applyState(const QHash<QString, QVariant> &state)
{
    // 控件赋值会触发一串参数连锁反应，ParamBinder 内部的 LoadingGuard 会挡住
    // 期间的一切 save()，别把中间状态写回去。
    binder_.apply(state);
    onParamChanged();   // 参数已整体换过，刷新一次预览
}

void DocCleanPage::loadSettings()
{
    // 输出目录绑在 outDir_ 成员上：load() 直接回填，所以「applyState 改控件触发预览
    // 防抖 → 回调里 saveSettings() 把还没赋值的 outDir_ 写回 ini」这个坑从根上没有了。
    const QHash<QString, QVariant> state = binder_.load();
    // 旧配置迁移：outMode 键出现之前，outDir_ 非空就等于「指定路径」语义 ——
    // 别让升级把老用户的输出悄悄改到「漂白输出」子目录（按 ini 里有没有该键判，state 总是全键）。
    {
        QSettings s = AppConfig::settings(binder_.module());
        if (!s.contains(QStringLiteral("outMode")) && !outDir_.isEmpty())
            outMode_->setCurrentIndex(2);
    }
    applyState(state);
    refreshOutDirButton();
    updateOutputHint();
}

void DocCleanPage::saveSettings()
{
    binder_.save();   // 路径绑在成员上，save() 现读；正在套用设置时自动跳过
}

// 参数重置：确认后把参数恢复为出厂默认值（处理范围与输出目录保留）
void DocCleanPage::onResetParams()
{
    if (!binder_.reset(this, DocCleanPage::tr("文档漂白矫正"),
                       DocCleanPage::tr("「调整矫正」与「后处理与输出」两页的参数"),
                       DocCleanPage::tr("处理范围与输出目录")))
        return;
}

// ---------------------------------------------------------------- 模型

DocCleanPage::Item &DocCleanPage::item(const QString &path)
{
    auto it = items_.find(path);
    if (it == items_.end()) {
        Item fresh;
        fresh.path = path;
        it = items_.insert(path, fresh);
    }
    return it.value();
}

QImage DocCleanPage::buildDisplay(const Item &it) const
{
    return applyItemEdits(it.base.isNull() ? algo::loadImage(it.path) : it.base, it.rotate,
                          it.inverted, it.crop, QPolygonF(), params_);
}

algo::DetectOptions DocCleanPage::detectOptions() const
{
    algo::DetectOptions opt;
    opt.fast = params_.fastCornerDetect;
    opt.sigma = params_.cornerSigma;
    return opt;
}

void DocCleanPage::applyCurrentToCanvas()
{
    if (curPath_.isEmpty()) {
        srcCanvas_->setImage({});
        resCanvas_->setImage({});
        return;
    }
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;   // base 还在后台解码（见 onImageChanged）；解码完成会回到这里摆图
    const QImage display = buildDisplay(it);
    srcCanvas_->setImage(display);
    srcCanvas_->setQuad({});
    srcCanvas_->setCropRect({});
    srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
    // 已保存的四点橡皮筋继续显示，方便随时微调
    if (!display.isNull() && it.quad.size() == 4) {
        srcCanvas_->setQuad(it.quad);
        srcCanvas_->setEditMode(ImageCanvas::EditMode::Corners);
    }
    if (!display.isNull()) {
        canvasBar_->setInfo(QStringLiteral("%1   %2 × %3 px")
                                .arg(QFileInfo(it.path).fileName())
                                .arg(display.width())
                                .arg(display.height()));
    }
    schedulePreview();
}

void DocCleanPage::schedulePreview()
{
    if (curPath_.isEmpty() || batchRunning_)
        return;
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;   // base 还在后台解码；解码完成回主线程后会再调到这里
    if (previewRunning_) {
        // 上一轮还没跑完：不排队跑中间态（QtConcurrent::run 的任务不可取消，
        // 全排上去就是 nCores 个全图流水线同时抢 CPU），记一笔，跑完用最新参数补一次
        previewPending_ = true;
        return;
    }
    struct Cap {
        QImage base;
        int rotate;
        bool inverted;
        QRectF crop;
        QPolygonF quad;
        algo::DocParams p;
    };
    const Cap cap{it.base, it.rotate, it.inverted, it.crop, it.quad, params_};
    previewRunning_ = true;
    // 「四点校正/自动检测 → 漂白流水线」整条搬到后台 —— 原来 buildBase 那段
    // （含全分辨率透视重采样）在主线程上跑，12MP 原图每次调参数冻结几百毫秒
    previewJob_ = QtConcurrent::run([cap] {
        const QImage img = applyItemEdits(cap.base, cap.rotate, cap.inverted, cap.crop,
                                          cap.quad, cap.p);
        if (img.isNull())
            return QImage();
        return algo::runDocPipeline(img, cap.p);
    });
    previewWatcher_.setFuture(previewJob_);
}

void DocCleanPage::onParamChanged()
{
    touchParams();
}

void DocCleanPage::onImageChanged(const QString &path)
{
    // 释放上一张的即时缓存
    if (!curPath_.isEmpty() && curPath_ != path) {
        auto it = items_.find(curPath_);
        if (it != items_.end())
            it.value().base = {};
    }
    curPath_ = path;
    baseLoading_.clear();
    if (!item(path).base.isNull()) {
        applyCurrentToCanvas();
        autoDetectQuad();
        return;
    }
    // 后台解码：全分辨率原图同步解码要 0.5~2s，点一下图片就冻住不可接受。
    // 解码期间画布先空着，完成后回主线程摆图 + 自动检测 + 预览。
    baseLoading_ = path;
    srcCanvas_->setImage({});
    resCanvas_->setImage({});
    canvasBar_->setInfo(DocCleanPage::tr("正在读取 %1 …").arg(QFileInfo(path).fileName()));
    const QPointer<DocCleanPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QImage img = algo::loadImage(path);
        QMetaObject::invokeMethod(self.data(), [self, path, img] {
            if (!self)
                return;
            if (self->baseLoading_ == path)
                self->baseLoading_.clear();
            if (self->curPath_ != path)
                return;   // 期间用户已经点了别的图
            if (img.isNull()) {
                self->canvasBar_->setInfo(DocCleanPage::tr("无法读取该图片"));
                return;
            }
            self->item(path).base = img;
            self->applyCurrentToCanvas();
            self->autoDetectQuad();
        }, Qt::QueuedConnection);
    });
}

// 「自动检测」：切换图片时自动找出四角并显示在橡皮筋上，
// 用户确认后点「四点校正」即可套用（对应参考软件的四角检测橡皮筋）。
// 在 srcCanvas_ 已经装着的显示图上跑 —— 原来这里再 buildDisplay 一遍，
// 同一次点击里全图旋转/反色要做两次。
void DocCleanPage::autoDetectQuad()
{
    if (curPath_.isEmpty() || !params_.autoDetectCorners)
        return;
    if (!item(curPath_).quad.isEmpty())
        return;   // 用户已定过四角，别盖掉
    const QImage display = srcCanvas_->image();
    if (display.isNull())
        return;
    const QPolygonF quad = algo::detectCorners(display, detectOptions());
    if (quad.size() == 4) {
        srcCanvas_->setQuad(quad);
        srcCanvas_->setEditMode(ImageCanvas::EditMode::Corners);
    }
}

void DocCleanPage::onImagesChanged()
{
    const int count = files_->currentImages().size();
    if (curPath_.isEmpty())
        canvasBar_->setInfo(count > 0
                                ? DocCleanPage::tr("当前目录 %1 张图片，点击图片开始处理").arg(count)
                                : DocCleanPage::tr("当前目录没有图片"));
}

// ---------------------------------------------------------------- 几何

void DocCleanPage::onRotateLeft()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    it.rotate = (it.rotate + 3) % 4;
    it.quad = {};
    it.crop = {};
    applyCurrentToCanvas();
}

void DocCleanPage::onRotateRight()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    it.rotate = (it.rotate + 1) % 4;
    it.quad = {};
    it.crop = {};
    applyCurrentToCanvas();
}

void DocCleanPage::onInvert()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    it.inverted = !it.inverted;
    applyCurrentToCanvas();
}

void DocCleanPage::onDetectCorners()
{
    if (curPath_.isEmpty())
        return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QPolygonF quad = algo::detectCorners(srcCanvas_->image(), detectOptions());
    QApplication::restoreOverrideCursor();
    srcCanvas_->setEditMode(ImageCanvas::EditMode::Corners);
    if (quad.isEmpty()) {
        QMessageBox::information(this, DocCleanPage::tr("四角检测"),
                                 DocCleanPage::tr("未检测到清晰的文档四角，请用四点调整手动指定"));
        if (srcCanvas_->quad().isEmpty()) {
            const QImage img = srcCanvas_->image();
            const QRectF r(0, 0, img.width() - 1.0, img.height() - 1.0);
            const double m = 0.05;
            srcCanvas_->setQuad(QPolygonF{
                r.topLeft() + QPointF(r.width() * m, r.height() * m),
                QPointF(r.right() - r.width() * m, r.top() + r.height() * m),
                r.bottomRight() - QPointF(r.width() * m, r.height() * m),
                QPointF(r.left() + r.width() * m, r.bottom() - r.height() * m)});
        }
    } else {
        srcCanvas_->setQuad(quad);
    }
}

void DocCleanPage::onApplyCorrect()
{
    if (curPath_.isEmpty())
        return;
    const QPolygonF quad = srcCanvas_->quad();
    if (quad.size() != 4) {
        QMessageBox::information(this, DocCleanPage::tr("四点校正"),
                                 DocCleanPage::tr("请先自动检测或手动拖动四角"));
        return;
    }
    item(curPath_).quad = quad;
    srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
    setStatus(curPath_, 1);
    applyCurrentToCanvas();
}

void DocCleanPage::onQuadReset()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    it.quad = {};
    it.crop = {};
    srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
    applyCurrentToCanvas();
}

void DocCleanPage::onCropToggle()
{
    if (curPath_.isEmpty())
        return;
    if (cropBtn_->isChecked()) {
        const QImage img = srcCanvas_->image();
        srcCanvas_->setCropRect(QRectF(img.width() * 0.05, img.height() * 0.05,
                                       img.width() * 0.9, img.height() * 0.9));
        srcCanvas_->setEditMode(ImageCanvas::EditMode::Crop);
    } else {
        const QRectF r = srcCanvas_->cropRect();
        if (!r.isEmpty() && r.width() > 8 && r.height() > 8) {
            Item &it = item(curPath_);
            it.crop = r;
            it.quad = {};   // 坐标空间已变
            setStatus(curPath_, 1);
        }
        srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
        applyCurrentToCanvas();
    }
}

// ---------------------------------------------------------------- 输出

void DocCleanPage::onPickBgColor()
{
    const QColor c = QColorDialog::getColor(QColor(bgColor_), this, DocCleanPage::tr("背景颜色"));
    if (c.isValid()) {
        bgColor_ = c.rgb();
        params_.bgColor = bgColor_;
        bgColorBtn_->setText(c.name());
        onParamChanged();
    }
}

void DocCleanPage::onPickOutDir()
{
    const QString dir = ui::pickDirectory(this, DocCleanPage::tr("选择输出目录"), outputDir());
    if (!dir.isEmpty()) {
        outDir_ = dir;
        refreshOutDirButton();
        updateOutputHint();
        saveSettings();
    }
}

int DocCleanPage::outMode() const
{
    return outMode_ ? outMode_->currentIndex() : 0;
}

// 目录按钮的文字 / 可用性随输出方式变：只有「指定路径」需要选目录（口径同批量压缩页），
// 免得一个灰掉的按钮上写着「输出目录：漂白输出」让人以为结果真会落到那儿。
void DocCleanPage::refreshOutDirButton()
{
    const bool pick = outMode() == 2;
    outDirBtn_->setEnabled(pick);
    if (pick)
        ui::syncDirButton(outDirBtn_, outDir_, DocCleanPage::tr("输出目录"),
                          DocCleanPage::tr("输出目录：漂白输出"));
    else
        ui::syncDirButton(outDirBtn_, QString(), DocCleanPage::tr("输出目录"),
                          DocCleanPage::tr("源目录"));
}

// 卡片底部一行说明：三种方式用**具体文件名**写清差别（≤16 汉字不折行，口径同批量压缩页）。
// 「原路径重命名」后缀为空 = 输出路径就是源文件本身 —— 必须把危险写在脸上。
void DocCleanPage::updateOutputHint()
{
    if (!outputHint_)
        return;
    const QString sfx = suffix_ ? suffix_->text() : DocCleanPage::tr("_漂白");
    switch (outMode()) {
    case 1:
        outputHint_->setText(sfx.isEmpty()
                                 ? DocCleanPage::tr("后缀为空 → 会覆盖源文件")
                                 : DocCleanPage::tr("写在源图旁：a.jpg → a%1.jpg").arg(sfx));
        break;
    case 2:
        outputHint_->setText(outDir_.isEmpty()
                                 ? DocCleanPage::tr("先用下面的按钮选择输出目录（未选时写到「漂白输出」）")
                                 : DocCleanPage::tr("写到上面选的目录，原图不动"));
        break;
    default:
        outputHint_->setText(DocCleanPage::tr("写在源图旁子目录：a.jpg → 漂白输出/a%1.jpg").arg(sfx));
    }
}

// 「原路径重命名」的落盘守卫：后缀为空时输出路径 = 源文件本身。单张保存与批量都先过这道闸。
bool DocCleanPage::ensureRenameSuffix()
{
    if (outMode() != 1 || !(suffix_ && suffix_->text().isEmpty()))
        return true;
    QMessageBox::warning(this, DocCleanPage::tr("后缀为空"),
                         DocCleanPage::tr("「原路径重命名」需要文件名后缀（如 _漂白），"
                                          "否则输出会直接覆盖源文件。\n"
                                          "请在「文件输出」卡里填写后缀，或改用其它输出方式。"));
    return false;
}

QString DocCleanPage::outputDir() const
{
    switch (outMode()) {
    case 1: {   // 原路径重命名：源图所在目录（批量处理的是同一个目录的图）
        const QString base = curPath_.isEmpty() ? files_->currentFolder() : curPath_;
        return base.isEmpty() ? QDir::currentPath() : QFileInfo(base).absolutePath();
    }
    case 2:     // 指定路径：没选过目录时回退到「子目录」档（口径同批量压缩页）
        if (!outDir_.isEmpty())
            return outDir_;
        return ui::defaultOutputDir(QString(), curPath_, DocCleanPage::tr("漂白输出"));
    default:    // 子目录（出厂）：源图目录 / 运行目录下的「漂白输出」，不再受所选目录影响
        return ui::defaultOutputDir(QString(), curPath_, DocCleanPage::tr("漂白输出"));
    }
}

QString DocCleanPage::outputPath(const Item &it) const
{
    const QString prefix = prefix_ ? prefix_->text() : QString();
    const QString suffix = suffix_ ? suffix_->text() : DocCleanPage::tr("_漂白");
    return buildOutputPath(outputDir(), it.path, params_,
                           outFormat_ && outFormat_->currentIndex() == 0, prefix, suffix);
}

void DocCleanPage::setStatus(const QString &path, int status)
{
    if (path.isEmpty())
        return;
    item(path).status = status;
    const char *name = status == 2 ? Theme::kSuccess
                     : status == 1 ? Theme::kWarning
                                   : Theme::kText;
    files_->setStatusColor(path, QColor(QLatin1String(name)));
}

// 单张落盘：校正 → 漂白 → 编码写盘整条链在后台跑（批量路径本来就在后台，
// 单张原来却在主线程同步执行，大图上点「保存」要冻结数秒）。跑批的冻结基建
// （禁单张动作 + 冻结目录树 + 进度条）直接复用，进度条给 (0,0) 忙碌指示。
void DocCleanPage::saveCurrentAsync()
{
    if (savingBusy_ || batchRunning_ || curPath_.isEmpty())
        return;
    if (!ensureRenameSuffix())
        return;
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;   // base 还在后台解码，没有可保存的基底
    struct Cap {
        QImage base;
        int rotate;
        bool inverted;
        QRectF crop;
        QPolygonF quad;
        algo::DocParams p;
    };
    const Cap cap{it.base, it.rotate, it.inverted, it.crop, it.quad, params_};
    const QString srcPath = it.path;
    const QString outPath = outputPath(it);
    QDir().mkpath(outputDir());
    int dpi = params_.paper == algo::PaperSize::Original ? 0 : params_.dpi;
    if (dpi > 0 && params_.snapDpi)
        dpi = algo::snapStandardDpi(dpi);
    const int quality = params_.outputQuality;

    savingBusy_ = true;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    setBatchRunning(true);
    progress_->setRange(0, 0);

    const QPointer<DocCleanPage> self(this);
    QThreadPool::globalInstance()->start([self, cap, srcPath, outPath, dpi, quality] {
        QImage img = applyItemEdits(cap.base, cap.rotate, cap.inverted, cap.crop,
                                    cap.quad, cap.p);
        bool ok = !img.isNull();
        if (ok)
            img = algo::runDocPipeline(img, cap.p);
        if (ok)
            ok = algo::saveWithDpi(img, outPath, dpi, quality);
        QMetaObject::invokeMethod(self.data(), [self, ok, srcPath, outPath] {
            if (!self)
                return;
            self->savingBusy_ = false;
            self->progress_->setRange(0, 100);
            self->setBatchRunning(false);
            QApplication::restoreOverrideCursor();
            if (ok)
                self->setStatus(srcPath, 2);
            else
                QMessageBox::warning(self.data(), DocCleanPage::tr("保存失败"), outPath);
        }, Qt::QueuedConnection);
    });
}

void DocCleanPage::onRun()
{
    // 「范围」决定作用对象：当前图片（预览为主，勾了自动保存才写盘）或当前目录全部（批量并保存）
    if (range_ && range_->currentIndex() == 1)
        onBatchRun();
    else
        onProcessOne();
}

void DocCleanPage::onProcessOne()
{
    if (batchRunning_ || curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    if (it.quad.isEmpty() && params_.autoDetectCorners) {
        const QPolygonF quad = algo::detectCorners(srcCanvas_->image(), detectOptions());
        if (!quad.isEmpty())
            it.quad = quad;
    }
    setStatus(curPath_, 1);
    schedulePreview();
    if (autoSave_ && autoSave_->isChecked())
        saveCurrentAsync();
}

void DocCleanPage::onSaveOne()
{
    saveCurrentAsync();
}

void DocCleanPage::onPrint()
{
    const QImage img = resCanvas_->image();
    if (img.isNull()) {
        QMessageBox::information(this, DocCleanPage::tr("打印"), DocCleanPage::tr("当前没有可打印的结果图"));
        return;
    }
    ui::printImageCentered(this, img, DocCleanPage::tr("打印结果"));
}

void DocCleanPage::onOverwriteOriginal()
{
    if (curPath_.isEmpty())
        return;
    const QImage res = resCanvas_->image();
    if (res.isNull())
        return;
    const auto answer = QMessageBox::question(
        this, DocCleanPage::tr("覆盖原图"),
        DocCleanPage::tr("用当前结果覆盖原文件？\n%1").arg(QDir::toNativeSeparators(curPath_)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    if (algo::saveImage(res, curPath_))
        setStatus(curPath_, 2);
    else
        QMessageBox::warning(this, DocCleanPage::tr("保存失败"), curPath_);
}

// ---------------------------------------------------------------- 批量

void DocCleanPage::setBusy(bool running)
{
    batchRunning_ = running;
    range_->setEnabled(!running);   // 批量跑起来后不允许再切范围
    setBatchRunning(running);
}

void DocCleanPage::onBatchRun()
{
    if (!ensureRenameSuffix())
        return;
    QStringList targets = files_->currentImages();
    // 「原路径重命名」的产物落在源目录里、名字只多一个后缀 → 不拦的话每跑一次就多一层
    // （a.jpg → a_漂白.jpg → a_漂白_漂白.jpg），判据与批量压缩共用 algo::filterOutSuffixedProducts
    if (outMode() == 1)
        targets = algo::filterOutSuffixedProducts(targets, {suffix_->text()});
    if (targets.isEmpty() || batchRunning_)
        return;
    QDir().mkpath(outputDir());
    setBusy(true);
    batchStop_ = false;
    // 恢复默认格式：上一轮若被中止过，format 还停在「已停止」上 ——
    // 那行文案是画布标题行进度条左侧的标签直接读的（CanvasPane::syncProgressText），
    // 不还原的话下一轮从头到尾都会顶着「已停止」。
    progress_->setFormat(QStringLiteral("%p%"));
    progress_->setRange(0, targets.size());
    progress_->setValue(0);

    struct Snap {
        QString path;
        int rotate;
        bool inverted;
        QPolygonF quad;
        QRectF crop;
    };
    QVector<Snap> snaps;
    snaps.reserve(targets.size());
    for (const QString &path : targets) {
        Snap s;
        s.path = path;
        s.rotate = 0;
        s.inverted = false;
        const auto found = items_.constFind(path);
        if (found != items_.constEnd()) {
            s.rotate = found->rotate;
            s.inverted = found->inverted;
            s.quad = found->quad;
            s.crop = found->crop;
        }
        snaps.push_back(s);
    }

    const algo::DocParams p = params_;
    const QString outDir = outputDir();
    const QString prefix = prefix_ ? prefix_->text() : QString();
    const QString suffix = suffix_ ? suffix_->text() : DocCleanPage::tr("_漂白");
    const bool normalize = p.paper != algo::PaperSize::Original;
    const bool pngFormat = outFormat_ && outFormat_->currentIndex() == 0;
    int dpi = normalize ? p.dpi : 0;
    if (dpi > 0 && p.snapDpi)
        dpi = algo::snapStandardDpi(dpi);
    const int quality = p.outputQuality;

    QPointer<DocCleanPage> self(this);
    // 批量任务是「发出去就不管」的（进度靠原子量 + 定时器回读）→ QThreadPool::start
    QThreadPool::globalInstance()->start([self, snaps, p, outDir, prefix, suffix, pngFormat, dpi, quality] {
        int done = 0, failed = 0;
        for (int i = 0; i < snaps.size(); ++i) {
            if (!self || self->batchStop_.load())
                break;
            const Snap &s = snaps[i];
            // 与预览/单张保存走**同一条链**（applyItemEdits / buildOutputPath），
            // 只是这里跑在后台线程上、不能碰控件，所以参数都提前抓好了值。
            QImage img = applyItemEdits(algo::loadImage(s.path), s.rotate, s.inverted, s.crop,
                                        s.quad, p);
            bool ok = !img.isNull();
            if (ok) {
                img = algo::runDocPipeline(img, p);
                const QString outPath = buildOutputPath(outDir, s.path, p, pngFormat, prefix, suffix);
                ok = algo::saveWithDpi(img, outPath, dpi, quality);
            }
            ++done;
            if (!ok)
                ++failed;
            const int doneNow = done;
            const bool saved = ok;
            QMetaObject::invokeMethod(self.data(), [self, s, doneNow, saved] {
                if (!self)
                    return;
                if (saved)
                    self->setStatus(s.path, 2);
                self->progress_->setValue(doneNow);
            }, Qt::QueuedConnection);
        }
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, failed] {
            if (!self)
                return;
            // ⚠️ 必须**先**写 format 再 setBusy(false)。
            //    setBusy(false) → setBatchRunning(false) 会触发一次 valueChanged，
            //    画布标题行那个百分比标签就是在那一下刷新文案的；顺序反了标签读到的
            //    还是旧的 "%p%"，会停在数字上（中止了却显示「62%」）。
            if (self->batchStop_.load())
                self->progress_->setFormat(DocCleanPage::tr("已停止"));
            self->setBusy(false);
            if (!self->batchStop_.load() && failed)
                QMessageBox::warning(self.data(), DocCleanPage::tr("批量完成"),
                                     DocCleanPage::tr("有 %1 张处理失败").arg(failed));
        }, Qt::QueuedConnection);
    });
}

void DocCleanPage::onBatchStop()
{
    batchStop_ = true;
}
