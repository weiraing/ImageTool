#include "features/mosaic/ui/MosaicPage.h"

#include "core/config/AppConfig.h"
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
#include "features/mosaic/ui/MosaicPageKit.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPair>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTextStream>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

// 进程优先级：只声明用到的两个 kernel32 导出函数，避免把 windows.h 拖进来
// （windows.h 的 min/max/interface 等宏会和 Qt 头文件打架）。
#ifdef Q_OS_WIN
extern "C" __declspec(dllimport) void *__stdcall GetCurrentProcess();
extern "C" __declspec(dllimport) int __stdcall SetPriorityClass(void *hProcess,
                                                               unsigned long dwPriorityClass);
#endif

using namespace mosaicui;   // rangeCombo / numCombo / maskButtonTip… 见 MosaicPageKit.h

namespace {

// 参数一变就重新拼一遍太费；停手 700ms 再算。
constexpr int kPreviewDebounceMs = 700;

// 预览画布的长边上限。A3@300PPI 的全尺寸是 4960 × 3425（约 68 MB 位图），
// 调一次参数就生成一张显然不现实；等比缩到 1600 长边后结构完全一样，只用 1/10 的时间。
constexpr int kPreviewMaxEdge = 1600;

// 素材目录里最多载入多少张。再多的边际收益极低，但内存与载入时间线性上涨。
constexpr int kMaxTiles = 4000;

// 卡张数还不够：镶元尺寸跟着输出分辨率走，4000 块 700×520 的 RGB32 就是 5.5 GB，
// 高分辨率成品会直接把进程撑爆。所以再按镶元字节数收紧上限。
constexpr qint64 kLibraryMaxBytes = 1024LL * 1024 * 1024;   // 1 GB

int libraryTileLimit(const QSize &tileSize)
{
    const qint64 perTile = qint64(tileSize.width()) * tileSize.height() * 4;
    if (perTile <= 0)
        return kMaxTiles;
    return int(qBound(qint64(64), kLibraryMaxBytes / perTile, qint64(kMaxTiles)));
}

// 进程优先级（参考软件的 Advanced.Options.Priority）
void applyProcessPriority(algo::ProcPriority p)
{
#ifdef Q_OS_WIN
    // IDLE / BELOW_NORMAL / NORMAL / ABOVE_NORMAL / HIGH
    unsigned long cls = 0x00000040UL;   // IDLE_PRIORITY_CLASS
    switch (p) {
    case algo::ProcPriority::Lowest:  cls = 0x00000040UL; break;   // IDLE
    case algo::ProcPriority::VeryLow: cls = 0x00000040UL; break;   // IDLE
    case algo::ProcPriority::Low:     cls = 0x00004000UL; break;   // BELOW_NORMAL
    case algo::ProcPriority::Lower:   cls = 0x00004000UL; break;   // BELOW_NORMAL
    case algo::ProcPriority::Normal:  cls = 0x00000020UL; break;   // NORMAL
    case algo::ProcPriority::High:    cls = 0x00008000UL; break;   // ABOVE_NORMAL
    case algo::ProcPriority::Higher:  cls = 0x00008000UL; break;   // ABOVE_NORMAL
    case algo::ProcPriority::Highest: cls = 0x00000080UL; break;   // HIGH
    }
    SetPriorityClass(GetCurrentProcess(), cls);
#else
    Q_UNUSED(p);
#endif
}

// 出厂预设目录（随软件分发、**只读**）：<exe>/data/mosaic/presets/system。
// 里面是复刻参考软件「载入/保存设置」下拉里那 6 项图片预设（缺省设置 / 横版 / 竖版 /
// 花式 / 混合 / 使用全部图片）。文件格式与本项目自己「另存为…」的预设**完全一致**
// （[preset] 组 + 同一套键名），所以载入走的是同一条代码路径，只是目录不同。
// 每一项复刻了原版的哪些键、有哪些有意偏离，都写在对应 .ini 的文件头注释里。
// 仓库里对应 resources/mosaic/presets/system，构建时整目录拷进 data/（见 CMakeLists）。
constexpr const char *kFactoryPresetSub = "presets/system";
constexpr const char *kUserPresetSub = "presets/user";

// 出厂预设的**列出顺序** = 参考软件「载入/保存设置」下拉里的原始顺序：
//   缺省设置 → 横版 / 竖版 / 花式 / 混合 → 使用全部图片
// ⚠️ QDir::Name 是按 Unicode 码位排的，排出来是「使用全部图片 / 横版 / 混合 / 竖版 /
//    缺省设置 / 花式」—— 和原版对不上，所以这里显式列出。
//    以后往 resources/mosaic/presets/system 里新增、但没写进这个表的文件，会按名字接在后面，
//    不会漏掉（见 refreshPresets）。
const char *kFactoryPresetOrder[] = {
    "缺省设置", "横版", "竖版", "花式", "混合", "使用全部图片",
};

} // namespace

MosaicPage::MosaicPage(QWidget *parent)
    : WorkbenchPage(MosaicPage::tr("马赛克拼图"), parent)
{
    setShellModule(binder_.module());

    buildParamPages();
    binder_.captureDefaults();   // 先记住出厂默认值，再读设置（loadSettings 与「参数重置」都靠它）
    buildActions();
    buildWorkArea();
    wireSignals();

    loadSettings();
    // 色块要在读完设置之后画一次：ini 里没有 borderCustom 这个键时（全新安装），
    // binder 的 setter 不会被调用，色块会停在 iconButton 的占位图标上。
    syncBorderSwatch();
    params()->selectFirst();
    applyProcessPriority(params_.priority);
    syncEnabledState();
    applyParamsFromUi();   // 只算参数与信息；载库要等用户动手（见 ensureLibrary）
    updateInfo();
}

MosaicPage::~MosaicPage()
{
    // 页面销毁时把两个后台任务都掐掉，否则线程会继续跑并往已释放的对象上回调
    if (libCancel_)
        libCancel_->store(true);
    if (cancel_)
        cancel_->store(true);
    saveSettings();
}

// ================================================================ 构建

void MosaicPage::buildParamPages()
{

    // 参考软件的参数比本项目其它模块密集得多，若按 4 张卡片/行排布，
    // 每张卡只有 ~224 逻辑像素，成对出现的「标签+输入框」会被压到裁字。
    // 故一律 3 张卡片/行（每张 ~311 像素）。
    //
    // 分页原则：①最常用的放第一个 Tab；②同类参数合并进同一张卡片；
    //          ③不重要的（素材列表 / 性能 / 预设）压到最后。
    // 卡片高度 = 该页最高卡，所以同一页里尽量放行数接近的卡，别让 1 行的卡陪 7 行的卡。
    //
    //   分区① 画布与镶元 3 卡（生成前必碰）：画布尺寸 / 镶元与细分 / 素材与预设
    //   原「细分与复用」并入「镶元与细分」；「素材与预设」从 Tab3 移来 ——
    //   素材（镶元图片文件夹 / 镶元列表）是镶元的取用来源，与「镶元与细分」同属一块；
    //   输出类参数则全部集中到 Tab3「输出与高级」。
    addParamPage(MosaicPage::tr("画布与镶元"));
    buildCanvasCard();
    buildTileCard();
    buildPresetCard();

    //   分区② 匹配与颜色 3 卡（原「匹配与变形」+「颜色与边框」两页合并）：
    //   变形方式 4（6 个朝向开关排成三列等分）/ 匹配与优先级 6 / 颜色与边框 5
    //   ⚠️ 参数区里**一个分区内所有卡片都在同一个水平布局中**（一行 3 张、等高），
    //      所以两页共 5 张卡必须整理成 3 张：原「镶元优先级」并入「匹配与优先级」、
    //      原「镶元边框」并入「颜色与边框」；再把成对的短控件压到同一行，总行数与原两页持平。
    addParamPage(MosaicPage::tr("匹配与颜色"));
    buildVariantCard();
    buildMatchCard();
    buildColorCard();

    //   分区③ 输出与高级 3 卡（原「输出」+「高级」两页合并，都是「设一次就不动」的）：
    //   附加产物 / 性能 / 输出位置与格式 —— **「输出位置与格式」固定排在本页最后一列**
    //   （用户定下的规则：写盘/收尾类卡片永远放每页最右边，见 MEMORY.md「布局骨架」）。
    addParamPage(MosaicPage::tr("输出与高级"));
    buildExtraCard();
    buildPerfCard();
    buildOutputCard();

    // ---- 路径类参数：不进 defaults_，因此「参数重置」会保留它们 ----
    binder_.bindPath("tileDir", &tileDir_);   // 素材照片目录
    binder_.bindPath("outDir", &outDir_);     // 成品输出目录
    binder_.bindPath("maskPath");   // 蒙板图

    // ---- 没有对应控件的参数：用一对回调接入，语义与控件绑定完全一致 ----
    // 边框自定义色（由取色器对话框 / 右侧色块改）；写入时顺带刷新色块
    binder_.bindValue("borderCustom",
                      [this] { return QVariant::fromValue(borderCustom_); },
                      [this](const QVariant &v) {
                          borderCustom_ = v.value<QColor>();
                          syncBorderSwatch();
                      });
    // 排除目录列表（由「排除目录…」按钮改）；写入时顺带刷新按钮文案
    binder_.bindValue("excludeDirs",
                      [this] { return QVariant::fromValue(excludeDirs_); },
                      [this](const QVariant &v) {
                          excludeDirs_ = v.toStringList();
                          syncExcludeDirsButton();
                      });
    // 预览图上「布局框架」（镶元格子）的显示开关。
    // 控件本体在 buildWorkArea() 里建（属于画布标题行，不是参数卡片），
    // 这里先按值登记 —— 绑定的读写都走 showGrid_，与控件创建先后无关。
    binder_.bindValue("showGrid",
                      [this] { return showGrid_; },
                      [this](const QVariant &v) { showGrid_ = v.toBool(); });
    // 「实时预览」：默认关 —— 参数配好后只有点「生成马赛克」才出图，
    // 勾上才恢复「改参数停手 700ms 自动重算缩略预览」的行为。控件同样在画布标题行。
    binder_.bindValue("livePreview",
                      [this] { return livePreview_; },
                      [this](const QVariant &v) { livePreview_ = v.toBool(); });
}

// ---- 操作区 / 工作区 ---------------------------------------------------

void MosaicPage::buildActions()
{
    // 主操作用强调色，与其它模块的主操作保持同一层级
    runBtn_ = addAction(MosaicPage::tr("生成马赛克"), QStringLiteral("run"),
                        MosaicPage::tr("按当前参数拼出全尺寸马赛克并显示在预览区"),
                        /*accent=*/true);
    saveBtn_ = addAction(MosaicPage::tr("保存结果"), QStringLiteral("save"),
                         MosaicPage::tr("把马赛克写入输出目录（只有预览时会先做一次全尺寸生成）"));

    addActionGap(10);
    addOpenOutDirAction(MosaicPage::tr("在资源管理器中打开马赛克输出目录"),
                        [this] { return outputDir(); });

    // 不提供「停止」按钮：与「批量压缩」「手写模拟」一致 —— 本地纯 CPU 任务，中断价值低而占位。
    // （后台任务的取消标志仍保留：析构与「重新开始」时靠它掐掉在跑的线程。）

    addResetAction(MosaicPage::tr("把全部参数恢复为软件初始值。\n"
                                  "素材目录 / 输出目录 / 蒙板图路径会保留。"));
}

void MosaicPage::buildWorkArea()
{
    files_ = new FolderTreePanel;
    setFilePanel(files_);
    files_->setLegend(MosaicPage::tr("选中一张图片作为「源图」"));

    auto *center = new QWidget;
    auto *box = new QVBoxLayout(center);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(8);

    canvas_ = new ImageCanvas;
    auto *pane = makeCanvasPane(MosaicPage::tr("预览"), canvas_);
    box->addWidget(pane, 1);

    // 马赛克图信息：两列表格，行数固定，避免生成前后高度跳动。
    // 右上角是显示单位下拉（原版这个面板右上角就有「像素 / 英寸 / 厘米」）。
    infoLabel_ = new QLabel;
    infoLabel_->setObjectName(QStringLiteral("Hint"));
    infoLabel_->setTextFormat(Qt::RichText);

    infoUnit_ = new QComboBox;
    infoUnit_->addItem(MosaicPage::tr("像素"), int(algo::LenUnit::Pixel));
    infoUnit_->addItem(MosaicPage::tr("英寸"), int(algo::LenUnit::Inch));
    infoUnit_->addItem(MosaicPage::tr("厘米"), int(algo::LenUnit::Cm));
    infoUnit_->addItem(MosaicPage::tr("块镶元"), int(algo::LenUnit::Tiles));
    infoUnit_->setAccessibleName(MosaicPage::tr("信息显示单位"));
    infoUnit_->setToolTip(MosaicPage::tr("下方「马赛克图信息」里的尺寸用哪个单位显示。"));
    ParamCard::hugContents(infoUnit_);

    {
        auto *infoRow = new QHBoxLayout;
        infoRow->setContentsMargins(0, 0, 0, 0);
        infoRow->setSpacing(6);
        infoRow->addWidget(infoLabel_, 1);
        infoRow->addWidget(infoUnit_, 0, Qt::AlignTop);
        box->addLayout(infoRow);
    }

    canvasBar_ = new CanvasInfoBar(MosaicPage::tr("在左侧选一张源图，并在「画布与镶元」里选择素材目录"));
    box->addWidget(canvasBar_);

    // 进度条放进「预览」标题行右端（CanvasPane::progressBar）——
    // 原来它挂在画布**下方**单独一行（左下角），白白占掉一整行高度、离标题很远。
    // 平时隐藏时这一行只剩标题与两个按钮，所以「忙时才出现」的行为不变。
    progress_ = pane->progressBar();
    progress_->setRange(0, 100);
    progress_->setValue(0);

    // 「实时预览」开关：默认关。关着时改任何参数都**不**自动跑生成，
    // 只有点「生成马赛克」才出图；勾上才恢复「停手 700ms 自动重算缩略预览」。
    // 位置在同一行「网格」的左边（addHeadWidget 是按加入顺序从左到右排的）。
    liveToggle_ = new QPushButton(MosaicPage::tr("实时预览"));
    // 不再 flat：标题行的功能按键统一「边框 + 底色」（与「适应窗口」同款，见 QSS）
    liveToggle_->setProperty("compact", true);
    liveToggle_->setProperty("toggle", true);
    liveToggle_->setCheckable(true);
    liveToggle_->setChecked(livePreview_);
    liveToggle_->setFixedWidth(68);
    liveToggle_->setFixedHeight(20);
    liveToggle_->setCursor(Qt::PointingHandCursor);
    liveToggle_->setToolTip(MosaicPage::tr("默认关：改参数只刷新「马赛克图信息」与格子框架，不自动出图。\n"
                                           "打开后停手 0.7 秒自动重算一张缩略预览（更耗 CPU）。"));
    liveToggle_->setAccessibleName(MosaicPage::tr("实时预览"));
    pane->addHeadWidget(liveToggle_);

    // 「网格」开关：预览图上「布局框架」（镶元格子）的显示开关，复刻参考软件
    // 「改参数即在图片上显示框架」的行为。默认开 —— 关掉是为了看干净的画面。
    // 尺寸与同一行的「1:1」按钮一致（compact：padding 0 7px + min-height 18 → 外框 20）。
    gridToggle_ = new QPushButton(MosaicPage::tr("网格"));
    // 不再 flat：同上，边框 + 底色
    gridToggle_->setProperty("compact", true);
    gridToggle_->setProperty("toggle", true);   // 勾选态用强调底（见 Theme 的 QSS）
    gridToggle_->setCheckable(true);
    gridToggle_->setChecked(showGrid_);
    gridToggle_->setFixedWidth(44);
    gridToggle_->setFixedHeight(20);
    gridToggle_->setCursor(Qt::PointingHandCursor);
    gridToggle_->setToolTip(MosaicPage::tr("在预览图上叠加镶元的布局框架。\n"
                                           "镶元很多时抽稀显示：只画其中一部分格线，框架比例不变。"));
    gridToggle_->setAccessibleName(MosaicPage::tr("网格"));
    pane->addHeadWidget(gridToggle_);

    workArea()->addWidget(makeSplitter({files_, center}, {0, 1}, {270, 910}, QStringLiteral("workspace")), 1);
}

void MosaicPage::wireSignals()
{
    // 跑批时冻结：进度条宿主 + 单张动作（生成 / 保存 / 参数重置）+ 左侧目录树
    setBatchTargets(progress_, {runBtn_, saveBtn_, resetAction()}, files_);

    // ---- 目录树 / 拖入 ----
    connect(files_, &FolderTreePanel::imageChanged, this, &MosaicPage::onImageChanged);
    connect(files_, &FolderTreePanel::imagesChanged, this, &MosaicPage::onImagesChanged);

    // ---- 画布工具条 ----
    // 「适应窗口 / 1:1」已挪到画布窗格标题行右端（CanvasPane），这里不再有连接；
    // 「2× / 标尺 / 滚轮反转」三个入口取消。

    // ---- 预览图上的「布局框架」开关 ----
    // 开关只影响叠加层，不必重跑生成 —— 直接重画一次框架即可。
    connect(gridToggle_, &QPushButton::toggled, this, [this](bool on) {
        showGrid_ = on;
        refreshOverlay();
        // 开了却一条线都没画出来 = 密到叠加层放弃了（上限见 algo::planGridLines 的
        // kMaxOverlayCells）。这里必须说一声：静默什么都不画，用户看到的就是
        // 「点了没反应」—— 这次报的失效正是这样被误判成开关坏了。
        if (on && !canvas_->image().isNull() && canvas_->overlayLines().isEmpty()) {
            canvasBar_->setInfo(MosaicPage::tr("%1   ·   镶元排得太密，预览上分辨不出布局框架，"
                                               "未叠加网格（把「镶元尺寸」调大即可看到）")
                                    .arg(QFileInfo(curPath_).fileName()));
        }
        if (!binder_.isLoading())
            binder_.save();   // 顺手记住这个开关（loadSettings 期间不要回写）
    });

    // ---- 参数控件：任何一项变了都重算（applyParamsFromUi 内部走 700ms 防抖）----
    const auto onChange = [this] { applyParamsFromUi(); };
    for (QWidget *w : binder_.boundWidgets()) {
        if (auto *c = qobject_cast<QComboBox *>(w))
            connect(c, &QComboBox::currentIndexChanged, this, onChange);
        else if (auto *s = qobject_cast<QSpinBox *>(w))
            connect(s, &QSpinBox::valueChanged, this, onChange);
        else if (auto *d = qobject_cast<QDoubleSpinBox *>(w))
            connect(d, &QDoubleSpinBox::valueChanged, this, onChange);
        else if (auto *k = qobject_cast<QCheckBox *>(w))
            connect(k, &QCheckBox::toggled, this, onChange);
    }

    // 纸张 / 单位 / 镶元单位变了要先刷新控件状态再算
    connect(paper_, &QComboBox::currentIndexChanged, this, &MosaicPage::onPaperChanged);
    connect(sizeUnit_, &QComboBox::currentIndexChanged, this, &MosaicPage::onPaperChanged);
    connect(sizeUnit_, &QComboBox::currentIndexChanged, this, &MosaicPage::onSizeUnitChanged);
    connect(borderColor_, &QComboBox::currentIndexChanged, this, &MosaicPage::onBorderColorChanged);
    connect(borderSwatch_, &QPushButton::clicked, this, &MosaicPage::pickBorderColor);
    connect(infoUnit_, &QComboBox::currentIndexChanged, this, &MosaicPage::updateInfo);
    connect(maskBtn_, &QPushButton::clicked, this, &MosaicPage::pickMask);
    connect(tileUnit_, &QComboBox::currentIndexChanged, this, [this] {
        syncEnabledState();
    });
    // 「细分与复用」「颜色修改」「附加产物」里那五个可编辑下拉框：
    // 既要按档位变化重算，也要接住用户手敲的数字（currentTextChanged）。
    const auto numChanged = [this] { applyParamsFromUi(); };
    const QList<QComboBox *> numCombos{halfTile_, quarterTile_, dupLimit_,
                                       dupSpacing_, colorChange_};
    for (QComboBox *c : numCombos) {
        connect(c, &QComboBox::currentIndexChanged, this, numChanged);
        connect(c, &QComboBox::currentTextChanged, this, numChanged);
    }
    connect(dupLimit_, &QComboBox::currentIndexChanged, this, &MosaicPage::syncEnabledState);
    connect(borderColor_, &QComboBox::currentIndexChanged, this, &MosaicPage::syncEnabledState);
    connect(splitMosaic_, &QCheckBox::toggled, this, &MosaicPage::syncEnabledState);

    // 素材目录口径变了 → 强制重载素材库（扫描范围变了）
    connect(tileDirMode_, &QComboBox::currentIndexChanged, this, [this] {
        syncEnabledState();
        saveSettings();
        lib_.clear();
        libTileSize_ = QSize();
        startLibraryLoad();
    });
    connect(excludeDirBtn_, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(
            this, MosaicPage::tr("选择要排除的子目录（再次点击同一目录即取消排除）"),
            tileDir_.isEmpty() ? QDir::homePath() : tileDir_);
        if (d.isEmpty())
            return;
        const QString norm = QDir::fromNativeSeparators(QDir(d).absolutePath());
        QStringList cur;
        for (const QString &e : excludeDirs_)
            cur << QDir::fromNativeSeparators(QDir(e).absolutePath());
        const int at = cur.indexOf(norm, 0, Qt::CaseInsensitive);
        if (at >= 0)
            excludeDirs_.removeAt(at);      // 再点一次 = 取消排除
        else
            excludeDirs_ << norm;
        syncExcludeDirsButton();
        saveSettings();
        lib_.clear();
        libTileSize_ = QSize();
        startLibraryLoad();
    });

    // ---- 参数预设 ----
    connect(presetSaveBtn_, &QPushButton::clicked, this, &MosaicPage::savePreset);
    connect(presetDelBtn_, &QPushButton::clicked, this, &MosaicPage::deletePreset);
    // 「选中即生效」—— 原来要再点一下「载入」按钮，按钮已按用户要求取消。
    // ⚠️ refreshPresets() 填充下拉时用 QSignalBlocker 挡着，启动 / 重建列表不会误触发；
    //    选中占位项「（选择预设）」时 loadPreset() 静默返回（见那里的注释）。
    connect(preset_, &QComboBox::currentIndexChanged, this, &MosaicPage::loadPreset);
    connect(priority_, &QComboBox::currentIndexChanged, this, [this] {
        applyProcessPriority(algo::ProcPriority(priority_->currentData().toInt()));
    });
    connect(tileListLoad_, &QCheckBox::toggled, this, [this] {
        saveSettings();
        lib_.clear();        // 过滤条件变了 → 强制重载素材库
        libTileSize_ = QSize();
        startLibraryLoad();
    });

    // 后缀 / 附加开关只影响保存，不参与生成 —— 存一次设置即可
    const auto saveOnly = [this] { saveSettings(); };
    connect(suffix_, &QLineEdit::textChanged, this, saveOnly);

    // ---- 素材 / 输出目录 ----
    connect(tileDirBtn_, &QPushButton::clicked, this, &MosaicPage::pickTileFolder);
    connect(outDirBtn_, &QPushButton::clicked, this, [this] {
        const QString dir = ui::pickDirectory(this, MosaicPage::tr("选择输出目录"), outputDir());
        if (!dir.isEmpty())
            setOutDir(dir);
    });

    // ---- 动作 ----
    connect(runBtn_, &QPushButton::clicked, this, &MosaicPage::onRun);
    connect(saveBtn_, &QPushButton::clicked, this, &MosaicPage::onSaveResult);

    // ---- 后台任务 ----
    libWatcher_ = new QFutureWatcher<QSharedPointer<algo::MosaicLibrary>>(this);
    connect(libWatcher_, &QFutureWatcher<QSharedPointer<algo::MosaicLibrary>>::finished,
            this, &MosaicPage::onLibraryLoaded);

    buildWatcher_ = new QFutureWatcher<algo::MosaicResult>(this);
    connect(buildWatcher_, &QFutureWatcher<algo::MosaicResult>::finished,
            this, &MosaicPage::onBuildFinished);

    // ---- 「实时预览」：只决定改参数后要不要自动重算 ----
    // 关着时 applyParamsFromUi / schedulePreview 照旧跑（参数、信息栏、格子框架都要更新），
    // 只是防抖到期后不再 startBuild —— 见下面 timeout 回调。
    connect(liveToggle_, &QPushButton::toggled, this, [this](bool on) {
        livePreview_ = on;
        saveSettings();
        if (on) {
            // 开「实时预览」= 明确要自动出图，素材库这时必须就位
            wakeLibrary();
            schedulePreview();   // 刚勾上：把当前参数补算一次预览
        }
    });

    setupParamDebounce(kPreviewDebounceMs);
    connect(this, &WorkbenchPage::paramSettled, this, [this] {
        saveSettings();          // 「改动停手即保存」：被强杀也不丢参数
        // 没勾「实时预览」就只存参数，不自动出图 —— 等用户点「生成马赛克」。
        if (livePreview_)
            startBuild(/*full=*/false);
    });

    // 后台线程只能写原子量，进度靠这个定时器读回界面
    progressVal_ = QSharedPointer<std::atomic_int>::create(0);
    pollTimer_ = new QTimer(this);
    pollTimer_->setInterval(200);
    connect(pollTimer_, &QTimer::timeout, this, [this] {
        if (progressVal_ && progress_->value() != progressVal_->load())
            progress_->setValue(progressVal_->load());
    });
}

// ---------------------------------------------------------------- 源图


void MosaicPage::onImageChanged(const QString &path)
{
    curPath_ = path;
    srcImage_ = QImage();
    result_ = QImage();
    resultIsFull_ = false;
    syncEnabledState();

    if (path.isEmpty()) {
        canvas_->setImage({});
        canvas_->clearOverlayLines();
        canvasBar_->setInfo(QString());   // 空串 = 回到构造时给的提示
        updateInfo();
        return;
    }

    // 源图按 2400 长边载入就够了：算法内部本来就会把源图缩到 kMaxWorkEdge(2400)，
    // 再大的原图只是白占内存（A0@600PPI 的源图能有上亿像素）。
    // 后台解码：大 JPEG 同步解码要 0.3~1s，点一下图就冻住不可接受；
    // 期间画布先空着，完成后回主线程再摆图 + 预览。
    canvas_->setImage({});
    canvas_->clearOverlayLines();
    canvasBar_->setInfo(MosaicPage::tr("正在读取 %1 …").arg(QFileInfo(path).fileName()));
    const QPointer<MosaicPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QImage img = algo::loadImageScaled(path, QSize(2400, 2400));
        QMetaObject::invokeMethod(self.data(), [self, path, img] {
            if (!self || self->curPath_ != path)
                return;   // 期间用户已经点了别的图
            if (img.isNull()) {
                self->params_.sourceAspect = 0.0;
                self->canvasBar_->setInfo(MosaicPage::tr("无法读取该图片"));
                self->updateInfo();
                return;
            }
            self->srcImage_ = img;
            // 画布按源图宽高比装入纸张上限（不拉伸）
            self->params_.sourceAspect = double(img.width()) / double(img.height());
            self->updateSourceView();
            self->updateInfo();
            self->wakeLibrary();         // 选了源图就是「准备要拼了」，此时才补载素材库
            self->schedulePreview();
        }, Qt::QueuedConnection);
    });
}

void MosaicPage::onImagesChanged()
{
    if (curPath_.isEmpty()) {
        const int count = files_->currentImages().size();
        canvasBar_->setInfo(count > 0
                                ? MosaicPage::tr("当前目录 %1 张图片，点一张作为源图").arg(count)
                                : MosaicPage::tr("当前目录没有图片"));
    }
}

// 还没生成结果时，画布上先显示源图本身
void MosaicPage::updateSourceView()
{
    if (!result_.isNull() || srcImage_.isNull())
        return;
    canvas_->setImage(srcImage_);
    refreshOverlay();
    canvasBar_->setInfo(MosaicPage::tr("%1   ·   源图 %2 × %3 px   ·   尚未生成")
                            .arg(QFileInfo(curPath_).fileName())
                            .arg(srcImage_.width())
                            .arg(srcImage_.height()));
}

// 预览图上的「布局框架」：把当前参数规划出的镶元格子画到图上。
// 参考软件就是这样 —— 改哪个参数，图上的格子立刻跟着变。
void MosaicPage::refreshOverlay()
{
    const QImage shown = canvas_->image();
    if (shown.isNull() || srcImage_.isNull() || !showGrid_) {
        canvas_->clearOverlayLines();
        return;
    }

    // 画布上显示的是成品 → 用**生成它的那份参数**（预览档会把画布等比缩小，
    // 拿当前的全尺寸参数去算，格子的列数会和画面上那张图对不上）；
    // 显示的是源图 → 用当前参数。
    const algo::MosaicParams &p = result_.isNull() ? params_ : builtParams_;
    const QSize out = p.outputSize();
    if (out.isEmpty()) {
        canvas_->clearOverlayLines();
        return;
    }

    const QImage mask = (p.sizeUnit == algo::LenUnit::MaskFile) ? maskImage_ : QImage();
    const QVector<QLineF> grid = algo::planGridLines(p, out, mask);
    if (grid.isEmpty()) {
        canvas_->clearOverlayLines();
        return;
    }

    // 画布坐标 → 显示图坐标：源图是**拉伸铺满**画布的（buildMosaic 用
    // IgnoreAspectRatio），成品本身就是画布，两种情况下都是「显示图尺寸 ÷ 画布尺寸」。
    const double sx = double(shown.width()) / out.width();
    const double sy = double(shown.height()) / out.height();
    QVector<QLineF> scaled;
    scaled.reserve(grid.size());
    for (const QLineF &l : grid)
        scaled << QLineF(l.x1() * sx, l.y1() * sy, l.x2() * sx, l.y2() * sy);
    canvas_->setOverlayLines(scaled);
}

// ---------------------------------------------------------------- 参数

void MosaicPage::applyParamsFromUi()
{
    params_.paper = algo::MosaicPaper(paper_->currentData().toInt());
    params_.sizeUnit = algo::LenUnit(sizeUnit_->currentData().toInt());
    params_.sizeWidth = sizeW_->value();
    params_.sizeHeight = sizeH_->value();
    params_.resUnit = resolutionUnit();   // 单位由「分辨率」档位决定（没有单独的「单位」控件）
    params_.resolution = resolutionValue();

    params_.tileUnit = algo::TileUnit(tileUnit_->currentData().toInt());
    params_.tileSize = tileSize_->value();
    params_.pattern = algo::patternAt(pattern_->currentData().toInt());
    params_.tileAspect = algo::TileAspect(tileAspect_->currentData().toInt());

    // 这五个是可编辑下拉框：-1 = 停在「nnn …」占位项或输入框为空 → 保持原值
    const auto numOr = [](int v, int fallback) { return v >= 0 ? v : fallback; };
    params_.halfTilePercent = numOr(numComboValue(halfTile_), params_.halfTilePercent);
    params_.quarterTilePercent = numOr(numComboValue(quarterTile_), params_.quarterTilePercent);
    params_.duplicateLimit = numOr(numComboValue(dupLimit_), params_.duplicateLimit);
    params_.duplicateSpacing = numOr(numComboValue(dupSpacing_), params_.duplicateSpacing);
    params_.colorChange = numOr(numComboValue(colorChange_), params_.colorChange);
    params_.colorPriority = algo::ColorChangePriority(colorPriority_->currentData().toInt());

    params_.vOriginal = vOriginal_->isChecked();
    params_.vMirror = vMirror_->isChecked();
    params_.vFlipVertically = vFlipV_->isChecked();
    params_.vRotate90 = vRot90_->isChecked();
    params_.vRotate180 = vRot180_->isChecked();
    params_.vRotate270 = vRot270_->isChecked();
    params_.integralTiles = vIntegral_->isChecked();

    params_.imageCompare = algo::ImageCompare(imageCompare_->currentData().toInt());
    params_.imageDetail = algo::ImageDetail(imageDetail_->currentData().toInt());
    params_.useAllImages = useAllImages_->isChecked();
    params_.tileOrder = algo::TileOrder(tileOrder_->currentData().toInt());
    params_.tileArea = algo::TilePriorityArea(tileArea_->currentData().toInt());
    params_.weightRed = wRed_->value();
    params_.weightGreen = wGreen_->value();
    params_.weightBlue = wBlue_->value();
    params_.mediumDetail = mediumDetail_->value();

    params_.borderColor = algo::BorderColor(borderColor_->currentData().toInt());
    params_.borderCustom = borderCustom_;
    params_.borderUnit = algo::LenUnit(borderUnit_->currentData().toInt());
    params_.borderSize = borderSize_->value();

    params_.fileFormat = algo::OutFileFormat(fileFormat_->currentData().toInt());
    params_.individualTiles = individualTiles_->isChecked();
    params_.splitMosaic = splitMosaic_->isChecked();
    params_.splitUnit = algo::SplitUnit(splitUnit_->currentData().toInt());
    params_.splitWidth = splitW_->value();
    params_.splitHeight = splitH_->value();
    params_.createMaskFile = createMaskFile_->isChecked();

    params_.tileDirMode = algo::TileDirMode(tileDirMode_->currentData().toInt());
    params_.excludeDirs = excludeDirs_;

    params_.threadCount = threadCount_->value();
    params_.memoryMaxMB = memoryMax_->value();
    params_.priority = algo::ProcPriority(priority_->currentData().toInt());
    params_.tileListLoad = tileListLoad_->isChecked();
    params_.tileListSave = tileListSave_->isChecked();

    // 画布按源图宽高比装入纸张上限（没有源图时先按纸张铺满，选了源图会立刻重算）
    params_.sourceAspect = srcImage_.isNull()
        ? 0.0
        : double(srcImage_.width()) / double(srcImage_.height());

    // 蒙板模式下画布尺寸由蒙板决定，换源图会改变裁剪 → 需要重跑一次分割
    if (params_.sizeUnit == algo::LenUnit::MaskFile && maskAnalyzedFor_ != params_.outputSize())
        analyzeMaskStats();

    resultIsFull_ = false;   // 参数变了，之前那张全尺寸结果作废
    // 没开实时预览时，画布上还是按旧参数生成的那一张 —— 说清楚，别让人以为「改了没反应」。
    if (!livePreview_ && !result_.isNull()) {
        canvasBar_->setInfo(MosaicPage::tr("%1   ·   参数已修改，画面上还是上一次的结果"
                                           "，点「生成马赛克」更新")
                                .arg(QFileInfo(curPath_).fileName()));
    }
    updateInfo();
    ensureLibrary();         // 只有镶元像素尺寸真的变了才会重新载库
    schedulePreview();
    syncEnabledState();

    // 画布上还是源图时，框架可以**立刻**跟着参数走，不用等 700ms 防抖 + 生成。
    // （显示成品时框架要贴着那张成品，得等新的一轮预览出来，见 onBuildFinished。）
    if (result_.isNull())
        refreshOverlay();
}

void MosaicPage::syncEnabledState()
{
    // 蒙板模式（原版 Mosaic Size = Maskfile）：尺寸/分辨率/镶元尺寸/样式全被忽略
    // —— 手册原文「The parameters Tile Size, Pattern and More Options Tile Borders
    //   are ignored」。
    const bool maskMode =
        algo::LenUnit(sizeUnit_->currentData().toInt()) == algo::LenUnit::MaskFile;

    // 纸张预设时宽高由规格决定，不让手改；选「自定义」才放开
    const auto paper = algo::MosaicPaper(paper_->currentData().toInt());
    const bool custom = paper == algo::MosaicPaper::Custom;

    // ⚠️「规格」与「单位」都**不能**禁用 —— 它们是切回非蒙板模式的两条出路。
    //    曾把「规格」写成 setEnabled(!maskMode)：选了「蒙板文件」之后下拉立刻变灰，
    //    用户再也换不回别的规格（2026-10-07 报的 BUG：出口被自己锁死）。
    //    真正不生效的是宽 / 高 / 分辨率，那三个才该置灰（见下）。
    paper_->setEnabled(true);
    sizeUnit_->setEnabled(true);          // 靠它切回非蒙板模式
    sizeW_->setEnabled(!maskMode && custom);
    sizeH_->setEnabled(!maskMode && custom);
    resolution_->setEnabled(!maskMode);   // 单位已并入档位，没有单独的「单位」控件
    maskBtn_->setEnabled(maskMode);
    // 蒙板模式下「宽高 × 分辨率」这个公式不成立 —— 提示跟着换口径，
    // 否则用户会照着一个无效公式去调那两个已经置灰的框。
    if (canvasHint_)
        canvasHint_->setText(maskMode
                                 ? MosaicPage::tr("成品尺寸 = 蒙板图尺寸（按源图比例裁剪）")
                                 : MosaicPage::tr("输出像素 = 宽高 × 分辨率"));
    tileUnit_->setEnabled(!maskMode);
    tileSize_->setEnabled(!maskMode);
    pattern_->setEnabled(!maskMode);
    tileAspect_->setEnabled(!maskMode);
    halfTile_->setEnabled(!maskMode);
    quarterTile_->setEnabled(!maskMode);

    // 「复用次数 = 不复用」时素材不会重复，间距就没意义了
    const bool canReuse = numComboValue(dupLimit_) != 1;
    dupSpacing_->setEnabled(canReuse);
    dupSpacing_->setToolTip(canReuse ? dupSpacingTip() : dupSpacingDisabledTip());

    // 边框：原版这里没有「无边框」这一项，「尺寸 = 0」就是无边框。
    // 三项都保持可用 —— 否则「先把颜色选好再给尺寸」会被卡住（尺寸为 0 时颜色被禁用）。

    // 「兆像素」只填一个总量，高由规格比例决定
    const bool megaPixel =
        algo::LenUnit(sizeUnit_->currentData().toInt()) == algo::LenUnit::MegaPixel;
    const bool customPaper = (paper == algo::MosaicPaper::Custom);
    if (!maskMode) {
        sizeW_->setEnabled(megaPixel || customPaper);
        sizeH_->setEnabled(!megaPixel && customPaper);
    }

    // 分割马赛克的宽高只在勾了「分割马赛克图」时可填
    const bool split = splitMosaic_->isChecked();
    splitUnit_->setEnabled(split);
    splitW_->setEnabled(split);
    splitH_->setEnabled(split);

    // 排除目录只在「素材目录模式 = 排除指定」时有用
    const bool excl = algo::TileDirMode(tileDirMode_->currentData().toInt())
                      == algo::TileDirMode::Exclude;
    excludeDirBtn_->setEnabled(excl);

    // 保存要有东西可存
    if (!building_ && !libLoading_)
        saveBtn_->setEnabled(!result_.isNull() && !srcImage_.isNull());
}

// 尺寸单位切到「蒙板图」时直接弹选图框 —— 少点一步，且立刻能看出成品变了
void MosaicPage::onSizeUnitChanged()
{
    syncEnabledState();
    // 读设置期间会被逐个控件赋值触发，这时绝不能弹模态框（启动就卡住）
    if (binder_.isLoading())
        return;
    if (algo::LenUnit(sizeUnit_->currentData().toInt()) == algo::LenUnit::MaskFile
        && params_.maskPath.isEmpty())
        pickMask();
}

void MosaicPage::pickMask()
{
    const QString start = params_.maskPath.isEmpty() ? outDir_ : params_.maskPath;
    const QString f = QFileDialog::getOpenFileName(this, MosaicPage::tr("选择蒙板图"), start,
                                                   MosaicPage::tr("图片 (*.jpg *.jpeg *.png *.bmp)"));
    if (f.isEmpty())
        return;
    params_.maskPath = f;
    loadMask();
    applyParamsFromUi();
}

// 读蒙板图并算出：原始尺寸 / 色块数 / 最大色块 —— 三者都要在生成前就交给参数
void MosaicPage::loadMask()
{
    params_.maskSize = QSize();
    params_.maskRegions = 0;
    params_.maskMaxRegion = QSize();
    maskAnalyzedFor_ = QSize();

    if (params_.maskPath.isEmpty()) {
        maskImage_ = QImage();
        maskLoaded_.clear();
        syncMaskButton();   // 路径被清空（参数重置 / 载入预设）时按钮要退回提示语
        return;
    }
    if (maskLoaded_ != params_.maskPath) {
        maskImage_ = algo::loadImage(params_.maskPath);
        maskLoaded_ = params_.maskPath;
    }
    if (maskImage_.isNull()) {
        syncMaskButton();   // 读不出来也别停在旧文件名上
        return;
    }

    params_.maskSize = maskImage_.size();
    analyzeMaskStats();
    syncMaskButton();
}

// 蒙板按钮的文案与提示：没选（或读不出来）时是提示语，选上了就显示文件名 + 尺寸/色块数
void MosaicPage::syncMaskButton()
{
    if (!maskBtn_)
        return;
    if (params_.maskPath.isEmpty() || maskImage_.isNull()) {
        maskBtn_->setText(MosaicPage::tr("选择蒙板图…"));
        maskBtn_->setToolTip(maskButtonTip());
        return;
    }
    maskBtn_->setText(MosaicPage::tr("蒙板：%1").arg(QFileInfo(params_.maskPath).fileName()));
    maskBtn_->setToolTip(MosaicPage::tr("%1\n%2 × %3 像素，%4 块色块")
                             .arg(params_.maskPath)
                             .arg(params_.maskSize.width())
                             .arg(params_.maskSize.height())
                             .arg(params_.maskRegions));
}

// 蒙板分割只跟「画布尺寸」有关，而画布尺寸又取决于源图宽高比 —— 换了源图就得重跑。
// 分割本身是 O(画布像素) 的（工作分辨率长边 ≤ 2400），不能挂在每次参数改动上，
// 所以用 maskAnalyzedFor_ 记住上次的口径，只有真的变了才重算。
void MosaicPage::analyzeMaskStats()
{
    params_.maskRegions = 0;
    params_.maskMaxRegion = QSize();
    maskAnalyzedFor_ = QSize();
    if (maskImage_.isNull() || params_.sizeUnit != algo::LenUnit::MaskFile)
        return;
    const QSize out = params_.outputSize();
    if (out.isEmpty())
        return;

    const QVector<algo::MaskRegion> regs = algo::analyzeMask(maskImage_, out, 24);
    params_.maskRegions = regs.size();
    for (const algo::MaskRegion &r : regs) {
        params_.maskMaxRegion.setWidth(qMax(params_.maskMaxRegion.width(), r.bounds.width()));
        params_.maskMaxRegion.setHeight(qMax(params_.maskMaxRegion.height(), r.bounds.height()));
    }
    maskAnalyzedFor_ = out;
}

// 边框颜色选到「自定义…」时弹取色器；取消则退回上一个具体颜色
void MosaicPage::onBorderColorChanged()
{
    syncBorderSwatch();   // 换成任何一项都要更新色块（不只是「自定义」那一项）

    if (algo::BorderColor(borderColor_->currentData().toInt()) != algo::BorderColor::Custom)
        return;
    // 读设置 / 载入预设时会被逐个控件赋值触发：这时绝不能弹模态框（启动就卡住），
    // 自定义色本身已经从 ini 恢复过了，直接用它即可。
    if (binder_.isLoading())
        return;
    const QColor c = QColorDialog::getColor(borderCustom_, this, MosaicPage::tr("选择边框颜色"));
    if (c.isValid()) {
        borderCustom_ = c;
    } else {
        // 取消：退回「黑色」，避免停在一个没有实际颜色的项上
        const int idx = borderColor_->findData(int(algo::BorderColor::Black));
        if (idx >= 0) {
            QSignalBlocker b(borderColor_);
            borderColor_->setCurrentIndex(idx);
        }
    }
    syncBorderSwatch();   // 上面两条分支都会改到「当前生效的颜色」
    applyParamsFromUi();
    updateInfo();
    schedulePreview();
}

// 当前界面上「实际会画出来」的边框色：预设色取枚举自带的，自定义取取色器选的那个。
// ⚠️ 不能直接用 algo::borderColorResolved(params_) —— params_.borderCustom 只在
//    applyParamsFromUi() 里同步，而本函数会被 binder 的 setter（读设置 / 载预设途中）调到，
//    那时 params_ 还是上一次的值，色块会画成旧颜色。
QColor MosaicPage::borderColorFromUi() const
{
    if (!borderColor_)
        return borderCustom_;
    const auto kind = algo::BorderColor(borderColor_->currentData().toInt());
    return kind == algo::BorderColor::Custom ? borderCustom_ : algo::borderColorValue(kind);
}

// 「边框颜色」右边的实时色块：画成 14×14 的色块图标（外面一圈淡描边，白色也看得见）。
// 做法照抄 HwSimPage::syncInkSwatch —— 纯图标按钮，**绝不能 setText**：
// setFixedSize(24,24) 会把文字裁成一条缝。
void MosaicPage::syncBorderSwatch()
{
    if (!borderSwatch_)
        return;
    const QColor c = borderColorFromUi();

    // 按 devicePixelRatio 出图：14×14 的位图在 1.5× 屏上会被拉成 21×21，
    // 描边糊成两条灰线（就是「边框看起来发虚」）。带上 DPR 让 Qt 按物理像素画。
    constexpr int kSide = 14;
    const qreal dpr = borderSwatch_->devicePixelRatioF();
    QPixmap pm(qRound(kSide * dpr), qRound(kSide * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(c);
    QPainter p(&pm);
    p.setPen(QColor(0, 0, 0, 70));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(0.5, 0.5, kSide - 1.0, kSide - 1.0));
    p.end();

    borderSwatch_->setIcon(QIcon(pm));
    borderSwatch_->setIconSize(QSize(kSide, kSide));
    borderSwatch_->setToolTip(MosaicPage::tr("当前边框颜色 %1；点击打开系统调色板")
                                  .arg(c.name().toUpper()));
}

// 点色块：直接开调色板，选完自动切到「自定义」。
// 为什么要有这个入口：下拉停在「自定义」时再选它**不发** currentIndexChanged，
// 想换个颜色就只能先切到别的颜色再切回来 —— 有快捷方式才说得过去。
void MosaicPage::pickBorderColor()
{
    const QColor c = QColorDialog::getColor(borderColorFromUi(), this, MosaicPage::tr("选择边框颜色"));
    if (!c.isValid())
        return;
    borderCustom_ = c;
    // 切到「自定义」——色块显示的和下拉说的是同一件事。
    // ⚠️ 必须屏蔽信号：currentIndexChanged 会走 onBorderColorChanged()，那里会**再弹一次**取色器。
    const int idx = borderColor_->findData(int(algo::BorderColor::Custom));
    if (idx >= 0) {
        QSignalBlocker b(borderColor_);
        borderColor_->setCurrentIndex(idx);
    }
    syncBorderSwatch();
    applyParamsFromUi();
    updateInfo();
    schedulePreview();
}

// 纸张 / 尺寸单位变了：把预设的单位与宽高填进控件（自定义时保留用户输入）
void MosaicPage::onPaperChanged()
{
    const auto paper = algo::MosaicPaper(paper_->currentData().toInt());
    const algo::PaperPreset pre = algo::paperPreset(paper);
    if (pre.keepUser) {   // 自定义：单位与宽高都交给用户
        syncEnabledState();
        return;
    }
    QSignalBlocker b0(sizeUnit_);
    QSignalBlocker b1(sizeW_);
    QSignalBlocker b2(sizeH_);
    // 预设自带单位 —— 选一项就同时把「尺寸单位」也定下来（原版就是这么存的）
    const int unitIdx = sizeUnit_->findData(int(pre.unit));
    if (unitIdx >= 0)
        sizeUnit_->setCurrentIndex(unitIdx);

    const auto u = pre.unit;
    const bool pixelLike = (u == algo::LenUnit::Pixel || u == algo::LenUnit::Tiles);
    sizeW_->setDecimals(pixelLike ? 0 : (u == algo::LenUnit::MegaPixel ? 1 : 2));
    sizeH_->setDecimals(sizeW_->decimals());
    sizeW_->setValue(pre.width);
    sizeH_->setValue(pre.height);
    syncEnabledState();
    applyParamsFromUi();
}

// 预览参数：画布等比缩到长边 kPreviewMaxEdge。
// 只缩**画布尺寸**，分辨率保持不变 —— 两个都缩就是缩了两次（输出像素 ∝ 尺寸 × 分辨率），
// 实测会得到 517 × 357 这种小得看不清的预览。
// 每行块数、样式、变形等都不动，所以缩略图与成品结构完全一致。
algo::MosaicParams MosaicPage::previewParams() const
{
    algo::MosaicParams p = params_;
    const QSize out = p.outputSize();
    const int edge = qMax(out.width(), out.height());
    if (edge > kPreviewMaxEdge) {
        const double k = double(kPreviewMaxEdge) / double(edge);
        p.sizeWidth = qMax(0.01, p.sizeWidth * k);
        p.sizeHeight = qMax(0.01, p.sizeHeight * k);
        // 蒙板模式的画布尺寸来自蒙板本身，得把蒙板尺寸一起缩 —— 否则预览还是全尺寸
        if (p.sizeUnit == algo::LenUnit::MaskFile && !p.maskSize.isEmpty()) {
            p.maskSize.setWidth(qMax(16, int(std::lround(p.maskSize.width() * k))));
            p.maskSize.setHeight(qMax(16, int(std::lround(p.maskSize.height() * k))));
        }
    }
    return p;
}

void MosaicPage::schedulePreview()
{
    if (binder_.isLoading())
        return;   // 读设置期间不要触发计算（控件还在逐个赋值）
    // 定时器照开：到期那一次至少要 saveSettings()。是否真的重算由「实时预览」决定。
    touchParams();
}

// 「分辨率」是档位下拉（可自定义输入）：停在自定义/空输入框时 numComboValue 返回 -1，
// 这时回退到 params_ 里上次生效的值。上限 4800 是原来 QSpinBox 的量程，手输超限时按它夹住。
int MosaicPage::resolutionValue() const
{
    const int v = numComboValue(resolution_);
    return v >= 0 ? qBound(36, v, 4800) : params_.resolution;
}

// 单位由「档位属于哪一组」决定。
// ⚠️ 档位文字里**没有**单位（只有数字，单位是画在框内右侧的小字后缀）→ 不能靠扫文本，
//    一律看档位自带的单位（存 Qt::UserRole + 1）；停在「nnn」占位 / 手输时
//    currentIndex() == -1、没有档位单位，沿用 resUnitSel_（最后选中的那一组）。
algo::ResUnit MosaicPage::resolutionUnit() const
{
    if (!resolution_)
        return resUnitSel_;
    const int i = resolution_->currentIndex();
    if (i >= 0) {
        const QVariant u = resolution_->itemData(i, Qt::UserRole + 1);
        if (u.isValid())
            return algo::ResUnit(u.toInt());
    }
    return resUnitSel_;
}

// 把「分辨率」框内右侧的小字单位刷成当前组的（DPI / PPI）。
// 触发点：切档位（currentIndexChanged）、读设置 / 载预设后重选档位。
void MosaicPage::refreshResUnit()
{
    ui::setUnitSuffix(resUnitLabel_, algo::resUnitName(resolutionUnit()));
}

QString MosaicPage::fmtLen(int px) const
{
    const auto u = algo::LenUnit(infoUnit_ ? infoUnit_->currentData().toInt()
                                           : int(algo::LenUnit::Pixel));
    const int dpi = qMax(1, resolutionValue());
    if (u == algo::LenUnit::Pixel)
        return MosaicPage::tr("%1 像素").arg(px);
    // 「块镶元」= 这段长度相当于多少个镶元宽（原版信息面板的第 4 个口径）
    if (u == algo::LenUnit::Tiles) {
        const int t = qMax(1, params_.tilePixelSize().width());
        return MosaicPage::tr("%1 块").arg(double(px) / t, 0, 'f', 2);
    }
    const QString unit = u == algo::LenUnit::Inch ? MosaicPage::tr("英寸") : MosaicPage::tr("厘米");
    return QStringLiteral("%1 %2").arg(algo::pixelToLen(px, u, dpi), 0, 'f', 2).arg(unit);
}

void MosaicPage::updateInfo()
{
    const algo::MosaicInfo info = algo::mosaicInfo(params_, lib_ ? lib_->count() : 0);

    const QString src = srcImage_.isNull()
        ? QStringLiteral("—")
        : QStringLiteral("%1 × %2")
              .arg(fmtLen(srcImage_.width()), fmtLen(srcImage_.height()));

    // 原版「List」行报的是「多少张横/方图 + 多少张竖图」，用来判断该选什么样式
    int land = 0, port = 0;
    if (lib_) {
        for (const algo::MosaicTileSource &t : lib_->tiles()) {
            if (t.image.width() >= t.image.height())
                ++land;
            else
                ++port;
        }
    }
    const QString tiles = lib_ && lib_->count() > 0
        ? MosaicPage::tr("横/方 %1 + 竖 %2%3")
              .arg(land)
              .arg(port)
              .arg(lib_->skipped().isEmpty()
                       ? QString()
                       : MosaicPage::tr("（跳过 %1）").arg(lib_->skipped().size()))
        : MosaicPage::tr("未载入");

    // 边框尺寸：按像素存，显示时换算
    const int borderPx = int(std::lround(
        params_.borderSize * (params_.borderUnit == algo::LenUnit::Pixel
                                  ? 1.0
                                  : (params_.borderUnit == algo::LenUnit::Cm
                                         ? params_.resolution / 2.54
                                         : params_.resolution))));

    // 蒙板模式：原版手册说「Mosaic Information will show only some of the usual
    // information」—— 行列/镶元尺寸/细分都没有意义，换成色块数与蒙板尺寸。
    if (params_.sizeUnit == algo::LenUnit::MaskFile) {
        const QString html = MosaicPage::tr(
            "<table cellspacing='0' cellpadding='0'>"
            "<tr><td>蒙板尺寸&nbsp;&nbsp;</td><td>%1 × %2</td>"
            "<td width='26'></td><td>色&nbsp;&nbsp;&nbsp;&nbsp;块&nbsp;&nbsp;</td><td>%3 块</td></tr>"
            "<tr><td>原始图片&nbsp;&nbsp;</td><td>%4</td>"
            "<td></td><td>马赛克图&nbsp;&nbsp;</td><td>%5 × %6</td></tr>"
            "<tr><td>最大色块&nbsp;&nbsp;</td><td>%7 × %8</td>"
            "<td></td><td>文件尺寸&nbsp;&nbsp;</td><td>约 %9 MB</td></tr>"
            "<tr><td>边框尺寸&nbsp;&nbsp;</td><td>%10</td>"
            "<td></td><td>列表类型&nbsp;&nbsp;</td><td>%11</td></tr>"
            "<tr><td>模&nbsp;&nbsp;&nbsp;&nbsp;式&nbsp;&nbsp;</td><td>蒙板（不规则）</td>"
            "<td></td><td>白/黑规则</td><td>白=背景，黑=并入最近块</td></tr>"
            "</table>")
            .arg(params_.maskSize.width()).arg(params_.maskSize.height())
            .arg(params_.maskRegions)
            .arg(src)
            .arg(info.outputSize.width()).arg(info.outputSize.height())
            .arg(params_.maskMaxRegion.width()).arg(params_.maskMaxRegion.height())
            .arg(info.fileSizeMB, 0, 'f', 1)
            .arg(borderPx > 0 ? fmtLen(borderPx) : QStringLiteral("0"))
            .arg(tiles);
        infoLabel_->setText(html);
        return;
    }

    // 「只有 1 行或 1 列」是个高频误操作（镶元用了绝对单位且比画布还大）——成品与源图几乎一样，
    // 看起来就像「没生成」。这里把它标成警告色，用户不用点「生成马赛克」就能发现。
    const bool tooFewCells = (info.cols <= 1 || info.rows <= 1);
    const QString baseCountHtml = tooFewCells
        ? QStringLiteral("<span style='color:%1;'><b>%2</b></span>")
              .arg(QColor(Theme::kWarning).name())
              .arg(MosaicPage::tr("%1 块").arg(info.cols * info.rows))
        : MosaicPage::tr("%1 块").arg(info.cols * info.rows);

    // 花式（N横 M竖）：竖版排成竖直条带，块数不是 cols × rows（右边/下边还有收边块），
    // 硬写 cols × rows 会跟下面「镶元合计」对不上。
    // 参考软件那行写「51 × 38 = 1996 块」，1996 也是它的**实际**块数。
    const QString styleCell = algo::patternIsParquet(params_.pattern)
        ? MosaicPage::tr("%1 · %2 块").arg(info.patternName).arg(info.baseCells)
        : QStringLiteral("%1 · %2 × %3 = %4")
              .arg(info.patternName).arg(info.cols).arg(info.rows).arg(baseCountHtml);

    // 两列 × 5 行，条目对齐原版「马赛克图信息」面板
    const QString html = MosaicPage::tr(
        "<table cellspacing='0' cellpadding='0'>"
        "<tr><td>上限尺寸&nbsp;&nbsp;</td><td>%1 × %2</td>"
        "<td width='26'></td><td>镶元尺寸&nbsp;&nbsp;</td><td>%3 × %4</td></tr>"
        "<tr><td>原始图片&nbsp;&nbsp;</td><td>%5</td>"
        "<td></td><td>镶元样式&nbsp;&nbsp;</td><td>%6</td></tr>"
        "<tr><td>马赛克图&nbsp;&nbsp;</td><td>%7 × %8</td>"
        "<td></td><td>镶元合计&nbsp;&nbsp;</td><td>%9 + %10½ + %11¼ = %12 块</td></tr>"
        "<tr><td>文件尺寸&nbsp;&nbsp;</td><td>约 %13 MB</td>"
        "<td></td><td>列表类型&nbsp;&nbsp;</td><td>列表：%14</td></tr>"
        "<tr><td>边框尺寸&nbsp;&nbsp;</td><td>%15</td>"
        "<td></td><td>分&nbsp;&nbsp;辨&nbsp;&nbsp;率</td><td>%16 %17</td></tr>"
        "</table>")
        .arg(fmtLen(info.limitSize.width()), fmtLen(info.limitSize.height()))
        .arg(fmtLen(info.tileSize.width()), fmtLen(info.tileSize.height()))
        .arg(src)
        .arg(styleCell)
        .arg(fmtLen(info.outputSize.width()), fmtLen(info.outputSize.height()))
        .arg(info.baseCells).arg(info.halfCells).arg(info.quarterCells).arg(info.totalCells)
        .arg(info.fileSizeMB, 0, 'f', 1)
        .arg(tiles)
        .arg(borderPx > 0 ? fmtLen(borderPx) : QStringLiteral("0"))
        .arg(params_.resolution)
        .arg(params_.resUnit == algo::ResUnit::Ppi ? QStringLiteral("PPI")
                                                   : QStringLiteral("DPI"));
    infoLabel_->setText(html);
}

// ---------------------------------------------------------------- 素材库

void MosaicPage::pickTileFolder()
{
    const QString start = tileDir_.isEmpty() ? QDir::homePath() : tileDir_;
    const QString dir = QFileDialog::getExistingDirectory(
        this, MosaicPage::tr("选择素材照片目录"), start);
    if (!dir.isEmpty())
        setTileFolder(dir);
}

void MosaicPage::setTileFolder(const QString &dir)
{
    tileDir_ = dir;
    ui::syncDirButton(tileDirBtn_, dir, MosaicPage::tr("镶元图片文件夹"),
                      MosaicPage::tr("选择镶元图片文件夹"));
    saveSettings();

    lib_.clear();
    libTileSize_ = QSize();
    updateInfo();
    libWake_ = true;         // 主动选目录 = 明确要载它
    startLibraryLoad();
}

// 镶元像素尺寸没变就不重新载入 —— 载入上千张图是有成本的。
// 判据用 tilePixelSizeLimit()（只看画布 / 分辨率 / 镶元尺寸 / 样式），
// 与源图宽高比无关 —— 否则换一张方向不同的源图就要把整个素材库重载一遍。
void MosaicPage::ensureLibrary()
{
    if (tileDir_.isEmpty())
        return;
    // 「启动后一点马赛克拼图，预览行就有条进度条在跑」是用户报的问题：页面构造末尾那次
    // applyParamsFromUi() 会按记住的素材目录直接扫一遍盘，人还没动手就先忙起来了。
    // 素材库改成**用户真的要用**才载 —— 选源图 / 选素材目录 / 开实时预览 / 点「生成马赛克」
    // 都会走 wakeLibrary()；参数面板与「列表：未载入」的信息照常见。
    if (!libWake_)
        return;
    const QSize need = params_.tilePixelSizeLimit();
    if (lib_ && lib_->count() > 0 && libTileSize_ == need
        && lib_->folder() == QDir(tileDir_).absolutePath())
        return;
    startLibraryLoad();
}

void MosaicPage::wakeLibrary()
{
    libWake_ = true;
    ensureLibrary();
}

void MosaicPage::startLibraryLoad()
{
    if (tileDir_.isEmpty())
        return;
    // 同一时刻只跑一个载库任务，后来的请求排队（见头文件里 libLoading_ 的说明）
    if (libLoading_) {
        libReloadPending_ = true;
        return;
    }
    libLoading_ = true;

    // 「进程数」= 原版的并行执行设置：0 表示交回全局线程池按核心数跑
    const int threads = params_.threadCount;
    QThreadPool *pool = QThreadPool::globalInstance();
    if (threads > 0)
        pool->setMaxThreadCount(qMax(1, threads));
    else
        pool->setMaxThreadCount(QThread::idealThreadCount());

    const QString dir = tileDir_;
    const QSize need = params_.tilePixelSizeLimit();
    const algo::TileDirMode mode = params_.tileDirMode;
    const QStringList excl = params_.excludeDirs;

    // 「载入镶元列表」：只保留列表里记录过的素材。清单在 UI 线程读好再带进后台任务。
    QStringList keep;
    if (params_.tileListLoad) {
        QFile f(dir + QStringLiteral("/镶元列表.txt"));
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream ts(&f);
            ts.setEncoding(QStringConverter::Utf8);
            while (!ts.atEnd()) {
                const QString line = ts.readLine().trimmed();
                if (!line.isEmpty() && !line.startsWith(QLatin1Char('#')))
                    keep << line;
            }
        }
    }

    libCancel_ = QSharedPointer<std::atomic_bool>::create(false);
    const auto flag = libCancel_;

    setBusy(true);
    // 载库进度是**可知**的：loadFromFolder 每 100ms 回报一次「已解码 / 总数」。
    // 以前这里写死 setRange(0, 0) 走忙碌条，看上去永远在跑却没有进度可言。
    progress_->setRange(0, 100);
    progress_->setValue(0);
    const auto pv = progressVal_;
    pv->store(0);
    canvasBar_->setInfo(MosaicPage::tr("正在载入素材库「%1」…")
                            .arg(QFileInfo(tileDir_).fileName()));

    const int tileLimit = libraryTileLimit(need);
    libWatcher_->setFuture(QtConcurrent::run([dir, need, keep, flag, mode, excl, tileLimit, pv]() {
        auto lib = QSharedPointer<algo::MosaicLibrary>::create();
        lib->loadFromFolder(dir, need, tileLimit,
                            [pv](int done, int total) {
                                pv->store(total > 0 ? done * 100 / total : 0);
                                return true;
                            },
                            [flag] { return flag->load(); }, mode, excl);
        if (!keep.isEmpty())
            lib->filterByPaths(keep);
        return lib;
    }));
}

void MosaicPage::onLibraryLoaded()
{
    libLoading_ = false;
    const QFuture<QSharedPointer<algo::MosaicLibrary>> libFut = libWatcher_->future();
    const QSharedPointer<algo::MosaicLibrary> lib =
        libFut.resultCount() > 0 ? libFut.result() : QSharedPointer<algo::MosaicLibrary>();
    const bool cancelled = libCancel_ && libCancel_->load();

    if (!cancelled) {
        if (lib && lib->count() > 0) {
            lib_ = lib;
            libTileSize_ = params_.tilePixelSizeLimit();
        } else {
            lib_.clear();
            libTileSize_ = QSize();
            QMessageBox::warning(this, MosaicPage::tr("素材库"),
                                 MosaicPage::tr("「%1」里没有找到可用的图片。")
                                     .arg(QFileInfo(tileDir_).fileName()));
            tileDir_.clear();
            ui::syncDirButton(tileDirBtn_, QString(), MosaicPage::tr("镶元图片文件夹"),
                              MosaicPage::tr("选择镶元图片文件夹"));
            saveSettings();
        }
    }

    setBusy(false);
    updateInfo();

    if (libReloadPending_) {
        libReloadPending_ = false;
        startLibraryLoad();
        return;
    }
    // 载库是被「点生成」催起来的 → 库一好就把那一次补跑掉，不用用户再点一遍
    if (buildAfterLib_) {
        buildAfterLib_ = false;
        if (!cancelled && lib_ && lib_->count() > 0) {
            startBuild(/*full=*/true);
            return;
        }
        saveAfterBuild_ = false;
    }
    if (!cancelled && lib_ && lib_->count() > 0) {
        // 载库期间「正在载入素材库…」那句话不能留在信息行上（用户会以为还在跑）
        if (srcImage_.isNull()) {
            canvasBar_->setInfo(MosaicPage::tr("素材库已载入（%1 张）· 在左侧选一张源图")
                                    .arg(lib_->count()));
        } else if (result_.isNull()) {
            canvasBar_->setInfo(MosaicPage::tr("%1   ·   源图 %2 × %3 px   ·   尚未生成")
                                    .arg(QFileInfo(curPath_).fileName())
                                    .arg(srcImage_.width())
                                    .arg(srcImage_.height()));
        }
        schedulePreview();
    }
}

// ---------------------------------------------------------------- 生成

void MosaicPage::startBuild(bool full)
{
    if (srcImage_.isNull() || !lib_ || lib_->count() == 0) {
        updateInfo();
        return;
    }
    // 全尺寸任务在跑时不再打断它；预览任务可以让位给新的预览
    if (building_) {
        if (fullBuild_ || !full)
            return;
        if (cancel_)
            cancel_->store(true);
    }

    // 全尺寸生成前先按「内存上限」拦一道（原版同名参数就是干这个的）
    if (full) {
        const QSize out = params_.outputSize();
        const double needMB = double(out.width()) * out.height() * 4.0 / (1024.0 * 1024.0);
        if (needMB > params_.memoryMaxMB) {
            QMessageBox::warning(this, MosaicPage::tr("生成马赛克"),
                                 MosaicPage::tr("成品位图约需 %1 MB，超过「性能与高级」里的"
                                                "内存上限 %2 MB。\n"
                                                "请降低分辨率或画布尺寸，或调高内存上限。")
                                     .arg(needMB, 0, 'f', 0)
                                     .arg(params_.memoryMaxMB));
            return;
        }
    }

    // 排不下时（只有 1 行或 1 列）成品与源图几乎一模一样，用户会以为「点了生成没反应」—— 先问一句。
    // 典型成因：「镶元尺寸」用了绝对单位（厘米/英寸）而数值比画布还大，比如 40 厘米 > 29 厘米画布。
    // 判据用 cols/rows 而不是 totalCells：1 × N 的成品只是把源图切成几条，同样不是马赛克。
    if (full) {
        const algo::MosaicInfo info = algo::mosaicInfo(params_, lib_->count());
        if (info.cols <= 1 || info.rows <= 1) {
            // ⚠️ fmtLen() 自带单位（像素/英寸/厘米/块）—— 后面不要再补「像素」，否则会重复。
            const QString tile = QStringLiteral("%1 × %2").arg(fmtLen(info.tileSize.width()),
                                                               fmtLen(info.tileSize.height()));
            const QString canvas = QStringLiteral("%1 × %2").arg(fmtLen(info.outputSize.width()),
                                                                 fmtLen(info.outputSize.height()));
            QString why;
            if (info.cols <= 1 && info.rows <= 1) {
                why = MosaicPage::tr("单块镶元 %1 已经不小于整张画布 %2 —— 「镶元尺寸」比画布还大。")
                          .arg(tile, canvas);
            } else {
                why = MosaicPage::tr("单块镶元 %1，画布 %2 —— 只排得下 %3 列 × %4 行。")
                          .arg(tile, canvas)
                          .arg(info.cols)
                          .arg(info.rows);
            }
            const auto answer = QMessageBox::question(
                this, MosaicPage::tr("生成马赛克"),
                MosaicPage::tr("当前参数只会排出 %1 × %2 = %3 块镶元，成品和源图几乎一模一样"
                               "（看起来像「没生成」）。\n\n%4\n\n"
                               "建议：把「画布与镶元 → 镶元尺寸」的单位改成「块镶元 x 行」，"
                               "或把数值调小。\n\n仍要生成吗？")
                    .arg(info.cols)
                    .arg(info.rows)
                    .arg(info.totalCells)
                    .arg(why),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes) {
                saveAfterBuild_ = false;
                updateInfo();
                return;
            }
        }
    }

    cancel_ = QSharedPointer<std::atomic_bool>::create(false);
    const auto flag = cancel_;
    const auto pv = progressVal_;
    pv->store(0);

    const QImage src = srcImage_;
    const algo::MosaicParams p = full ? params_ : previewParams();
    buildParams_ = p;   // 跑完（成功）后提交给 builtParams_，供「布局框架」换算
    const QSharedPointer<algo::MosaicLibrary> lib = lib_;
    // 蒙板模式：把蒙板图一起带进后台线程（QImage 隐式共享，只读无竞争）
    const QImage maskImg = (p.sizeUnit == algo::LenUnit::MaskFile) ? maskImage_ : QImage();

    building_ = true;
    fullBuild_ = full;
    timer_.start();
    setBusy(true);
    progress_->setRange(0, 100);

    // 后台线程只写原子进度，界面靠 pollTimer_ 读回来
    buildFuture_ = QtConcurrent::run([src, p, lib, flag, pv, maskImg]() {
        auto onProgress = [pv](int done, int total) {
            pv->store(total > 0 ? done * 100 / total : 0);
            return true;
        };
        return algo::buildMosaic(src, *lib, p, onProgress, [flag] { return flag->load(); },
                                 maskImg);
    });
    buildWatcher_->setFuture(buildFuture_);
}

void MosaicPage::onBuildFinished()
{
    // 迟到的旧任务通知：watcher 已经被换成新任务，此刻读 result() 会阻塞 UI 线程等新任务，
    // 直接跳过（新任务跑完还会再发一次 finished）。
    if (!buildFuture_.isFinished())
        return;

    const bool wasFull = fullBuild_;
    building_ = false;
    fullBuild_ = false;

    // QtConcurrent::run 的 future 不可取消，正常都会带一个结果回来；
    // 只有线程池已在关闭（退出程序时）才可能一个结果都没有。
    algo::MosaicResult res;
    if (buildFuture_.resultCount() > 0)
        res = buildFuture_.result();
    const qint64 ms = timer_.elapsed();
    const bool cancelled = cancel_ && cancel_->load();

    if (cancelled) {
        canvasBar_->setInfo(MosaicPage::tr("已停止生成"));
    } else if (!res.image.isNull()) {
        result_ = res.image;
        resultIsFull_ = wasFull;
        builtParams_ = buildParams_;   // 框架要按「生成这张图的那份参数」算
        placements_ = res.placements;   // 附加产物（独立镶元 / 镶元列表 / 网页）要用
        canvas_->setImage(result_);
        refreshOverlay();
        const int used = res.usedTiles;
        const int total = lib_ ? lib_->count() : 0;
        canvasBar_->setInfo(MosaicPage::tr("%1   ·   %2 %3 × %4 px   ·   %5 块   ·   "
                                           "用到素材 %6 / %7 张   ·   %8 ms")
                                .arg(QFileInfo(curPath_).fileName())
                                .arg(wasFull ? MosaicPage::tr("马赛克") : MosaicPage::tr("预览"))
                                .arg(result_.width())
                                .arg(result_.height())
                                .arg(res.cells)
                                .arg(used)
                                .arg(total)
                                .arg(ms));
    } else if (!res.error.isEmpty()) {
        canvasBar_->setInfo(MosaicPage::tr("生成失败：%1").arg(res.error));
    }

    setBusy(false);
    updateInfo();

    if (saveAfterBuild_ && !cancelled && !res.image.isNull()) {
        saveAfterBuild_ = false;
        onSaveResult();
        return;
    }
    saveAfterBuild_ = false;
}

// 点「生成马赛克」/「保存结果」时素材库还没载好（进模块不再自动扫描）：
// 目录是记住的 → 先补载，载完自动把这一次跑掉，不用用户再点一遍。
// 返回 false 表示催不动（压根没选过素材目录），调用方该给提示。
bool MosaicPage::buildAfterLibraryLoad(bool thenSave)
{
    if (tileDir_.isEmpty())
        return false;
    buildAfterLib_ = true;
    saveAfterBuild_ = thenSave;
    wakeLibrary();
    return true;
}

void MosaicPage::onRun()
{
    if (srcImage_.isNull()) {
        QMessageBox::information(this, MosaicPage::tr("生成马赛克"),
                                 MosaicPage::tr("请先在左侧目录树里选一张源图。"));
        return;
    }
    if (!lib_ || lib_->count() == 0) {
        if (buildAfterLibraryLoad(/*thenSave=*/false)) {
            canvasBar_->setInfo(MosaicPage::tr("正在载入素材库，完成后自动开始生成…"));
            return;
        }
        QMessageBox::information(this, MosaicPage::tr("生成马赛克"),
                                 MosaicPage::tr("请先在「画布与镶元」里选择素材照片目录。"));
        return;
    }
    if (building_ && fullBuild_)
        return;
    saveAfterBuild_ = false;
    startBuild(/*full=*/true);
}

void MosaicPage::onSaveResult()
{
    if (srcImage_.isNull())
        return;
    // 当前结果只是预览（或还没有结果）→ 先做一次全尺寸生成，完成后再回来保存
    if (!resultIsFull_ || result_.isNull()) {
        if (building_ && fullBuild_) {
            saveAfterBuild_ = true;   // 全尺寸正在跑，跑完接着存，别再起一个
            return;
        }
        if (srcImage_.isNull()) {
            QMessageBox::information(this, MosaicPage::tr("保存结果"),
                                     MosaicPage::tr("请先选好源图。"));
            return;
        }
        if (!lib_ || lib_->count() == 0) {
            if (buildAfterLibraryLoad(/*thenSave=*/true)) {
                canvasBar_->setInfo(MosaicPage::tr("正在载入素材库，完成后自动全尺寸生成并保存…"));
                return;
            }
            QMessageBox::information(this, MosaicPage::tr("保存结果"),
                                     MosaicPage::tr("请先选好源图与素材目录。"));
            return;
        }
        saveAfterBuild_ = true;
        startBuild(/*full=*/true);
        return;
    }
    doSave();
}

void MosaicPage::setBusy(bool busy)
{
    // 单张动作（生成 / 保存 / 参数重置）+ 目录树 + 进度条由基类一起管，
    // 这里只补本模块特有的两件事：进度轮询定时器、保存按钮的可用性判据。
    setBatchRunning(busy);
    if (busy)
        pollTimer_->start();
    else
        pollTimer_->stop();
    saveBtn_->setEnabled(!busy && !result_.isNull() && !srcImage_.isNull());
}

// ---------------------------------------------------------------- 输出

int MosaicPage::outMode() const
{
    return outMode_ ? outMode_->currentIndex() : 0;
}

// 目录按钮的文字 / 可用性随输出方式变：只有「指定路径」需要选目录（口径同批量压缩页）。
void MosaicPage::refreshOutDirButton()
{
    const bool pick = outMode() == 1;
    outDirBtn_->setEnabled(pick);
    if (pick)
        ui::syncDirButton(outDirBtn_, outDir_, MosaicPage::tr("输出目录"),
                          MosaicPage::tr("输出目录：马赛克输出"));
    else
        ui::syncDirButton(outDirBtn_, QString(), MosaicPage::tr("输出目录"),
                          MosaicPage::tr("源目录"));
}

QString MosaicPage::outputDir() const
{
    // 「原路径重命名」：源图所在目录（口径同批量压缩页）
    if (outMode() == 0) {
        const QString base = curPath_.isEmpty() ? files_->currentFolder() : curPath_;
        return base.isEmpty() ? QDir::currentPath() : QFileInfo(base).absolutePath();
    }
    QString base = ui::defaultOutputDir(outDir_, curPath_, MosaicPage::tr("马赛克输出"));
    if (curPath_.isEmpty())
        return base;
    const QString stem = QFileInfo(curPath_).completeBaseName();
    if (params_.subdir == algo::SubdirMode::Create) {
        base += QLatin1Char('/') + stem;
    } else if (params_.subdir == algo::SubdirMode::New) {
        // 「每次新建」：同名子目录已存在就往后找，绝不覆盖上一次的成品
        QString dir = base + QLatin1Char('/') + stem;
        for (int n = 2; n < 1000 && QDir(dir).exists(); ++n)
            dir = base + QLatin1Char('/') + stem + QStringLiteral("_%1").arg(n);
        base = dir;
    }
    return base;
}

QString MosaicPage::outputPath() const
{
    const QString stem = curPath_.isEmpty()
        ? QStringLiteral("mosaic")
        : QFileInfo(curPath_).completeBaseName();
    const QString suf = suffix_->text().isEmpty() ? MosaicPage::tr("_马赛克") : suffix_->text();
    const auto fmt = algo::OutFileFormat(fileFormat_->currentData().toInt());
    const QString dir = outputDir();
    QString path = dir + QLatin1Char('/') + stem + suf
                   + QLatin1Char('.') + algo::outFormatSuffix(fmt);

    // 「新建文件」：同名时自动加序号，绝不覆盖已有成品
    if (params_.fileNameMode == algo::FileNameMode::New && QFileInfo::exists(path)) {
        for (int n = 2; n < 1000; ++n) {
            const QString cand = dir + QLatin1Char('/')
                                 + QStringLiteral("%1%2_%3.%4")
                                       .arg(stem, suf)
                                       .arg(n)
                                       .arg(algo::outFormatSuffix(fmt));
            if (!QFileInfo::exists(cand)) {
                path = cand;
                break;
            }
        }
    }
    return path;
}

// 按 excludeDirs_ 刷新「排除目录…」按钮的文案与提示
// （排除目录既可被按钮改动，也会被「参数重置 / 载入预设」通过 ParamBinder 回写）
void MosaicPage::syncExcludeDirsButton()
{
    if (!excludeDirBtn_)
        return;
    excludeDirBtn_->setText(excludeDirs_.isEmpty()
                                ? MosaicPage::tr("排除目录…")
                                : MosaicPage::tr("排除目录（%1）").arg(excludeDirs_.size()));
    excludeDirBtn_->setToolTip(excludeDirs_.isEmpty()
                                   ? MosaicPage::tr("要跳过的子目录（可多选）。"
                                                    "只有「目录模式 = 排除指定」时才生效")
                                   : excludeDirs_.join(QLatin1Char('\n')));
}

void MosaicPage::setOutDir(const QString &dir)
{
    outDir_ = dir;
    refreshOutDirButton();
    updateOutputHint();
    saveSettings();
}

bool MosaicPage::doSave()
{
    const auto fmt = algo::OutFileFormat(fileFormat_->currentData().toInt());
    if (!algo::canSaveSuffix(algo::outFormatSuffix(fmt))) {
        QMessageBox::warning(this, MosaicPage::tr("保存失败"),
                             MosaicPage::tr("本机没有能写出 %1 的图像插件。\n"
                                            "请把「文件格式」改成 JPEG / PNG / BMP。")
                                 .arg(algo::outFormatName(fmt)));
        return false;
    }

    const QString path = outputPath();
    const QString dir = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(dir)) {
        QMessageBox::warning(this, MosaicPage::tr("保存失败"),
                             MosaicPage::tr("无法创建输出目录：%1").arg(dir));
        return false;
    }
    if (!algo::saveImage(result_, path, algo::outFormatQuality(fmt))) {
        QMessageBox::warning(this, MosaicPage::tr("保存失败"),
                             MosaicPage::tr("无法写入：%1").arg(path));
        return false;
    }
    lastSavedPath_ = path;

    // ---- 附加产物（对齐原版的 Output Options）----
    QStringList extras;
    if (params_.individualTiles) {
        const QString s = saveIndividualTiles(dir);
        if (!s.isEmpty())
            extras << s;
    }
    if (params_.splitMosaic) {
        const QString s = saveSplitPieces(dir);
        if (!s.isEmpty())
            extras << s;
    }
    if (params_.createMaskFile) {
        const QString s = saveMaskFile(dir);
        if (!s.isEmpty())
            extras << s;
    }
    if (params_.tileListSave)
        writeTileList();

    files_->setStatusColor(curPath_, QColor(Theme::kSuccess));
    QString info = MosaicPage::tr("已保存 %1（%2 × %3 px，%4）")
                       .arg(QFileInfo(path).fileName())
                       .arg(result_.width())
                       .arg(result_.height())
                       .arg(util::humanSize(QFileInfo(path).size()));
    if (!extras.isEmpty())
        info += MosaicPage::tr("   ·   另加 ") + extras.join(MosaicPage::tr("、"));
    canvasBar_->setInfo(info);

    // 结束动作（原版 Advanced.Options.FinalAction）
    if (params_.finalAction != algo::FinalAction::Nothing) {
        bool open = params_.finalAction == algo::FinalAction::OpenFolder;
        if (params_.finalAction == algo::FinalAction::Ask) {
            open = QMessageBox::question(this, MosaicPage::tr("马赛克完成"),
                                         MosaicPage::tr("完成！要打开目标文件夹吗？"))
                   == QMessageBox::Yes;
        }
        if (open)
            QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    }
    return true;
}

// 把成品按行列切成多张小图（原版 Split Mosaic：保存前询问分割参数）
QString MosaicPage::saveSplitPieces(const QString &dir)
{
    const int W = qMax(1, result_.width());
    const int H = qMax(1, result_.height());
    const auto unit = algo::SplitUnit(splitUnit_->currentData().toInt());

    // 先按「输出 → 附加产物」里的分割口径算行列数（原版手册：宽高可用
    // 像素 / 镶元数 / 行列数三种口径指定）；两者都为 0 时才退回交互式询问。
    int n = 0;   // 列数
    int m = 0;   // 行数
    int wv = splitW_->value();
    int hv = splitH_->value();

    if (unit == algo::SplitUnit::ColumnsRows) {
        n = wv;
        m = hv;
    } else {
        int pw = 0;   // 每片的像素宽
        int ph = 0;   // 每片的像素高
        if (unit == algo::SplitUnit::Pixel) {
            pw = wv;
            ph = hv;
        } else {
            const QSize t = params_.tilePixelSize();
            pw = wv * qMax(1, t.width());
            ph = hv * qMax(1, t.height());
        }
        if (pw > 0 || ph > 0) {
            // 只填了一个时，另一个按成品宽高比推算（原版手册：
            // 「When inserting one of the Width (or Height) values then the other
            //   values of the column are automatically updated」）
            if (pw <= 0)
                pw = qMax(1, int(std::lround(double(ph) * W / double(H))));
            if (ph <= 0)
                ph = qMax(1, int(std::lround(double(pw) * H / double(W))));
            n = qMax(1, int(std::ceil(double(W) / double(pw))));
            m = qMax(1, int(std::ceil(double(H) / double(ph))));
        }
    }

    if (n <= 0 || m <= 0) {
        // 没在界面上指定 → 沿用原来的交互式询问
        bool ok = true;
        n = QInputDialog::getInt(this, MosaicPage::tr("分割马赛克图"),
                                 MosaicPage::tr("切成几列？"), 2, 1, 40, 1, &ok);
        if (!ok)
            return QString();
        m = QInputDialog::getInt(this, MosaicPage::tr("分割马赛克图"),
                                 MosaicPage::tr("切成几行？"), 2, 1, 40, 1, &ok);
        if (!ok)
            return QString();
    }
    n = qBound(1, n, 200);
    m = qBound(1, m, 200);

    const auto fmt = algo::OutFileFormat(fileFormat_->currentData().toInt());
    const QString sfx = algo::outFormatSuffix(fmt);
    const int quality = algo::outFormatQuality(fmt);
    const QString base = QFileInfo(lastSavedPath_).completeBaseName();
    for (int r = 0; r < m; ++r) {
        const int y0 = r * result_.height() / m;
        const int y1 = (r + 1) * result_.height() / m;
        for (int c = 0; c < n; ++c) {
            const int x0 = c * result_.width() / n;
            const int x1 = (c + 1) * result_.width() / n;
            const QRect part(x0, y0, qMax(1, x1 - x0), qMax(1, y1 - y0));
            const QString p = QStringLiteral("%1/%2_%3x%4.%5")
                                  .arg(dir, base)
                                  .arg(r + 1, 2, 10, QChar('0'))
                                  .arg(c + 1, 2, 10, QChar('0'))
                                  .arg(sfx);
            algo::saveImage(result_.copy(part), p, quality);
        }
    }
    return MosaicPage::tr("分割 %1×%2").arg(n).arg(m);
}

// 把本次用到的素材各复制一份到「镶元」子目录
QString MosaicPage::saveIndividualTiles(const QString &dir)
{
    if (!lib_ || placements_.isEmpty())
        return QString();
    const QString sub = dir + QStringLiteral("/镶元");
    if (!QDir().mkpath(sub))
        return QString();
    QSet<int> used;
    for (const algo::MosaicPlacement &pl : placements_)
        if (pl.tile >= 0)
            used.insert(pl.tile);
    int n = 0;
    for (int t : used) {
        const QString src = lib_->tiles()[t].path;
        if (QFile::copy(src, sub + QLatin1Char('/') + QFileInfo(src).fileName()))
            ++n;
    }
    return MosaicPage::tr("独立镶元 %1 张").arg(n);
}

QString MosaicPage::saveMaskFile(const QString &dir)
{
    const QImage mask = algo::buildMaskImage(algo::MosaicResult{result_, placements_, 0, 0, {}},
                                             params_);
    if (mask.isNull())
        return QString();
    const QString base = QFileInfo(lastSavedPath_).completeBaseName();
    const QString p = dir + QLatin1Char('/') + base + QStringLiteral("_蒙板.png");
    return algo::saveImage(mask, p, -1) ? MosaicPage::tr("蒙板") : QString();
}

// 把本次用到的素材清单写进素材目录，下次可以只按这份清单出图
void MosaicPage::writeTileList()
{
    if (tileDir_.isEmpty() || !lib_)
        return;
    QFile f(tileDir_ + QStringLiteral("/镶元列表.txt"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return;
    QTextStream ts(&f);
    ts.setEncoding(QStringConverter::Utf8);
    ts << MosaicPage::tr("# 镶元列表 —— 每行一张素材的完整路径\n");
    QSet<int> used;
    for (const algo::MosaicPlacement &pl : placements_)
        if (pl.tile >= 0)
            used.insert(pl.tile);
    for (int t : used)
        ts << lib_->tiles()[t].path << QLatin1Char('\n');
}

// ---------------------------------------------------------------- 设置
//
// 参数存进软件运行目录下的 config/mosaic.ini；参数预设（整套参数的快照）属于用户数据，
// 存进 data/mosaic/presets/user/<名字>.ini。都不再写注册表。
// 绑定表与出厂默认值都在 buildParamPages() 里登记给 ParamBinder。

// 把一份参数快照写回界面。调用方不必自己管 loading_ —— ParamBinder 内部有守卫。
void MosaicPage::applyState(const QHash<QString, QVariant> &state)
{
    binder_.apply(state);

    // 纸张 / 单位读完后要把预设尺寸回填到宽高，并刷新可用状态
    onPaperChanged();
    syncEnabledState();

    // 「网格」开关的控件在画布标题行（不是参数卡片），binder_ 只按值读写 showGrid_，
    // 控件状态要在这里补一刀 —— 读设置 / 载预设 / 参数重置都走 applyState。
    syncGridToggle();
    syncLiveToggle();
    refreshOverlay();
}

void MosaicPage::syncGridToggle()
{
    if (!gridToggle_ || gridToggle_->isChecked() == showGrid_)
        return;
    const QSignalBlocker block(gridToggle_);   // 别再触发一轮 refreshOverlay + save
    gridToggle_->setChecked(showGrid_);
}

void MosaicPage::syncLiveToggle()
{
    if (!liveToggle_ || liveToggle_->isChecked() == livePreview_)
        return;
    const QSignalBlocker block(liveToggle_);   // 别让回填状态顺手补起一轮预览
    liveToggle_->setChecked(livePreview_);
}

// 「输出位置与格式」卡底部的实时示例：结果写到哪里，用**具体文件名**写出来
// （口径同批量压缩页的 outputHint_）。直接读控件当前值而不是 params_ ——
// 控件信号触发时 applyParamsFromUi 可能还没把 params_ 刷新过来。
void MosaicPage::updateOutputHint()
{
    if (!outputHint_)
        return;
    const QString sfx = suffix_->text().isEmpty() ? MosaicPage::tr("_马赛克") : suffix_->text();
    outputHint_->setText(outMode() == 0
                             ? MosaicPage::tr("写在源图旁：a.jpg → a%1.jpg").arg(sfx)
                             : MosaicPage::tr("写到上面选的目录，原图不动"));
}

void MosaicPage::loadSettings()
{
    // 先读 ini（缺键回退到出厂默认值），顺带刷新 ParamBinder 内部的路径表
    QHash<QString, QVariant> state = binder_.load();

    // ---- 路径：outDir_ / tileDir_ 绑在成员上，load() 已经回填好（不存在的路径会被
    //      丢掉、保留出厂默认）；maskPath 是「文件在不在都照原样记着」的，单独取。----
    params_.maskPath = binder_.path("maskPath");

    // 「记住上次设置」关掉时，除了这个开关本身，其余一律用出厂默认值
    if (!state.value(QStringLiteral("autoSave"), true).toBool()) {
        state = binder_.defaults();
        state.insert(QStringLiteral("autoSave"), false);
    }
    applyState(state);

    // ---- 路径类的界面表现 ----
    // 旧配置迁移：outMode 键出现之前，outDir_ 非空就等于「指定路径」语义 ——
    // 别让升级把老用户的输出悄悄改到源图旁（按 ini 里有没有该键判）。
    {
        QSettings st = AppConfig::settings(binder_.module());
        if (!st.contains(QStringLiteral("outMode")) && !outDir_.isEmpty())
            outMode_->setCurrentIndex(1);
    }
    refreshOutDirButton();
    // 素材目录只回填文字，**不在这里载入** —— 交给构造函数末尾的
    // applyParamsFromUi → ensureLibrary 启动，那时各控件都已经就位。
    ui::syncDirButton(tileDirBtn_, tileDir_, MosaicPage::tr("镶元图片文件夹"),
                      MosaicPage::tr("选择镶元图片文件夹"));
    if (!params_.maskPath.isEmpty())
        loadMask();

    refreshPresets();
    updateOutputHint();
}

void MosaicPage::saveSettings()
{
    // 路径不进 defaults_，所以「参数重置」不会动它们。
    // tileDir_ / outDir_ 绑在成员上（save() 现读），只有 maskPath 还要显式同步。
    binder_.setPath("maskPath", params_.maskPath);
    binder_.save();   // 正在套用设置时自动跳过
}

// 参数重置：确认后把参数恢复为出厂默认值。
// 素材目录 / 输出目录 / 蒙板图路径是「用户选的路径」而不是参数 → 保留。
void MosaicPage::onResetParams()
{
    if (!binder_.reset(this, MosaicPage::tr("马赛克拼图"),
                       MosaicPage::tr("尺寸 / 镶元 / 变形 / 匹配 / 颜色 / 输出 / 性能等"),
                       MosaicPage::tr("素材目录、输出目录与蒙板图路径")))
        return;

    syncGridToggle();      // binder_.reset 只按值改了 showGrid_，控件要补一刀
    syncLiveToggle();      // 同上，livePreview_ 也被恢复成出厂值（关）
    applyParamsFromUi();   // 重算 + 重排预览 + 必要时重载素材库
    params()->selectFirst();
}

// ---------------------------------------------------------------- 参数预设
//
// 原版在「More Options」里有 Save Default Values 按钮，并把整套参数写进
// `AndreaMosaicSettings12x9.txt`（每张成品还能再落一份 Mosaic Settings.txt）；
// 主界面右下角还有一个「载入/保存设置」下拉，列出 9 项预设。
//
// 本项目做成两档命名预设，格式相同（[preset] 组 + 同一套键名）：
//   · **出厂预设**（只读）：<exe>/data/mosaic/presets/system/*.ini —— 复刻原版下拉里的 6 项，
//     见 kFactoryPresetSub 上方的注释与各 .ini 的文件头。
//   · **用户预设**：<exe>/data/mosaic/presets/user/<名字>.ini，可另存 / 可删。
// 下拉项的 userData 存的是**预设文件的绝对路径**（两个目录不同，不能再靠名字反推）；
// 「上次用了哪个」仍按**名字**记进 config/mosaic.ini（路径会随软件目录变）。
//
// ⚠️ 原版下拉里剩下的两项不是参数集，本项目没有做成预设：
//   · (上一张马赛克图) —— 一个动作：把上次成品的参数套回来。本项目由「记住上次设置」
//     勾上时自动完成（启动即恢复上次全部参数）。
//   · (自动保存)       —— 一个动作：把当前参数写进设置文件。本项目同样由「记住上次设置」
//     承担（改参数即存，见 wireSignals 里的 saveOnly）。
//   原版 (缺省设置) 对应的「恢复出厂默认」在本项目另有「参数重置」按钮，这里也保留成预设，
//   以便与原版下拉逐项对应。

QString MosaicPage::presetDir()
{
    const QString dir = AppConfig::moduleDataDir(QStringLiteral("mosaic"))
                        + QLatin1Char('/') + QString::fromUtf8(kUserPresetSub);
    QDir().mkpath(dir);   // 先建好，用户能在资源管理器里直接看到预设文件
    return dir;
}

// 出厂预设目录：<exe>/data/mosaic/presets/system。**不 mkpath** —— 那是构建时从 resources/
// 拷进来的只读素材，运行期凭空建一个空目录只会让人以为「出厂预设丢了」。
QString MosaicPage::factoryPresetDir()
{
    return AppConfig::moduleDataDir(QStringLiteral("mosaic"))
           + QLatin1Char('/') + QString::fromUtf8(kFactoryPresetSub);
}

QString MosaicPage::presetFile(const QString &name)
{
    return presetDir() + QLatin1Char('/') + name + QStringLiteral(".ini");
}

void MosaicPage::refreshPresets()
{
    if (!preset_)
        return;
    // 下拉里存的是路径，但「上次用的」记的是名字 —— 换台机器 / 挪个目录后路径会变。
    QString wantName = QFileInfo(preset_->currentData().toString()).completeBaseName();
    if (wantName.isEmpty()) {
        // 没选过就沿用上次用过的那个（原版的行为：上次的设置下次启动还在）
        QSettings s = AppConfig::settings(QStringLiteral("mosaic"));
        wantName = s.value(QStringLiteral("mosaic/lastPreset")).toString();
    }
    QSignalBlocker b(preset_);
    preset_->clear();
    preset_->addItem(MosaicPage::tr("（选择预设）"), QString());
    // 先列用户自己的（数量少、更常用），再列出厂预设。
    // 顺序与「手写模拟」的预设下拉一致，两个模块看起来是同一套东西。
    const QDir userDir(presetDir());
    for (const QString &f : userDir.entryList({QStringLiteral("*.ini")}, QDir::Files, QDir::Name))
        preset_->addItem(QFileInfo(f).completeBaseName(), userDir.absoluteFilePath(f));
    // 出厂预设按参考软件下拉里的原始顺序列（见 kFactoryPresetOrder）；
    // 表里没提到的文件接在后面，保证「放在 resources 里就能用」。
    const QDir factoryDir(factoryPresetDir());
    const QStringList factoryFiles =
        factoryDir.entryList({QStringLiteral("*.ini")}, QDir::Files, QDir::Name);
    QSet<QString> listed;
    for (const char *want : kFactoryPresetOrder) {
        const QString name = QString::fromUtf8(want);
        const QString f = name + QStringLiteral(".ini");
        if (!factoryFiles.contains(f))
            continue;
        listed.insert(f);
        preset_->addItem(name, factoryDir.absoluteFilePath(f));
    }
    for (const QString &f : factoryFiles) {
        if (listed.contains(f))
            continue;
        preset_->addItem(QFileInfo(f).completeBaseName(), factoryDir.absoluteFilePath(f));
    }
    // 按名字找（findData 比的是路径，用不上）
    int i = -1;
    if (!wantName.isEmpty()) {
        for (int k = 0; k < preset_->count(); ++k) {
            if (QFileInfo(preset_->itemData(k).toString()).completeBaseName() == wantName) {
                i = k;
                break;
            }
        }
    }
    preset_->setCurrentIndex(i >= 0 ? i : 0);
}

void MosaicPage::savePreset()
{
    bool ok = false;
    // 预填的初始名：当前选中的预设名（出厂预设也能「另存为」成自己的副本）
    const QString name = QInputDialog::getText(this, MosaicPage::tr("保存参数预设"),
                                               MosaicPage::tr("预设名称"),
                                               QLineEdit::Normal,
                                               QFileInfo(preset_->currentData().toString())
                                                   .completeBaseName(),
                                               &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;
    const QString safe = util::sanitizeFileName(name);
    if (safe.isEmpty()) {
        QMessageBox::warning(this, MosaicPage::tr("保存参数预设"),
                             MosaicPage::tr("预设名称不能只由非法字符组成。"));
        return;
    }

    QSettings s(presetFile(safe), QSettings::IniFormat);
    s.beginGroup(QStringLiteral("preset"));
    // binder_.current() 已含全部参数（含边框自定义色、排除目录等非控件项）
    const QHash<QString, QVariant> cur = binder_.current();
    for (auto it = cur.constBegin(); it != cur.constEnd(); ++it)
        s.setValue(it.key(), it.value());
    s.setValue(QStringLiteral("tileDir"), tileDir_);
    s.setValue(QStringLiteral("maskPath"), params_.maskPath);
    s.endGroup();
    s.sync();

    {
        QSettings ls = AppConfig::settings(QStringLiteral("mosaic"));
        ls.setValue(QStringLiteral("mosaic/lastPreset"), safe);
    }
    refreshPresets();
    const int i = preset_->findData(safe);
    if (i >= 0)
        preset_->setCurrentIndex(i);
}

void MosaicPage::loadPreset()
{
    // 下拉项的 userData 就是预设文件的绝对路径（出厂在 presets/system、用户在 presets/user）
    const QString file = preset_->currentData().toString();
    const QString name = QFileInfo(file).completeBaseName();
    if (file.isEmpty()) {
        // 占位项「（选择预设）」= 没有选中任何预设。本槽现在由下拉的 currentIndexChanged
        // 直接触发（「载入」按钮已取消），用户选回占位项是常见操作 —— 这里必须**静默返回**，
        // 弹框会变成「随便点一下就挨一句提示」。
        return;
    }
    if (!QFileInfo::exists(file)) {
        QMessageBox::warning(this, MosaicPage::tr("载入参数预设"),
                             MosaicPage::tr("预设「%1」已不存在。").arg(name));
        refreshPresets();
        return;
    }

    QSettings s(file, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("preset"));
    // 预设里没写的项回退到出厂默认值。
    // ⚠️ 先取一份键列表再插入：直接在 loaded 上迭代并 insert 会踩到 QHash 的迭代器失效。
    QHash<QString, QVariant> loaded = binder_.defaults();
    const QStringList keys = loaded.keys();
    for (const QString &k : keys) {
        if (s.contains(k))
            loaded.insert(k, s.value(k));
    }
    const QString tdir = s.value(QStringLiteral("tileDir")).toString();
    const QString mpath = s.value(QStringLiteral("maskPath")).toString();
    s.endGroup();

    // 「记住上次设置」不属于预设的语义（原版那是另一个预设项）——
    // 载入预设不该把用户特意关掉的开关又打开，故保留当前值。
    // 若放进 loaded，它会跟着 defaults_ 一起被写成 true。
    loaded.insert(QStringLiteral("autoSave"), autoSave_->isChecked());

    applyState(loaded);   // ParamBinder 内部有 loading 守卫，屏蔽期间的一切 save

    if (!tdir.isEmpty() && QFileInfo(tdir).isDir())
        setTileFolder(tdir);
    params_.maskPath = mpath;
    loadMask();
    {
        QSettings ls = AppConfig::settings(QStringLiteral("mosaic"));
        ls.setValue(QStringLiteral("mosaic/lastPreset"), name);
    }
    applyParamsFromUi();     // 顺带重算 + 重排预览 + 必要时重载素材库
    saveSettings();
}

void MosaicPage::deletePreset()
{
    const QString file = preset_->currentData().toString();
    const QString name = QFileInfo(file).completeBaseName();
    if (file.isEmpty()) {
        QMessageBox::information(this, MosaicPage::tr("删除参数预设"),
                                 MosaicPage::tr("请先在下拉框里选一个预设。"));
        return;
    }
    // 出厂预设随软件分发，不允许删 —— 按**目录**判断（不按名字，用户起个同名预设也不受影响）
    if (QFileInfo(file).absolutePath()
        == QFileInfo(factoryPresetDir()).absoluteFilePath()) {
        QMessageBox::information(this, MosaicPage::tr("删除参数预设"),
                                 MosaicPage::tr("「%1」是复刻参考软件的出厂预设，不能删除。\n"
                                                "可以用「另存为…」把它存成自己的副本再改。")
                                     .arg(name));
        return;
    }
    if (QMessageBox::question(this, MosaicPage::tr("删除参数预设"),
                              MosaicPage::tr("确定删除预设「%1」？").arg(name))
        != QMessageBox::Yes)
        return;
    QFile::remove(file);
    QSettings ls = AppConfig::settings(QStringLiteral("mosaic"));
    if (ls.value(QStringLiteral("mosaic/lastPreset")).toString() == name)
        ls.remove(QStringLiteral("mosaic/lastPreset"));
    refreshPresets();
}
