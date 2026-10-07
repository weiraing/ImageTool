#include "features/compress/ui/CompressPage.h"

#include "core/io/FileScan.h"

#include "ui/Theme.h"
#include "core/io/ImageIO.h"
#include "core/util/Format.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/FolderTreePanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"

#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QFontMetrics>
#include <QImageReader>
#include <QProgressBar>
#include <QPushButton>
#include <QSemaphore>
#include <QSharedPointer>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>

namespace {

// 批量并行度：图片编码是 CPU + 内存双密集（一张 4000×3000 解码后约 48 MB），
// 按核数全开会让内存峰值随核数线性上涨，所以压在 4 以内。
constexpr int kMaxParallel = 4;

// 结果项：数字列按**数值**排序 —— 默认按字符串排会把 "1.2 MB" 排到 "900 KB" 前面。
// 各列在 Qt::UserRole 里存了原始数值，排序时优先用它。
class ResultItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        QTreeWidget *tree = treeWidget();
        const int col = tree ? tree->sortColumn() : 0;
        if (col >= 1 && col <= 3) {
            const QVariant a = data(col, Qt::UserRole);
            const QVariant b = other.data(col, Qt::UserRole);
            if (a.isValid() && b.isValid())
                return a.toDouble() < b.toDouble();
        }
        return QTreeWidgetItem::operator<(other);
    }
};

// 在资源管理器里定位到文件（explorer 只认「/select,路径」这种连写形式）
void revealInExplorer(const QString &path)
{
    if (path.isEmpty() || !QFileInfo::exists(path))
        return;
#ifdef Q_OS_WIN
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,") + QDir::toNativeSeparators(path)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

} // namespace

CompressPage::CompressPage(QWidget *parent)
    : WorkbenchPage(CompressPage::tr("批量压缩与格式转换"),
               CompressPage::tr("统一压缩体积、转换输出格式，支持整目录批量处理"), parent)
{
    setShellModule(binder_.module());

    buildParamPages();
    binder_.captureDefaults();   // 先记住出厂默认值，再读设置（重置时要用）
    buildActions();
    buildWorkArea();
    wireSignals();

    loadSettings();
    params()->selectFirst();
    onFormatChanged(format_->currentIndex());
    showWorkList(collectWorkSet());   // 开局就把清单建好（此时通常还没有当前目录 → 空清单）
}

CompressPage::~CompressPage()
{
    saveSettings();   // 参数下次启动沿用
}

// ---------------------------------------------------------------- 构建

// ② 上方参数控制区：单功能模块只有一个分区、4 张卡片。原「常用 / 高级 / 输出」三页合计只有 6 个设置项，
// 分页反而要来回切换才能看全「压缩参数 + 输出位置」，合并后按同类项重排。
void CompressPage::buildParamPages()
{
    addParamPage(CompressPage::tr("压缩设置"));

    // ==== 卡片 1：压缩参数（输出格式 / 质量 / 输出尺寸 / 预计体积）====
    {
        // 标题与功能分区名区分开：分区是页面级（「压缩设置」），卡片是分组级（「压缩参数」）。
        auto *card = params()->addCard(CompressPage::tr("压缩参数"));

        format_ = new QComboBox;
        format_->addItems({CompressPage::tr("保持原格式"), QStringLiteral("JPEG"),
                           QStringLiteral("PNG"), QStringLiteral("WebP")});
        format_->setAccessibleName(CompressPage::tr("输出格式"));
        format_->setToolTip(CompressPage::tr("保持原格式时只做重新编码压缩"));
        // 项目约定：下拉框按最长条目定宽、不占满整行 —— 必须放进一行并在末尾加弹性，
        // 直接 addWidget 的话 QVBoxLayout 会把控件横向拉满。
        ParamCard::hugContents(format_);
        {
            auto *row = card->addRowLayout(4);
            row->addWidget(new QLabel(CompressPage::tr("格式")));
            row->addWidget(format_);
            row->addStretch(1);
        }

        const auto qrow = card->addSlider(CompressPage::tr("质量"), 10, 100, 80,
                                          [this](int) { applyParamsFromUi(); });
        quality_ = qrow.slider;
        quality_->setAccessibleName(CompressPage::tr("压缩质量"));
        qualityValue_ = qrow.valueLabel;

        estimateLabel_ = new QLabel(CompressPage::tr("预计：—"));
        estimateLabel_->setObjectName(QStringLiteral("Hint"));
        estimateLabel_->setWordWrap(true);
        card->addWidget(estimateLabel_);
    }

    // ==== 卡片 2：缩放（一行「缩放」滑块 + 一行「宽度 | 高度」两列 + 一行「缩放算法」）====
    // 2026-10-06 从「压缩参数」里独立出来：这一组是「三者联动」的一个整体（见 algo::SizeMode），
    // 塞在压缩参数卡里时和「格式 / 质量」混在一起，看不出它们是同一个参数。
    {
        auto *card = params()->addCard(CompressPage::tr("缩放"));

        // 模式取**最后一次操作的那个控件**：拖滑块 = 每张图各自缩放到该百分比；
        // 填宽/高 = 所有图统一到该尺寸（另一边按各自比例）。换算基准是当前选中图的
        // **原始尺寸**（不是预览用的缩略图）；没选图时不派生，但宽高框里填过的目标值保留。
        const auto srow = card->addSlider(CompressPage::tr("缩放"), 20, 200, 100,
                                          [this](int v) { onScaleChanged(v); });
        scale_ = srow.slider;
        scaleValue_ = srow.valueLabel;
        scale_->setAccessibleName(CompressPage::tr("缩放比例"));
        scale_->setToolTip(CompressPage::tr("每张图各自缩放到这个百分比（等比，20%~200%）；"
                                            "想让所有图统一尺寸，直接填下面的宽度或高度"));
        scale_->setSingleStep(5);
        scale_->setPageStep(20);
        // addSlider 的数值标签是按「最长数字」定宽的，装不下「200%」的百分号
        // → 按带 % 的文本重新定宽，否则百分号会被裁掉。
        scaleValue_->setFixedWidth(
            QFontMetrics(scaleValue_->font()).horizontalAdvance(QStringLiteral("200%")) + 2);
        updateScaleLabel();
        // addSlider 内部已经连了一个「把值写成纯数字」的槽，这里再连一个改成带 % 的；
        // Qt 按连接顺序调用，所以最终显示的是带百分号的那个 ✓
        connect(scale_, &QSlider::valueChanged, this, [this](int) { updateScaleLabel(); });

        const auto halves = card->addHalfRow(6);

        // ⚠️ 两个数字框必须用**可伸缩**的裸 QSpinBox + stretch，不能用 ParamCard::makeSpin：
        //    makeSpin 走 hugSpin() 定宽（按「30000 五个字 + 框体」算），宽度会超过半栏
        //    （半栏只有 ~97 逻辑像素，而框要 ~95 还要加上左边的「宽度」二字）→
        //    父容器 RowHalf 把它裁掉，右侧的「px」后缀就只剩半个「p」。
        //    与超分页「切片 / 重叠」一行两列同一做法（见 SuperResPage::buildParamPages）。
        const auto makeSizeSpin = [](const QString &tip) {
            auto *spin = new QSpinBox;
            spin->setRange(0, 30000);
            spin->setValue(0);
            // 0 = 未设置（按比例模式，尺寸不改）。显示成「—」而不是「0」：
            // 「宽 0」看着像坏值，而它其实只是「没限制」。未设置时联动也不会跑（baseW_ 为 0 直接返回）。
            spin->setSpecialValueText(CompressPage::tr("—"));
            spin->setToolTip(tip);
            return spin;
        };

        // ⚠️ 行名用「宽」「高」而不是「宽度」「高度」：半栏只有 ~97 逻辑像素，
        //    两个字的名占 24，留给数字框 ~69；而数字框的「框体开销」（上下按钮 + 边框
        //    + 内边距）约 42，剩 ~27 只放得下 4 位数，上限 30000 的末位会被裁掉。
        //    缩成一字后数字框拿到 ~81，6 位数也放得下。单位 px 写在 tooltip 里
        //    （半栏太窄，塞不下 attachUnitSuffix 画的框内单位）。
        halves.first->addWidget(new QLabel(CompressPage::tr("宽")));
        outWidth_ = makeSizeSpin(CompressPage::tr(
            "统一输出宽度（像素）。填了就按「统一宽度」缩放所有图，高度按各图自身比例算；留空（—）表示不限制。"));
        outWidth_->setAccessibleName(CompressPage::tr("输出宽度"));
        halves.first->addWidget(outWidth_, 1);

        halves.second->addWidget(new QLabel(CompressPage::tr("高")));
        outHeight_ = makeSizeSpin(CompressPage::tr(
            "统一输出高度（像素）。填了就按「统一高度」缩放所有图，宽度按各图自身比例算；留空（—）表示不限制。"));
        outHeight_->setAccessibleName(CompressPage::tr("输出高度"));
        halves.second->addWidget(outHeight_, 1);

        // 键盘逐字符触发会让联动抖动（输「800」会先触发 8、80 再触发 800）
        outWidth_->setKeyboardTracking(false);
        outHeight_->setKeyboardTracking(false);
        connect(outWidth_, &QSpinBox::valueChanged, this, &CompressPage::onOutWidthChanged);
        connect(outHeight_, &QSpinBox::valueChanged, this, &CompressPage::onOutHeightChanged);

        // 缩放算法：只影响观感，不影响输出尺寸。条目顺序必须与 algo::ScaleAlgo 一致
        // （没设 userData → ParamBinder 按下标存），改顺序要同步改 core/image/Resample.h。
        scaleAlgo_ = card->addComboRow(CompressPage::tr("缩放算法"),
                                       {CompressPage::tr("自动（推荐）"),
                                        CompressPage::tr("面积平均"),
                                        CompressPage::tr("双三次"),
                                        QStringLiteral("Lanczos"),
                                        CompressPage::tr("最近邻")});
        scaleAlgo_->setToolTip(CompressPage::tr(
            "重采样核。缩小要抗混叠、放大要保细节，两者想要的核不一样：\n"
            "· 自动（推荐）—— 缩小用面积平均、放大用双三次，照片一般就用它；\n"
            "· 面积平均 —— 缩小最干净（无锯齿、无振铃），放大等于最近邻，别用于放大；\n"
            "· 双三次 —— 放大细节清楚，边缘只有极轻的振铃；\n"
            "· Lanczos —— 最锐利，线条 / 文字放大最好，强边缘可能有轻微振铃；\n"
            "· 最近邻 —— 像素画、图标，保留硬边与原始色值。"));
    }

    // ==== 卡片 3：编码选项（PNG 量化 / WebP 无损）====
    {
        auto *card = params()->addCard(CompressPage::tr("编码选项"));

        quantize_ = new QCheckBox(CompressPage::tr("调色板量化"));
        quantize_->setChecked(true);
        quantize_->setToolTip(CompressPage::tr("仅输出格式为 PNG 时可用；把颜色数降到 256 以内，"
                                             "照片类图片体积可减半以上"));
        const auto row = card->addSliderWith(quantize_, 8, 256, 256,
                                             [this](int) { applyParamsFromUi(); });
        colors_ = row.slider;
        colorsValue_ = row.valueLabel;

        lossless_ = ParamCard::makeCheck(CompressPage::tr("WebP 无损"), CompressPage::tr("仅输出格式为 WebP 时可用；无损模式忽略质量滑块"));
        card->addInlineRow({lossless_}, 0);

        // 显式断行（项目约定：卡内每行 ~23 汉字）—— 交给自动折行会把「效」孤零零甩到第二行
        card->addHint(CompressPage::tr("量化仅对 PNG 生效\n无损仅对 WebP 生效"));
    }

    // ==== 卡片 4：输出（输出方式 / 后缀 / 输出目录 / 说明）====
    // 本页卡片数与卡宽成反比（见 ParamTabs::relayoutPage）：「缩放」独立成卡后若仍留 5 张，
    // 每张只剩 ~179 逻辑像素、半栏掉到 ~73，宽/高的数字框连「框体开销」都装不下，
    // 所以一路都是合并而非新增。2026-10-06 把「直接覆盖源文件」复选框升格成三选一的
    // **输出方式**；同日再删掉「包含子目录 / 跳过已存在」两个开关（工作集固定为当前目录、
    // 产物一律重新编码），这一卡只剩 3 行控件 + 1 行说明。
    {
        auto *card = params()->addCard(CompressPage::tr("输出"));

        // 输出方式：三选一。条目顺序必须与 algo::OutputMode 一致（没设 userData → 按下标存）。
        outputMode_ = card->addComboRow(CompressPage::tr("输出方式"),
                                        {CompressPage::tr("覆盖原图片"),
                                         CompressPage::tr("原路径重命名"),
                                         CompressPage::tr("指定路径")});
        // 出厂默认「原路径重命名」：结果落在源图旁边、不动原文件，也不要求先选目录。
        // ⚠️ 第 0 项不是想要的默认 → 必须显式 setCurrentIndex（captureDefaults 只认控件当时的值）。
        outputMode_->setCurrentIndex(int(algo::OutputMode::RenameInPlace));
        outputMode_->setToolTip(CompressPage::tr(
            "结果写到哪里：\n"
            "· 覆盖原图片 —— 直接写回源文件，不可撤销；格式固定为原格式，后缀不生效；\n"
            "· 原路径重命名 —— 写在源图所在目录，文件名 = 原名 + 后缀（已带该后缀的会被跳过）；\n"
            "· 指定路径 —— 写到下面选的目录，未指定时用「源目录/压缩输出」。"));

        suffix_ = new QLineEdit(QStringLiteral("_min"));
        suffix_->setAccessibleName(CompressPage::tr("文件名后缀"));
        suffix_->setToolTip(CompressPage::tr("追加在输出文件名后：a.png → a_min.png；"
                                           "「覆盖原图片」时不生效"));
        card->addRow(CompressPage::tr("后缀"), suffix_);

        outDirBtn_ = Theme::glyphButton(QStringLiteral("folder"),
                                        CompressPage::tr("源目录/压缩输出"));
        outDirBtn_->setAccessibleName(CompressPage::tr("输出目录"));
        outDirBtn_->setToolTip(CompressPage::tr("仅「指定路径」可用；未指定时输出到源目录下的「压缩输出」"));
        card->addWidget(outDirBtn_);

        // 说明随输出方式变（见 updateOutputHint）—— 比原来那句固定的「处理的是左侧目录树…」有用，
        // 因为它把这三种方式的实际差别写在眼前。⚠️ 每档 ≤16 汉字，否则会在卡内折成两行。
        outputHint_ = new QLabel;
        outputHint_->setObjectName(QStringLiteral("Hint"));
        outputHint_->setWordWrap(true);
        card->addWidget(outputHint_);
    }

    // 参数 → 绑定表。键名就是 ini 里的键（与老配置保持一致，不要随手改名）。
    binder_.bind("format", format_);
    binder_.bind("quality", quality_);
    binder_.bind("pngQuantize", quantize_);
    binder_.bind("pngColors", colors_);
    binder_.bind("webpLossless", lossless_);
    binder_.bind("scalePercent", scale_);
    binder_.bind("outWidth", outWidth_);
    binder_.bind("outHeight", outHeight_);
    // 缩放算法：下拉没设 userData → 按下标存取，下标即 algo::ScaleAlgo
    binder_.bind("scaleAlgo", scaleAlgo_);
    // 最后操作的是哪个控件（决定批量时按比例还是按统一尺寸）—— 没有对应控件，用读写回调接入
    binder_.bindValue("sizeMode",
                      [this] { return int(sizeMode_); },
                      [this](const QVariant &v) { sizeMode_ = algo::SizeMode(v.toInt()); });
    binder_.bind("suffix", suffix_);
    // 输出方式：同样没设 userData → 按下标存取，下标即 algo::OutputMode
    binder_.bind("outputMode", outputMode_);
    binder_.bindPath("outDir", &outDir_);   // 空 = 「源目录/压缩输出」（仅「指定路径」用）
}

// ③ 右上操作区（挂在卡片行最右侧 → 与卡片自动等高）
void CompressPage::buildActions()
{
    // 主操作「开始压缩」用强调色，与文档漂白页的主操作保持同一层级
    // （项目约定：次级 = glyphButton 白底描边，主操作 = accentButton 强调底）。
    // 不提供「停止」：本地纯 CPU 任务逐张处理很快，中断价值低而按钮占位。
    runBtn_ = addAction(CompressPage::tr("开始压缩"), QStringLiteral("run"),
                        CompressPage::tr("对当前目录内全部图片执行压缩并按上面的设置输出"),
                        /*accent=*/true);
    addOpenOutDirAction(CompressPage::tr("在资源管理器中打开压缩结果所在目录"),
                        [this] { return outputDir(); });

    addResetAction(CompressPage::tr("把除输出目录外的全部参数恢复为软件初始值。"));
}

// ④ 下方工作区：左目录树 + 中「预览 / 结果表」
void CompressPage::buildWorkArea()
{
    files_ = new FolderTreePanel;
    setFilePanel(files_);
    files_->setLegend(CompressPage::tr("选中目录后对其中的图片批量压缩"));

    auto *center = new QWidget;
    auto *centerBox = new QVBoxLayout(center);
    centerBox->setContentsMargins(0, 0, 0, 0);
    centerBox->setSpacing(8);

    canvas_ = new ImageCanvas;
    auto *pane = makeCanvasPane(CompressPage::tr("预览"), canvas_);

    results_ = new QTreeWidget;
    results_->setHeaderLabels({CompressPage::tr("文件"), CompressPage::tr("原始"),
                               CompressPage::tr("输出"), CompressPage::tr("节省")});
    results_->setRootIsDecorated(false);
    results_->setAlternatingRowColors(true);
    results_->setColumnWidth(0, 240);
    results_->setMinimumHeight(110);
    results_->header()->setStretchLastSection(true);
    // 点列头排序；数字列走 ResultItem 的 operator<（按 UserRole 里的原始数值比）
    results_->setSortingEnabled(true);
    results_->sortByColumn(0, Qt::AscendingOrder);
    // 右键：打开 / 定位 / 复制路径；双击 = 在资源管理器中定位
    results_->setContextMenuPolicy(Qt::CustomContextMenu);

    auto *split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    split->addWidget(pane);
    split->addWidget(results_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    split->setSizes({480, 180});
    centerBox->addWidget(split, 1);

    canvasBar_ = new CanvasInfoBar(CompressPage::tr("在左侧目录树中选择图片"));

    // 进度条放进「预览」标题行右端（CanvasPane::progressBar）——
    // 原来它和下面的汇总标签挤在画布下方同一行（左下角），现在搬到标题旁边；
    // 汇总标签留在原处，那一行因此只剩它自己（右对齐）。
    progress_ = pane->progressBar();

    totalLabel_ = new QLabel(CompressPage::tr("尚未处理"));
    totalLabel_->setObjectName(QStringLiteral("Hint"));

    // 画布信息条与批处理汇总**合并到同一行**（左信息 / 右状态）。
    // 原来 canvasBar_ 独占一行、footer 里的 totalLabel_ 又占一行：空态时两条都在说
    // 「去左边选目录」，却错开成两行、还各自对齐到不同的边（用户反馈「不在同一行」）。
    // canvasBar_ 吃 stretch —— 文件名很长时先压缩它，右侧汇总始终贴右。
    auto *bottomRow = new QHBoxLayout;
    bottomRow->setContentsMargins(0, 0, 0, 0);
    bottomRow->setSpacing(10);
    bottomRow->addWidget(canvasBar_, 1);
    bottomRow->addWidget(totalLabel_);
    centerBox->addLayout(bottomRow);

    workArea()->addWidget(makeSplitter({files_, center}, {0, 1}, {270, 910}, QStringLiteral("workspace")), 1);
}

void CompressPage::wireSignals()
{
    // 跑批时冻结：进度条宿主 + 单张动作（「开始压缩」「参数重置」）+ 左侧目录树。
    // 「打开输出目录」不在名单里 —— 跑批中途看一眼产物是正常需求，它不写文件。
    setBatchTargets(progress_, {runBtn_, resetAction()}, files_);

    // ---- 单图：预计大小 ----
    estimateWatcher_ = new QFutureWatcher<EstimateResult>(this);
    connect(estimateWatcher_, &QFutureWatcher<EstimateResult>::finished, this, [this] {
        // 解码结果按路径缓存住：同一张图反复调参数估大小，只有第一次真解码
        estimateImg_ = estimateWatcher_->result().img;
        const qint64 est = estimateWatcher_->result().bytes;
        if (curPath_.isEmpty())
            return;
        const qint64 orig = QFileInfo(curPath_).size();
        if (est < 0) {
            estimateLabel_->setText(CompressPage::tr("预计：无法读取该图片"));
            return;
        }
        const double ratio = orig > 0 ? (1.0 - double(est) / double(orig)) * 100.0 : 0.0;
        estimateLabel_->setText(CompressPage::tr("预计：%1（原 %2，%3 %4%）")
                                    .arg(util::humanSize(est), util::humanSize(orig),
                                         ratio >= 0 ? CompressPage::tr("节省") : CompressPage::tr("增大"),
                                         QString::number(std::abs(ratio), 'f', 1)));
    });

    // ---- 单图：压缩预览 ----
    previewWatcher_ = new QFutureWatcher<QImage>(this);
    connect(previewWatcher_, &QFutureWatcher<QImage>::finished, this, [this] {
        const QImage out = previewWatcher_->result();
        if (out.isNull() || curPath_.isEmpty() || thumb_.isNull())
            return;
        canvas_->setImage(out);
        updateCanvasInfo(true);
    });

    // 一次防抖同时驱动「预计大小」与「压缩预览」—— 两者都要跑一遍编码，节奏保持一致
    setupParamDebounce(260);
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        scheduleEstimate();
        schedulePreview();
        // 顺手把参数落盘。放在这里（而不是只靠析构）是因为进程被强杀 / 崩溃时
        // 析构不会执行，参数就丢了；挂在这个 260ms 防抖上则「改动停手即保存」，
        // 既不会随滑块拖动狂写注册表，又能扛住异常退出。
        saveSettings();
    });

    // ---- 批量：每张就绪就填一行，全部结束后汇总 ----
    batchWatcher_ = new QFutureWatcher<algo::CompressResult>(this);
    connect(batchWatcher_, &QFutureWatcher<algo::CompressResult>::resultReadyAt, this,
            [this](int index) {
                addResultRow(batchWatcher_->resultAt(index));
                progress_->setValue(progress_->value() + 1);
            });
    connect(batchWatcher_, &QFutureWatcher<algo::CompressResult>::finished, this,
            &CompressPage::finishBatch);

    // ---- 目录树 / 画布 ----
    connect(files_, &FolderTreePanel::imageChanged, this, &CompressPage::onImageChanged);
    connect(files_, &FolderTreePanel::imagesChanged, this, &CompressPage::onImagesChanged);

    // 「适应窗口 / 1:1」已挪到画布窗格标题行右端（CanvasPane）；
    // 「2× / 标尺 / 滚轮反转」三个入口取消。

    // ---- 参数控件 ----
    connect(format_, &QComboBox::currentIndexChanged, this, &CompressPage::onFormatChanged);
    connect(quantize_, &QCheckBox::toggled, this,
            [this] { onFormatChanged(format_->currentIndex()); });
    // 输出方式变了会改变格式 / 后缀 / 输出目录的可用性，还要重写卡片底部那行说明
    connect(outputMode_, &QComboBox::currentIndexChanged, this,
            [this] { onFormatChanged(format_->currentIndex()); });
    connect(lossless_, &QCheckBox::toggled, this, [this] { applyParamsFromUi(); });
    // 缩放算法只影响观感（不影响输出尺寸），但预览要重跑一遍才看得出差别
    connect(scaleAlgo_, &QComboBox::currentIndexChanged, this,
            [this] { applyParamsFromUi(); });
    // 后缀既影响输出文件名，也出现在「输出」卡片底部那行示例里 → 一起刷
    connect(suffix_, &QLineEdit::textChanged, this, [this] {
        applyParamsFromUi();
        updateOutputHint();
    });
    connect(outDirBtn_, &QPushButton::clicked, this, [this] {
        const QString dir = ui::pickDirectory(this, CompressPage::tr("选择输出目录"), outputDir());
        if (!dir.isEmpty())
            setOutDir(dir);
    });
    connect(runBtn_, &QPushButton::clicked, this, &CompressPage::onRun);

    // ---- 结果列表 ----
    connect(results_, &QTreeWidget::customContextMenuRequested, this, &CompressPage::onResultMenu);
    connect(results_, &QTreeWidget::itemDoubleClicked, this, [](QTreeWidgetItem *item, int) {
        if (item)
            revealInExplorer(item->data(0, Qt::UserRole).toString());
    });
}

// ---------------------------------------------------------------- 单图预览

void CompressPage::onImageChanged(const QString &path)
{
    curPath_ = path;
    thumb_ = QImage();   // 换图 → 旧缩略图立即作废，防止旧预览被当成新图
    if (path.isEmpty()) {
        canvas_->setImage({});
        estimateLabel_->setText(CompressPage::tr("预计：—"));
        baseW_ = baseH_ = 0;   // 没图 → 尺寸联动的换算基准清零（宽高框保留上次填的目标值）
        return;
    }

    // 输出尺寸联动的换算基准：读文件头拿**原图**尺寸（不解码像素，很快）。
    // 注意不能拿预览缩略图（被限制在 1400 内），否则「填 800 宽」会按缩略图的比例去算。
    const QSize native = QImageReader(path).size();
    baseW_ = native.width();
    baseH_ = native.height();
    updateSizeFieldsFromMode();   // 基准变了，按 sizeMode_ 重刷滑块与宽高框

    // 先异步读出缩略图：既用于显示，也缓存下来给「压缩预览」反复复用
    // （调滑块时不必反复读盘 + 解码原图）。读出后再重启防抖计时器，
    // 保证防抖到点时 thumb_ 一定已经就绪。解不出来也要走这一步（img 为空），
    // 否则画布停在旧图上，「预计」那一栏也不会提示「无法读取该图片」。
    ui::requestThumbnail(path, QSize(1400, 1400), this, [this, path](const QImage &img) {
        if (curPath_ != path)
            return;
        thumb_ = img;
        canvas_->setImage(img);
        updateCanvasInfo(false);
        touchParams();
    });
}

// 画布下方的信息条：文件名 + 原图尺寸（压缩预览时再补上输出尺寸）
void CompressPage::updateCanvasInfo(bool compressed)
{
    if (curPath_.isEmpty() || thumb_.isNull()) {
        canvasBar_->setInfo(QString());   // 空串 = 回到构造时给的提示
        return;
    }
    // ⚠️ 尺寸必须用 baseW_/baseH_（读文件头拿到的**原图**尺寸），不能用 thumb_ 的尺寸：
    //    loadThumbnail 会把小于上限的图**放大**到 1400 长边，512×512 的小图会显示成 1400×1400。
    const int w = baseW_ > 0 ? baseW_ : thumb_.width();
    const int h = baseH_ > 0 ? baseH_ : thumb_.height();
    QString text = QStringLiteral("%1   %2 × %3 px")
                       .arg(QFileInfo(curPath_).fileName())
                       .arg(w)
                       .arg(h);
    if (compressed) {
        // 画布上画的已经是**压缩后**的像素，把输出尺寸一并标出来 —— 拖「缩放」时一眼看到差别
        const QImage &shown = canvas_->image();
        text += CompressPage::tr("   · 压缩预览 %1 × %2 px")
                    .arg(shown.width())
                    .arg(shown.height());
    }
    canvasBar_->setInfo(text);
}

// 把当前缩略图按参数压一遍再解码，画到画布上 —— 调质量 / 量化 / 格式时能立刻看到效果
void CompressPage::schedulePreview()
{
    if (thumb_.isNull() || curPath_.isEmpty())
        return;
    if (previewWatcher_->isRunning())
        previewWatcher_->cancel();

    const QImage src = thumb_;
    const algo::CompressParams params = params_;
    const QString suffix = QFileInfo(curPath_).suffix().toLower();
    previewWatcher_->setFuture(QtConcurrent::run([src, suffix, params] {
        return algo::compressForPreview(src, params.format, suffix, params);
    }));
}

void CompressPage::onImagesChanged()
{
    const int count = files_->currentImages().size();
    if (curPath_.isEmpty())
        canvasBar_->setInfo(count > 0
                                ? CompressPage::tr("当前目录 %1 张图片，点击图片预览").arg(count)
                                : CompressPage::tr("当前目录没有图片"));
    if (!running_)   // 跑批期间目录树是禁用的，这里只防个万一
        showWorkList(collectWorkSet());
}

void CompressPage::scheduleEstimate()
{
    if (curPath_.isEmpty())
        return;
    if (estimateWatcher_->isRunning())
        estimateWatcher_->cancel();

    // 换图 → 上一张的解码缓存作废
    if (estimatePath_ != curPath_) {
        estimatePath_ = curPath_;
        estimateImg_ = QImage();
    }
    const QString path = curPath_;
    const QImage cached = estimateImg_;
    const algo::CompressParams params = params_;
    estimateWatcher_->setFuture(QtConcurrent::run([path, params, cached]() -> EstimateResult {
        // 有缓存就不再解码（大 JPEG 解码 0.5~2s，调一次滑块解一次完全不值得）
        const QImage img = !cached.isNull() ? cached : algo::loadImage(path);
        if (img.isNull())
            return {QImage(), qint64(-1)};
        return {img, algo::estimateSize(img, params.format,
                                        QFileInfo(path).suffix().toLower(), params)};
    }));
}

// ---------------------------------------------------------------- 参数

// ---------------------------------------------------------------- 输出尺寸联动
//
// 三个控件（缩放滑块 / 宽度 / 高度）**互为主从**，谁被用户动过谁就是主：
//   · 拖滑块 → Percent：宽高只是它派生出来的显示值
//   · 填宽度 → Width  ：滑块与高度反过来跟着它走
//   · 填高度 → Height ：滑块与宽度反过来跟着它走
// 这样「都缩到 50%」和「统一成 800 宽」两种用法都能表达（见 algo::SizeMode）。
// ⚠️ 换算基准是**当前选中图的原始尺寸** baseW_/baseH_（不是预览用的 1400 缩略图）；
//    没选图时基准为 0，只记 sizeMode_、不动数字框。

void CompressPage::updateScaleLabel()
{
    scaleValue_->setText(QStringLiteral("%1%").arg(scale_->value()));
}

void CompressPage::syncSizeFieldsFromPercent()
{
    if (baseW_ <= 0 || baseH_ <= 0)
        return;
    const double k = scale_->value() / 100.0;
    QSignalBlocker bw(outWidth_);
    QSignalBlocker bh(outHeight_);
    outWidth_->setValue(qRound(baseW_ * k));
    outHeight_->setValue(qRound(baseH_ * k));
}

void CompressPage::onScaleChanged(int)
{
    // 载入设置时不联动：那时还没选图（基准为 0），联动只会把宽高清成 0
    if (binder_.isLoading() || syncingSize_)
        return;
    sizeMode_ = algo::SizeMode::Percent;
    syncSizeFieldsFromPercent();
    applyParamsFromUi();
}

void CompressPage::onOutWidthChanged(int width)
{
    if (binder_.isLoading() || syncingSize_ || baseW_ <= 0)
        return;
    sizeMode_ = algo::SizeMode::Width;
    const double k = double(width) / baseW_;

    syncingSize_ = true;
    {
        QSignalBlocker b(scale_);
        scale_->setValue(qBound(scale_->minimum(), qRound(k * 100), scale_->maximum()));
        updateScaleLabel();   // 滑块信号被屏蔽了，数值标签得自己刷
    }
    if (baseH_ > 0) {
        QSignalBlocker b(outHeight_);
        outHeight_->setValue(qRound(baseH_ * k));
    }
    syncingSize_ = false;
    applyParamsFromUi();
}

void CompressPage::onOutHeightChanged(int height)
{
    if (binder_.isLoading() || syncingSize_ || baseH_ <= 0)
        return;
    sizeMode_ = algo::SizeMode::Height;
    const double k = double(height) / baseH_;

    syncingSize_ = true;
    {
        QSignalBlocker b(scale_);
        scale_->setValue(qBound(scale_->minimum(), qRound(k * 100), scale_->maximum()));
        updateScaleLabel();
    }
    if (baseW_ > 0) {
        QSignalBlocker b(outWidth_);
        outWidth_->setValue(qRound(baseW_ * k));
    }
    syncingSize_ = false;
    applyParamsFromUi();
}

// 换图 / 载入设置 / 重置参数之后：基准尺寸变了，按 sizeMode_ 重刷三个控件
void CompressPage::updateSizeFieldsFromMode()
{
    // 没选图 → 没有换算基准，什么都别做：宽高框里保留 ini 里存着的目标值，
    // 别清成 0（否则「统一宽度 1920」这种设定下次启动就丢了）。选了图再派生。
    if (baseW_ <= 0 || baseH_ <= 0)
        return;

    // 主值是宽/高、但它却是 0（配置损坏或从未设置）→ 退回比例模式，
    // 否则会按 1px 去反算比例，把滑块和另一边的数字一起带偏。
    if (sizeMode_ == algo::SizeMode::Width && outWidth_->value() <= 0)
        sizeMode_ = algo::SizeMode::Percent;
    if (sizeMode_ == algo::SizeMode::Height && outHeight_->value() <= 0)
        sizeMode_ = algo::SizeMode::Percent;

    syncingSize_ = false;   // 下面借回调做联动，先确保不在同步中
    if (sizeMode_ == algo::SizeMode::Width) {
        onOutWidthChanged(outWidth_->value());
    } else if (sizeMode_ == algo::SizeMode::Height) {
        onOutHeightChanged(outHeight_->value());
    } else {
        // Percent / None：比例是主，宽高按比例派生
        // （None 时比例恒为 100 → 宽高显示原图尺寸，用户一眼看到「当前就是原大小」）
        syncSizeFieldsFromPercent();
    }
}

void CompressPage::onFormatChanged(int index)
{
    // 覆盖原图片 → 输出路径就是源文件本身：格式必须保持原格式、后缀也不再生效，两者一起禁用
    // （tooltip 里已写明原因，样式表的 :disabled 会把文字转灰）。
    // 输出目录只有「指定路径」用得上，另两档的输出位置由方式本身决定。
    const algo::OutputMode mode = outputMode();
    const bool overwrite = algo::overwritesSource(mode);
    format_->setEnabled(!overwrite);
    suffix_->setEnabled(!overwrite);
    outDirBtn_->setEnabled(mode == algo::OutputMode::PickDir);
    refreshOutDirButton();
    updateOutputHint();

    // 覆盖源文件时格式被强制为「原格式」，PNG / WebP 选项要按它来判断可用性
    const int effective = overwrite
        ? int(algo::formatOfSuffix(QFileInfo(curPath_).suffix().toLower()))
        : index;

    const bool png = effective == 2 || effective == 0;
    quantize_->setEnabled(png);
    // PNG 由调色板颜色数决定体积，质量滑块对其无效
    const bool qualityUsed = effective != 2 || !quantize_->isChecked();
    quality_->setEnabled(qualityUsed);
    qualityValue_->setEnabled(qualityUsed);
    colors_->setEnabled(png && quantize_->isChecked());
    colorsValue_->setEnabled(png && quantize_->isChecked());
    lossless_->setEnabled(effective == 3);
    applyParamsFromUi();
}

void CompressPage::applyParamsFromUi()
{
    params_.format = algo::OutFormat(format_->currentIndex());
    params_.quality = quality_->value();
    params_.pngQuantize = quantize_->isChecked();
    params_.pngColors = colors_->value();
    params_.webpLossless = lossless_->isChecked();
    params_.suffix = suffix_->text();
    params_.outputMode = outputMode();
    // 输出尺寸：三种模式互斥，取「最后一次操作的那个控件」对应的语义（见 sizeMode_ 的说明）
    params_.sizeMode = sizeMode_;
    params_.scalePercent = scale_->value();
    params_.outWidth = outWidth_->value();
    params_.outHeight = outHeight_->value();
    params_.scaleAlgo = algo::ScaleAlgo(scaleAlgo_->currentIndex());
    touchParams();
}

void CompressPage::setOutDir(const QString &dir)
{
    outDir_ = dir;
    refreshOutDirButton();
    saveSettings();   // 输出目录也是要记住的设置项
}

// 三档输出方式落盘位置的唯一出口（「打开输出目录」也走它）：
//   · 覆盖原图片 / 原路径重命名 —— 结果就在源图旁边，返回源图所在目录
//   · 指定路径 —— 用用户选的目录；没选就回退「源目录/压缩输出」
QString CompressPage::outputDir() const
{
    const algo::OutputMode mode = outputMode();
    if (mode != algo::OutputMode::PickDir) {
        const QString base = curPath_.isEmpty() ? files_->currentFolder() : curPath_;
        return base.isEmpty() ? QDir::currentPath() : QFileInfo(base).absolutePath();
    }
    return ui::defaultOutputDir(outDir_, curPath_, CompressPage::tr("压缩输出"));
}

algo::OutputMode CompressPage::outputMode() const
{
    return algo::OutputMode(outputMode_->currentIndex());
}

// 目录按钮的文字/可用性随输出方式变：只有「指定路径」需要选目录，另两档固定显示「源目录」，
// 免得一个灰掉的按钮上写着「源目录/压缩输出」让人以为结果真会落到那儿。
void CompressPage::refreshOutDirButton()
{
    if (outputMode() == algo::OutputMode::PickDir)
        ui::syncDirButton(outDirBtn_, outDir_, CompressPage::tr("输出"),
                          CompressPage::tr("源目录/压缩输出"));
    else
        ui::syncDirButton(outDirBtn_, QString(), CompressPage::tr("输出"),
                          CompressPage::tr("源目录"));
}

// 卡片底部一行说明：把这三种方式的实际差别写在眼前，且尽量用**具体文件名**而不是抽象描述。
// ⚠️ 每档 ≤16 汉字，否则卡内会折成两行。
void CompressPage::updateOutputHint()
{
    switch (outputMode()) {
    case algo::OutputMode::Overwrite:
        outputHint_->setText(CompressPage::tr("直接写回源文件，不可撤销"));
        break;
    case algo::OutputMode::PickDir:
        outputHint_->setText(CompressPage::tr("写到上面选的目录，原图不动"));
        break;
    case algo::OutputMode::RenameInPlace:
    default: {
        // 后缀是用户可改的，说明里就用他当前填的那个，比「原名 + 后缀」直观得多。
        // ⚠️ 后缀为空时输出路径 = 源文件本身（a.jpg → a.jpg），等于绕过确认框直接覆盖源图 ——
        //    这里必须把危险写在脸上，onRun 还会再拦一道。
        const QString sfx = suffix_->text();
        outputHint_->setText(sfx.isEmpty()
                                 ? CompressPage::tr("后缀为空 → 会覆盖源文件")
                                 : CompressPage::tr("写在源图旁：a.jpg → a%1.jpg").arg(sfx));
        break;
    }
    }
}

// ---------------------------------------------------------------- 设置
//
// 参数存进软件运行目录下的 config/compress.ini（便携、可整包拷走），不再写注册表。
// 出厂默认值由 binder_.captureDefaults() 抓一份（控件构造时的值），
// loadSettings 与「参数重置」都以它为准 —— 保证「初始值」只有一个来源。
// 绑定表在 buildParamPages() 里填，这里只做装载后的收尾动作。

void CompressPage::loadSettings()
{
    binder_.apply(binder_.load());

    // 输出目录绑在 outDir_ 上（binder_.load() 已经把它回填好了），这里只补按钮文字 ——
    // 文字还要看输出方式（非「指定路径」时固定显示「源目录」），所以走 refreshOutDirButton。
    refreshOutDirButton();

    // 格式 / 输出方式 会改变其它控件的可用状态与预览，必须重新走一遍；
    // 输出尺寸联动也要按载入进来的 sizeMode_ 重刷一次（此时可能还没选图，基准为 0）
    onFormatChanged(format_->currentIndex());
    updateSizeFieldsFromMode();
}

void CompressPage::saveSettings()
{
    binder_.save();   // 路径绑在成员上，save() 现读
}

// 参数重置：确认后把参数恢复为出厂默认值（输出目录保留 —— 那是用户选的路径）
void CompressPage::onResetParams()
{
    if (!binder_.reset(this, CompressPage::tr("批量压缩"),
                       CompressPage::tr("压缩参数 / 缩放 / 编码选项 / 输出"),
                       CompressPage::tr("输出目录")))
        return;

    onFormatChanged(format_->currentIndex());
    updateSizeFieldsFromMode();
    params()->selectFirst();
}

// ---------------------------------------------------------------- 批处理

// 工作集：左侧目录树**当前目录**下的图片（不递归子目录）。
QStringList CompressPage::collectWorkSet() const
{
    const algo::OutputMode mode = outputMode();
    QStringList base = files_->currentImages();

    // 「原路径重命名」的产物就落在源目录里、名字只多了个后缀 → 不拦的话每跑一次就多一层
    // （a.jpg → a_min.jpg → a_min_min.jpg）。
    // ⚠️ 这也是「产物一律重新编码」下唯一需要的去重手段：不能改用「排除输出目录」，
    //    因为「原路径重命名」的输出目录**就是源目录本身**，排除它等于把整个工作集清空。
    if (mode == algo::OutputMode::RenameInPlace)
        base = algo::filterOutSuffixedProducts(base, {suffix_->text()});
    return base;
}

// 把工作集先列成「待处理」清单：点开始之前就能看清要处理哪些文件、一共多大；
// 跑完再按路径把结果填回原来的行（见 addResultRow）。
void CompressPage::showWorkList(const QStringList &paths)
{
    results_->setSortingEnabled(false);
    results_->clear();
    workRows_.clear();

    qint64 total = 0;
    for (const QString &path : paths) {
        const QFileInfo fi(path);
        const qint64 size = fi.size();
        total += size;

        auto *entry = new ResultItem(results_);
        entry->setText(0, fi.fileName());
        entry->setData(0, Qt::UserRole, path);   // 还没输出 → 双击先定位到源文件
        entry->setToolTip(0, path);
        entry->setText(1, util::humanSize(size));
        entry->setData(1, Qt::UserRole, double(size));
        entry->setText(2, QStringLiteral("—"));
        entry->setText(3, QStringLiteral("—"));
        workRows_.insert(path, entry);
    }
    results_->setSortingEnabled(true);

    // 空清单时只说「清单为空」——「在左侧选一个放图片的目录」已由同一行左侧的
    // canvasBar_ 说了，两条都写就重复了（这正是用户当初看到「不在同一行」的那两行）。
    totalLabel_->setText(paths.isEmpty()
                             ? CompressPage::tr("清单为空")
                             : CompressPage::tr("待处理 %1 张 · 共 %2 · 点「开始压缩」")
                                   .arg(paths.size())
                                   .arg(util::humanSize(total)));
}

void CompressPage::addResultRow(const algo::CompressResult &res)
{
    // 结果填回「待处理清单」里对应的那一行；清单里没有才另插一行
    // （正常不会没有 —— 跑的过程中换了目录时兜底用）
    QTreeWidgetItem *entry = workRows_.value(res.srcPath);
    if (!entry)
        entry = new ResultItem(results_);
    const double saved = res.before > 0
        ? (1.0 - double(res.after) / double(res.before)) * 100.0 : 0.0;

    entry->setText(0, QFileInfo(res.srcPath).fileName());
    entry->setData(0, Qt::UserRole, res.outPath);   // 右键 / 双击要用的输出路径
    entry->setToolTip(0, res.outPath);

    entry->setText(1, util::humanSize(res.before));
    entry->setData(1, Qt::UserRole, double(res.before));

    if (res.ok) {
        entry->setText(2, util::humanSize(res.after));
        entry->setData(2, Qt::UserRole, double(res.after));
        entry->setText(3, QStringLiteral("%1%2%")
                              .arg(saved >= 0 ? CompressPage::tr("节省 ") : CompressPage::tr("增大 "))
                              .arg(QString::number(std::abs(saved), 'f', 1)));
        entry->setData(3, Qt::UserRole, saved);
        entry->setForeground(3, QColor(saved >= 0 ? Theme::kSuccess : Theme::kWarning));
    } else {
        entry->setText(2, res.error);
        entry->setForeground(2, QColor(Theme::kWarning));
    }
}

void CompressPage::onRun()
{
    const QStringList paths = collectWorkSet();
    if (paths.isEmpty() || running_)
        return;
    applyParamsFromUi();

    // 覆盖原图片不可撤销 → 批量执行前必须确认一次
    if (algo::overwritesSource(params_.outputMode)) {
        const auto answer = QMessageBox::warning(
            this, CompressPage::tr("确认覆盖源文件"),
            CompressPage::tr("将直接用压缩结果覆盖 %1 张源文件，此操作不可撤销。\n\n是否继续？")
                .arg(paths.size()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }
    // ⚠️ 「原路径重命名」+ 空后缀 → 输出路径就是源文件本身（a.jpg → a.jpg），
    //    等于绕开上面那个确认框去覆盖源图。这不是用户会想要的结果，直接拦掉而不是默默覆盖。
    if (params_.outputMode == algo::OutputMode::RenameInPlace && params_.suffix.isEmpty()) {
        QMessageBox::warning(this, CompressPage::tr("后缀不能为空"),
                             CompressPage::tr("「原路径重命名」必须有文件名后缀，否则输出文件会与源文件同名、"
                                              "直接覆盖原图。\n\n请填一个后缀，或改用「覆盖原图片」。"));
        return;
    }

    // 只有「指定路径」需要（也才该）建目录：另两档的输出目录就是源图所在目录，早就存在
    if (params_.outputMode == algo::OutputMode::PickDir)
        QDir().mkpath(outputDir());

    running_ = true;
    showWorkList(paths);                   // 先把清单立起来（顺带清掉上一轮的结果）
    results_->setSortingEnabled(false);    // 填充期间关排序，否则每填一行都要重排
    progress_->setRange(0, paths.size());
    progress_->setValue(0);
    setBatchRunning(true);
    batchTimer_.start();

    const algo::CompressParams params = params_;
    const QString outDir = outputDir();
    // 限流：图片编码内存开销大，不让线程池的全部线程一起上（QSharedPointer 保证
    // 信号量的生命周期覆盖到所有任务结束 —— 它比页面活得久也没关系）
    auto gate = QSharedPointer<QSemaphore>::create(kMaxParallel);

    batchWatcher_->setFuture(QtConcurrent::mapped(
        paths, [gate, params, outDir](const QString &p) {
            gate->acquire();
            algo::CompressResult r = algo::compressFile(p, outDir, params);
            gate->release();
            return r;
        }));
}

void CompressPage::finishBatch()
{
    running_ = false;
    setBatchRunning(false);
    results_->setSortingEnabled(true);   // 汇总完再开启，顺带按当前排序列排一次

    qint64 sumBefore = 0, sumAfter = 0;
    int failed = 0, done = 0;
    const int total = batchWatcher_->future().resultCount();
    for (int i = 0; i < total; ++i) {
        const algo::CompressResult r = batchWatcher_->resultAt(i);
        if (!r.ok) {
            ++failed;
        } else {
            ++done;
            sumBefore += r.before;
            sumAfter += r.after;
        }
    }

    const double saved = sumBefore > 0 ? (1.0 - double(sumAfter) / double(sumBefore)) * 100.0 : 0.0;
    const QString text = CompressPage::tr("总计 %1 → %2，%3%4%（%5 张，耗时 %6 s）")
                       .arg(util::humanSize(sumBefore), util::humanSize(sumAfter))
                       .arg(saved >= 0 ? CompressPage::tr("节省 ") : CompressPage::tr("增大 "))
                       .arg(qAbs(saved), 0, 'f', 1)
                       .arg(done)
                       .arg(batchTimer_.elapsed() / 1000.0, 0, 'f', 1);
    totalLabel_->setText(text);

    if (failed > 0)
        QMessageBox::warning(this, CompressPage::tr("压缩完成"),
                             CompressPage::tr("有 %1 张处理失败").arg(failed));

    // 覆盖源文件后磁盘上的内容已经变了 → 重新读缩略图，让预览反映新文件
    if (algo::overwritesSource(params_.outputMode) && !curPath_.isEmpty())
        onImageChanged(curPath_);
}

void CompressPage::onResultMenu(const QPoint &pos)
{
    QTreeWidgetItem *item = results_->itemAt(pos);
    if (!item)
        return;
    const QString path = item->data(0, Qt::UserRole).toString();

    QMenu menu(this);
    QAction *openAct = menu.addAction(CompressPage::tr("打开文件"));
    QAction *revealAct = menu.addAction(CompressPage::tr("在资源管理器中定位"));
    menu.addSeparator();
    // 清单里的行还没输出时存的是源文件路径 → 文案不说「输出」
    QAction *copyAct = menu.addAction(CompressPage::tr("复制路径"));

    const bool exists = QFileInfo::exists(path);
    openAct->setEnabled(exists);
    revealAct->setEnabled(exists);
    copyAct->setEnabled(!path.isEmpty());

    QAction *chosen = menu.exec(results_->viewport()->mapToGlobal(pos));
    if (chosen == openAct)
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    else if (chosen == revealAct)
        revealInExplorer(path);
    else if (chosen == copyAct)
        QGuiApplication::clipboard()->setText(path);
}
