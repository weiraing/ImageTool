#include "features/improcess/ui/ImProcessPage.h"

#include "core/config/AppConfig.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include "core/util/Format.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/OutputCard.h"
#include "ui/widgets/ParamCard.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QMenu>
#include <QScrollArea>
#include <QButtonGroup>
#include <QSaveFile>
#include <QStackedWidget>
#include <QSemaphore>
#include <QSet>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QVector>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>

namespace {

constexpr int kMaxParallel = 4;

// 右侧参数控制区宽度（EditPage 同款 300：固定宽，别让队列被挤）。
constexpr int kControlWidth = 300;
// 控制区标题行高 = EditPageInternal.h 的 kMiniBarHeight（两区第一条横带等高才齐平）。
constexpr int kControlTitleHeight = 37;

constexpr int kColCheck = 0;   // 勾选列：只有勾选的行参与预览/确认（新增行默认勾选）
constexpr int kColFile = 1;
constexpr int kColCurSize = 2;
constexpr int kColCurBytes = 3;
constexpr int kColOutSize = 4;
constexpr int kColOutBytes = 5;
constexpr int kColOutFormat = 6;
constexpr int kColStatus = 7;

// 数值列按 UserRole 排序（文本「1.2 MB」字典序会乱）；文件列 UserRole = 源路径。
class RowItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        const int col = treeWidget() ? treeWidget()->sortColumn() : 0;
        if (col >= kColCurSize && col <= kColOutBytes) {
            const QVariant a = data(col, Qt::UserRole);
            const QVariant b = other.data(col, Qt::UserRole);
            if (a.isValid() && b.isValid())
                return a.toLongLong() < b.toLongLong();
        }
        return QTreeWidgetItem::operator<(other);
    }
};

QString imageSizeText(const QSize &sz)
{
    return sz.isValid() && !sz.isEmpty()
               ? QStringLiteral("%1×%2").arg(sz.width()).arg(sz.height())
               : QStringLiteral("—");
}

QString formatDisplayText(const QString &suffix)
{
    if (suffix == QLatin1String("jpg"))
        return QStringLiteral("JPEG");
    if (suffix == QLatin1String("webp"))
        return QStringLiteral("WebP");
    if (suffix == QLatin1String("png"))
        return QStringLiteral("PNG");
    return suffix.toUpper();
}

QString humanBytes(qint64 bytes)
{
    return bytes > 0 ? util::humanSize(bytes) : QStringLiteral("—");
}

} // namespace

ImProcessPage::ImProcessPage(QWidget *parent)
    : WorkbenchPage(ImProcessPage::tr("图像处理"), parent)
{
    setShellModule(binder_.module());

    // 版式（图像编辑/印章页同款三区骨架）：顶部功能标签栏 + 左队列右参数。
    // 根布局全宽出血（基类定死），标签栏插在根布局第 0 行；下方内容边距由 buildWorkArea 补回。

    buildParamPages();
    buildActions();
    buildWorkArea();
    binder_.captureDefaults();
    wireSignals();

    loadSettings();
    refreshSummary();
    updateCountLabel();
}

// 析构落在 OutputCard 完整可见处（见头文件注释）
ImProcessPage::~ImProcessPage() = default;

void ImProcessPage::loadInitialFiles(const QStringList &paths)
{
    addPaths(algo::expandImagePaths(paths));
}

// ---------------------------------------------------------------- 参数卡

void ImProcessPage::buildParamPages()
{
    // 右侧控制区（EditPage 同款配方）：固定宽 300、白底 + 左分割线、不套 Panel 盒。
    controlArea_ = new QWidget;
    controlArea_->setObjectName(QStringLiteral("ImProcessControlArea"));
    controlArea_->setFixedWidth(kControlWidth);
    auto *controlBox = new QVBoxLayout(controlArea_);
    // ⚠️ 上边距 0 + 间距 0：标题行(37)与左栏表格标题行等高，卡片顶边与队列顶边齐平。
    controlBox->setContentsMargins(12, 0, 12, 10);
    controlBox->setSpacing(0);

    controlTitle_ = new QLabel(ImProcessPage::tr("压缩"));   // 首个功能 tab 的名字
    controlTitle_->setObjectName(QStringLiteral("ImProcessControlTitle"));
    controlTitle_->setFixedHeight(kControlTitleHeight);
    controlBox->addWidget(controlTitle_);

    controlStack_ = new QStackedWidget;
    controlBox->addWidget(controlStack_, 1);

    // 卡片进页面的统一入口（EditPage 同款）：页要钉 objectName（裸 QWidget 会被全局
    // 灰底规则刷灰），卡片 (Preferred, Maximum) 不许被栈拉高。
    const auto newPage = [this](ParamCard *card) {
        auto *page = new QWidget;
        page->setObjectName(QStringLiteral("ImProcessControlPage"));
        auto *pageBox = new QVBoxLayout(page);
        pageBox->setContentsMargins(0, 0, 0, 0);
        pageBox->setSpacing(0);
        card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        pageBox->addWidget(card);
        pageBox->addStretch(1);
        controlStack_->addWidget(ui::wrapParamScroll(page));
        return page;
    };

    {
        auto *card = new ParamCard(ImProcessPage::tr("压缩算法"));

        // 四档平铺、互斥：档位自带全部编码参数，质量/颜色数不再暴露。
        // 图标上文字下沿用「编辑方法」大按钮口径；短名进卡，全称与口径进 tooltip。
        const auto makeAlgoBtn = [this](const QString &glyph, const QString &text,
                                        const QString &tip) {
            auto *b = new QToolButton;
            b->setObjectName(QStringLiteral("EditMethodBtn"));
            b->setText(text);
            b->setIcon(theme::icon(glyph, 24, QColor(theme::kText)));
            b->setIconSize(QSize(24, 24));
            b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            b->setCheckable(true);
            b->setToolTip(tip);
            b->setAccessibleName(text);
            return b;
        };
        auto *tinyBtn = makeAlgoBtn(QStringLiteral("sparkle"), ImProcessPage::tr("TinyPNG"),
                                    ImProcessPage::tr("TinyPNG 智能压缩：256 色调色板 + 误差扩散，输出 PNG"));
        auto *losslessBtn = makeAlgoBtn(QStringLiteral("image"), ImProcessPage::tr("无损"),
                                        ImProcessPage::tr("PNG 真无损重编码，颜色不变"));
        auto *webpBtn = makeAlgoBtn(QStringLiteral("convert"), QStringLiteral("WebP"),
                                    ImProcessPage::tr("WebP 有损压缩，固定质量 80"));
        auto *jpegBtn = makeAlgoBtn(QStringLiteral("save"), QStringLiteral("JPEG"),
                                    ImProcessPage::tr("JPEG 有损压缩，固定质量 85"));

        algoGroup_ = new QButtonGroup(card);
        algoGroup_->setExclusive(true);
        algoGroup_->addButton(tinyBtn, int(algo::ImCompressAlgo::TinyPng));
        algoGroup_->addButton(losslessBtn, int(algo::ImCompressAlgo::PngLossless));
        algoGroup_->addButton(webpBtn, int(algo::ImCompressAlgo::Webp));
        algoGroup_->addButton(jpegBtn, int(algo::ImCompressAlgo::Jpeg));
        tinyBtn->setChecked(true);
        card->addEvenRow({tinyBtn, losslessBtn, webpBtn, jpegBtn}, 4);

        algoHint_ = card->addHint(QString());
        algoHint_->setWordWrap(true);
        refreshAlgoHint();
        newPage(card);
    }

    {
        auto *card = new ParamCard(ImProcessPage::tr("尺寸调整"));

        // 调整方式先行：人先想「动不动尺寸、按什么动」，再填数 —— 四档互斥，未选中的输入置灰。
        sizeMode_ = card->addComboRow(ImProcessPage::tr("调整方式"),
                                      {ImProcessPage::tr("保持原尺寸"),
                                       ImProcessPage::tr("按百分比缩放"),
                                       ImProcessPage::tr("指定宽度"),
                                       ImProcessPage::tr("指定高度")});
        sizeMode_->setToolTip(ImProcessPage::tr("仅当前档可输入"));

        const auto srow = card->addSlider(ImProcessPage::tr("缩放"), 20, 200, 100,
                                          [this](int) { applyParamsFromUi(); });
        scale_ = srow.slider;
        scaleValue_ = srow.valueLabel;
        scale_->setAccessibleName(ImProcessPage::tr("缩放比例"));
        scale_->setToolTip(ImProcessPage::tr("每张各自缩放"));
        scale_->setSingleStep(5);
        scale_->setPageStep(20);
        scaleValue_->setFixedWidth(
            QFontMetrics(scaleValue_->font()).horizontalAdvance(QStringLiteral("200%")) + 2);

        const auto halves = card->addHalfRow(6);
        const auto makeSizeSpin = [](const QString &tip) {
            auto *spin = new QSpinBox;
            spin->setRange(0, 30000);
            spin->setValue(0);
            spin->setSpecialValueText(ImProcessPage::tr("—"));
            spin->setToolTip(tip);
            return spin;
        };
        halves.first->addWidget(new QLabel(ImProcessPage::tr("宽")));
        outWidth_ = makeSizeSpin(ImProcessPage::tr("统一宽，高按比例"));
        outWidth_->setAccessibleName(ImProcessPage::tr("输出宽度"));
        halves.first->addWidget(outWidth_, 1);
        halves.second->addWidget(new QLabel(ImProcessPage::tr("高")));
        outHeight_ = makeSizeSpin(ImProcessPage::tr("统一输出高度，宽度按各图比例"));
        outHeight_->setAccessibleName(ImProcessPage::tr("输出高度"));
        halves.second->addWidget(outHeight_, 1);
        outWidth_->setKeyboardTracking(false);
        outHeight_->setKeyboardTracking(false);
        newPage(card);
    }

    {
        auto *card = new ParamCard(ImProcessPage::tr("格式转换"));

        format_ = new QComboBox;
        // 下拉项带 userData=枚举值（ParamBinder 按 data 模式存取 ini）；数值保留 1/2/3 兼容旧配置，
        // 旧「保持原格式」档（0）findData 落空即落回出厂默认 JPEG。
        format_->addItem(QStringLiteral("JPEG"), int(algo::ImOutFormat::Jpeg));
        format_->addItem(QStringLiteral("PNG"), int(algo::ImOutFormat::Png));
        format_->addItem(QStringLiteral("WebP"), int(algo::ImOutFormat::Webp));
        format_->setCurrentIndex(0);   // 与默认压缩算法 TinyPNG 同步（下方 syncFormatFromAlgo 会再校准）
        format_->setAccessibleName(ImProcessPage::tr("输出格式"));
        format_->setToolTip(ImProcessPage::tr("与「压缩算法」是同一状态：换格式等于换算法"));
        ParamCard::hugContents(format_);
        {
            auto *row = card->addRowLayout(4);
            row->addWidget(new QLabel(ImProcessPage::tr("格式")));
            row->addWidget(format_);
            row->addStretch(1);
        }

        newPage(card);
    }

    {
        // 输出卡（三档方式/后缀/目录）—— 三个功能 tab 共用这一份输出设置。
        auto *card = new ParamCard(ImProcessPage::tr("输出"));
        ui::OutputSpec spec;
        spec.modeLabel = ImProcessPage::tr("输出方式");
        spec.modes = {{ImProcessPage::tr("覆盖原图片"), false},
                      {ImProcessPage::tr("原路径重命名"), false},
                      {ImProcessPage::tr("指定路径"), true}};
        spec.defaultMode = int(algo::ImOutputMode::RenameInPlace);
        spec.suffixLabel = ImProcessPage::tr("后缀");
        spec.suffixDefault = QStringLiteral("_out");
        spec.suffixAccessibleName = ImProcessPage::tr("文件名后缀");
        spec.dirAccessibleName = ImProcessPage::tr("输出目录");
        spec.dirFallbackName = ImProcessPage::tr("图像处理输出");
        spec.syncDirButton = [](QPushButton *btn, bool pick, const QString &dir) {
            if (pick)
                ui::syncDirButton(btn, dir, ImProcessPage::tr("输出"),
                                  ImProcessPage::tr("源目录/图像处理输出"));
            else
                ui::syncDirButton(btn, QString(), ImProcessPage::tr("输出"),
                                  ImProcessPage::tr("源目录"));
        };
        spec.hintText = [](int mode, const QString &sfx, bool) {
            if (mode == int(algo::ImOutputMode::Overwrite))
                return ImProcessPage::tr("直接写回源文件，不可撤销");
            if (mode == int(algo::ImOutputMode::PickDir))
                return ImProcessPage::tr("写到上面选的目录，原图不动");
            return sfx.isEmpty() ? ImProcessPage::tr("后缀为空 → 会覆盖源文件")
                                 : ImProcessPage::tr("写在源图旁：a.jpg → a%1.jpg").arg(sfx);
        };
        outCard_ = std::make_unique<ui::OutputCard>(card, spec);
        outCard_->modeCombo()->setToolTip(ImProcessPage::tr("覆盖原图不可撤销"));
        outCard_->suffixEdit()->setToolTip(ImProcessPage::tr("覆盖原图时不生效"));
        outCard_->dirButton()->setToolTip(
            ImProcessPage::tr("未选时写「图像处理输出」"));
        newPage(card);
    }

    binder_.bindValue("algo",
                      [this] { return algoGroup_->checkedId(); },
                      [this](const QVariant &v) {
                          const int id = v.toInt();
                          for (QAbstractButton *b : algoGroup_->buttons()) {
                              const bool on = algoGroup_->id(b) == id;
                              b->blockSignals(true);
                              b->setChecked(on);
                              b->blockSignals(false);
                          }
                          refreshAlgoHint();
                      });
    binder_.bind("sizeMode", sizeMode_);
    binder_.bind("scalePercent", scale_);
    binder_.bind("outWidth", outWidth_);
    binder_.bind("outHeight", outHeight_);
    binder_.bind("suffix", outCard_->suffixEdit());
    binder_.bind("outMode", outCard_->modeCombo());
    binder_.bindPath("outDir", outCard_->pickedDirPtr());
    syncFormatFromAlgo();
}

// ---------------------------------------------------------------- 操作区

void ImProcessPage::buildActions()
{
    previewBtn_ = addAction(ImProcessPage::tr("预览处理"), QStringLiteral("eye"),
                            ImProcessPage::tr("逐张试跑当前参数，尺寸/大小/格式写进表格"));
    confirmBtn_ = addAction(ImProcessPage::tr("确认处理"), QStringLiteral("check"),
                            ImProcessPage::tr("把预览结果写入输出位置（需先预览）"),
                            /*accent=*/true);
    // 本页确认钮走 barAction 描边样式（浅底蓝字）—— accentButton 配的白勾会隐身，
    // 换成「常态 accent 蓝勾 / 禁用灰勾」（accentButton 的白图标是给蓝底实心钮用的）。
    confirmBtn_->setIcon(theme::iconDual(QStringLiteral("check"), 15,
                                         QColor(theme::kAccent), QColor(theme::kTextMuted)));

    requireImagesFor({previewBtn_});
    requireReadyFor(confirmBtn_, [this] { return previewValid_; });
}

void ImProcessPage::buildWorkArea()
{
    table_ = new QTreeWidget;
    table_->setHeaderLabels({ImProcessPage::tr("勾选"), ImProcessPage::tr("文件"),
                             ImProcessPage::tr("当前尺寸"), ImProcessPage::tr("当前大小"),
                             ImProcessPage::tr("处理后尺寸"), ImProcessPage::tr("处理后大小"),
                             ImProcessPage::tr("处理后格式"), ImProcessPage::tr("状态")});
    table_->setRootIsDecorated(false);
    table_->setAlternatingRowColors(true);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setSortingEnabled(true);
    table_->sortByColumn(kColFile, Qt::AscendingOrder);
    table_->setColumnWidth(kColCheck, 44);
    table_->setColumnWidth(kColFile, 220);
    table_->setColumnWidth(kColCurSize, 90);
    table_->setColumnWidth(kColCurBytes, 80);
    table_->setColumnWidth(kColOutSize, 90);
    table_->setColumnWidth(kColOutBytes, 80);
    table_->setColumnWidth(kColOutFormat, 80);
    table_->header()->setStretchLastSection(true);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);

    // 队列工具条带（EditPage #EditMiniBar 同款：37 高、白底下边框、全宽出血）。
    // 处理进度不再设进度条 —— 逐行状态直接写进表格（待预览 → 预览中… → 已预览/失败 → 完成）。
    // ⚠️ 清空键的 accessibleName 固定「清除列表」—— 与各页文件列表共用同一契约名（actiongate 按它定位）。
    auto *queueBar = new QWidget;
    queueBar->setObjectName(QStringLiteral("ImProcessQueueBar"));
    queueBar->setFixedHeight(kControlTitleHeight);
    auto *queueRow = new QHBoxLayout(queueBar);
    queueRow->setContentsMargins(10, 5, 10, 5);
    queueRow->setSpacing(6);
    auto *queueTitle = new QLabel(ImProcessPage::tr("处理队列"));
    queueTitle->setObjectName(QStringLiteral("PanelTitle"));
    queueTitle->setFixedHeight(theme::kHeadButtonHeight);
    queueRow->addWidget(queueTitle);

    // 工具钮带语义图标（theme::icon 语义色：相框蓝/文件夹橙/垃圾桶红/扫帚红），与功能栏 tab 同配方。
    const auto makeToolBtn = [](const QString &glyph, const QString &text, const QString &tip) {
        auto *btn = new QPushButton(text);
        btn->setIcon(theme::icon(glyph, 16));
        btn->setIconSize(QSize(16, 16));
        btn->setToolTip(tip);
        btn->setAccessibleName(text);
        return btn;
    };
    addImagesBtn_ = makeToolBtn(QStringLiteral("image"), ImProcessPage::tr("添加图片"),
                                ImProcessPage::tr("加入处理队列"));
    addFolderBtn_ = makeToolBtn(QStringLiteral("folder"), ImProcessPage::tr("添加文件夹"),
                                ImProcessPage::tr("扫描一个文件夹（含子目录）里的全部图片加入队列"));
    removeBtn_ = makeToolBtn(QStringLiteral("remove"), ImProcessPage::tr("移除所选"),
                             ImProcessPage::tr("把表格里选中的行移出队列（不删文件）"));
    removeBtn_->setEnabled(false);
    clearBtn_ = makeToolBtn(QStringLiteral("clear"), ImProcessPage::tr("清空"),
                            ImProcessPage::tr("清空处理队列（不删文件）"));
    clearBtn_->setAccessibleName(ImProcessPage::tr("清除列表"));
    countLabel_ = new QLabel;
    countLabel_->setFixedHeight(theme::kHeadButtonHeight);
    queueRow->addWidget(addImagesBtn_);
    queueRow->addWidget(addFolderBtn_);
    queueRow->addWidget(removeBtn_);
    queueRow->addWidget(clearBtn_);
    queueRow->addStretch(1);
    queueRow->addWidget(countLabel_);

    // 状态文字改由主窗口标题显示，不再占一行。
    infoBar_ = new CanvasInfoBar(ImProcessPage::tr(
        "点「添加图片」或把图片 / 文件夹拖进来；配好参数后先「预览处理」再「确认处理」"), this);
    infoBar_->hide();

    // 左列：工具条带 + 表格 + 汇总信息条（间距 0，齐平；表格全宽贴边 —— 与队列条带、
    // ImageListPanel 同一出血语言，不再包一圈留白）。
    auto *left = new QWidget;
    auto *leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 0, 0);
    leftBox->setSpacing(0);
    leftBox->addWidget(queueBar);
    auto *tableWrap = new QWidget;
    auto *tableBox = new QVBoxLayout(tableWrap);
    tableBox->setContentsMargins(0, 0, 0, 0);
    tableBox->addWidget(table_);
    leftBox->addWidget(tableWrap, 1);

    // ---- 顶部功能标签栏（EditPage toolTab 同款）：tab 居左，右端「预览 / 确认」。
    // 两颗按钮经基类 addAction 建出并登记（actionButtons() 契约不变），这里放进栏内。
    toolBar_ = new QWidget;
    toolBar_->setObjectName(QStringLiteral("ImProcessToolBar"));
    auto *barRow = new QHBoxLayout(toolBar_);
    barRow->setContentsMargins(10, 8, 10, 8);   // 与 EditToolBar 逐项一致（含 QSS 的 toolTab 尺寸）
    barRow->setSpacing(6);

    const struct TabDef {
        const char *glyph;
        const char *text;
    } tabs[] = {
        {"compress", "压缩"},
        {"ruler", "尺寸调整"},
        {"convert", "格式转换"},
        {"save", "输出"},
    };
    funcGroup_ = new QButtonGroup(toolBar_);
    funcGroup_->setExclusive(true);
    int tabId = 0;
    for (const TabDef &def : tabs) {
        auto *btn = new QPushButton(ImProcessPage::tr(def.text));
        btn->setCheckable(true);
        btn->setChecked(tabId == 0);
        btn->setProperty("toolTab", true);
        btn->setIconSize(QSize(20, 20));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QString());   // 外观交给 QSS（toolTab）
        btn->setAccessibleName(ImProcessPage::tr(def.text));
        // 彩色图标（语义色表见 Theme autoIconColor）；选中态不换色，toolTab 的勾选高亮足够表意
        btn->setIcon(theme::icon(QString::fromLatin1(def.glyph), 20));
        funcGroup_->addButton(btn, tabId++);
        barRow->addWidget(btn);
    }
    barRow->addStretch(1);

    // 栏内按钮走 barAction 外观（与 toolTab 同套几何；确认已带 accent 属性 → 强调色文字）。
    previewBtn_->setProperty("barAction", true);
    confirmBtn_->setProperty("barAction", true);
    for (QPushButton *b : {previewBtn_, confirmBtn_})
        b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    barRow->addWidget(previewBtn_);
    barRow->addWidget(confirmBtn_);

    // 全宽出血：插到基类根布局第 0 行（工作区在其下）
    if (auto *root = qobject_cast<QVBoxLayout *>(layout()))
        root->insertWidget(0, toolBar_);

    // 下半部：左队列右参数，边界只靠控制区的左分割线（EditPage 同款，不再有盒套盒）。
    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(left, 1);
    body->addWidget(controlArea_);
    workArea()->addLayout(body, 1);
}

// ---------------------------------------------------------------- 接线

void ImProcessPage::wireSignals()
{
    setBatchTargets({previewBtn_, confirmBtn_});

    setupParamSaving();

    // 参数一动：落盘防抖 + 预览作废（确认键随之灰掉，必须重新预览）。
    const auto onParamChange = [this] {
        touchParams();
        refreshParamEnabled();
        invalidatePreview();
    };
    for (QWidget *w : binder_.boundWidgets()) {
        if (auto *c = qobject_cast<QComboBox *>(w))
            connect(c, &QComboBox::currentIndexChanged, this, onParamChange);
        else if (auto *s = qobject_cast<QSpinBox *>(w))
            connect(s, &QSpinBox::valueChanged, this, onParamChange);
        else if (auto *k = qobject_cast<QCheckBox *>(w))
            connect(k, &QCheckBox::toggled, this, onParamChange);
    }
    // 算法平铺卡与格式下拉是同一状态的两个视图：点算法会同步格式，改格式会落到对应算法。
    connect(algoGroup_, &QButtonGroup::idClicked, this, &ImProcessPage::onAlgoSelected);
    connect(format_, &QComboBox::currentIndexChanged, this, &ImProcessPage::onFormatSelected);

    connect(scale_, &QSlider::valueChanged, this, [this](int) {
        applyParamsFromUi();
        touchParams();
        invalidatePreview();
    });
    outCard_->setOnChanged(onParamChange);

    connect(addImagesBtn_, &QPushButton::clicked, this, [this] {
        const QStringList files = QFileDialog::getOpenFileNames(
            this, ImProcessPage::tr("添加图片"),
            QString(),
            ImProcessPage::tr("图片文件 (*.jpg *.jpeg *.png *.webp *.bmp *.tif *.tiff *.gif *.heic *.heif)"));
        addPaths(files);
    });
    connect(addFolderBtn_, &QPushButton::clicked, this, [this] {
        const QString dir = ui::pickDirectory(this, ImProcessPage::tr("添加文件夹"));
        if (dir.isEmpty())
            return;
        addPaths(algo::findImages(dir, true));
    });
    connect(removeBtn_, &QPushButton::clicked, this, [this] { removeSelected(); });
    connect(clearBtn_, &QPushButton::clicked, this, [this] { clearRows(); });

    connect(table_, &QTreeWidget::itemSelectionChanged, this, [this] {
        removeBtn_->setEnabled(!batchRunning() && !table_->selectedItems().isEmpty());
    });
    connect(table_, &QTreeWidget::itemDoubleClicked, this, [](QTreeWidgetItem *item, int col) {
        if (item && col == kColFile)
            ui::revealInExplorer(item->data(kColFile, Qt::UserRole).toString());
    });
    // 勾选列：只有勾选的行参与预览/确认。勾选一动 = 参与集合变了，旧预览作废
    // （确认随之灰掉）；其它列的 itemChanged（状态/结果回填）不进这里。
    connect(table_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *, int col) {
        if (col != kColCheck)
            return;
        invalidatePreview();
        updateCountLabel();
        refreshSummary();
    });
    connect(table_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QTreeWidgetItem *item = table_->itemAt(pos);
        if (!item)
            return;
        const QString path = item->data(kColFile, Qt::UserRole).toString();
        QMenu menu(this);
        QAction *revealAct = menu.addAction(ImProcessPage::tr("在资源管理器中定位"));
        QAction *copyAct = menu.addAction(ImProcessPage::tr("复制路径"));
        revealAct->setEnabled(QFileInfo::exists(path));
        QAction *chosen = menu.exec(table_->viewport()->mapToGlobal(pos));
        if (chosen == revealAct)
            ui::revealInExplorer(path);
        else if (chosen == copyAct)
            QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
    });

    // 功能 tab 切换：右栏参数页栈 + 标题跟随（EditPage refreshControlTitle 同款）
    connect(funcGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        controlStack_->setCurrentIndex(id);
        if (auto *btn = funcGroup_->button(id))
            controlTitle_->setText(btn->text());
    });

    connect(previewBtn_, &QPushButton::clicked, this, &ImProcessPage::onPreview);
    connect(confirmBtn_, &QPushButton::clicked, this, &ImProcessPage::onConfirm);

    previewWatcher_ = new QFutureWatcher<RowResult>(this);
    connect(previewWatcher_, &QFutureWatcher<RowResult>::resultReadyAt, this, [this](int index) {
        if (previewRunGen_ != previewGen_)
            return;   // 跑批期间参数被改 → 本轮结果已作废，不回填
        const RowResult r = previewWatcher_->resultAt(index);
        if (QTreeWidgetItem *it = findRow(r.src))
            setRowPreview(it, r);
    });
    connect(previewWatcher_, &QFutureWatcher<RowResult>::finished, this,
            &ImProcessPage::finishPreview);

    confirmWatcher_ = new QFutureWatcher<QList<bool>>(this);
    connect(confirmWatcher_, &QFutureWatcher<QList<bool>>::finished, this,
            &ImProcessPage::finishConfirm);
}

// ---------------------------------------------------------------- 参数

void ImProcessPage::applyParamsFromUi()
{
    params_.algo = algo::ImCompressAlgo(algoGroup_->checkedId());
    params_.format = algo::algoFormat(params_.algo);
    params_.sizeMode = algo::ImSizeMode(sizeMode_->currentIndex());
    params_.scalePercent = scale_->value();
    params_.outWidth = outWidth_->value();
    params_.outHeight = outHeight_->value();
    params_.suffix = outCard_->suffixEdit()->text();
    params_.outputMode = algo::ImOutputMode(outCard_->modeIndex());
}

void ImProcessPage::refreshAlgoHint()
{
    if (!algoHint_)
        return;
    switch (algoGroup_->checkedId()) {
    case int(algo::ImCompressAlgo::TinyPng):
        algoHint_->setText(ImProcessPage::tr(
            "TinyPNG 档：自动压到 256 色并做误差扩散，输出 PNG、保留透明；颜色与质量无需设置。"));
        break;
    case int(algo::ImCompressAlgo::PngLossless):
        algoHint_->setText(ImProcessPage::tr(
            "无损档：PNG 原色重编码，一个像素都不改；体积收益取决于图片本身。"));
        break;
    case int(algo::ImCompressAlgo::Webp):
        algoHint_->setText(ImProcessPage::tr(
            "WebP 档：固定质量 80 的有损编码，通常比 JPEG 更小。"));
        break;
    case int(algo::ImCompressAlgo::Jpeg):
        algoHint_->setText(ImProcessPage::tr(
            "JPEG 档：固定质量 85 的有损编码，透明通道会被拼成白底。"));
        break;
    default:
        algoHint_->setText(QString());
        break;
    }
}

void ImProcessPage::syncFormatFromAlgo()
{
    const int index = format_->findData(int(algo::algoFormat(
        algo::ImCompressAlgo(algoGroup_->checkedId()))));
    if (index < 0)
        return;
    const QSignalBlocker block(format_);
    format_->setCurrentIndex(index);
}

void ImProcessPage::onAlgoSelected(int)
{
    syncFormatFromAlgo();
    applyParamsFromUi();
    refreshAlgoHint();
    touchParams();
    invalidatePreview();
}

void ImProcessPage::onFormatSelected(int)
{
    const auto fmt = algo::ImOutFormat(format_->currentData().toInt());
    const auto keepLossless = algo::ImCompressAlgo(algoGroup_->checkedId())
                              == algo::ImCompressAlgo::PngLossless;
    const int id = fmt == algo::ImOutFormat::Jpeg ? int(algo::ImCompressAlgo::Jpeg)
                   : fmt == algo::ImOutFormat::Webp ? int(algo::ImCompressAlgo::Webp)
                   : keepLossless ? int(algo::ImCompressAlgo::PngLossless)
                                  : int(algo::ImCompressAlgo::TinyPng);
    if (QAbstractButton *b = algoGroup_->button(id))
        b->setChecked(true);   // idClicked 会接着走 onAlgoSelected，统一在那边落盘/作废预览
}

algo::ImProcessParams ImProcessPage::collectParams()
{
    applyParamsFromUi();
    return params_;
}

void ImProcessPage::refreshParamEnabled()
{
    if (!format_)
        return;
    // 压缩档位不暴露可调参数，无需门控；尺寸调整四档互斥，只亮当前档的输入。
    // 「输出」是各功能共用的，不参与任何门控。
    const int sm = sizeMode_->currentIndex();
    scale_->setEnabled(sm == int(algo::ImSizeMode::Percent));
    if (scaleValue_)
        scaleValue_->setEnabled(sm == int(algo::ImSizeMode::Percent));
    outWidth_->setEnabled(sm == int(algo::ImSizeMode::Width));
    outHeight_->setEnabled(sm == int(algo::ImSizeMode::Height));
}

void ImProcessPage::loadSettings()
{
    // 旧配置迁移：压缩方式/质量/颜色数已被固定档位取代，首次加载时按旧「格式 × 有损无损」
    // 折算成一个算法档位；折算只在没有 algo 键时做，之后删掉旧键，别让废键继续参与加载。
    {
        QSettings old = appconfig::settings(QStringLiteral("compress"));
        QSettings cur = appconfig::settings(binder_.module());
        cur.beginGroup(binder_.module());
        if (!cur.contains(QStringLiteral("algo"))) {
            const auto oldValue = [&old](const QString &key) {
                QVariant v = old.value(key);
                if (!v.isValid()) {
                    old.beginGroup(QStringLiteral("compress"));
                    v = old.value(key);
                    old.endGroup();
                }
                return v;
            };
            const int fmt = cur.contains(QStringLiteral("format"))
                                ? cur.value(QStringLiteral("format")).toInt()
                                : (oldValue(QStringLiteral("format")).isValid()
                                       ? oldValue(QStringLiteral("format")).toInt() : 2);
            const int mode = cur.contains(QStringLiteral("compressMode"))
                                 ? cur.value(QStringLiteral("compressMode")).toInt()
                                 : ((oldValue(QStringLiteral("webpLossless")).toBool()
                                     || oldValue(QStringLiteral("compressMode")).toInt() == 1) ? 1 : 0);
            const int algoId = mode == 1 ? int(algo::ImCompressAlgo::PngLossless)
                               : fmt == 1 ? int(algo::ImCompressAlgo::Jpeg)
                               : fmt == 3 ? int(algo::ImCompressAlgo::Webp)
                                          : int(algo::ImCompressAlgo::TinyPng);
            cur.setValue(QStringLiteral("algo"), algoId);
        }
        for (const char *key : { "format", "quality", "compressMode", "pngQuantize", "pngColors" })
            cur.remove(QLatin1String(key));
        cur.endGroup();
    }

    binder_.apply(binder_.load());
    syncFormatFromAlgo();
    applyParamsFromUi();
    outCard_->refresh();
    refreshParamEnabled();
}

void ImProcessPage::saveSettings()
{
    binder_.save();
}

// ---------------------------------------------------------------- 队列表

void ImProcessPage::addPaths(const QStringList &paths)
{
    QSet<QString> have;
    for (int i = 0; i < table_->topLevelItemCount(); ++i)
        have.insert(table_->topLevelItem(i)->data(kColFile, Qt::UserRole).toString());

    QStringList uniq;
    for (const QString &p : paths) {
        const QString abs = QFileInfo(p).absoluteFilePath();
        if (!abs.isEmpty() && !have.contains(abs)) {
            have.insert(abs);
            uniq << abs;
        }
    }
    if (uniq.isEmpty())
        return;

    table_->setSortingEnabled(false);   // 插行期间关排序，插入完一次性恢复
    const QSignalBlocker blockTable(table_);   // 新行逐列 setText/勾选不逐条触发 itemChanged
    for (const QString &p : uniq) {
        const QFileInfo fi(p);
        const QSize sz = algo::imageSize(p);   // 只量尺寸不解码（webp/tiff 走 ImageIO 补齐的口径）
        auto *it = new RowItem(table_);
        it->setCheckState(kColCheck, Qt::Checked);   // 默认全部勾选：不加勾选就不参与处理
        it->setText(kColFile, fi.completeBaseName() + QLatin1Char('.') + fi.suffix());
        it->setData(kColFile, Qt::UserRole, p);
        it->setToolTip(kColFile, QDir::toNativeSeparators(p));
        it->setText(kColCurSize, imageSizeText(sz));
        it->setData(kColCurSize, Qt::UserRole, qint64(sz.width()) * sz.height());
        it->setText(kColCurBytes, humanBytes(fi.size()));
        it->setData(kColCurBytes, Qt::UserRole, fi.size());
        for (int col : {kColOutSize, kColOutBytes, kColOutFormat})
            it->setText(col, QStringLiteral("—"));
        it->setText(kColStatus, ImProcessPage::tr("待预览"));
    }
    table_->setSortingEnabled(true);

    invalidatePreview();
    updateCountLabel();
    setHasImages(true);
    refreshActionState();
    refreshSummary();
}

void ImProcessPage::removeSelected()
{
    const QList<QTreeWidgetItem *> sel = table_->selectedItems();
    if (sel.isEmpty())
        return;
    for (QTreeWidgetItem *it : sel)
        delete it;
    invalidatePreview();
    updateCountLabel();
    setHasImages(table_->topLevelItemCount() > 0);
    refreshActionState();
    refreshSummary();
}

void ImProcessPage::clearRows()
{
    table_->clear();
    invalidatePreview();
    updateCountLabel();
    setHasImages(false);
    refreshActionState();
    refreshSummary();
}

void ImProcessPage::updateCountLabel()
{
    int checked = 0;
    for (int i = 0; i < table_->topLevelItemCount(); ++i)
        if (table_->topLevelItem(i)->checkState(kColCheck) == Qt::Checked)
            ++checked;
    countLabel_->setText(
        ImProcessPage::tr("%1/%2 张").arg(checked).arg(table_->topLevelItemCount()));
}

QTreeWidgetItem *ImProcessPage::findRow(const QString &path) const
{
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = table_->topLevelItem(i);
        if (it->data(kColFile, Qt::UserRole).toString() == path)
            return it;
    }
    return nullptr;
}

void ImProcessPage::setRowPreview(QTreeWidgetItem *it, const RowResult &r)
{
    applyParamsFromUi();
    it->setText(kColOutSize, imageSizeText(r.dims));
    it->setData(kColOutSize, Qt::UserRole, qint64(r.dims.width()) * r.dims.height());
    it->setText(kColOutBytes, humanBytes(r.bytes));
    it->setData(kColOutBytes, Qt::UserRole, r.bytes);
    // 「处理后格式」以实际写盘的 tempPath 后缀为准（覆盖档被强制回源格式，不能照抄所选格式）；
    // 预览失败的行没有 tempPath，退回按所选格式展示。
    const QString outSuffix = r.tempPath.isEmpty()
        ? algo::formatSuffix(params_.format)
        : QFileInfo(r.tempPath).suffix().toLower();
    it->setText(kColOutFormat, formatDisplayText(outSuffix));
    if (r.error.isEmpty()) {
        it->setText(kColStatus, ImProcessPage::tr("已预览"));
        it->setData(kColFile, Qt::UserRole + 1, r.tempPath);
        it->setToolTip(kColStatus, ImProcessPage::tr("待确认处理"));
    } else {
        it->setText(kColStatus, ImProcessPage::tr("失败"));
        it->setData(kColFile, Qt::UserRole + 1, QString());
        it->setToolTip(kColStatus, r.error);
    }
}

void ImProcessPage::invalidatePreview()
{
    previewValid_ = false;
    previewGen_++;   // 迟到的旧预览结果按代次丢弃
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = table_->topLevelItem(i);
        for (int col : {kColOutSize, kColOutBytes, kColOutFormat})
            it->setText(col, QStringLiteral("—"));
        it->setText(kColStatus, it->checkState(kColCheck) == Qt::Checked
                                    ? ImProcessPage::tr("待预览") : ImProcessPage::tr("未勾选"));
        it->setData(kColFile, Qt::UserRole + 1, QString());
        it->setToolTip(kColStatus, QString());
    }
    refreshActionState();
}

void ImProcessPage::refreshSummary()
{
    if (table_->topLevelItemCount() == 0) {
        infoBar_->setInfo(QString());
        return;
    }
    qint64 sumBefore = 0, sumAfter = 0;
    int previewed = 0, failed = 0;
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *it = table_->topLevelItem(i);
        const qint64 before = it->data(kColCurBytes, Qt::UserRole).toLongLong();
        const QString temp = it->data(kColFile, Qt::UserRole + 1).toString();
        if (it->text(kColStatus) == ImProcessPage::tr("失败")) {
            ++failed;
        } else if (!temp.isEmpty()) {
            ++previewed;
            sumBefore += before;
            sumAfter += it->data(kColOutBytes, Qt::UserRole).toLongLong();
        }
    }
    if (previewed == 0) {
        infoBar_->setInfo(ImProcessPage::tr("共 %1 张 — 配好参数后点「预览处理」").arg(table_->topLevelItemCount()));
        return;
    }
    const double saved = sumBefore > 0 ? (1.0 - double(sumAfter) / double(sumBefore)) * 100.0 : 0.0;
    QString text = ImProcessPage::tr("共 %1 张 · 已预览 %2 张 · 预计 %3 → %4（%5%6%）")
                       .arg(table_->topLevelItemCount())
                       .arg(previewed)
                       .arg(util::humanSize(sumBefore), util::humanSize(sumAfter))
                       .arg(saved >= 0 ? ImProcessPage::tr("节省 ") : ImProcessPage::tr("增大 "))
                       .arg(qAbs(saved), 0, 'f', 1);
    if (failed > 0)
        text += ImProcessPage::tr(" · %1 张失败").arg(failed);
    infoBar_->setInfo(text);
}

// ---------------------------------------------------------------- 预览

bool ImProcessPage::ensureOutputSafe()
{
    applyParamsFromUi();
    // 「原路径重命名」+ 空后缀 → 输出路径 = 源文件本身（a.jpg → a.jpg），等于绕过确认覆盖源图。
    if (params_.outputMode == algo::ImOutputMode::RenameInPlace && params_.suffix.isEmpty()) {
        QMessageBox::warning(this, ImProcessPage::tr("后缀不能为空"),
                             ImProcessPage::tr("「原路径重命名」必须有文件名后缀，否则输出文件会与源文件同名、"
                                               "直接覆盖原图。\n\n请填一个后缀，或改用「覆盖原图片」。"));
        return false;
    }
    return true;
}

void ImProcessPage::onPreview()
{
    if (table_->topLevelItemCount() == 0 || !ensureOutputSafe())
        return;
    applyParamsFromUi();

    // 只有勾选的行参与处理；一张没勾就不跑（不建临时目录）。
    QStringList rows;
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = table_->topLevelItem(i);
        if (it->checkState(kColCheck) == Qt::Checked)
            rows << it->data(kColFile, Qt::UserRole).toString();
    }
    if (rows.isEmpty()) {
        infoBar_->setInfo(ImProcessPage::tr("没有勾选任何行：勾选后才会参与预览处理与确认处理"));
        return;
    }

    previewGen_++;
    previewRunGen_ = previewGen_;
    previewValid_ = false;
    previewDir_ = QSharedPointer<QTemporaryDir>::create(
        appconfig::cacheDir() + QStringLiteral("/improcess-preview-XXXXXX"));
    if (!previewDir_->isValid()) {
        infoBar_->setInfo(ImProcessPage::tr("无法创建预览临时目录：%1").arg(previewDir_->path()));
        previewDir_.reset();
        return;
    }

    table_->setSortingEnabled(false);
    removeBtn_->setEnabled(false);
    // 进度反馈进表格：勾选行整批置「预览中…」，未勾选行标「未勾选」原地不动。
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = table_->topLevelItem(i);
        it->setText(kColStatus, it->checkState(kColCheck) == Qt::Checked
                                    ? ImProcessPage::tr("预览中…")
                                    : ImProcessPage::tr("未勾选"));
    }
    setBatchRunning(true);
    batchTimer_.start();

    const auto params = params_;
    const QString tempBase = previewDir_->path();
    gate_ = QSharedPointer<QSemaphore>::create(kMaxParallel);

    const auto gate = gate_;   // 成员不能直接按名捕获，拷一份进 lambda（QSharedPointer 保证活得比任务久）
    previewWatcher_->setFuture(QtConcurrent::mapped(
        rows, [params, tempBase, gate](const QString &src) -> RowResult {
            RowResult r;
            r.src = src;
            const QFileInfo fi(src);
            const QString srcSuffix = fi.suffix().toLower();
            // 覆盖档与实际写盘同口径：目标格式强制按源后缀判（防扩展名与内容不符）
            algo::ImProcessParams p = params;
            if (algo::overwritesSource(p.outputMode)) {
                if (!algo::suffixOverwriteSafe(srcSuffix)) {
                    r.error = ImProcessPage::tr("覆盖模式不支持 .%1 源（扩展名会与内容不符）").arg(srcSuffix);
                    return r;
                }
                p.format = algo::formatOfSuffix(srcSuffix);
                p.algo = algo::formatAlgo(p.format);
            }
            const QString outPath = tempBase + QLatin1Char('/') + QString::number(uint(qHash(src)))
                                    + QLatin1Char('_') + fi.completeBaseName() + QLatin1Char('.')
                                    + algo::formatSuffix(p.format);
            r.error = algo::processImage(p, src, outPath);
            if (!r.error.isEmpty())
                return r;
            r.tempPath = outPath;
            r.dims = algo::imageSize(outPath);
            r.bytes = QFileInfo(outPath).size();
            return r;
        }));
}

void ImProcessPage::finishPreview()
{
    setBatchRunning(false);
    removeBtn_->setEnabled(!table_->selectedItems().isEmpty());
    table_->setSortingEnabled(true);

    if (previewRunGen_ != previewGen_ || table_->topLevelItemCount() == 0) {
        refreshActionState();   // 结果作废也要恢复按钮态（确认仍灰，等重新预览）
        return;
    }
    previewValid_ = true;
    refreshActionState();   // ⚠️ 必须在 previewValid_ 置位之后再刷，否则确认键按旧值灰着
    refreshSummary();
}

// ---------------------------------------------------------------- 确认

void ImProcessPage::onConfirm()
{
    if (!previewValid_ || !ensureOutputSafe())
        return;
    applyParamsFromUi();

    struct Pending {
        QString src;
        QString temp;
        QString dest;
        bool overwrite;
    };
    QVector<Pending> pending;
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = table_->topLevelItem(i);
        if (it->checkState(kColCheck) != Qt::Checked)   // 未勾选不参与写入
            continue;
        const QString temp = it->data(kColFile, Qt::UserRole + 1).toString();
        if (temp.isEmpty() || it->text(kColStatus) == ImProcessPage::tr("失败"))
            continue;
        const QString src = it->data(kColFile, Qt::UserRole).toString();
        Pending p;
        p.src = src;
        p.temp = temp;
        p.dest = algo::outputPathFor(src, outCard_->outputDir(src, src), params_);
        p.overwrite = algo::overwritesSource(params_.outputMode);
        pending << p;
    }
    if (pending.isEmpty()) {
        QMessageBox::information(this, ImProcessPage::tr("没有可执行的结果"),
                                 ImProcessPage::tr("先点「预览处理」生成结果，再执行确认处理。"));
        return;
    }

    // 覆盖原图片不可撤销 → 执行前确认一次（预览态只落在临时目录，这步才真写盘）
    if (params_.outputMode == algo::ImOutputMode::Overwrite) {
        const auto answer = QMessageBox::warning(
            this, ImProcessPage::tr("确认覆盖源文件"),
            ImProcessPage::tr("将直接用处理结果覆盖 %1 张源文件，此操作不可撤销。\n\n是否继续？")
                .arg(pending.size()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }

    table_->setSortingEnabled(false);
    removeBtn_->setEnabled(false);
    // 进度反馈进表格：整批置「写入中…」，完成后翻成 完成/失败。
    for (const Pending &p : pending) {
        if (QTreeWidgetItem *it = findRow(p.src))
            it->setText(kColStatus, ImProcessPage::tr("写入中…"));
    }
    setBatchRunning(true);
    batchTimer_.start();

    // 行序快照（字符串，不是行指针）：finishConfirm 按 src 找回行回填 —— 跑批期间
    // 勾选变动/清空把行删了也不串位（行没了就跳过该条结果）。
    confirmSrcs_.clear();
    for (const Pending &p : pending)
        confirmSrcs_ << p.src;

    const auto items = pending;
    confirmWatcher_->setFuture(QtConcurrent::run([items]() -> QList<bool> {
        QList<bool> ok;
        ok.reserve(items.size());
        for (const Pending &p : items) {
            bool done = false;
            QDir().mkpath(QFileInfo(p.dest).absolutePath());
            if (p.overwrite) {
                // 写回源路径必须原子替换（先删再改名会留下「删了却没写上」的窗口）
                QFile in(p.temp);
                QSaveFile out(p.dest);
                if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly)) {
                    char buf[1 << 16];
                    bool copyOk = true;
                    while (!in.atEnd()) {
                        const qint64 n = in.read(buf, sizeof(buf));
                        if (n <= 0 || out.write(buf, n) != n) {
                            copyOk = false;
                            break;
                        }
                    }
                    done = copyOk && out.commit();
                }
            } else {
                // 目标已存在 → 追加序号（a_out.jpg → a_out_1.jpg），不悄悄覆盖
                QString dest = p.dest;
                if (QFileInfo::exists(dest)) {
                    const QFileInfo fi(dest);
                    for (int n = 1; n < 1000; ++n) {
                        const QString cand = fi.absolutePath() + QLatin1Char('/')
                            + fi.completeBaseName() + QStringLiteral("_%1.").arg(n) + fi.suffix();
                        if (!QFileInfo::exists(cand)) {
                            dest = cand;
                            break;
                        }
                    }
                }
                done = QFile::rename(p.temp, dest)
                       || (QFile::copy(p.temp, dest) && QFile::remove(p.temp));
            }
            ok << done;
        }
        return ok;
    }));
}

void ImProcessPage::finishConfirm()
{
    setBatchRunning(false);
    removeBtn_->setEnabled(!table_->selectedItems().isEmpty());
    table_->setSortingEnabled(true);

    const QList<bool> ok = confirmWatcher_->result();

    int failed = 0;
    // 逐行回填结果：ok[] 与 confirmSrcs_（确认任务入参行序）一一对应，按路径找回行 ——
    // 跑批期间勾选变动/清空也不串位；行已不在表格里的结果直接跳过。
    applyParamsFromUi();
    for (int i = 0; i < ok.size() && i < confirmSrcs_.size(); ++i) {
        QTreeWidgetItem *it = findRow(confirmSrcs_.at(i));
        if (!it)
            continue;
        if (ok[i]) {
            it->setText(kColStatus, ImProcessPage::tr("完成"));
            it->setToolTip(kColStatus, QString());
            // 覆盖档源文件已被写回：当前列跟着刷新，反映新字节
            if (algo::overwritesSource(params_.outputMode)) {
                const QString src = it->data(kColFile, Qt::UserRole).toString();
                const QFileInfo fi(src);
                const QSize sz = algo::imageSize(src);
                it->setText(kColCurSize, imageSizeText(sz));
                it->setData(kColCurSize, Qt::UserRole, qint64(sz.width()) * sz.height());
                it->setText(kColCurBytes, humanBytes(fi.size()));
                it->setData(kColCurBytes, Qt::UserRole, fi.size());
            }
        } else {
            ++failed;
            it->setText(kColStatus, ImProcessPage::tr("失败"));
            it->setToolTip(kColStatus, ImProcessPage::tr("写入输出位置失败"));
        }
    }
    confirmSrcs_.clear();

    previewValid_ = false;
    refreshActionState();
    refreshSummary();
    previewDir_.reset();   // 临时文件已搬走/清掉，目录随即删除

    if (failed > 0)
        QMessageBox::warning(this, ImProcessPage::tr("处理完成"),
                             ImProcessPage::tr("有 %1 张写入失败").arg(failed));
}
