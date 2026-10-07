#include "features/superres/ui/SuperResPage.h"

#include "features/superres/Onnx.h"

#include "core/io/FileScan.h"
#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/widgets/FolderTreePanel.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"
#include "ui/ImageCanvas.h"

#include <cstdio>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QHeaderView>
#include <QDir>
#include <QFile>
#include <QComboBox>
#include <QDesktopServices>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QSettings>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPalette>
#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

using namespace superres;

namespace {

// 结果表列序。**`setHeaderLabels()` 的顺序必须与这里逐项对齐**，
// 全页一律用这些常量取列，别再写裸下标（改列序时漏一处就会静默串列）。
enum ResultCol { ColFile = 0, ColSize, ColResult, ColElapsed, ColOut };

// 读图片头拿「宽×高」。`QImageReader::size()` 只解文件头、不解码像素，逐文件调也不心疼。
QString imageSizeText(const QString &path)
{
    if (path.isEmpty())
        return {};
    const QSize s = QImageReader(path).size();
    return s.isValid() ? QStringLiteral("%1×%2").arg(s.width()).arg(s.height()) : QString();
}

// 「名称 + 控件」整行，行句柄交回调用方 —— 本页的模式行需要按模式显隐，
// ParamCard::addRow() 只返回控件不返回行，这里包一层。
// 行内间距/伸缩策略与 addRow() 一致（见 ParamCard::canGrowHorizontally 的说明）。
QWidget *makeParamRow(ParamCard *card, const QString &name, QWidget *widget)
{
    auto *holder = new QWidget;
    // ⚠️ **裸 QWidget 会命中全局 `QWidget { background: {{window}} }`**，在白色卡片上刷出
    //    一整条窗口灰横带（用户反馈「这两个参数取消底色」—— 超分模型 / 二次放大至 16x 两行）。
    //    ParamCard::addRow() 之所以没这问题，是因为它直接把控件塞进卡片布局、没有中间容器。
    //    行容器一律标 ActionRow（样式表里刷成透明底）；项目里另外三处同款容器也是这么标的
    //    （docclean 的两条按钮行、hwsim 的页码行、mosaic 的预设三按钮行）。
    holder->setObjectName(QStringLiteral("ActionRow"));
    auto *row = new QHBoxLayout(holder);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    auto *label = new QLabel(name);
    row->addWidget(label);
    if (ParamCard::canGrowHorizontally(widget)) {
        row->addWidget(widget, 1);
    } else {
        row->addWidget(widget);
        row->addStretch(1);
    }
    card->addWidget(holder);
    return holder;
}

// 「推理设备」下拉里**不可用**的项：置灰 + 悬停给出原因。
//
// 项本身在 model 里被摘掉 Qt::ItemIsEnabled（QComboBox 便不会选中它 —— 鼠标点、方向键
// 都跳过去），但**光摘标志不会变灰**：全局样式表给 QWidget 写死了 color，
// 原生那套「禁用色组」被它盖住了（本项目的同类坑：QGroupBox 里的 QLabel 也一样）。
// 所以这里显式把 Disabled 色组刷成 kTextMuted 再交给样式画 —— 与马赛克
// ResItemDelegate 同一套画法（自己 initStyleOption + drawControl）。
class DeviceItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        QStyleOptionViewItem o = opt;
        initStyleOption(&o, idx);
        if (!(idx.flags() & Qt::ItemIsEnabled)) {
            // 清掉 Enabled：否则鼠标划过时样式还会画高亮，看着像「能选」
            o.state &= ~QStyle::State_Enabled;
            const QColor muted(Theme::kTextMuted);
            o.palette.setColor(QPalette::Disabled, QPalette::Text, muted);
            o.palette.setColor(QPalette::Disabled, QPalette::HighlightedText, muted);
        }
        QStyle *st = o.widget ? o.widget->style() : QApplication::style();
        st->drawControl(QStyle::CE_ItemViewItem, &o, p, o.widget);
    }

    // 禁用项的原因写在 Qt::ToolTipRole 里（见 refreshDeviceUi）
    bool helpEvent(QHelpEvent *event, QAbstractItemView *view, const QStyleOptionViewItem &opt,
                   const QModelIndex &idx) override
    {
        const QString tip = idx.data(Qt::ToolTipRole).toString();
        if (!tip.isEmpty()) {
            QToolTip::showText(event->globalPos(), tip, view);
            return true;
        }
        return QStyledItemDelegate::helpEvent(event, view, opt, idx);
    }
};

} // namespace

QString SuperResPage::modelLabel(const QString &key)
{
    if (key == QLatin1String("x4plus"))  return SuperResPage::tr("照片 4x（x4plus）");
    if (key == QLatin1String("x2plus"))  return SuperResPage::tr("照片 2x（x2plus）");
    if (key == QLatin1String("anime6b")) return SuperResPage::tr("动漫 4x（x4plus-anime）");
    return SuperResPage::tr("通用 4x（general·快）");
}

SuperResPage::SuperResPage(QWidget *parent)
    : WorkbenchPage(SuperResPage::tr("图像超分与增强"), parent)
    , binder_(QStringLiteral("superres"))
{
    setShellModule(binder_.module());
    engine_ = new Engine(this);

    buildParamPages();
    buildActions();
    buildWorkArea();
    wireSignals();

    // ---- 参数绑定（先于 captureDefaults；出厂默认 = 控件构造时的值）----
    binder_.bind("mode", mode_);
    binder_.bind("model", model_);
    binder_.bind("bgUpscale", bgUpscale_);
    binder_.bind("x16", x16_);
    binder_.bind("skipExisting", skipExisting_);
    binder_.bind("edgeMode", edgeMode_);
    binder_.bind("colorModel", colorModel_);
    binder_.bind("suffix", suffix_);
    binder_.bind("outMode", outMode_);
    binder_.bind("device", device_);
    binder_.bind("tile", tile_);
    binder_.bind("padding", padding_);
    binder_.bindPath("outDir", &outDir_);
    binder_.bindPath("engineRoot", &engineDir_);

    binder_.captureDefaults();
    binder_.apply(binder_.load());
    // 旧配置迁移：outMode 键出现之前，outDir_ 非空就等于「指定路径」语义 ——
    // 别让升级把老用户的输出悄悄改回源目录（按 ini 里有没有该键判，apply 的 state 总是全键）。
    {
        QSettings s = AppConfig::settings(binder_.module());
        if (!s.contains(QStringLiteral("outMode")) && !outDir_.isEmpty())
            outMode_->setCurrentIndex(1);
    }
    refreshOutDirButton();
    updateOutputHint();
    // 模型目录：配置缺失或配置处没有模型时，选第一个真实存在的候选
    // （开发/发布两种布局；引擎随版本升级搬家时旧配置也能自动跟上）
    const auto modelsOk = [](const QString &dir) {
        return QFileInfo::exists(dir + QStringLiteral("/matting/u2netp.onnx"));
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
    engineRoot_->setText(engineDir_);
    updateModeUi();
    refreshEnv();
}

SuperResPage::~SuperResPage() = default;

void SuperResPage::buildParamPages()
{
    addParamPage(SuperResPage::tr("处理设置"));

    // ==== 卡片 1：模式与模型 ====
    {
        auto *card = params()->addCard(SuperResPage::tr("模式与模型"));

        mode_ = new QComboBox;
        mode_->addItem(SuperResPage::tr("AI 超分放大"), QStringLiteral("upscale"));
        mode_->addItem(SuperResPage::tr("背景移除（抠图）"), QStringLiteral("matting"));
        mode_->addItem(SuperResPage::tr("人像增强"), QStringLiteral("face"));
        mode_->addItem(SuperResPage::tr("黑白照上色"), QStringLiteral("color"));
        card->addRow(SuperResPage::tr("模式"), mode_);

        model_ = new QComboBox;
        const auto models = upscaleModels();
        for (const ModelSpec &m : models)
            model_->addItem(modelLabel(QLatin1String(m.key)), QLatin1String(m.key));
        modelRow_ = makeParamRow(card, SuperResPage::tr("超分模型"), model_);

        x16_ = new QCheckBox(SuperResPage::tr("二次放大至 16x"));
        x16_->setToolTip(SuperResPage::tr("同一 4x 模型连续推理两遍，慢约 4 倍；适合壁纸级输出"));
        x16Row_ = makeParamRow(card, QString(), x16_);

        bgUpscale_ = new QCheckBox(SuperResPage::tr("背景同步 2x 超分"));
        bgUpscale_->setToolTip(SuperResPage::tr("修复人脸的同时用超分引擎把整张背景放大一倍"));
        bgRow_ = makeParamRow(card, QString(), bgUpscale_);

        edgeMode_ = new QComboBox;
        edgeMode_->addItem(SuperResPage::tr("二值边缘"), QStringLiteral("bin"));
        edgeMode_->addItem(SuperResPage::tr("软边缘（保留发丝）"), QStringLiteral("soft"));
        edgeRow_ = makeParamRow(card, SuperResPage::tr("边缘"), edgeMode_);

        colorModel_ = new QComboBox;
        colorModel_->addItem(SuperResPage::tr("large（效果优先）"), QStringLiteral("large"));
        colorModel_->addItem(SuperResPage::tr("tiny（速度优先）"), QStringLiteral("tiny"));
        colorRow_ = makeParamRow(card, SuperResPage::tr("上色模型"), colorModel_);
    }

    // ==== 卡片 2：引擎与性能 ====
    {
        auto *card = params()->addCard(SuperResPage::tr("引擎与性能"));

        engineRoot_ = new QLineEdit;
        engineRoot_->setAccessibleName(SuperResPage::tr("模型目录"));
        engineRoot_->setToolTip(SuperResPage::tr("模型目录（含 onnx/ matting/ face/ ddcolor/）"));
        engineBtn_ = Theme::glyphButton(QStringLiteral("folder"),
                                        SuperResPage::tr("选择"));
        engineBtn_->setAccessibleName(SuperResPage::tr("选择模型目录"));
        auto *engineRow = card->addRowLayout(4);
        engineRow->addWidget(new QLabel(SuperResPage::tr("模型目录")));
        engineRow->addWidget(engineRoot_, 1);
        engineRow->addWidget(engineBtn_);

        envLabel_ = new QLabel;
        envLabel_->setObjectName(QStringLiteral("Hint"));
        // 单行显示（完整信息在 tooltip），压住卡片高度
        envLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        card->addWidget(envLabel_);

        device_ = new QComboBox;
        // 只有「GPU / CPU」两项，**没有「自动（GPU 优先）」那一档**：
        //   ① 引擎里 "auto" 与 "dml" 走的是同一条路（OnnxSession::create 先试 DML、
        //      失败即回退 CPU），摆两项只会让人以为有区别；
        //   ② 「用哪个设备」由**探测结果**决定：GPU 可用就自动选中 GPU，不可用就把
        //      GPU 项置灰、不可选（还留在列表里，用户看得见「为什么没用 GPU」）。
        // 探测是后台真建一个 DML 会话（见 startDeviceProbe），不是猜 dll 在不在。
        device_->addItem(SuperResPage::tr("GPU（DirectML）"), QStringLiteral("dml"));
        device_->addItem(QStringLiteral("CPU"), QStringLiteral("cpu"));
        device_->setItemDelegate(new DeviceItemDelegate(device_));
        device_->setAccessibleName(SuperResPage::tr("推理设备"));
        card->addRow(SuperResPage::tr("推理设备"), device_);

        tile_ = new QSpinBox;
        tile_->setRange(64, 1024);
        tile_->setSingleStep(32);
        tile_->setValue(256);
        tile_->setToolTip(SuperResPage::tr("切片越大越快、占显存越多；显存不足时调小"));
        padding_ = new QSpinBox;
        padding_->setRange(0, 128);
        padding_->setValue(32);
        padding_->setToolTip(SuperResPage::tr("切片重叠像素：32 起切片拼接肉眼无缝"));
        // 切片 / 重叠：一行两组，**左右严格各占 50%**。
        // ⚠️ 别自己 new QWidget + QHBoxLayout 拼：那样两半是按 sizeHint 分剩余宽度（一宽一窄），
        //    而且裸 QWidget 会被全局 `QWidget{background}` 刷出一条灰底横带（用户反馈「不要底色」）。
        //    addHalfRow 的两半是 objectName=RowHalf 的透明容器 + 水平策略 Ignored → 严格对半。
        const QPair<QHBoxLayout *, QHBoxLayout *> halves = card->addHalfRow(6);
        const auto putSpin = [](QHBoxLayout *half, const QString &name, QSpinBox *spin) {
            half->addWidget(new QLabel(name));
            half->addWidget(spin, 1);   // 数字框吃掉本半栏剩余宽度（两半等宽 ⇒ 两个框也等宽）
        };
        putSpin(halves.first, SuperResPage::tr("切片"), tile_);
        putSpin(halves.second, SuperResPage::tr("重叠"), padding_);
        // 显隐跟随超分模式：两半各自隐藏，整行随之塌掉（updateModeUi）
        tileRow_ = halves.first->parentWidget();
        paddingRow_ = halves.second->parentWidget();
    }

    // ==== 卡片 3：输出（放最后：参数区的口径是「先决定做什么,再决定写到哪」） ====
    {
        auto *card = params()->addCard(SuperResPage::tr("输出"));

        // 「输出方式」三件套（方式下拉 / 目录按钮跟随 / 实时示例说明）照批量压缩页的模板。
        outMode_ = card->addComboRow(SuperResPage::tr("输出方式"),
                                     {SuperResPage::tr("源目录重命名"),
                                      SuperResPage::tr("指定路径")});
        // 出厂默认「源目录重命名」= 历史行为：结果落在源图旁边，不要求先选目录。
        outMode_->setToolTip(SuperResPage::tr(
            "结果写到哪里：\n"
            "· 源目录重命名 —— 写在源图所在目录，文件名 = 原名 + 后缀（已带该后缀的会被跳过）；\n"
            "· 指定路径 —— 写到下面选的目录，未选时写到源图旁。"));

        suffix_ = new QLineEdit(defaultSuffix(Mode::Upscale));
        suffix_->setAccessibleName(SuperResPage::tr("文件名后缀"));
        suffix_->setToolTip(SuperResPage::tr("追加在输出文件名后：a.png → a_x4.png；输出一律 PNG"));
        card->addRow(SuperResPage::tr("后缀"), suffix_);

        outDirBtn_ = Theme::glyphButton(QStringLiteral("folder"),
                                        SuperResPage::tr("源目录"));
        outDirBtn_->setAccessibleName(SuperResPage::tr("输出目录"));
        outDirBtn_->setToolTip(SuperResPage::tr("仅「指定路径」可用；未指定时输出到源目录"));
        card->addRow(SuperResPage::tr("输出目录"), outDirBtn_);

        skipExisting_ = new QCheckBox(SuperResPage::tr("跳过已存在的产物"));
        skipExisting_->setToolTip(SuperResPage::tr("中断续跑：产物已存在的图片直接跳过"));
        card->addRow(QString(), skipExisting_);

        // 实时说明行：两种方式各写一句、用具体文件名（口径同批量压缩页）
        outputHint_ = new QLabel;
        outputHint_->setObjectName(QStringLiteral("Hint"));
        outputHint_->setWordWrap(true);
        card->addWidget(outputHint_);
    }
}

void SuperResPage::buildActions()
{
    // 不提供「停止」按钮（与「批量压缩」「文档漂白」「手写模拟」「马赛克拼图」一致）：
    // 本地纯推理任务，中断价值低而按钮占位。取消能力留在代码里 —— Engine::cancel()
    // 在管线每个 tile 边界检查（见 SuperResEngine.h），只是界面上没有入口。
    runBtn_ = addAction(SuperResPage::tr("开始处理"), QStringLiteral("run"),
                        SuperResPage::tr("对左侧选中的图片执行当前模式的处理"),
                        /*accent=*/true);
    addOpenOutDirAction(SuperResPage::tr("在资源管理器中打开输出目录"), [this] {
        return outDir_.isEmpty() ? files_->currentFolder() : outDir_;
    });

    addResetAction(SuperResPage::tr("把除输出目录与引擎目录外的全部参数恢复为软件初始值。"));
}

void SuperResPage::buildWorkArea()
{
    files_ = new FolderTreePanel;
    setFilePanel(files_);
    files_->setLegend(SuperResPage::tr("选中目录后对其中的图片逐张处理"));

    auto *center = new QWidget;
    auto *centerBox = new QVBoxLayout(center);
    centerBox->setContentsMargins(0, 0, 0, 0);
    centerBox->setSpacing(8);

    canvas_ = new ImageCanvas;
    pane_ = makeCanvasPane(SuperResPage::tr("预览"), canvas_);
    compareCheck_ = new QCheckBox(SuperResPage::tr("对比原图"));
    compareCheck_->setToolTip(SuperResPage::tr("点结果行预览时，在产物与输入原图之间切换"));
    compareCheck_->setEnabled(false);
    pane_->addHeadWidget(compareCheck_);
    connect(compareCheck_, &QCheckBox::toggled, this, [this] { refreshPreview(); });

    results_ = new QTreeWidget;
    results_->setObjectName(QStringLiteral("ResultTable"));
    // 列序必须与文件头的 ResultCol 枚举逐项对齐（全页只用枚举取列，不写裸下标）
    results_->setHeaderLabels({SuperResPage::tr("文件"), SuperResPage::tr("尺寸"),
                               SuperResPage::tr("结果"), SuperResPage::tr("耗时"),
                               SuperResPage::tr("输出")});
    results_->setRootIsDecorated(false);
    results_->setAlternatingRowColors(true);
    results_->setColumnWidth(ColFile, 190);
    results_->setColumnWidth(ColSize, 165);
    results_->setColumnWidth(ColResult, 165);
    results_->setColumnWidth(ColElapsed, 58);
    results_->header()->setStretchLastSection(true);
    results_->setMinimumHeight(110);   // 与「批量压缩」结果表一致
    // 右键：打开 / 定位 / 复制路径；双击 = 打开产物
    results_->setContextMenuPolicy(Qt::CustomContextMenu);
    results_->setSelectionMode(QAbstractItemView::SingleSelection);

    // 空态提示：直接盖在表格**视口**中间 —— 不占任何额外高度，表格有行时自动隐藏。
    // 它承担原来运行日志里那两条「必要信息」：引擎未就绪的原因、当前目录待处理张数。
    // ⚠️ 必须是 viewport() 的子控件并跟随其尺寸（见 eventFilter），否则会画到表头上去。
    // ⚠️ **不要设 Qt::WA_TransparentForMouseEvents** —— 鼠标穿透的控件收不到 ToolTip 事件，
    //    挂在它身上的 tooltip 永远不会弹（「缺失清单」就在那里）。这里不需要穿透：
    //    表格空的时候本来就没有行可点，有行时这个提示已经隐藏了。
    emptyHint_ = new QLabel(results_->viewport());
    emptyHint_->setObjectName(QStringLiteral("TableEmptyHint"));
    emptyHint_->setAlignment(Qt::AlignCenter);
    emptyHint_->setWordWrap(true);
    results_->viewport()->installEventFilter(this);

    // 运行日志区**已取消**（用户：「下部分的红框不要了」）。
    // 它原来和结果表一起套在零间距容器里拼成一块；现在整块只剩表格，
    // 分割器也跟着回到两格 —— 结构与「批量压缩」页完全一致（预览 + 结果表，{480,180}）。
    // 日志原来承载的信息去向：
    //   · 失败原因  → 结果列（本来就写在那里）+ 该行 tooltip 里放完整文本
    //   · 开始横幅 / 结束汇总 → 页脚 totalLabel_（本来就写在那里）
    //   · 引擎加载错误（Engine::logLine）→ 页脚 totalLabel_ + tooltip
    //   · 引擎未就绪的缺失清单 → 结果表空态提示 + tooltip（refreshEnv 会把清单写进 envTip_）
    auto *split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    split->addWidget(pane_);
    split->addWidget(results_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    split->setSizes({480, 180});
    centerBox->addWidget(split, 1);

    progress_ = pane_->progressBar();
    progress_->setVisible(false);
    totalLabel_ = new QLabel(SuperResPage::tr("尚未处理"));
    totalLabel_->setObjectName(QStringLiteral("Hint"));

    auto *footer = new QHBoxLayout;
    footer->setSpacing(8);
    footer->addStretch(1);
    footer->addWidget(totalLabel_);
    centerBox->addLayout(footer);

    workArea()->addWidget(makeSplitter({files_, center}, {0, 1}, {270, 910},
                                       QStringLiteral("workspace")), 1);
}

void SuperResPage::wireSignals()
{
    setBatchTargets(progress_, {runBtn_, resetAction()}, files_);

    connect(runBtn_, &QPushButton::clicked, this, &SuperResPage::onRun);

    connect(mode_, &QComboBox::currentIndexChanged, this, [this] {
        binder_.save();
        updateModeUi();
    });
    connect(model_, &QComboBox::currentIndexChanged, this, [this] { binder_.save(); });
    connect(colorModel_, &QComboBox::currentIndexChanged, this, [this] { binder_.save(); });
    connect(device_, &QComboBox::currentIndexChanged, this, [this] {
        // deviceSync_：探测结果回写选中项时不要存 ini，否则「暂时没探到 GPU」
        // 会把用户选的 dml 改写成 cpu，下次启动就再也自动不回去了
        if (!deviceSync_)
            binder_.save();
        updateEnvLabel();
    });
    connect(tile_, &QSpinBox::valueChanged, this, [this] { binder_.save(); });
    connect(padding_, &QSpinBox::valueChanged, this, [this] { binder_.save(); });
    connect(bgUpscale_, &QCheckBox::toggled, this, [this] { binder_.save(); });
    connect(x16_, &QCheckBox::toggled, this, [this] { binder_.save(); });
    connect(skipExisting_, &QCheckBox::toggled, this, [this] { binder_.save(); });
    connect(edgeMode_, &QComboBox::currentIndexChanged, this, [this] { binder_.save(); });
    connect(suffix_, &QLineEdit::textEdited, this, [this] {
        binder_.save();
        updateOutputHint();
    });
    connect(outMode_, &QComboBox::currentIndexChanged, this, [this] {
        binder_.save();
        refreshOutDirButton();
        updateOutputHint();
    });
    connect(engineRoot_, &QLineEdit::textEdited, this, [this] { binder_.save(); });

    connect(outDirBtn_, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(
            this, SuperResPage::tr("选择输出目录"), outDir_.isEmpty() ? files_->currentFolder() : outDir_);
        if (dir.isEmpty())
            return;
        outDir_ = dir;
        binder_.setPath("outDir", outDir_);
        binder_.save();
        refreshOutDirButton();
        updateOutputHint();
    });
    connect(engineBtn_, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(
            this, SuperResPage::tr("选择模型目录"), engineDir_);
        if (dir.isEmpty())
            return;
        engineDir_ = dir;
        binder_.setPath("engineRoot", engineDir_);
        binder_.save();
        engineRoot_->setText(engineDir_);
        refreshEnv();
    });
    connect(engineRoot_, &QLineEdit::editingFinished, this, [this] {
        engineDir_ = engineRoot_->text();
        binder_.setPath("engineRoot", engineDir_);
        refreshEnv();
    });

    connect(files_, &FolderTreePanel::imagesChanged, this, &SuperResPage::onImagesChanged);
    // 目录树点图 → 预览输入原图
    connect(files_, &FolderTreePanel::imageChanged, this, [this](const QString &path) {
        if (!engine_->running())
            showPreview(path);
    });

    // 结果表：点行预览产物；双击打开；右键菜单
    connect(results_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        lastInput_ = item->data(ColFile, Qt::UserRole).toString();
        lastOutput_ = item->text(ColOut);
        refreshPreview();
    });
    connect(results_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        const QString out = item->text(ColOut);
        if (!out.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(out));
    });
    connect(results_, &QTreeWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
                auto *item = results_->itemAt(pos);
                if (!item)
                    return;
                const QString out = item->text(ColOut);
                QMenu menu(this);
                if (!out.isEmpty()) {
                    menu.addAction(SuperResPage::tr("打开产物"), this, [out] {
                        QDesktopServices::openUrl(QUrl::fromLocalFile(out));
                    });
                    menu.addAction(SuperResPage::tr("在资源管理器中定位"), this, [out] {
                        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(out).absolutePath()));
                    });
                    menu.addAction(SuperResPage::tr("复制路径"), this, [out] {
                        QApplication::clipboard()->setText(QDir::toNativeSeparators(out));
                    });
                    menu.addSeparator();
                }
                menu.addAction(SuperResPage::tr("复制文件名"), this, [item] {
                    QApplication::clipboard()->setText(item->text(0));
                });
                menu.exec(results_->mapToGlobal(pos));
            });

    // ---- 引擎回调 ----
    connect(engine_, &Engine::fileStarted, this, [this](int index, int total, const QString &path) {
        if (index < results_->topLevelItemCount()) {
            auto *item = results_->topLevelItem(index);
            item->setText(ColSize, imageSizeText(path));   // 原始尺寸：开跑就知道，先填上
            item->setText(ColResult, SuperResPage::tr("处理中…"));
            item->setText(ColOut, QString());
            item->setToolTip(ColOut, QString());   // 上一轮的产物路径别留着当 tooltip
        }
        totalLabel_->setText(SuperResPage::tr("第 %1/%2 张：%3")
                                 .arg(index + 1).arg(total).arg(QFileInfo(path).fileName()));
    });
    connect(engine_, &Engine::fileProgress, this, [this](int percent) {
        const int total = results_->topLevelItemCount();
        if (total <= 0)
            return;
        // 找到当前正在跑的行（第一行「处理中…」）
        for (int i = 0; i < total; ++i) {
            auto *item = results_->topLevelItem(i);
            if (item->text(ColResult) == SuperResPage::tr("处理中…")) {
                progress_->setValue(int((double(i) + percent / 100.0) / total * 100.0));
                totalLabel_->setText(SuperResPage::tr("第 %1/%2 张：%3（%4%）")
                                         .arg(i + 1).arg(total)
                                         .arg(item->text(ColFile), QString::number(percent)));
                return;
            }
        }
    });
    connect(engine_, &Engine::fileFinished, this,
            [this](int index, bool ok, const QString &message, const QString &outPath,
                   double seconds) {
        if (index < results_->topLevelItemCount()) {
            auto *item = results_->topLevelItem(index);
            item->setText(ColResult, ok ? SuperResPage::tr("完成")
                                        : SuperResPage::tr("失败：%1").arg(message));
            // 列宽有限，「失败：…」常被省略号截断 → 完整原因挂 tooltip（日志区取消后的补偿）
            item->setToolTip(ColResult, ok ? QString() : message);
            if (ok) {
                // 尺寸列升级成「原始 → 产物」：超分最该看见的就是这个
                const QString in = imageSizeText(item->data(ColFile, Qt::UserRole).toString());
                const QString out = imageSizeText(outPath);
                if (!in.isEmpty() || !out.isEmpty())
                    item->setText(ColSize, in.isEmpty() ? out
                                                        : (out.isEmpty() ? in
                                                                         : QStringLiteral("%1 → %2")
                                                                               .arg(in, out)));
                lastOutput_ = outPath;
            }
            item->setText(ColElapsed,
                          seconds > 0 ? QStringLiteral("%1s").arg(seconds, 0, 'f', 1) : QString());
            item->setText(ColOut, QDir::toNativeSeparators(outPath));
            item->setToolTip(ColOut, QDir::toNativeSeparators(outPath));
        }
    });
    connect(engine_, &Engine::allFinished, this,
            [this](int okCount, int failCount, bool cancelled) {
        setBatchRunning(false);
        progress_->setValue(100);
        totalLabel_->setText(SuperResPage::tr("%1：成功 %2 · 失败 %3")
                                 .arg(cancelled ? SuperResPage::tr("已取消") : SuperResPage::tr("完成"))
                                 .arg(okCount).arg(failCount));
        refreshPreview();   // 跑完自动预览最后一张产物
    });
    // 引擎自身的错误（例如 onnxruntime.dll 加载失败，此时一张都不会跑）。
    // 日志区取消后落到页脚状态行，完整文本挂 tooltip。
    connect(engine_, &Engine::logLine, this, [this](const QString &line) {
        totalLabel_->setText(line);
        totalLabel_->setToolTip(line);
    });
}

void SuperResPage::updateModeUi()
{
    const Mode mode = modeFromKey(mode_->currentData().toString());
    const bool isUpscale = (mode == Mode::Upscale);
    modelRow_->setVisible(isUpscale);
    x16Row_->setVisible(isUpscale);
    bgRow_->setVisible(mode == Mode::FaceEnhance);
    colorRow_->setVisible(mode == Mode::Colorize);
    edgeRow_->setVisible(mode == Mode::Matting);
    tileRow_->setVisible(isUpscale);
    paddingRow_->setVisible(isUpscale);

    // 后缀仍是空的（或还是别的模式的默认值）时，跟着模式/倍数换成默认后缀
    const QString cur = suffix_->text();
    QString def = effectiveSuffix(currentParams());
    if (cur.isEmpty() || cur == defaultSuffix(Mode::Upscale) || cur == defaultSuffix(Mode::Matting)
        || cur == defaultSuffix(Mode::FaceEnhance) || cur == defaultSuffix(Mode::Colorize)
        || cur == QStringLiteral("_x16")) {
        suffix_->setText(def);
        binder_.save();
    }
    updateOutputHint();
}

int SuperResPage::outMode() const
{
    return outMode_ ? outMode_->currentIndex() : 0;
}

// 目录按钮的文字 / 可用性随输出方式变：只有「指定路径」需要选目录（口径同批量压缩页）。
void SuperResPage::refreshOutDirButton()
{
    const bool pick = outMode() == 1;
    outDirBtn_->setEnabled(pick);
    outDirBtn_->setText(pick && !outDir_.isEmpty() ? outDir_ : SuperResPage::tr("源目录"));
}

// 卡片底部一行说明：用**具体文件名**写清两种方式的差别（口径同批量压缩页）。
void SuperResPage::updateOutputHint()
{
    if (!outputHint_)
        return;
    if (outMode() == 1) {
        outputHint_->setText(outDir_.isEmpty()
                                 ? SuperResPage::tr("先用下面的按钮选择输出目录（未选时写到源图旁）")
                                 : SuperResPage::tr("写到上面选的目录，原图不动"));
        return;
    }
    outputHint_->setText(SuperResPage::tr("写在源图旁：a.png → a%1.png")
                             .arg(effectiveSuffix(currentParams())));
}

void SuperResPage::onImagesChanged()
{
    if (engine_->running())
        return;
    const int count = files_->currentImages().size();
    if (results_->topLevelItemCount() == 0)
        totalLabel_->setText(count > 0
                                 ? SuperResPage::tr("当前目录 %1 张图片，可开始处理").arg(count)
                                 : SuperResPage::tr("当前目录没有图片"));
    updateEmptyHint();
}

// 结果表空态提示：盖在表格视口中间，不占额外高度；有结果行时自动隐藏。
// 这里放的是「必要信息」——引擎未就绪的原因、当前目录待处理张数（原来都在日志里）。
void SuperResPage::updateEmptyHint()
{
    if (!emptyHint_)
        return;
    const bool empty = results_->topLevelItemCount() == 0;
    emptyHint_->setVisible(empty);
    if (!empty)
        return;

    QString text;
    QString tip;
    if (!envReady_) {
        text = envMissingCount_ > 0
                   ? SuperResPage::tr("引擎未就绪：缺少 %1 项（悬停看清单）").arg(envMissingCount_)
                   : SuperResPage::tr("引擎未就绪（悬停看详情）");
        tip = envTip_;                       // refreshEnv 已把缺失清单写进来（分号分隔）
    } else {
        const int count = files_->currentImages().size();
        text = count > 0 ? SuperResPage::tr("当前目录 %1 张图片，点「开始处理」").arg(count)
                         : SuperResPage::tr("在左侧目录树里选一个含图片的目录");
    }
    emptyHint_->setText(text);
    emptyHint_->setToolTip(tip);
    emptyHint_->setGeometry(results_->viewport()->rect());
}

// 只服务空态提示：表格视口一变尺寸就跟着铺满（见 buildWorkArea 里 installEventFilter）
bool SuperResPage::eventFilter(QObject *obj, QEvent *ev)
{
    if (emptyHint_ && obj == results_->viewport() && ev->type() == QEvent::Resize)
        emptyHint_->setGeometry(results_->viewport()->rect());
    return WorkbenchPage::eventFilter(obj, ev);
}

void SuperResPage::refreshEnv()
{
    engineDir_ = engineRoot_->text();
    OnnxSession::loadRuntime(QCoreApplication::applicationDirPath());
    const EngineEnv env = detectEngine(engineDir_);
    envReady_ = env.ready();
    envMissingCount_ = env.missing.size();
    envTip_ = envReady_ ? QDir::toNativeSeparators(env.modelsRoot)
                        : env.missing.join(QStringLiteral("；"));
    updateEnvLabel();
    updateEmptyHint();   // 引擎状态变了 → 表格空态提示跟着换（「引擎未就绪」↔ 待处理张数）
    // 模型目录可能刚换过 → 设备可用性重新探测（引擎不换就没必要重跑，见 startDeviceProbe）
    startDeviceProbe();
}

// 探测用的模型：优先**最小**的抠图模型（4.6MB、纯卷积，DML 一定吃得下），
// 拿它建会话成功与否判断「这台机器能不能跑 DirectML」——
// 比「onnxruntime.dll 里有没有 DML 导出」靠谱得多（有 dll 不等于有 DX12 显卡）。
QString SuperResPage::probeModelPath(const EngineEnv &env) const
{
    const QStringList candidates = {
        env.modelsRoot + QStringLiteral("/matting/u2netp.onnx"),
        modelFileFor(env, model_->currentData().toString()),
    };
    for (const QString &path : candidates) {
        if (QFileInfo::exists(path))
            return path;
    }
    return {};
}

void SuperResPage::startDeviceProbe()
{
    if (probeWatcher_) {
        probePending_ = true;    // 探测期间又换了目录 → 这轮跑完再补一次（结果才对应新目录）
        return;
    }
    if (engine_->running())
        return;                  // 跑批中别抢显存，等下一次刷新（换目录 / 参数重置）
    const EngineEnv env = detectEngine(engineDir_);
    const QString model = probeModelPath(env);
    if (model.isEmpty()) {
        // 连模型都没有 → 无法验证。**不置灰**（「没验过」不等于「不可用」），
        // 只把原因放进提示；等模型就位后这次探测会被重新触发。
        dmlProbed_ = false;
        dmlAvailable_ = false;
        dmlDetail_ = SuperResPage::tr("模型文件不存在，无法检测 GPU");
        refreshDeviceUi();
        return;
    }

    dmlProbed_ = false;          // 探测期间：可用性未知 → 先按可用显示，探完再定
    dmlDetail_.clear();
    refreshDeviceUi();

    probe_ = QSharedPointer<DeviceProbe>::create();
    const QSharedPointer<DeviceProbe> result = probe_;
    auto *watcher = new QFutureWatcher<bool>(this);
    probeWatcher_ = watcher;
    connect(watcher, &QFutureWatcher<bool>::finished, this,
            [this, watcher] { onDeviceProbeDone(watcher); });
    watcher->setFuture(QtConcurrent::run([model, result] {
        OnnxSession session;                       // 只在工作线程里活着，探完即销毁
        const bool created = session.create(model, QStringLiteral("dml"));
        result->dml = created && session.dmlActive();
        if (!created)
            result->detail = session.error();
        else if (!result->dml)
            result->detail = QCoreApplication::translate(
                "SuperResPage", "DirectML 会话创建后回退到了 CPU（显卡不支持或显存不足）");
        return result->dml;
    }));
}

void SuperResPage::onDeviceProbeDone(QFutureWatcher<bool> *watcher)
{
    if (!watcher || watcher != probeWatcher_)
        return;                  // 旧任务迟到的 finished（同一时刻只留一个探测，理论上不会）
    probeWatcher_ = nullptr;
    watcher->deleteLater();
    dmlProbed_ = true;
    dmlAvailable_ = probe_ && probe_->dml;
    dmlDetail_ = probe_ ? probe_->detail : QString();
    probe_.clear();
    refreshDeviceUi();
    if (probePending_) {         // 探测期间换过目录：补一次，结果才对应新目录
        probePending_ = false;
        startDeviceProbe();
    }
}

// 探测结果 → 下拉项：可用的能选，不可用的置灰 + 不可选（还留在列表里）
void SuperResPage::refreshDeviceUi()
{
    const int gpuIndex = device_->findData(QStringLiteral("dml"));
    const int cpuIndex = device_->findData(QStringLiteral("cpu"));
    // 没探过 = 可用性未知 → 先不禁用（避免启动那两秒把 GPU 显示成灰的）
    const bool gpuUsable = !dmlProbed_ || dmlAvailable_;

    if (auto *model = qobject_cast<QStandardItemModel *>(device_->model())) {
        if (QStandardItem *item = gpuIndex >= 0 ? model->item(gpuIndex) : nullptr) {
            Qt::ItemFlags flags = item->flags();
            if (gpuUsable)
                flags |= Qt::ItemIsEnabled | Qt::ItemIsSelectable;
            else
                flags &= ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            item->setFlags(flags);
            // 悬停说明：不可用给原因；还在探测就说在探测（此时不禁用，见上面 gpuUsable）
            const QString gpuTip =
                !gpuUsable
                    ? SuperResPage::tr("不可用：%1").arg(dmlDetail_.isEmpty()
                                                             ? SuperResPage::tr("未检测到 DirectML GPU")
                                                             : dmlDetail_)
                    : (dmlProbed_ ? QString() : SuperResPage::tr("正在检测 GPU 可用性…"));
            item->setData(gpuTip, Qt::ToolTipRole);
        }
    }

    // 选中项不能停在一个已经不可用的设备上（用户之前存的是 dml，这次没探到 GPU）
    if (!gpuUsable && cpuIndex >= 0 && device_->currentData().toString() != QLatin1String("cpu")) {
        deviceSync_ = true;
        device_->setCurrentIndex(cpuIndex);
        deviceSync_ = false;
    }
    device_->setToolTip(gpuUsable
                            ? SuperResPage::tr("用显卡（DirectML）推理。\n"
                                               "个别模型不支持 GPU 时会自动回退 CPU，不影响出图。")
                            : SuperResPage::tr("未检测到可用的 DirectML GPU，已改用 CPU。\n%1")
                                  .arg(dmlProbed_ ? dmlDetail_
                                                  : SuperResPage::tr("正在检测…")));
    updateEnvLabel();
}

void SuperResPage::updateEnvLabel()
{
    if (!envReady_) {
        envLabel_->setText(SuperResPage::tr("尚未就绪（悬停查看）"));
        envLabel_->setToolTip(envTip_);
        return;
    }
    const bool gpu = device_->currentData().toString() == QLatin1String("dml") && dmlAvailable_;
    envLabel_->setText(SuperResPage::tr("引擎就绪 · %1")
                           .arg(!dmlProbed_ ? SuperResPage::tr("检测 GPU…")
                                            : (gpu ? SuperResPage::tr("GPU 推理")
                                                   : SuperResPage::tr("CPU 推理"))));
    QString tip = envTip_;
    if (dmlProbed_ && !dmlAvailable_ && !dmlDetail_.isEmpty())
        tip += QStringLiteral("\n") + SuperResPage::tr("GPU 不可用：%1").arg(dmlDetail_);
    envLabel_->setToolTip(tip);
}

void SuperResPage::refreshPreview()
{
    const bool wantInput = compareCheck_->isChecked();
    const QString path = (wantInput && !lastInput_.isEmpty()) ? lastInput_ : lastOutput_;
    if (path.isEmpty())
        return;
    QImage img(path);
    if (!img.isNull())
        canvas_->setImage(img);
    compareCheck_->setEnabled(!lastInput_.isEmpty() && !lastOutput_.isEmpty()
                              && QFileInfo::exists(lastInput_));
}

void SuperResPage::showPreview(const QString &path)
{
    QImage img(path);
    if (!img.isNull())
        canvas_->setImage(img);
}

QStringList SuperResPage::collectWorkSet() const
{
    // 输出默认落在源目录：把「本轮后缀 / 各模式默认后缀」的产物排除掉，
    // 否则 a.jpg → a_x4.png → a_x4_x4.png … 越滚越多（批量压缩的 excludeDirs 同款问题）。
    QStringList badSuffixes = {suffix_->text()};
    for (const int mode : {int(Mode::Upscale), int(Mode::Matting), int(Mode::FaceEnhance), int(Mode::Colorize)})
        badSuffixes << defaultSuffix(static_cast<Mode>(mode));
    badSuffixes.removeAll(QString());

    QStringList out = algo::filterOutSuffixedProducts(files_->currentImages(), badSuffixes);
    // 断点续跑：跳过产物已存在的图片（输出目录 + 后缀都按当前设置推算）
    if (skipExisting_->isChecked()) {
        const Params p = currentParams();
        out.erase(std::remove_if(out.begin(), out.end(), [&](const QString &f) {
                      return QFileInfo::exists(outputPathFor(p, f));
                  }), out.end());
    }
    return out;
}

Params SuperResPage::currentParams() const
{
    Params p;
    p.mode = modeFromKey(mode_->currentData().toString());
    p.modelKey = model_->currentData().toString();
    p.colorLarge = colorModel_->currentData().toString() == QLatin1String("large");
    p.enhanceBgUpscale = bgUpscale_->isChecked();
    p.passes = (mode_ && mode_->currentData().toString() == QLatin1String("upscale") && x16_->isChecked()) ? 2 : 1;
    p.mattingSoft = edgeMode_->currentData().toString() == QLatin1String("soft");
    p.device = device_->currentData().toString();
    p.tile = tile_->value();
    p.padding = padding_->value();
    p.suffix = suffix_->text();
    p.outputMode = outMode();
    p.outputDir = outDir_;
    return p;
}

void SuperResPage::onRun()
{
    if (engine_->running())
        return;
    const EngineEnv env = detectEngine(engineDir_);
    if (!env.ready()) {
        // 原来把这些缺失项写进日志；日志取消后：清单进空态提示的 tooltip + 引擎卡提示行，
        // 页脚给一行摘要（用户要求「必要信息放在上部分红框内」）
        refreshEnv();               // 会把缺失清单写进 envTip_（同时刷新 envLabel_）
        totalLabel_->setText(SuperResPage::tr("引擎未就绪：缺少 %1 项（悬停看清单）")
                                 .arg(env.missing.size()));
        totalLabel_->setToolTip(envTip_);
        updateEmptyHint();
        return;
    }
    const QStringList work = collectWorkSet();
    if (work.isEmpty()) {
        totalLabel_->setText(files_->currentImages().isEmpty()
                                 ? SuperResPage::tr("左侧没有选中图片")
                                 : SuperResPage::tr("产物均已存在，已全部跳过"));
        return;
    }
    if (!outDir_.isEmpty())
        QDir().mkpath(outDir_);

    results_->clear();
    lastOutput_.clear();
    const Params params = currentParams();
    for (const QString &f : work) {
        auto *item = new QTreeWidgetItem(results_);
        item->setText(ColFile, QFileInfo(f).fileName());
        item->setToolTip(ColFile, QDir::toNativeSeparators(f));   // 全路径挂文件名列
        item->setText(ColSize, imageSizeText(f));                 // 原始尺寸（产物尺寸跑完再补）
        item->setText(ColResult, SuperResPage::tr("排队中"));
        item->setData(ColFile, Qt::UserRole, f);   // 输入路径（对比原图用）
    }
    totalLabel_->setToolTip(QString());
    updateEmptyHint();             // 有结果行了 → 收起空态提示
    lastInput_ = work.first();
    compareCheck_->setEnabled(false);
    showPreview(work.first());   // 预览第一张输入

    setBatchRunning(true);
    progress_->setValue(0);
    // 引擎要先把 onnx 会话建起来（大模型能花好几秒），这段时间一张都还没开始跑。
    // 进度条此时只能停在 0% —— 页脚先说一句在干嘛，别让人以为卡住了。
    totalLabel_->setText(SuperResPage::tr("正在加载引擎与模型…"));
    totalLabel_->setToolTip(QString());
    engine_->start(env, params, work);
}

void SuperResPage::onResetParams()
{
    if (binder_.reset(this, SuperResPage::tr("图像超分与增强"),
                      SuperResPage::tr("模式 / 模型 / 输出 / 引擎与性能"),
                      SuperResPage::tr("输出目录 / 引擎目录"))) {
        engineRoot_->setText(engineDir_);
        refreshOutDirButton();
        updateOutputHint();
        updateModeUi();
        refreshEnv();
    }
}

