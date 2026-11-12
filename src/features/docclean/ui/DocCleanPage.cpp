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
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"
#include "ui/widgets/OutputCard.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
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

const char *statusColorName(int status)
{
    return status == 2 ? Theme::kSuccess
         : status == 1 ? Theme::kWarning
                       : Theme::kText;
}

// 橡皮笔迹贴回：遮罩 alpha 处按不透明度往结果上混白。尺寸不符（几何参数改了结果尺寸）
// 直接原样返回 —— 调用方负责按同条件丢弃失效遮罩。
QImage applyEraseMask(const QImage &src, const QImage &mask)
{
    if (mask.isNull() || mask.size() != src.size())
        return src;
    QImage out = src.convertToFormat(src.hasAlphaChannel() ? QImage::Format_ARGB32
                                                           : QImage::Format_RGB32);
    const int w = out.width(), h = out.height();
    for (int y = 0; y < h; ++y) {
        const QRgb *m = reinterpret_cast<const QRgb *>(mask.constScanLine(y));
        QRgb *d = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int a = qAlpha(m[x]);
            if (a == 0)
                continue;
            const int b = 255 - a;
            d[x] = qRgba((255 * a + qRed(d[x]) * b) / 255,
                         (255 * a + qGreen(d[x]) * b) / 255,
                         (255 * a + qBlue(d[x]) * b) / 255,
                         qAlpha(d[x]));
        }
    }
    return out;
}

QPolygonF defaultCropQuad(const QImage &img)
{
    const double w = double(img.width()), h = double(img.height());
    constexpr double m = 0.05;
    return QPolygonF{QPointF(w * m, h * m), QPointF(w * (1 - m), h * m),
                     QPointF(w * (1 - m), h * (1 - m)), QPointF(w * m, h * (1 - m))};
}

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
                  ? algo::cropRectLeaveBlank(img, crop)
                  : algo::cropRect(img, crop);
    }
    if (quad.size() == 4) {
        img = p.cropMode == algo::CropMode::LeaveBlank
                  ? algo::perspectiveCorrectLeaveBlank(img, quad)
                  : algo::perspectiveCorrect(img, quad);
    }
    return img;
}

// 输出文件命名：<目录>/<前缀><原名><后缀>.<扩展名>。扩展名：按原图 → 沿用源扩展名（透明强制 png、jpeg 归一 jpg）；规格化 → 「透明 or PNG」为 png 否则 jpg。单张与批量共用。
QString buildOutputPath(const QString &dir, const QString &srcPath, const algo::DocParams &p,
                        bool pngFormat, const QString &suffix)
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
    return dir + QLatin1Char('/') + info.completeBaseName() + suffix + QLatin1Char('.')
           + ext;
}

} // namespace

DocCleanPage::~DocCleanPage() = default;

DocCleanPage::DocCleanPage(QWidget *parent)
    : WorkbenchPage(DocCleanPage::tr("文档漂白与矫正"), parent)
{
    setShellModule(binder_.module());
    buildWorkArea();
    buildParamPages();
    buildActions();

    connect(&previewWatcher_, &QFutureWatcher<QImage>::finished, this, [this] {
        if (!previewJob_.isFinished())
            return;
        if (previewPending_) {
            previewPending_ = false;
            previewRunning_ = false;
            schedulePreview();
            return;
        }
        previewRunning_ = false;
        if (previewJob_.resultCount() == 0) {
            syncToolEnabled();
            return;
        }
        QImage out = previewJob_.result();
        // 迟到的旧任务：落在已换图之后的回调里会把 A 的结果当成 B 的上屏/入打印 —— 按归属丢弃
        if (out.isNull() || curPath_.isEmpty() || curPath_ != previewPath_) {
            syncToolEnabled();
            return;
        }
        // 橡皮笔迹贴回：遮罩与结果同尺寸才有效；几何参数改了结果尺寸 ⇒ 旧笔迹坐标失效，丢弃。
        {
            Item &cur = item(curPath_);
            if (!cur.eraseMask.isNull()) {
                if (cur.eraseMask.size() == out.size())
                    out = applyEraseMask(out, cur.eraseMask);
                else
                    cur.eraseMask = {};
            }
        }
        lastResult_ = out;
        if (!baseEditing_ && !cropEditing_) {
            showResultOnCanvas();
            setStatus(curPath_, 1);
        }
        syncToolEnabled();
    });

    setupParamDebounce(120);
    setupParamSaving();   // 落盘：统一 300ms 防抖 + 退出兜底（与预览这条链路分开）
    connect(this, &WorkbenchPage::paramSettled, this, [this] { schedulePreview(); });

    connect(files_, &ImageListPanel::imageChanged, this, &DocCleanPage::onImageChanged);
    connect(files_, &ImageListPanel::imagesChanged, this, &DocCleanPage::onImagesChanged);
    connect(files_, &ImageListPanel::folderChanged, this, [this](const QString &dir) {
        if (dir.isEmpty())
            canvasBar_->setInfo(QString());
    });
    // 图片只在换图 / 改窗口尺寸时自动适应窗口，用户侧滚轮、平移、1:1 全被挡掉。

    // 焦点在输入框里时让给控件自己的 Ctrl+Z，别抢用户的文本编辑。
    const auto inTextEdit = [] {
        return qobject_cast<QLineEdit *>(QApplication::focusWidget()) != nullptr;
    };
    const QList<QKeySequence> historyKeys{
        QKeySequence(QKeySequence::Undo), QKeySequence(QKeySequence::Redo),
        QKeySequence(QStringLiteral("Ctrl+Shift+Z"))};
    for (const QKeySequence &seq : historyKeys) {
        auto *sc = new QShortcut(seq, this);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        const bool isUndo = (seq == QKeySequence(QKeySequence::Undo));
        connect(sc, &QShortcut::activated, this, [this, isUndo, inTextEdit] {
            if (inTextEdit())
                return;
            if (isUndo)
                undoEdit();
            else
                redoEdit();
        });
    }

    // Esc：裁切编辑中 = 放弃本次裁切；几何编辑中 = 收笔回漂白结果；否则 = 中断批量（见 onBatchStop）
    auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, this, [this] {
        if (erasing_)
            eraserBtn_->setChecked(false);
        else if (cropEditing_)
            cancelCrop();
        else if (baseEditing_)
            applyCurrentToCanvas();
        else
            onBatchStop();
    });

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
    binder_.bind("cropMode", cropMode_);
    binder_.bind("despeckle", despeckle_);
    binder_.bind("despeckleRadius", despeckleRadius_);
    binder_.bind("transparent", transparent_);
    binder_.bind("paper", paper_);
    binder_.bind("landscape", landscape_);
    binder_.bind("dpi", dpi_);
    binder_.bind("outFormat", outFormat_);
    binder_.bind("suffix", outCard_->suffixEdit());
    // 输出目录属于「用户选的路径」而不是参数 → 重置时保留
    binder_.bindPath("outDir", outCard_->pickedDirPtr());
    binder_.bind("outMode", outCard_->modeCombo());
    binder_.bind("scope", files_->scopeCombo());

    syncToolEnabled();
    binder_.captureDefaults();
    loadSettings();
}

// 参数存进软件运行目录下的 config/docclean.ini（便携、可整包拷走，不写注册表）；绑定表与出厂默认都在构造函数里交给 ParamBinder。


void DocCleanPage::buildWorkArea()
{
    files_ = new ImageListPanel;
    setFilePanel(files_);

    srcCanvas_ = new ImageCanvas;
    srcCanvas_->setObjectName(QStringLiteral("SrcCanvas"));
    // 固定取景：滚轮 / 1:1 / 拖拽平移全部失效；换图与改窗口仍自动适应，图片始终完整可见。
    srcCanvas_->setZoomEnabled(false);

    auto *center = new QWidget;
    auto *centerBox = new QVBoxLayout(center);
    centerBox->setContentsMargins(0, 0, 0, 0);
    centerBox->setSpacing(6);

    auto *pane = makeCanvasPane(DocCleanPage::tr("工作区"), srcCanvas_);
    pane->setZoomControlsVisible(false);

    //    隐藏的缩放控件仍占 index，不影响插入位置。
    cropBtn_ = Theme::glyphButton(QStringLiteral("crop"), DocCleanPage::tr("裁剪"));
    cropBtn_->setCheckable(true);
    cropBtn_->setToolTip(DocCleanPage::tr("重新框选裁剪范围"));
    finishCropBtn_ = Theme::glyphButton(QStringLiteral("check"), DocCleanPage::tr("确认裁剪"),
                                        DocCleanPage::tr("把四边形拉正并只保留框内区域，工作区实时显示结果"));
    cancelCropBtn_ = Theme::glyphButton(QStringLiteral("close"), DocCleanPage::tr("取消裁剪"),
                                        DocCleanPage::tr("放弃本次裁剪，回到裁剪前的状态（Esc）"));
    eraserBtn_ = Theme::glyphButton(QStringLiteral("eraser"), DocCleanPage::tr("橡皮"));
    eraserBtn_->setCheckable(true);
    eraserBtn_->setToolTip(DocCleanPage::tr("在漂白结果上涂白；滚轮调半径，Esc 退出"));

    // ⚠️ glyphButton 造出来的按钮没有父对象，先挂到 pane 上再进布局，
    for (QPushButton *b : {cropBtn_, finishCropBtn_, cancelCropBtn_, eraserBtn_}) {
        b->setParent(pane);
        b->setProperty("inHead", true);
        b->setFixedHeight(Theme::kHeadButtonHeight);
        b->setFocusPolicy(Qt::NoFocus);
        b->setAccessibleName(b->text());   // 门禁按 accessibleName 定位按钮
    }

    auto *sep = new QWidget(pane);
    sep->setObjectName(QStringLiteral("ToolSep"));
    sep->setFixedWidth(1);
    sep->setStyleSheet(QStringLiteral("#ToolSep{background:%1;}")
                           .arg(QString::fromLatin1(Theme::kBorder)));
    auto *sep2 = new QWidget(pane);
    sep2->setObjectName(QStringLiteral("ToolSep"));
    sep2->setFixedWidth(1);
    sep2->setStyleSheet(sep->styleSheet());

    for (QWidget *w : {static_cast<QWidget *>(cropBtn_), sep,
                       static_cast<QWidget *>(finishCropBtn_),
                       static_cast<QWidget *>(cancelCropBtn_), sep2,
                       static_cast<QWidget *>(eraserBtn_)})
        pane->addHeadWidget(w);

    connect(cropBtn_, &QPushButton::toggled, this, [this](bool) { onCropToggle(); });
    connect(finishCropBtn_, &QPushButton::clicked, this, &DocCleanPage::onFinishCrop);
    connect(cancelCropBtn_, &QPushButton::clicked, this, &DocCleanPage::cancelCrop);
    // 裁剪框上按 Enter = 点「确认裁剪」（画布在 QuadCrop 模式吃 Return/Enter）。
    connect(srcCanvas_, &ImageCanvas::cropConfirmed, this, &DocCleanPage::onFinishCrop);
    connect(eraserBtn_, &QPushButton::toggled, this, &DocCleanPage::onEraserToggled);
    connect(srcCanvas_, &ImageCanvas::brushStroke,
            this, &DocCleanPage::onBrushStroke);
    connect(srcCanvas_, &ImageCanvas::brushRadiusChanged, this, [this](int r) {
        eraserRadius_ = r;
        if (erasing_)
            canvasBar_->setInfo(DocCleanPage::tr("橡皮  R=%1 px（滚轮调节）").arg(r));
    });

    centerBox->addWidget(pane, 1);
    canvasBar_ = new CanvasInfoBar(DocCleanPage::tr("在左侧照片列表中选择图片"));
    centerBox->addWidget(canvasBar_);
    syncToolEnabled();

    workArea()->addWidget(makeSplitter({files_, center}, {0, 1}, {kFileColumnWidth, 910},
                                       QStringLiteral("workspace")), 1);
}

void DocCleanPage::buildParamPages()
{
    addParamPage(DocCleanPage::tr("调整矫正"));
    buildToneCard();
    buildBleachCard();
    buildCorrectionCard();
    addParamPage(DocCleanPage::tr("输出"));
    params()->setPageCardSlots(3);
    buildOutputCard();
    buildFileCard();
    params()->selectFirst();
}

void DocCleanPage::buildToneCard()
{
    auto *card = params()->addCard(DocCleanPage::tr("图像调整"), 176);
    auto *rotL = Theme::iconButton(QStringLiteral("rotateL"), DocCleanPage::tr("左旋 90°"), 24);
    auto *rotR = Theme::iconButton(QStringLiteral("rotateR"), DocCleanPage::tr("右旋 90°"), 24);
    auto *invBtn = Theme::iconButton(QStringLiteral("invert"), DocCleanPage::tr("反色"), 24);
    // 一行三个动作按钮 → 三等分铺满整行（用户确认「按钮行也等分」）；iconButton 默认固定 24×24，这里放开宽度只锁高度。
    for (auto *b : {rotL, rotR, invBtn}) {
        b->setMinimumWidth(0);
        b->setMaximumWidth(QWIDGETSIZE_MAX);
        b->setFixedHeight(24);
    }
    card->addEvenRow({rotL, rotR, invBtn}, 5);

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
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(autoQuant_);
        halves.second->addWidget(sharpen_);
    }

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
    // 「开关+方式+算法」压成一行（三者都是漂白模式选择）。⚠️ 下拉宽度取决于最长条目：「自适应阈值」会顶破这行（实测超约 11px），缩成「自适应」。
    bleachAlgo_ = new QComboBox;
    bleachAlgo_->addItems({DocCleanPage::tr("实时"), DocCleanPage::tr("快速"),
                           DocCleanPage::tr("自适应")});
    bleachAlgo_->setAccessibleName(DocCleanPage::tr("算法"));
    ParamCard::hugContents(bleachAlgo_);
    card->addEvenLabeledRow({QString(), DocCleanPage::tr("方式"), DocCleanPage::tr("算法")},
                            {bleachOn_, bleachMode_, bleachAlgo_});

    strength_ = card->addSlider(DocCleanPage::tr("强度"), 0, 100, 60,
                                [this](int v) { params_.strength = v; onParamChanged(); }).slider;
    strength_->setToolTip(DocCleanPage::tr("背景白化力度，越大底纹越干净"));

    const auto detail = card->addSliderPair(
        DocCleanPage::tr("深度"), 0, 100, 60,
        [this](int v) { params_.depth = v; onParamChanged(); },
        DocCleanPage::tr("彩色保留"), 0, 100, 35,
        [this](int v) { params_.colorThreshold = v; onParamChanged(); });
    depth_ = detail.sliderA;
    colorThr_ = detail.sliderB;
    depth_->setToolTip(DocCleanPage::tr("字迹压黑的力度：越大中间调越暗"));
    colorThr_->setToolTip(DocCleanPage::tr("彩色方式下，饱和度高于此值的像素保留原色"));

    auto *presetLabel = new QLabel(DocCleanPage::tr("强度预设"));
    auto *presetS = new QPushButton(DocCleanPage::tr("小"));
    auto *presetM = new QPushButton(DocCleanPage::tr("中"));
    auto *presetL = new QPushButton(DocCleanPage::tr("大"));
    for (auto *b : {presetS, presetM, presetL})
        b->setCursor(Qt::PointingHandCursor);
    presetS->setToolTip(DocCleanPage::tr("轻度漂白：强度 30 / 深度 30（浅底纹）"));
    presetM->setToolTip(DocCleanPage::tr("中度漂白：强度 60 / 深度 60（默认）"));
    presetL->setToolTip(DocCleanPage::tr("重度漂白：强度 90 / 深度 90（深底纹、阴影）"));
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

void DocCleanPage::buildCorrectionCard()
{
    auto *card = params()->addCard(DocCleanPage::tr("其他操作"), 176);

    cropMode_ = new QComboBox;
    cropMode_->addItems({DocCleanPage::tr("切除"), DocCleanPage::tr("留白")});
    cropMode_->setCurrentIndex(0);
    cropMode_->setAccessibleName(DocCleanPage::tr("裁切方式"));
    cropMode_->setToolTip(DocCleanPage::tr("切除=只输出框内；留白=保留原尺寸"));
    ParamCard::hugContents(cropMode_);
    transparent_ = ParamCard::makeCheck(DocCleanPage::tr("透明 PNG"), DocCleanPage::tr("把漂白后的白底变成透明"));
    {
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(new QLabel(DocCleanPage::tr("裁切方式")));
        halves.first->addWidget(cropMode_, 1);
        halves.second->addWidget(transparent_);
        halves.second->addStretch(1);
    }

    despeckle_ = ParamCard::makeCheck(DocCleanPage::tr("去麻点"), DocCleanPage::tr("抹掉孤立的深色小点"));
    despeckleRadius_ = card->addSliderWith(despeckle_, 1, 4, 2,
                                           [this](int v) {
                                               params_.despeckleRadius = v;
                                               onParamChanged();
                                           }).slider;
    despeckleRadius_->setAccessibleName(DocCleanPage::tr("去麻点半径"));
    despeckleRadius_->setToolTip(DocCleanPage::tr("勾选「去麻点」后才生效"));

    connect(cropMode_, &QComboBox::currentIndexChanged, this, [this](int i) {
        params_.cropMode = i == 0 ? algo::CropMode::Clip : algo::CropMode::LeaveBlank;
        // ⚠️ bind() 只登记键↔控件，不负责保存：必须另接 onParamChanged()（防抖重算预览 + 落盘）。
        onParamChanged();
    });
    connect(despeckle_, &QCheckBox::toggled, this,
            [this](bool on) { params_.despeckleOn = on; onParamChanged(); });
    connect(transparent_, &QCheckBox::toggled, this,
            [this](bool on) { params_.transparentOn = on; onParamChanged(); });
}

void DocCleanPage::buildOutputCard()
{
    auto *card = params()->addCard(DocCleanPage::tr("输出规格"), 176);
    paper_ = new QComboBox;
    paper_->addItems({DocCleanPage::tr("按原图"), DocCleanPage::tr("A4 规格化"),
                      DocCleanPage::tr("B5 规格化")});
    paper_->setAccessibleName(DocCleanPage::tr("页面规格"));
    paper_->setToolTip(DocCleanPage::tr("按原图保留原尺寸；规格化按 DPI 居中"));
    ParamCard::hugContents(paper_);
    landscape_ = new QCheckBox(DocCleanPage::tr("横向"));
    landscape_->setToolTip(DocCleanPage::tr("仅 A4 / B5 规格化时生效"));
    {
        const auto halves = card->addHalfRow(8);
        auto *paperLabel = new QLabel(DocCleanPage::tr("规格"));
        halves.first->addWidget(paperLabel);
        halves.first->addWidget(paper_);
        halves.first->addStretch(1);
        halves.second->addWidget(landscape_);
    }

    dpi_ = new QSpinBox;
    dpi_->setRange(72, 1200);
    dpi_->setValue(300);
    dpi_->setAccessibleName(DocCleanPage::tr("输出 DPI"));
    dpi_->setToolTip(DocCleanPage::tr("规格化输出分辨率；按原图时不生效"));
    ParamCard::hugSpin(dpi_);
    outFormat_ = new QComboBox;
    outFormat_->addItems({QStringLiteral("PNG"), QStringLiteral("JPG")});
    outFormat_->setAccessibleName(DocCleanPage::tr("输出格式"));
    outFormat_->setToolTip(DocCleanPage::tr("规格化输出格式；按原图时沿用原格式"));
    ParamCard::hugContents(outFormat_);
    {
        const auto halves = card->addHalfRow(8);
        auto *dpiLabel = new QLabel(QStringLiteral("DPI"));
        halves.first->addWidget(dpiLabel);
        halves.first->addWidget(dpi_);
        halves.first->addStretch(1);

        auto *formatLabel = new QLabel(DocCleanPage::tr("格式"));
        halves.second->addWidget(formatLabel);
        halves.second->addWidget(outFormat_);
        halves.second->addStretch(1);
    }

    // 无效即灰显：横向 / DPI / 格式都只作用于「规格化」输出，
    // 「按原图」时控件留着但置灰。JPG 质量不设滑块，保存一律用最好档（见 PaperOutput.h）。
    const auto updateSpecEnabled = [this] {
        const bool normalize = params_.paper != algo::PaperSize::Original;
        landscape_->setEnabled(normalize);
        dpi_->setEnabled(normalize);
        outFormat_->setEnabled(normalize);
    };
    connect(paper_, &QComboBox::currentIndexChanged, this, [this, updateSpecEnabled](int i) {
        params_.paper = algo::PaperSize(i);
        updateSpecEnabled();
        onParamChanged();
    });
    connect(landscape_, &QCheckBox::toggled, this,
            [this](bool on) { params_.landscape = on; onParamChanged(); });
    connect(dpi_, &QSpinBox::valueChanged, this,
            [this](int v) { params_.dpi = v; onParamChanged(); });
    // 输出格式只影响保存，不参与预览 → 同样走防抖，保证被强杀也不丢
    connect(outFormat_, &QComboBox::currentIndexChanged, this, [this, updateSpecEnabled] {
        updateSpecEnabled();
        onParamChanged();
    });
    updateSpecEnabled();
}

void DocCleanPage::buildFileCard()
{
    // 三方式的目录口径（「子目录」档不走模块默认口径 → dirOverride 整条接管）。
    ui::OutputSpec spec;
    spec.cardTitle = DocCleanPage::tr("文件输出");
    spec.cardMinWidth = 176;   // = ParamCard::kMinWidth，等价于不设下限（沿用本页历史值）
    spec.modeLabel = DocCleanPage::tr("输出方式");
    spec.modes = {{DocCleanPage::tr("子目录"), false},
                  {DocCleanPage::tr("原路径重命名"), false},
                  {DocCleanPage::tr("指定路径"), true}};
    spec.suffixLabel = DocCleanPage::tr("后缀");
    spec.suffixDefault = DocCleanPage::tr("_漂白");
    spec.suffixAccessibleName = DocCleanPage::tr("文件名后缀");
    spec.dirAccessibleName = DocCleanPage::tr("输出目录");
    spec.dirFallbackName = DocCleanPage::tr("漂白输出");
    spec.syncDirButton = [](QPushButton *btn, bool pick, const QString &dir) {
        // 非「指定路径」档固定显示「源目录」—— 免得灰按钮上写着「输出目录：漂白输出」让人以为结果真会落到那儿。
        if (pick)
            ui::syncDirButton(btn, dir, DocCleanPage::tr("输出目录"),
                              DocCleanPage::tr("输出目录：漂白输出"));
        else
            ui::syncDirButton(btn, QString(), DocCleanPage::tr("输出目录"),
                              DocCleanPage::tr("源目录"));
    };
    // 三种方式用具体文件名写清差别（≤16 汉字不折行，口径同批量压缩页）；「原路径重命名」后缀为空 = 输出就是源文件本身，必须把危险写在脸上。
    spec.hintText = [](int mode, const QString &sfx, bool dirSet) {
        switch (mode) {
        case DocCleanPage::OutModeRenameInPlace:
            return sfx.isEmpty() ? DocCleanPage::tr("后缀为空 → 会覆盖源文件")
                                 : DocCleanPage::tr("写在源图旁：a.jpg → a%1.jpg").arg(sfx);
        case DocCleanPage::OutModePickDir:
            return dirSet
                       ? DocCleanPage::tr("写到上面选的目录，原图不动")
                       : DocCleanPage::tr("先用下面的按钮选择输出目录（未选时写到「漂白输出」）");
        default:
            return DocCleanPage::tr("写在源图旁子目录：a.jpg → 漂白输出/a%1.jpg").arg(sfx);
        }
    };
    // ⚠️ modeRowLayout 分支里 OutputCard 不再设下拉的无障碍名 → 这里必须补（自动化按它定位）。
    spec.modeRowLayout = [](ParamCard *card, QComboBox *mode, QLineEdit *suffix) {
        mode->setAccessibleName(DocCleanPage::tr("输出方式"));
        const auto halves = card->addHalfRow(8);
        halves.first->addWidget(new QLabel(DocCleanPage::tr("输出方式")));
        halves.first->addWidget(mode, 1);
        halves.second->addWidget(new QLabel(DocCleanPage::tr("后缀")));
        halves.second->addWidget(suffix, 1);
    };
    // 目录口径：三档里有两档不是模块默认口径（「子目录」档建源图旁子目录、「指定路径」档未选目录也回退该子目录）→ 整条覆盖掉。
    spec.dirOverride = [this](const QString &sourcePath) {
        switch (outMode()) {
        case DocCleanPage::OutModeRenameInPlace: {   // 原路径重命名：源图所在目录（批处理的是同一个目录的图）
            return sourcePath.isEmpty() ? QDir::currentPath()
                                        : QFileInfo(sourcePath).absolutePath();
        }
        case DocCleanPage::OutModePickDir:     // 指定路径：没选过目录时回退到「子目录」档（口径同批量压缩页）
            if (!outCard_->pickedDir().isEmpty())
                return outCard_->pickedDir();
            return ui::defaultOutputDir(QString(), curPath_, DocCleanPage::tr("漂白输出"));
        default:    // 子目录（出厂）：源图目录 / 运行目录下的「漂白输出」，不再受所选目录影响
            return ui::defaultOutputDir(QString(), curPath_, DocCleanPage::tr("漂白输出"));
        }
    };

    outCard_ = std::make_unique<ui::OutputCard>(params(), spec);

    outCard_->modeCombo()->setToolTip(DocCleanPage::tr("决定写到源图旁、原位加后缀或所选目录"));
    outCard_->dirButton()->setToolTip(
        DocCleanPage::tr("仅「指定路径」可用，未选时写到「漂白输出」"));

    outCard_->setOnChanged([this] { onParamChanged(); });

    connect(outCard_->dirButton(), &QPushButton::clicked, this, &DocCleanPage::onPickOutDir);
}


void DocCleanPage::buildActions()
{
    // 「范围」下拉在左栏「图片列表」标题行右端（ImageListPanel 共享控件，四模块同一套）；这里只是取回 range_。
    range_ = files_->scopeCombo();
    range_->setToolTip(DocCleanPage::tr("决定「批处理」处理当前图还是列表全部"));

    saveBtn_ = addAction(DocCleanPage::tr("保存"), QStringLiteral("save"),
                         DocCleanPage::tr("把当前图片按当前参数写入输出目录（工作区结果实时刷新，不需要先点处理）"),
                         true);
    auto *printBtn = addAction(DocCleanPage::tr("打印"), QStringLiteral("print"),
                               DocCleanPage::tr("居中打印当前漂白结果"));
    batchBtn_ = addAction(DocCleanPage::tr("批处理"), QStringLiteral("run"), QString(), false);
    // ⚠️ 必须在 addResetAction 之前：两者先从竖列摘出、再塞进同一个 ActionRow 行容器。
    addActionRow(printBtn, batchBtn_);

    addResetAction(DocCleanPage::tr("把处理范围与「调整矫正 / 输出」两页的参数恢复为软件初始值。\n"
                                    "输出目录会保留。"));

    // 单张动作：批量运行期间必须一起禁用，否则会与后台线程写同一个输出文件。
    setBatchTargets(nullptr, {saveBtn_, printBtn, batchBtn_, resetAction()}, files_);
    requireImagesFor({saveBtn_, printBtn, batchBtn_});

    connect(batchBtn_, &QPushButton::clicked, this, &DocCleanPage::onBatchRun);
    // 「范围」变了 → 按钮提示换口径 + 立刻落盘：scope 也是 binder 的键，从前只改它时根本没机会保存。
    connect(files_, &ImageListPanel::scopeChanged, this, [this] {
        refreshActionTips();
        saveSettings();
    });

    refreshActionTips();
    connect(saveBtn_, &QPushButton::clicked, this, &DocCleanPage::onSaveOne);
    connect(printBtn, &QPushButton::clicked, this, &DocCleanPage::onPrint);
}

// ⚠️ files_ 由 buildWorkArea() 建（构造里最先跑），在 buildActions() 里调是安全的。
void DocCleanPage::refreshActionTips()
{
    batchBtn_->setToolTip(files_->scopeAll()
                              ? DocCleanPage::tr("逐张处理并保存列表全部图片")
                              : DocCleanPage::tr("只处理并保存当前选中的图片"));
}

void DocCleanPage::applyState(const QHash<QString, QVariant> &state)
{
    // 控件赋值会触发一串参数连锁反应，ParamBinder 内部 LoadingGuard 挡住期间一切 save()，别把中间状态写回去。
    binder_.apply(state);
    onParamChanged();
}

void DocCleanPage::loadSettings()
{
    // 输出目录绑在 outCard_ 的 pickedDir 上由 load() 直接回填，「applyState 改控件触发防抖 → saveSettings 把未赋值的 outDir 写回」这个坑从根上没有了。
    const QHash<QString, QVariant> state = binder_.load();
    applyState(state);
    // 旧配置迁移（仅服务 outMode 还没进 ini 的老配置）：outMode 出现前 outDir 非空 = 「指定路径」语义，
    // 别让升级把老用户输出悄悄改到「漂白输出」子目录。⚠️ 必须放在 applyState() 之后，否则会被回填的出厂默认（子目录）盖掉。
    {
        QSettings s = AppConfig::settings(binder_.module());
        if (!s.contains(QStringLiteral("outMode")) && !outCard_->pickedDir().isEmpty())
            outCard_->modeCombo()->setCurrentIndex(2);
    }
    outCard_->refresh();
}

void DocCleanPage::saveSettings()
{
    binder_.save();
}

// 参数重置：确认后把参数恢复为出厂默认值（只有输出目录保留）
void DocCleanPage::onResetParams()
{
    // ⚠️ 「处理范围」已登记进 binder_，重置一并退回出厂「当前图片」（否则重置后还留批量口径，下次「批处理」会突然批量写盘）。
    if (!binder_.reset(this, DocCleanPage::tr("文档漂白矫正"),
                       DocCleanPage::tr("处理范围与「调整矫正」与「输出」两页的参数"),
                       DocCleanPage::tr("输出目录")))
        return;
    refreshActionTips();
}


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

QImage DocCleanPage::buildUncropped(const Item &it) const
{
    Item copy = it;
    copy.crop = QRectF();
    return buildDisplay(copy);
}

QPolygonF DocCleanPage::currentCropQuad() const
{
    return items_.value(curPath_).quad;
}

QRectF DocCleanPage::currentCropRect() const
{
    return items_.value(curPath_).crop;
}

void DocCleanPage::applyCurrentToCanvas()
{
    // 预览一算完 showResultOnCanvas() 就把漂白结果顶回画布（结果恒显）。
    baseEditing_ = false;
    if (!resultShown_)
        refreshBaseView();
    schedulePreview();
}

void DocCleanPage::refreshBaseView()
{
    if (curPath_.isEmpty()) {
        srcCanvas_->setImage({});
        lastResult_ = {};
        resultShown_ = false;
        syncToolEnabled();
        return;
    }
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;
    const QImage display = buildDisplay(it);
    srcCanvas_->setImage(display);
    resultShown_ = false;
    srcCanvas_->setQuad({});
    srcCanvas_->setCropRect({});
    srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
    // 当前选区不再叠在基底上（唯一入口是点「裁剪」），免得把过渡画面当成可编辑态。
    if (!display.isNull()) {
        canvasBar_->setInfo(QStringLiteral("%1   %2 × %3 px")
                                .arg(QFileInfo(it.path).fileName())
                                .arg(display.width())
                                .arg(display.height()));
    }
    syncToolEnabled();
}

void DocCleanPage::ensureBaseView()
{
    if (cropEditing_)
        return;
    baseEditing_ = true;
    if (resultShown_)
        refreshBaseView();
}

void DocCleanPage::showResultOnCanvas()
{
    if (lastResult_.isNull())
        return;
    resultShown_ = true;
    srcCanvas_->setQuad({});
    srcCanvas_->setCropRect({});
    srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
    srcCanvas_->setImage(lastResult_);
    canvasBar_->setInfo(DocCleanPage::tr("漂白结果   %1 × %2 px")
                            .arg(lastResult_.width())
                            .arg(lastResult_.height()));
}

void DocCleanPage::syncToolEnabled()
{
    // · 橡皮 = 作用在漂白结果上 ⇒ 结果已上屏才可用（裁剪编辑态/基底过渡态一律置灰）。
    const bool hasBase = !curPath_.isEmpty() && !item(curPath_).base.isNull();
    if (cropBtn_)
        cropBtn_->setEnabled(hasBase);
    if (finishCropBtn_)
        finishCropBtn_->setEnabled(cropEditing_ && hasBase);
    if (cancelCropBtn_)
        cancelCropBtn_->setEnabled(cropEditing_ && hasBase);
    if (eraserBtn_)
        eraserBtn_->setEnabled(hasBase && resultShown_ && !cropEditing_);
}

void DocCleanPage::pushUndo()
{
    if (curPath_.isEmpty())
        return;
    const Item &it = item(curPath_);
    undoStack_.append(EditSnapshot{it.rotate, it.inverted, it.quad, it.crop});
    if (undoStack_.size() > 50)
        undoStack_.removeFirst();
    redoStack_.clear();
}

void DocCleanPage::undoEdit()
{
    if (undoStack_.isEmpty() || curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    redoStack_.append(EditSnapshot{it.rotate, it.inverted, it.quad, it.crop});
    const EditSnapshot s = undoStack_.takeLast();
    it.rotate = s.rotate;
    it.inverted = s.inverted;
    it.quad = s.quad;
    it.crop = s.crop;
    it.eraseMask = {};   // 几何状态回退 ⇒ 结果坐标系的橡皮笔迹全部失效
    applyCurrentToCanvas();
    syncToolEnabled();
}

void DocCleanPage::redoEdit()
{
    if (redoStack_.isEmpty() || curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    undoStack_.append(EditSnapshot{it.rotate, it.inverted, it.quad, it.crop});
    const EditSnapshot s = redoStack_.takeLast();
    it.rotate = s.rotate;
    it.inverted = s.inverted;
    it.quad = s.quad;
    it.crop = s.crop;
    it.eraseMask = {};   // 几何状态变化 ⇒ 结果坐标系的橡皮笔迹全部失效
    applyCurrentToCanvas();
    syncToolEnabled();
}

// 标题行按钮位置恒定，用户不会看到按钮跳位。
// ⚠️ cropBtn_ 恒启用（模式出口），checked 高亮表示正在裁剪。
void DocCleanPage::setCropEditActive(bool editing)
{
    cropEditing_ = editing;
    if (editing)
        baseEditing_ = true;
    syncToolEnabled();
}

void DocCleanPage::cancelCrop()
{
    if (!cropBtn_ || !cropBtn_->isChecked())
        return;
    // setChecked(false) 会发 toggled → onCropToggle；cancelingCrop_ 让那条分支
    // 走「只退出编辑、不写回 item」（即不覆盖 it.quad / it.crop）。
    cancelingCrop_ = true;
    cropBtn_->setChecked(false);
    cancelingCrop_ = false;
    if (!undoStack_.isEmpty())
        undoEdit();
}

void DocCleanPage::onFinishCrop()
{
    if (!cropBtn_ || !cropBtn_->isChecked())
        return;
    // 与再次点「裁剪」等价：退出编辑态并保存当前四边形
    cropBtn_->setChecked(false);
}

void DocCleanPage::schedulePreview()
{
    if (curPath_.isEmpty() || batchRunning_)
        return;
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;   // base 还在后台解码；解码完成回主线程后会再调到这里
    if (previewRunning_) {
        previewPending_ = true;
        return;
    }
    // 捕获值副本（QImage 隐式共享浅拷贝）：工作线程只读，主线程后续写会先分离
    const QImage base = it.base;
    const int rotate = it.rotate;
    const bool inverted = it.inverted;
    const QRectF crop = it.crop;
    const QPolygonF quad = it.quad;
    const algo::DocParams p = params_;
    previewPath_ = it.path;
    previewRunning_ = true;
    // 「四点校正/自动检测 → 漂白流水线」整条搬后台 —— 原来 buildBase（含全分辨率透视重采样）在主线程跑，12MP 图每次调参冻结几百毫秒
    previewJob_ = QtConcurrent::run([base, rotate, inverted, crop, quad, p] {
        const QImage img = applyItemEdits(base, rotate, inverted, crop, quad, p);
        if (img.isNull())
            return QImage();
        return algo::runDocPipeline(img, p);
    });
    previewWatcher_.setFuture(previewJob_);
}

void DocCleanPage::onParamChanged()
{
    baseEditing_ = false;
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
    baseEditing_ = false;
    // 几何快照不跨图：撤销/重做栈是「当前图」语义，换图后套到别的图上是静默破坏
    undoStack_.clear();
    redoStack_.clear();
    // 上一张的预览结果立即作废（画布/打印/橡皮启用判定都读它）——
    // 不作废的话，命中缓存分支会让画布/打印多显示上一张 ~1 个预览周期
    lastResult_ = {};
    resultShown_ = false;
    if (!item(path).base.isNull()) {
        applyCurrentToCanvas();
        return;
    }
    // 后台解码：全分辨率原图同步解码要 0.5~2s，点一下图就冻住不可接受；解码期间画布先空着，完成后回主线程摆图 + 预览。
    baseLoading_ = path;
    srcCanvas_->setImage({});
    syncToolEnabled();
    canvasBar_->setInfo(DocCleanPage::tr("正在读取 %1 …").arg(QFileInfo(path).fileName()));
    const QPointer<DocCleanPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QImage img = algo::loadImage(path);
        // 投递给 qApp 而不是 self：QPointer 判空之后、传参之前对象仍可能刚好析构，
        // post 给必死的接收者是 UB（与 EditPageActions 同口径）；落地段开头守卫兜住。
        QMetaObject::invokeMethod(qApp, [self, path, img] {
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
        }, Qt::QueuedConnection);
    });
}

void DocCleanPage::onImagesChanged()
{
    // 列表里已移除的图：清掉缓存条目（base 是 12MP 级 QImage，常驻只会吃内存；
    // 磁盘文件被替换后旧 quad/crop/eraseMask 再套回来是静默错误）
    const QStringList alive = files_->currentImages();
    for (auto it = items_.begin(); it != items_.end();) {
        if (!alive.contains(it.key()))
            it = items_.erase(it);
        else
            ++it;
    }

    const int count = files_->currentImages().size();
    if (curPath_.isEmpty())
        canvasBar_->setInfo(count > 0
                                ? DocCleanPage::tr("列表内 %1 张图片，点击图片即可看到漂白结果").arg(count)
                                : DocCleanPage::tr("列表里还没有图片"));
}


namespace {

// 传 base 尺寸在二次旋转时坐标就错了。矩形结果 normalized() 保证 w/h 为正。
QTransform rotateTransform(int rotateSteps, const QSize &imgSize)
{
    QTransform t;
    switch (((rotateSteps % 4) + 4) % 4) {
    case 1:
        t.translate(imgSize.height(), 0);
        t.rotate(90.0);
        break;
    case 3:
        t.translate(0, imgSize.width());
        t.rotate(-90.0);
        break;
    case 2:
        t.rotate(180.0);
        t.translate(imgSize.width(), imgSize.height());
        break;
    default:
        break;
    }
    return t;
}

QPolygonF remapQuad(const QPolygonF &quad, const QTransform &t)
{
    QPolygonF out(quad.size());
    for (int i = 0; i < quad.size(); ++i)
        out[i] = t.map(quad[i]);
    return out;
}

QRectF remapCrop(const QRectF &crop, const QTransform &t)
{
    if (crop.isEmpty())
        return {};
    const QPolygonF poly = t.map(QPolygonF(crop));
    return poly.boundingRect().normalized();
}

}   // namespace

void DocCleanPage::onRotateLeft()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    const QSize disp = (it.rotate % 2 == 0) ? it.base.size() : it.base.size().transposed();
    const QTransform t = rotateTransform(-1, disp);
    it.rotate = (it.rotate + 3) % 4;
    it.quad = remapQuad(it.quad, t);
    it.crop = remapCrop(it.crop, t);
    it.eraseMask = {};   // 结果坐标系整体转了 ⇒ 橡皮笔迹失效（180° 时尺寸不变，必须显式清）
    applyCurrentToCanvas();
}

void DocCleanPage::onRotateRight()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    const QSize disp = (it.rotate % 2 == 0) ? it.base.size() : it.base.size().transposed();
    const QTransform t = rotateTransform(1, disp);
    it.rotate = (it.rotate + 1) % 4;
    it.quad = remapQuad(it.quad, t);
    it.crop = remapCrop(it.crop, t);
    it.eraseMask = {};
    applyCurrentToCanvas();
}

void DocCleanPage::onInvert()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    it.inverted = !it.inverted;
    it.eraseMask = {};   // 尺寸不变但内容反了 ⇒ 遮罩坐标失效，显式清
    applyCurrentToCanvas();
}


void DocCleanPage::onEraserToggled(bool on)
{
    // 进橡皮必须作用在「漂白结果」上：结果还没上屏（刚换图/预览没算完/在裁剪编辑态）就不进，
    if (on && (curPath_.isEmpty() || lastResult_.isNull() || cropEditing_ || batchRunning_)) {
        if (eraserBtn_->isChecked())
            eraserBtn_->setChecked(false);
        erasing_ = false;
        return;
    }
    erasing_ = on;
    srcCanvas_->setBrushMode(on);
    if (on) {
        srcCanvas_->setBrushRadius(eraserRadius_);
        canvasBar_->setInfo(DocCleanPage::tr("橡皮  R=%1 px（滚轮调节）").arg(eraserRadius_));
    } else if (resultShown_) {
        // 退出橡皮：信息条回「漂白结果」口径。⚠️ 不重设画布图像 —— 笔迹已实时涂进画布，
        // 页面侧由遮罩记录，重设反而会拿未涂的 lastResult_ 把画面洗回没擦的样子。
        canvasBar_->setInfo(DocCleanPage::tr("漂白结果   %1 × %2 px")
                                .arg(lastResult_.width()).arg(lastResult_.height()));
    }
    syncToolEnabled();
}

void DocCleanPage::onBrushStroke(const QPointF &from, const QPointF &to)
{
    if (curPath_.isEmpty())
        return;
    const QSize sz = srcCanvas_->image().size();
    if (sz.isEmpty())
        return;
    Item &it = item(curPath_);
    if (it.eraseMask.isNull() || it.eraseMask.size() != sz) {
        it.eraseMask = QImage(sz, QImage::Format_ARGB32_Premultiplied);
        it.eraseMask.fill(Qt::transparent);
    }
    QPainter mp(&it.eraseMask);
    ui::stampBrushStroke(mp, from, to, srcCanvas_->brushRadius(), QBrush(Qt::white));
    mp.end();
    if (it.status == 2)
        setStatus(curPath_, 1);
}

void DocCleanPage::onCropToggle()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    if (cropBtn_->isChecked()) {
        if (erasing_)
            eraserBtn_->setChecked(false);
        ensureBaseView();
        const QImage src = it.base.isNull() ? QImage() : buildUncropped(it);
        if (src.isNull()) {
            cancelingCrop_ = true;
            cropBtn_->setChecked(false);
            cancelingCrop_ = false;
            return;
        }
        pushUndo();
        baseEditing_ = true;
        resultShown_ = false;
        srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
        srcCanvas_->setImage(src);
        srcCanvas_->setCropRect({});
        srcCanvas_->setQuad(defaultCropQuad(src));
        srcCanvas_->setEditMode(ImageCanvas::EditMode::QuadCrop);
        // 拿到焦点 Enter 才能到达画布（按钮都是 NoFocus，进来时焦点可能还在别处）。
        srcCanvas_->setFocus();
        canvasBar_->setInfo(DocCleanPage::tr("拖动调整裁剪区域   %1 × %2 px")
                                .arg(src.width()).arg(src.height()));
        setCropEditActive(true);
    } else {
        if (!cancelingCrop_) {
            const QPolygonF q = srcCanvas_->quad();
            const QRectF bb = q.boundingRect();
            if (q.size() == 4 && bb.width() > 8 && bb.height() > 8) {
                it.quad = q;
                it.crop = QRectF();   // 统一走透视拉直，不再叠加一次矩形裁切
                it.eraseMask = {};    // 结果几何变了 ⇒ 结果坐标系的橡皮笔迹失效
                setStatus(curPath_, 1);
            }
        }
        setCropEditActive(false);
        srcCanvas_->setQuad({});
        srcCanvas_->setCropRect({});
        applyCurrentToCanvas();
    }
}


void DocCleanPage::onPickOutDir()
{
    const QString dir = ui::pickDirectory(this, DocCleanPage::tr("选择输出目录"), outputDir());
    if (!dir.isEmpty()) {
        outCard_->setPickedDir(dir);
        saveSettings();
    }
}

int DocCleanPage::outMode() const
{
    return outCard_ ? outCard_->modeIndex() : 0;
}

QStringList DocCleanPage::collectWorkSet() const
{
    QStringList targets = files_->currentImages();
    if (outMode() == DocCleanPage::OutModeRenameInPlace)
        targets = algo::filterOutSuffixedProducts(targets, {outCard_->suffixEdit()->text()});
    return targets;
}

// 目录按钮的文字/可用性与卡片底部说明统一由 ui::OutputCard::refresh() 管（三档各自的措辞与目录口径见 buildFileCard()）。

bool DocCleanPage::ensureRenameSuffix(bool warn)
{
    // ⚠️ 判据是「后缀为空」才拦：旧条件写反了，默认后缀 _漂白 反被判成危险、一次都存不了。
    if (outMode() != DocCleanPage::OutModeRenameInPlace || !outCard_
        || !outCard_->suffixEdit()->text().isEmpty())
        return true;
    if (warn)
        QMessageBox::warning(this, DocCleanPage::tr("后缀为空"),
                             DocCleanPage::tr("「原路径重命名」需要文件名后缀（如 _漂白），"
                                              "否则输出会直接覆盖源文件。\n"
                                              "请在「文件输出」卡里填写后缀，或改用其它输出方式。"));
    return false;   // 静默模式（自动保存）只跳过这次写盘，不弹窗打断实时预览
}

// 目录口径本体在 ui::OutputCard::outputDir()（本页经 OutputSpec::dirOverride 整条接管）—— 这里只负责把「源图」基准喂给它。
QString DocCleanPage::outputDir() const
{
    const QString base = curPath_.isEmpty() ? files_->currentFolder() : curPath_;
    return outCard_->outputDir(base);
}

QString DocCleanPage::outputPath(const Item &it) const
{
    return buildOutputPath(outputDir(), it.path, params_,
                           outFormat_ && outFormat_->currentIndex() == 0,
                           outCard_->suffixEdit()->text());
}

void DocCleanPage::setStatus(const QString &path, int status)
{
    if (path.isEmpty())
        return;
    item(path).status = status;
    files_->setStatusColor(path, QColor(QLatin1String(statusColorName(status))));
}

void DocCleanPage::saveCurrentAsync(bool interactive)
{
    if (savingBusy_ || batchRunning_ || curPath_.isEmpty())
        return;
    if (!ensureRenameSuffix(interactive))
        return;
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;
    struct Cap {
        QImage base;
        int rotate;
        bool inverted;
        QRectF crop;
        QPolygonF quad;
        algo::DocParams p;
        QImage eraseMask;
    };
    const Cap cap{it.base, it.rotate, it.inverted, it.crop, it.quad, params_, it.eraseMask};
    const QString srcPath = it.path;
    const QString outPath = outputPath(it);
    QDir().mkpath(outputDir());
    int dpi = params_.paper == algo::PaperSize::Original ? 0 : params_.dpi;

    savingBusy_ = true;
    if (interactive) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        setBatchRunning(true);
    }

    const QPointer<DocCleanPage> self(this);
    QThreadPool::globalInstance()->start([self, cap, srcPath, outPath, dpi, interactive] {
        QImage img = applyItemEdits(cap.base, cap.rotate, cap.inverted, cap.crop,
                                    cap.quad, cap.p);
        bool ok = !img.isNull();
        if (ok)
            img = algo::runDocPipeline(img, cap.p);
        // 橡皮笔迹与结果尺寸不符（画完又改了几何参数）⇒ 笔迹失效：清遮罩、回「未保存」，
        // 让用户在画布上看到笔迹消失（与预览完成处同一语义），而不是静默把输出写成没擦过的样子。
        bool maskDropped = false;
        if (ok && !cap.eraseMask.isNull() && cap.eraseMask.size() != img.size()) {
            maskDropped = true;
            img = applyEraseMask(img, {});
        } else if (ok) {
            img = applyEraseMask(img, cap.eraseMask);
        }
        if (ok)
            ok = algo::saveWithDpi(img, outPath, dpi);
        QMetaObject::invokeMethod(qApp, [self, ok, srcPath, outPath, interactive, maskDropped] {
            if (interactive)
                QApplication::restoreOverrideCursor();
            if (!self)
                return;
            self->savingBusy_ = false;
            if (interactive)
                self->setBatchRunning(false);   // 旧实现只冻结不归还，存一次后按钮全灰
            if (maskDropped) {
                if (self->curPath_ == srcPath)
                    self->items_[srcPath].eraseMask = {};
                self->setStatus(srcPath, 1);
                if (self->curPath_ == srcPath)
                    self->applyCurrentToCanvas();   // 画布同步回到无笔迹状态
            } else if (ok)
                self->setStatus(srcPath, 2);
            else if (interactive)
                QMessageBox::warning(self.data(), DocCleanPage::tr("保存失败"), outPath);
        }, Qt::QueuedConnection);
    });
}

void DocCleanPage::onSaveOne()
{
    saveCurrentAsync();
}

void DocCleanPage::onPrint()
{
    const QImage img = lastResult_;
    if (img.isNull()) {
        QMessageBox::information(this, DocCleanPage::tr("打印"), DocCleanPage::tr("当前没有可打印的结果图"));
        return;
    }
    ui::printImageCentered(this, img, DocCleanPage::tr("打印结果"));
}


void DocCleanPage::setBusy(bool running)
{
    batchRunning_ = running;
    range_->setEnabled(!running);   // 批量跑起来后不允许再切范围（面板整体也会被 setInteractionEnabled 冻结）
    setBatchRunning(running);
}

void DocCleanPage::onBatchRun()
{
    if (!ensureRenameSuffix())
        return;
    QStringList targets;
    if (files_->scopeAll()) {
        targets = collectWorkSet();
    } else {
        const QString cur = files_->currentImage();
        if (!cur.isEmpty())
            targets << cur;
    }
    if (targets.isEmpty() || batchRunning_)
        return;
    QDir().mkpath(outputDir());
    setBusy(true);
    batchStop_ = false;
    // 跑批期间只靠操作区按钮禁用 + 左栏冻结表达忙碌，结束只保留失败弹窗。

    struct Snap {
        QString path;
        int rotate;
        bool inverted;
        QPolygonF quad;
        QRectF crop;
        QImage eraseMask;
        QString outDir;   // 按目标图逐张解析（「源图旁」口径跟各自的目录走，不能整批共用）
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
            s.eraseMask = found->eraseMask;
        }
        s.outDir = outCard_->outputDir(path);
        snaps.push_back(s);
    }

    const algo::DocParams p = params_;
    const QString outDir = outputDir();
    const QString suffix = outCard_->suffixEdit()->text();
    const bool normalize = p.paper != algo::PaperSize::Original;
    const bool pngFormat = outFormat_ && outFormat_->currentIndex() == 0;
    int dpi = normalize ? p.dpi : 0;

    QPointer<DocCleanPage> self(this);
    QThreadPool::globalInstance()->start([self, snaps, p, outDir, suffix, pngFormat, dpi] {
        int failed = 0;
        for (int i = 0; i < snaps.size(); ++i) {
            if (!self || self->batchStop_.load())
                break;
            const Snap &s = snaps[i];
            // 与预览/单张保存走同一条链（applyItemEdits / buildOutputPath），只是跑在后台线程、不能碰控件，参数都提前抓好值。
            QImage img = applyItemEdits(algo::loadImage(s.path), s.rotate, s.inverted, s.crop,
                                        s.quad, p);
            bool ok = !img.isNull();
            if (ok) {
                img = algo::runDocPipeline(img, p);
                img = applyEraseMask(img, s.eraseMask);
                if (!s.outDir.isEmpty())
                    QDir().mkpath(s.outDir);
                const QString outPath = buildOutputPath(s.outDir, s.path, p, pngFormat, suffix);
                ok = algo::saveWithDpi(img, outPath, dpi);
            }
            if (!ok)
                ++failed;
            const bool saved = ok;
            QMetaObject::invokeMethod(qApp, [self, s, saved] {
                if (!self)
                    return;
                if (saved)
                    self->setStatus(s.path, 2);
            }, Qt::QueuedConnection);
        }
        if (!self)
            return;
        QMetaObject::invokeMethod(qApp, [self, failed] {
            if (!self)
                return;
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
    if (batchStopFlag_)
        batchStopFlag_->store(true);
}
