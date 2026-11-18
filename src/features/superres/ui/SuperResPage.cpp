#include "features/superres/ui/SuperResPage.h"

#include "features/superres/ui/CompareCanvas.h"
#include "features/superres/Onnx.h"
#include "features/superres/GpuAdapters.h"
#include "ui/widgets/RunOverlay.h"

#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/ParamTabs.h"
#include "ui/widgets/OutputCard.h"
#include "ui/ImageCanvas.h"

#include <cstdio>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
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
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

using namespace superres;

namespace {

QWidget *makeParamRow(ParamCard *card, const QString &name, QWidget *widget)
{
    auto *holder = new QWidget;
    // ⚠️ 裸 QWidget 会命中全局 QWidget{background}，在白卡片上刷出灰横带；
    //    行容器一律标 ActionRow（样式表刷成透明底）。ParamCard::addRow() 无中间容器，没这问题。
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

// 「推理设备」下拉里不可用的项：置灰 + 悬停给出原因。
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

// 「推理设备」下拉里存「点名设备串」的角色。
// ⚠️ 不能用 Qt::UserRole：addItem(text, data) 存的就是它，再存一份会覆盖设备串（findData/回填失效）。
constexpr int kDeviceProbeRole = Qt::UserRole + 1;

constexpr int kDeviceLabelPx = 225;

// 「抠图模型」「上色模型」下拉末尾的动作项（打开模型文件夹）：userData 存这个角色标记。
// ⚠️ 同 DeviceItemDelegate 的坑：不能占 Qt::UserRole（addItem(data) 存的就是它）。
constexpr int kMattingOpenDirRole = Qt::UserRole + 1;
constexpr int kColorOpenDirRole = Qt::UserRole + 1;

// 本地（用户自下载）抠图模型项的口径提示 —— 文件名白名单分类出来的口径写进 tooltip。
QString mattingKindTip(superres::MattingKind kind)
{
    switch (kind) {
    case MattingKind::U2Net:        return SuperResPage::tr("本地模型 · 320² ImageNet 归一（u2net 系）");
    case MattingKind::IsnetAnime:   return SuperResPage::tr("本地模型 · 1024² 动漫口径（仅 /255）");
    case MattingKind::IsnetGeneral: return SuperResPage::tr("本地模型 · 1024² 通用口径（(x-0.5) 归一）");
    case MattingKind::BiRefNet:     return SuperResPage::tr("本地模型 · 1024² ImageNet 口径（BiRefNet/bria 系）");
    }
    return {};
}

} // namespace

QString SuperResPage::modelLabel(const QString &key)
{
    if (key == QLatin1String("x4plus"))  return SuperResPage::tr("照片 4x（x4plus）");
    if (key == QLatin1String("x2plus"))  return SuperResPage::tr("照片 2x（x2plus）");
    if (key == QLatin1String("anime6b")) return SuperResPage::tr("动漫 4x（x4plus-anime）");
    return SuperResPage::tr("通用 4x（general·快）");
}

QString SuperResPage::mattingModelLabel(const QString &key)
{
    if (key == QLatin1String("general"))         return SuperResPage::tr("通用照片（isnet-general）");
    if (key == QLatin1String("light"))           return SuperResPage::tr("轻量快速（u2netp）");
    if (key == QLatin1String("birefnet"))        return SuperResPage::tr("通用高质量（BiRefNet）");
    if (key == QLatin1String("birefnet-tiny"))   return SuperResPage::tr("通用轻量（BiRefNet-tiny）");
    return SuperResPage::tr("二次元（isnet-anime）");
}

QString SuperResPage::mattingModelTip(const QString &key)
{
    if (key == QLatin1String("general"))
        return SuperResPage::tr("1024² 通用高质量，照片/实物优先选它");
    if (key == QLatin1String("light"))
        return SuperResPage::tr("320² 最快，精度有限");
    if (key == QLatin1String("birefnet"))
        return SuperResPage::tr("第三代 SOTA，人像发丝边缘最佳");
    if (key == QLatin1String("birefnet-tiny"))
        return SuperResPage::tr("BiRefNet 轻量版，1/4 体积");
    if (key.startsWith(QLatin1String("u:"))) {
        MattingKind kind;
        if (mattingKindForFile(key.mid(2), kind))
            return mattingKindTip(kind);
    }
    return SuperResPage::tr("动漫/插画特化：白底白发等难例不丢主体");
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
        return SuperResPage::tr("DDColor 轻量版，速度快得多，效果略逊默认档");
    if (key == QLatin1String("ddcolor-qcom"))
        return SuperResPage::tr("Qualcomm 官方导出：256² 输入比默认档快得多，效果接近默认档（约 216MB）");
    if (key == QLatin1String("deoldify"))
        return SuperResPage::tr("DeOldify artistic：老照片色彩浓郁有质感，约 128MB");
    if (key.startsWith(QLatin1String("u:"))) {
        ColorizeKind kind;
        if (colorizeKindForFile(key.mid(2), kind)) {
            if (kind == ColorizeKind::Deoldify)
                return SuperResPage::tr("DeOldify 口径（灰度 RGB 直喂）");
            return SuperResPage::tr("DDColor 口径（512² 灰度 RGB）");
        }
    }
    return SuperResPage::tr("DDColor 默认档：效果细腻，色彩自然");
}

// 抠图下拉重建：静态常驻档 + modelsRoot/rembg/ 扫描出的本地模型（严格白名单）+ 末尾动作项。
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
    mattingModel_->insertSeparator(mattingModel_->count());
    mattingModel_->addItem(SuperResPage::tr("打开模型文件夹…"),
                           QVariant(int(kMattingOpenDirRole)));
    const int idx = mattingModel_->findData(keep);
    mattingModel_->setCurrentIndex(idx >= 0 ? idx : 0);
}

// 上色下拉重建：与 repopulateMattingCombo 同构 —— 静态常驻档 + colorize/ 本地模型白名单扫描 + 动作项，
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
    colorModel_->insertSeparator(colorModel_->count());
    colorModel_->addItem(SuperResPage::tr("打开模型文件夹…"),
                         QVariant(int(kColorOpenDirRole)));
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
    return WorkbenchPage::eventFilter(watched, event);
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

    binder_.bind("mode", mode_);
    binder_.bind("model", model_);
    binder_.bind("matModel", mattingModel_);
    binder_.bind("bgUpscale", bgUpscale_);
    binder_.bind("x16", x16_);
    binder_.bind("edgeMode", edgeMode_);
    binder_.bind("colorModel", colorModel_);
    binder_.bind("suffix", outCard_->suffixEdit());
    binder_.bind("outMode", outCard_->modeCombo());
    binder_.bind("device", device_);
    binder_.bind("tile", tile_);
    binder_.bind("padding", padding_);
    binder_.bindPath("outDir", outCard_->pickedDirPtr());
    binder_.bindPath("engineRoot", &engineDir_);
    // 「处理范围」控件在左栏图片列表的标题行上（全项目共用一份，见 ImageListPanel）
    binder_.bind("scope", files_->scopeCombo());

    binder_.captureDefaults();
    binder_.apply(binder_.load());
    outCard_->migrateLegacyOutMode(binder_.module());
    outCard_->refresh();   // 目录按钮文字 + 实时说明行（口径同批量压缩页）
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
    const QString savedMat = AppConfig::settings(binder_.module())
                                 .value(binder_.module() + QStringLiteral("/matModel")).toString();
    const int savedIdx = mattingModel_->findData(savedMat);
    if (savedIdx >= 0)
        mattingModel_->setCurrentIndex(savedIdx);
    // 上色下拉同理：engineDir_ 定位后再扫本地模型并回填 ini 里存的 key（可能是 "u:<文件名>"）。
    // 旧 ini 存的是布尔档 "large"/"tiny" —— 过一遍 colorizeModelByKey 迁成新 key 再回填
    //（引擎侧同走此映射，UI 不迁会出现「界面显示默认档、实际跑 tiny」的口径分裂）。
    repopulateColorizeCombo();
    const QString savedColor = colorizeModelByKey(
        AppConfig::settings(binder_.module())
            .value(binder_.module() + QStringLiteral("/colorModel")).toString()).key;
    const int savedColorIdx = colorModel_->findData(savedColor);
    if (savedColorIdx >= 0)
        colorModel_->setCurrentIndex(savedColorIdx);
    syncEngineButton();
    updateModeUi();
    refreshEnv();
    refreshRunTip();
}

SuperResPage::~SuperResPage() = default;

void SuperResPage::buildParamPages()
{
    addParamPage(SuperResPage::tr("处理设置"));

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
        x16_->setToolTip(SuperResPage::tr("连续两次 4x 放大，较慢"));
        x16Row_ = makeParamRow(card, QString(), x16_);

        bgUpscale_ = new QCheckBox(SuperResPage::tr("背景同步 2x 超分"));
        bgRow_ = makeParamRow(card, QString(), bgUpscale_);

        mattingModel_ = new QComboBox;
        repopulateMattingCombo();   // 初次填充（此时 engineDir_ 未定位，只填静态常驻档 + 动作项）
        mattingModel_->installEventFilter(this);   // 每次弹出前重扫本地模型目录
        mattingModelRow_ = makeParamRow(card, SuperResPage::tr("抠图模型"), mattingModel_);

        edgeMode_ = new QComboBox;
        edgeMode_->addItem(SuperResPage::tr("二值边缘"), QStringLiteral("bin"));
        edgeMode_->addItem(SuperResPage::tr("软边缘（保留发丝）"), QStringLiteral("soft"));
        edgeRow_ = makeParamRow(card, SuperResPage::tr("边缘"), edgeMode_);

        colorModel_ = new QComboBox;
        repopulateColorizeCombo();   // 初次填充（此时 engineDir_ 未定位，只填静态常驻档 + 动作项）
        colorModel_->installEventFilter(this);   // 每次弹出前重扫本地模型目录
        colorRow_ = makeParamRow(card, SuperResPage::tr("上色模型"), colorModel_);
    }

    {
        auto *card = params()->addCard(SuperResPage::tr("引擎与性能"));

        // 「模型目录」= 一个全宽目录按钮（文字 = 目录名末段，tooltip = 完整路径），
        // 口径见 syncEngineButton()。
        engineBtn_ = Theme::glyphButton(QStringLiteral("folder"),
                                        SuperResPage::tr("选择模型目录"));
        engineBtn_->setAccessibleName(SuperResPage::tr("模型目录"));
        card->addWidget(engineBtn_);

        envLabel_ = new QLabel;
        envLabel_->setObjectName(QStringLiteral("Hint"));
        envLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        card->addWidget(envLabel_);

        device_ = new QComboBox;
        buildDeviceCombo();
        device_->setItemDelegate(new DeviceItemDelegate(device_));
        device_->setAccessibleName(SuperResPage::tr("推理设备"));
        card->addRow(SuperResPage::tr("推理设备"), device_);

        tile_ = new QSpinBox;
        tile_->setRange(64, 1024);
        tile_->setSingleStep(32);
        tile_->setValue(256);
        tile_->setToolTip(SuperResPage::tr("切片大=快但占显存"));
        padding_ = new QSpinBox;
        padding_->setRange(0, 128);
        padding_->setValue(32);
        padding_->setToolTip(SuperResPage::tr("切片间重叠像素，拼接更无缝"));
        // 切片 / 重叠：一行两组，左右严格各占 50%。
        // ⚠️ 别自己拼 QWidget+QHBoxLayout（按 sizeHint 分宽一宽一窄、裸 QWidget 刷灰底）；addHalfRow 是 RowHalf 透明容器 + Ignored → 严格对半。
        const QPair<QHBoxLayout *, QHBoxLayout *> halves = card->addHalfRow(6);
        const auto putSpin = [](QHBoxLayout *half, const QString &name, QSpinBox *spin) {
            half->addWidget(new QLabel(name));
            half->addWidget(spin, 1);
        };
        putSpin(halves.first, SuperResPage::tr("切片"), tile_);
        putSpin(halves.second, SuperResPage::tr("重叠"), padding_);
        tileRow_ = halves.first->parentWidget();
        paddingRow_ = halves.second->parentWidget();
    }

    // 整张卡交给五页共用的 ui::OutputCard，这里只填本页特有配置（档位表/按钮摆法/生效后缀）。
    {
        ui::OutputSpec spec;
        spec.cardTitle = SuperResPage::tr("输出");
        spec.modeLabel = SuperResPage::tr("输出方式");
        // 出厂默认「源目录重命名」：结果落在源图旁边，不要求先选目录。
        spec.modes = {{SuperResPage::tr("源目录重命名"), false},
                      {SuperResPage::tr("指定路径"), true}};
        spec.suffixLabel = SuperResPage::tr("后缀");
        spec.suffixDefault = defaultSuffix(Mode::Upscale);
        spec.suffixAccessibleName = SuperResPage::tr("文件名后缀");
        spec.dirAccessibleName = SuperResPage::tr("输出目录");
        spec.dirRowLabel = SuperResPage::tr("输出目录");
        // ⚠️ 超分页是五页里唯一**不走** ui::syncDirButton 的：它把全路径直接写在按钮上。
        spec.syncDirButton = [](QPushButton *btn, bool pick, const QString &dir) {
            btn->setText(pick && !dir.isEmpty() ? dir : SuperResPage::tr("源目录"));
        };
        // 示例行里的后缀是按当前超分模式算出的生效后缀（_x4/_x16/_cut…），非后缀框文字。
        // ⚠️ 只读 mode_ / x16_，不能走 currentParams()：回调在 OutputCard 构造期间被调，outCard_ 还没赋值。
        spec.suffixText = [this](const QString &) {
            Params p;
            p.mode = modeFromKey(mode_->currentData().toString());
            p.passes = passesFromUi();
            return effectiveSuffix(p);
        };
        spec.hintText = [](int mode, const QString &sfx, bool dirSet) {
            if (mode == 1)
                return dirSet ? SuperResPage::tr("写到上面选的目录，原图不动")
                              : SuperResPage::tr("先用下面的按钮选择输出目录（未选时写到源图旁）");
            return SuperResPage::tr("写在源图旁：a.png → a%1.png").arg(sfx);
        };
        // 「自动保存」勾选框搬进输出卡（原在动作列当滑动开关）：摆在输出方式右侧，落盘口径不变。
        // ⚠️ modeRowLayout 分支里 OutputCard 不再设下拉的无障碍名 → 这里必须补（自动化按它定位）。
        // ⚠️ 回调在 OutputCard 构造期间被调，outCard_ 还没赋值 —— 只能写 autoSave_ 这类裸成员。
        spec.modeRowLayout = [this](ParamCard *card, QComboBox *mode, QLineEdit *suffix) {
            mode->setAccessibleName(SuperResPage::tr("输出方式"));
            auto *row = card->addRowLayout(4);
            row->addWidget(new QLabel(SuperResPage::tr("输出方式")));
            row->addWidget(mode);
            row->addStretch(1);
            autoSave_ = new QCheckBox(SuperResPage::tr("自动保存"));
            autoSave_->setChecked(false);   // 默认不勾：产物只在预览对比视图里，不写任何文件
            autoSave_->setToolTip(SuperResPage::tr("勾选后，处理完成的结果写入输出目录；不勾则只预览不写文件"));
            autoSave_->setAccessibleName(SuperResPage::tr("自动保存"));
            row->addWidget(autoSave_);
            card->addRow(SuperResPage::tr("后缀"), suffix);
        };

        outCard_ = std::make_unique<ui::OutputCard>(params(), spec);

        outCard_->modeCombo()->setToolTip(SuperResPage::tr("选结果写到源图旁还是指定目录"));
        outCard_->suffixEdit()->setToolTip(
            SuperResPage::tr("加在输出文件名后，输出一律 PNG"));
        outCard_->dirButton()->setToolTip(
            SuperResPage::tr("仅「指定路径」可用；未指定时输出到源目录"));

        outCard_->setOnChanged([this] { binder_.save(); });
    }
}

void SuperResPage::buildActions()
{
    // 不提供「停止」：本地纯推理任务，中断价值低；取消能力留在 Engine::cancel()（tile 边界检查）。
    runBtn_ = addAction(SuperResPage::tr("开始处理"), QStringLiteral("run"),
                        QString(),
                        /*accent=*/true);
    // 「保存结果」：「自动保存」不勾时产物只停在预览对比视图里，这颗钮把当前预览的
    // 产物按输出设置落盘（路径口径与引擎保存一致 = outputPathFor(当前输出设置, 当前图)）。
    saveBtn_ = addAction(SuperResPage::tr("保存结果"), QStringLiteral("save"),
                         SuperResPage::tr("把当前预览的处理结果写入输出位置\n口径同「自动保存」：按输出方式/后缀落盘，一律 PNG"));
    saveBtn_->setEnabled(false);   // 没有产物可存；有产物后在 fileFinished 里点亮

    addResetAction(SuperResPage::tr("把除输出目录与引擎目录外的全部参数恢复为软件初始值。"));
    requireImagesFor({runBtn_});
}

// 主操作的悬停提示随「范围」变 —— 只处理一张和跑整列表是两件完全不同的事。
// ⚠️ 必须在 buildWorkArea()（建 files_）之后调；buildActions() 里调会空指针。
void SuperResPage::refreshRunTip()
{
    runBtn_->setToolTip(files_->scopeAll()
                            ? SuperResPage::tr("按当前模式处理照片列表里的所有图片")
                            : SuperResPage::tr("按当前模式只处理当前选中的那张图片"));
}

void SuperResPage::buildWorkArea()
{
    files_ = new ImageListPanel;
    setFilePanel(files_);

    auto *center = new QWidget;
    auto *centerBox = new QVBoxLayout(center);
    centerBox->setContentsMargins(0, 0, 0, 0);
    centerBox->setSpacing(8);

    canvas_ = new CompareCanvas;
    // 预览只看结果：关掉鼠标缩放/拖拽和「适应窗口 / 1:1」按钮，图片贴合预览边缘。
    canvas_->setZoomEnabled(false);
    canvas_->setFitMargin(0);
    pane_ = makeCanvasPane(SuperResPage::tr("预览"), canvas_);
    pane_->setZoomControlsVisible(false);

    // 「透镜视图 [开关] 滑块视图」：复刻 Upscayl 的对比视图切换（checked = 滑块视图）。
    // 开关恒可用：空画布下切换只改视图模式，提前选好的状态等产物出来直接生效。
    viewRow_ = new QWidget;
    viewRow_->setObjectName(QStringLiteral("ActionRow"));   // 透明底（同 makeParamRow 口径）
    auto *viewBox = new QHBoxLayout(viewRow_);
    viewBox->setContentsMargins(0, 0, 0, 0);
    viewBox->setSpacing(4);
    viewBox->addWidget(new QLabel(SuperResPage::tr("透镜视图")));
    viewSwitch_ = new ModeSwitch;
    viewSwitch_->setAccessibleName(SuperResPage::tr("对比视图切换"));
    viewBox->addWidget(viewSwitch_);
    viewBox->addWidget(new QLabel(SuperResPage::tr("滑块视图")));
    pane_->addHeadWidget(viewRow_);
    connect(viewSwitch_, &QAbstractButton::toggled, this, [this](bool checked) {
        canvas_->setView(checked ? CompareCanvas::View::Slider : CompareCanvas::View::Lens);
    });

    centerBox->addWidget(pane_, 1);   // 结果表已删：预览占满工作区，跑批状态只走页脚

    // 处理中遮罩盖在预览上（Upscayl 口径）：进度条不再摆到页头。
    runOverlay_ = new RunOverlay(canvas_);

    totalLabel_ = new QLabel(SuperResPage::tr("尚未处理"));
    totalLabel_->setObjectName(QStringLiteral("Hint"));

    auto *footer = new QHBoxLayout;
    footer->setSpacing(8);
    footer->addStretch(1);
    footer->addWidget(totalLabel_);
    centerBox->addLayout(footer);

    workArea()->addWidget(makeSplitter({files_, center}, {0, 1}, {kFileColumnWidth, 910},
                                       QStringLiteral("workspace")), 1);
}

// 参数落盘（覆盖基类 WorkbenchPage::saveSettings）：统一入口 → config/superres.ini。
// 由基类在「停手 300ms」与「退出兜底」两个时机调用，本页不自己喊保存。
void SuperResPage::saveSettings()
{
    binder_.save();
}

void SuperResPage::wireSignals()
{
    setBatchTargets(nullptr, {runBtn_, saveBtn_, resetAction()}, files_);

    // 参数落盘：统一 300ms 防抖 + 退出兜底（本页没有预览防抖，控件回调只 touchParams()）
    setupParamSaving();

    connect(runBtn_, &QPushButton::clicked, this, &SuperResPage::onRun);
    connect(saveBtn_, &QPushButton::clicked, this, &SuperResPage::onSaveResult);
    // 遮罩上的「停止」→ 引擎取消（tile 边界检查后落 allFinished(cancelled)，页脚照常汇总）。
    connect(runOverlay_, &RunOverlay::stopRequested, this, [this] { engine_->cancel(); });

    // 「范围」变了就换主操作提示并立刻落盘（"scope" 是 binder 的键，本页无析构保存）。
    connect(files_, &ImageListPanel::scopeChanged, this, [this] {
        refreshRunTip();
        binder_.save();
    });


    connect(mode_, &QComboBox::currentIndexChanged, this, [this] {
        touchParams();
        updateModeUi();
    });
    connect(model_, &QComboBox::currentIndexChanged, this, [this] { touchParams(); });
    // 抠图/上色下拉：普通模型项照常记参；末尾的「打开模型文件夹」动作项只是入口 —— 打开资源
    // 管理器后把选中项弹回上一个真实模型（动作项本身不该成为当前模型，也不写 ini）。
    connect(mattingModel_, &QComboBox::currentIndexChanged, this, [this] {
        if (mattingModel_->currentData() == QVariant(int(kMattingOpenDirRole))) {
            const QString dir = engineDir_ + QStringLiteral("/rembg");
            QDir().mkpath(dir);
            ui::revealInExplorer(dir);
            QMetaObject::invokeMethod(
                this,
                [this] {
                    const int back = mattingModel_->findData(mattingActiveKey_);
                    mattingModel_->setCurrentIndex(back >= 0 ? back : 0);
                },
                Qt::QueuedConnection);
            return;
        }
        mattingActiveKey_ = mattingModel_->currentData().toString();
        touchParams();
    });
    connect(colorModel_, &QComboBox::currentIndexChanged, this, [this] {
        if (colorModel_->currentData() == QVariant(int(kColorOpenDirRole))) {
            const QString dir = engineDir_ + QStringLiteral("/colorize");
            QDir().mkpath(dir);
            ui::revealInExplorer(dir);
            QMetaObject::invokeMethod(
                this,
                [this] {
                    const int back = colorModel_->findData(colorizeActiveKey_);
                    colorModel_->setCurrentIndex(back >= 0 ? back : 0);
                },
                Qt::QueuedConnection);
            return;
        }
        colorizeActiveKey_ = colorModel_->currentData().toString();
        touchParams();
    });
    connect(device_, &QComboBox::currentIndexChanged, this, [this] {
        // deviceSync_：探测结果回写选中项时不要存 ini，否则「暂时没探到 GPU」
        if (!deviceSync_)
            touchParams();
        updateEnvLabel();
    });
    connect(tile_, &QSpinBox::valueChanged, this, [this] { touchParams(); });
    connect(padding_, &QSpinBox::valueChanged, this, [this] { touchParams(); });
    connect(bgUpscale_, &QCheckBox::toggled, this, [this] { touchParams(); });
    connect(x16_, &QCheckBox::toggled, this, [this] { touchParams(); });
    connect(edgeMode_, &QComboBox::currentIndexChanged, this, [this] { touchParams(); });
    connect(outCard_->dirButton(), &QPushButton::clicked, this, [this] {
        const QString start = outCard_->pickedDir().isEmpty() ? files_->currentFolder()
                                                              : outCard_->pickedDir();
        const QString dir = QFileDialog::getExistingDirectory(
            this, SuperResPage::tr("选择输出目录"), start);
        if (dir.isEmpty())
            return;
        outCard_->setPickedDir(dir);
        binder_.save();
    });
    connect(engineBtn_, &QPushButton::clicked, this, [this] {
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

    // 处理进度只进预览遮罩（Upscayl progress-bar.tsx 口径）：批量时给计数标题，单张只给百分数。
    connect(engine_, &Engine::fileStarted, this, [this](int index, int total, const QString &path) {
        runInputPath_ = path;   // 完成后与产物配对进对比视图
        if (files_->scopeAll() && total > 1)
            runOverlay_->setTitle(SuperResPage::tr("批量处理进行中：%1").arg(index));
        runOverlay_->setText(SuperResPage::tr("%1%").arg(0));
    });
    connect(engine_, &Engine::fileProgress, this, [this](int percent) {
        runOverlay_->setText(SuperResPage::tr("%1%").arg(percent));
    });
    connect(engine_, &Engine::fileFinished, this,
            [this](int index, bool ok, const QString &message, const QString &outPath,
                   double seconds, const QImage &image) {
        Q_UNUSED(index);
        Q_UNUSED(seconds);
        Q_UNUSED(outPath);   // 产物图随信号带来，对比视图不再从盘上重读
        if (ok) {
            lastInput_ = runInputPath_;
            lastOutput_ = outPath;
            lastResultImage_ = image;   // 产物留一手，给「保存结果」按钮落盘用
            saveBtn_->setEnabled(true);   // ok 的产物图必非空（引擎侧已按保存成败记账）
            // 每张完成即进对比视图（Upscayl 口径：原图 + 产物，透镜/滑块随开关）。
            const QImage inImg = algo::loadImage(lastInput_);
            if (!image.isNull())
                canvas_->showCompare(inImg, image);
        } else {
            totalLabel_->setText(SuperResPage::tr("失败：%1").arg(message));
            totalLabel_->setToolTip(message);
        }
    });
    connect(engine_, &Engine::allFinished, this,
            [this](int okCount, int failCount, bool cancelled) {
        setBatchRunning(false);
        runOverlay_->end();
        // setBatchRunning(false) 会把一次性按钮无脑点亮，这里按「还有没有可存的产物」校正回来。
        saveBtn_->setEnabled(!lastResultImage_.isNull());
        totalLabel_->setText(SuperResPage::tr("%1：成功 %2 · 失败 %3")
                                 .arg(cancelled ? SuperResPage::tr("已取消") : SuperResPage::tr("完成"))
                                 .arg(okCount).arg(failCount));
        // 一张都没成功（全失败 / 刚开始就取消）：回退到输入图预览，别留着旧产物。
        if (!canvas_->comparing() && !lastInput_.isEmpty())
            showPreview(lastInput_);
    });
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
    mattingModelRow_->setVisible(mode == Mode::Matting);
    edgeRow_->setVisible(mode == Mode::Matting);
    tileRow_->setVisible(isUpscale);
    paddingRow_->setVisible(isUpscale);

    // 后缀仍是空的（或还是别的模式的默认值）时，跟着模式/倍数换成默认后缀
    const QString cur = outCard_->suffixEdit()->text();
    QString def = effectiveSuffix(currentParams());
    if (cur.isEmpty() || cur == defaultSuffix(Mode::Upscale) || cur == defaultSuffix(Mode::Matting)
        || cur == defaultSuffix(Mode::FaceEnhance) || cur == defaultSuffix(Mode::Colorize)
        || cur == QStringLiteral("_x16")) {
        outCard_->suffixEdit()->setText(def);
        binder_.save();
    }
    outCard_->refresh();
}

int SuperResPage::outMode() const
{
    return outCard_ ? outCard_->modeIndex() : 0;
}


// 「模型目录」按钮：文字 = 目录名末段（窄卡片放不下整条路径），tooltip = 完整路径 + 目录里该有什么。
// 空目录时退化成一句引导语 —— 按钮上写着一串斜杠比「没选」更难懂。
void SuperResPage::syncEngineButton()
{
    if (!engineBtn_)
        return;
    const QString name = QFileInfo(engineDir_).fileName();
    if (name.isEmpty()) {
        engineBtn_->setText(SuperResPage::tr("选择模型目录"));
        engineBtn_->setToolTip(SuperResPage::tr("存放模型文件的目录（含 upscale/ rembg/ face/ colorize/）"));
        return;
    }
    engineBtn_->setText(SuperResPage::tr("模型目录：%1").arg(name));
    engineBtn_->setToolTip(SuperResPage::tr("存放模型文件的目录（含 upscale/ rembg/ face/ colorize/）\n%1")
                               .arg(QDir::toNativeSeparators(engineDir_)));
}


void SuperResPage::onImagesChanged()
{
    if (engine_->running())
        return;
    if (hasResultSummary_)
        return;   // 跑完一批后页脚是结果汇总，别被「列表内 N 张」覆盖
    const int count = files_->currentImages().size();
    totalLabel_->setText(count > 0
                             ? SuperResPage::tr("列表内 %1 张图片，可开始处理").arg(count)
                             : SuperResPage::tr("列表里还没有图片"));
}

void SuperResPage::refreshEnv()
{
    // engineDir_ 是模型目录的唯一真源（按钮只显示它，bindPath 只读写它），不从别处回读。
    // ⚠️ 这里不 loadRuntime：构造期会调 refreshEnv，把 onnxruntime.dll 拉进进程（+17MB 模块
    //    + 运行时堆）只是为了让「引擎就绪」标签查模型目录。dll 的加载挪到真正要建会话的
    //    startDeviceProbe / onRun（loadRuntime 幂等，哪里要用哪里补）。
    const EngineEnv env = detectEngine(engineDir_);
    envReady_ = env.ready();
    envMissingCount_ = env.missing.size();
    envTip_ = envReady_ ? QDir::toNativeSeparators(env.modelsRoot)
                        : env.missing.join(QStringLiteral("；"));
    updateEnvLabel();
}

// 设备探测会为每块显卡建 ORT 会话、拉入 DirectML/D3D12 依赖链（启动时约 +114MB 映射、
// +266MB 峰值），所以推迟到用户首次真正切到本页时才做；启动不碰 DML。
void SuperResPage::showEvent(QShowEvent *event)
{
    WorkbenchPage::showEvent(event);
    if (!dmlProbeStarted_) {
        dmlProbeStarted_ = true;
        startDeviceProbe();
    }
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

    if (hw.isEmpty()) {
        // 一块显卡都没枚举到：保留「GPU（DirectML）」项交给探测置灰，比整档消失好解释。
        device_->addItem(label(SuperResPage::tr("GPU（DirectML）")), QStringLiteral("dml"));
        deviceTips_.insert(QStringLiteral("dml"), QString());
    } else {
        for (int i = 0; i < hw.size(); ++i) {
            const GpuAdapter &a = hw.at(i);
            const QString key = deviceKeyFor(a, i == recommended);
            device_->addItem(label(SuperResPage::tr("GPU（%1）").arg(displayName(a.name))), key);
            // 身份（设备串）永远是完整显卡名：显示名会被截短，键不能跟着变
            device_->setItemData(device_->count() - 1, QStringLiteral("dml:") + a.name,
                                 kDeviceProbeRole);
            const QString tip = a.name + QLatin1Char('\n')
                                + SuperResPage::tr("DirectML · 专用显存 %1 MB")
                                      .arg(a.dedicatedVram / (1024 * 1024));
            deviceTips_.insert(key, tip);
            device_->setItemData(device_->count() - 1, tip, Qt::ToolTipRole);
        }
    }
    // CPU 这一档也带型号（括号里就是型号，不再写「型号：」）：多卡机器上「CPU」单独一个词看不出是哪颗处理器。
    const QString cpu = cpuDisplayName();
    device_->addItem(label(cpu.isEmpty() ? QStringLiteral("CPU")
                                        : SuperResPage::tr("CPU（%1）").arg(cpu)),
                     QStringLiteral("cpu"));
    device_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    device_->setMinimumWidth(120);
    // 默认选中推荐那块（DXGI 0 号常是核显）；推荐项的值恒为 "dml"，
    // 出厂默认仍是机器无关的 "dml"（paramgate 基线不变）。
    const int recommendedItem = device_->findData(QStringLiteral("dml"));
    if (recommendedItem > 0)
        device_->setCurrentIndex(recommendedItem);

    // 弹层宽度贴合未省略的完整文案（同 ParamCard::hugContents 口径，36 = 箭头+内边距+边框）。
    if (QAbstractItemView *view = device_->view()) {
        int w = 0;
        for (const QString &s : fullLabels)
            w = qMax(w, fm.horizontalAdvance(s));
        view->setMinimumWidth(w + 36);
    }
}

// 设备串可用吗：没探过 = 未知（当可用，别在启动那两秒把 GPU 显示成灰的）
bool SuperResPage::deviceUsable(const QString &device) const
{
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
    OnnxSession::loadRuntime(QCoreApplication::applicationDirPath());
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
        probeNote_ = SuperResPage::tr("模型文件不存在，无法检测 GPU");
        refreshDeviceUi();
        return;
    }
    probeNote_.clear();

    // 只探还没探过的设备串：每块卡建一次会话即可，不必每次进页面重来。
    // ⚠️ 探测用点名的设备串（存 kDeviceProbeRole）：推荐项值 "dml" 会兜底到别的卡，「可用」≠「这块卡可用」。
    QVector<QPair<QString, QString>> pending;
    for (int i = 0; i < device_->count(); ++i) {
        const QString key = device_->itemData(i).toString();
        if (!key.startsWith(QLatin1String("dml")) || probeDone_.contains(key))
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
            OnnxSession session;                       // 只在工作线程里活着，探完即销毁
            DeviceProbeItem item;
            item.key = p.first;
            item.probe = p.second;
            const bool created = session.create(model, item.probe);
            item.ok = created && session.dmlActive();
            if (!created) {
                item.detail = session.error();
            } else if (!item.ok) {
                item.detail = session.dmlError().isEmpty()
                                  ? "DirectML 会话创建后回退到了 CPU（显卡不支持或显存不足）"
                                  : session.dmlError();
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

void SuperResPage::refreshDeviceUi()
{
    if (auto *model = qobject_cast<QStandardItemModel *>(device_->model())) {
        for (int i = 0; i < device_->count(); ++i) {
            const QString dev = device_->itemData(i).toString();
            if (!dev.startsWith(QLatin1String("dml")))
                continue;
            QStandardItem *item = model->item(i);
            if (!item)
                continue;
            const bool blocked = dmlProbed_ && deviceBlocked_.contains(dev);
            Qt::ItemFlags flags = item->flags();
            if (blocked)
                flags &= ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            else
                flags |= Qt::ItemIsEnabled | Qt::ItemIsSelectable;
            item->setFlags(flags);
            // 悬停说明：不可用给原因；还在探测就说在探测（此时不禁用）
            if (blocked)
                item->setData(SuperResPage::tr("不可用：%1").arg(deviceBlocked_.value(dev)),
                              Qt::ToolTipRole);
            else if (!dmlProbed_)
                item->setData(probeNote_.isEmpty() ? SuperResPage::tr("正在检测 GPU 可用性…")
                                                   : probeNote_,
                              Qt::ToolTipRole);
            else
                item->setData(deviceTips_.value(dev), Qt::ToolTipRole);
        }
    }

    const QString current = device_->currentData().toString();
    if (dmlProbed_ && deviceBlocked_.contains(current)) {
        int fallback = -1;
        for (int i = 0; i < device_->count() && fallback < 0; ++i) {
            const QString dev = device_->itemData(i).toString();
            if (dev.startsWith(QLatin1String("dml")) && !deviceBlocked_.contains(dev))
                fallback = i;
        }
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
        device_->setToolTip(SuperResPage::tr("用显卡推理，失败自动回 CPU"));
    } else {
        device_->setToolTip(SuperResPage::tr("不可用：%1").arg(
            deviceBlocked_.value(now, SuperResPage::tr("未检测到 DirectML GPU"))));
    }
    updateEnvLabel();
}

void SuperResPage::updateEnvLabel()
{
    if (!envReady_) {
        envLabel_->setText(SuperResPage::tr("尚未就绪（悬停查看）"));
        envLabel_->setToolTip(envTip_);
        return;
    }
    const QString dev = device_->currentData().toString();
    const bool gpu = dev.startsWith(QLatin1String("dml")) && deviceUsable(dev);
    envLabel_->setText(SuperResPage::tr("引擎就绪 · %1")
                           .arg(!dmlProbed_ ? SuperResPage::tr("检测 GPU…")
                                            : (gpu ? SuperResPage::tr("GPU 推理")
                                                   : SuperResPage::tr("CPU 推理"))));
    QString tip = envTip_;
    if (dmlProbed_ && !deviceBlocked_.value(dev).isEmpty())
        tip += QStringLiteral("\n") + SuperResPage::tr("GPU 不可用：%1").arg(deviceBlocked_.value(dev));
    envLabel_->setToolTip(tip);
}

void SuperResPage::showPreview(const QString &path)
{
    // 画布切回原图（换图浏览/新一轮处理开始），旧产物不能再存。
    lastResultImage_ = QImage();
    saveBtn_->setEnabled(false);
    const QImage img = algo::loadImage(path);
    if (!img.isNull())
        canvas_->showSingle(img);
}

QStringList SuperResPage::collectWorkSet() const
{
    // 把「本轮后缀/各模式默认后缀」的产物排除掉，否则 a_x4.png → a_x4_x4.png 越滚越多。
    QStringList badSuffixes = {outCard_->suffixEdit()->text()};
    for (const int mode : {int(Mode::Upscale), int(Mode::Matting), int(Mode::FaceEnhance), int(Mode::Colorize)})
        badSuffixes << defaultSuffix(static_cast<Mode>(mode));
    badSuffixes.removeAll(QString());

    QStringList out = algo::filterOutSuffixedProducts(files_->currentImages(), badSuffixes);
    return out;
}

int SuperResPage::passesFromUi() const
{
    return (modeFromKey(mode_->currentData().toString()) == Mode::Upscale && x16_->isChecked())
               ? 2 : 1;
}

Params SuperResPage::currentParams() const
{
    Params p;
    p.mode = modeFromKey(mode_->currentData().toString());
    p.modelKey = model_->currentData().toString();
    p.mattingModelKey = mattingModel_->currentData().toString();
    p.colorModelKey = colorModel_->currentData().toString();
    p.enhanceBgUpscale = bgUpscale_->isChecked();
    p.passes = passesFromUi();
    p.mattingSoft = edgeMode_->currentData().toString() == QLatin1String("soft");
    p.device = device_->currentData().toString();
    p.tile = tile_->value();
    p.padding = padding_->value();
    p.suffix = outCard_->suffixEdit()->text();
    p.outputMode = outMode();
    p.outputDir = outCard_->pickedDir();
    return p;
}

void SuperResPage::onRun()
{
    if (engine_->running())
        return;
    const EngineEnv env = detectEngine(engineDir_);
    if (!env.ready()) {
        refreshEnv();
        totalLabel_->setText(SuperResPage::tr("引擎未就绪：缺少 %1 项（悬停看清单）")
                                 .arg(env.missing.size()));
        totalLabel_->setToolTip(envTip_);
        return;
    }
    QStringList work;
    if (files_->scopeAll()) {
        work = collectWorkSet();
        if (work.isEmpty()) {
            totalLabel_->setText(files_->currentImages().isEmpty()
                                     ? SuperResPage::tr("左侧没有选中图片")
                                     : SuperResPage::tr("产物均已存在，已全部跳过"));
            return;
        }
    } else {
        const QString cur = files_->currentImage();
        if (cur.isEmpty()) {
            totalLabel_->setText(SuperResPage::tr("左侧没有选中图片"));
            return;
        }
        work << cur;
    }
    if (!outCard_->pickedDir().isEmpty())
        QDir().mkpath(outCard_->pickedDir());

    lastOutput_.clear();
    hasResultSummary_ = true;
    const Params params = currentParams();
    totalLabel_->setToolTip(QString());
    lastInput_ = work.first();
    showPreview(work.first());

    setBatchRunning(true);
    // 引擎建会话要好几秒：遮罩先给一句「在干嘛」，别让人以为卡住了（Upscayl 的 "Hold on..."）。
    runOverlay_->begin();
    runOverlay_->setText(SuperResPage::tr("正在加载引擎与模型…"));
    engine_->start(env, params, work, autoSave_->isChecked());
}

// 「保存结果」：把当前预览里的产物按当前输出设置落盘（路径口径与引擎自动保存完全一致，
// 输出方式/后缀变了就跟着新值走）；产物在预览对比视图里，切回原图预览时按钮已置灰。
void SuperResPage::onSaveResult()
{
    if (lastResultImage_.isNull() || lastInput_.isEmpty())
        return;
    const QString output = outputPathFor(currentParams(), lastInput_);
    QDir().mkpath(QFileInfo(output).absolutePath());
    if (lastResultImage_.save(output))
        totalLabel_->setText(SuperResPage::tr("已保存：%1").arg(QDir::toNativeSeparators(output)));
    else
        totalLabel_->setText(SuperResPage::tr("保存失败：%1").arg(QDir::toNativeSeparators(output)));
    totalLabel_->setToolTip(output);
}

void SuperResPage::onResetParams()
{
    if (binder_.reset(this, SuperResPage::tr("图像超分与增强"),
                      SuperResPage::tr("处理范围 / 模式 / 模型 / 输出 / 引擎与性能"),
                      SuperResPage::tr("输出目录 / 引擎目录"))) {
        syncEngineButton();
        outCard_->refresh();
        autoSave_->setChecked(false);   // 勾选框不是 binder 参数，手动回出厂（默认不勾）
        updateModeUi();       // 末尾也会 refresh 一次，这里先刷是为了顺序上不留中间态
        refreshEnv();
    }
}

