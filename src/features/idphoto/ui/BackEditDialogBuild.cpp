#include "features/idphoto/ui/BackEditDialog.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/ui/DetailCanvas.h"
#include "features/idphoto/ui/PresetSwatches.h"
#include "ui/SwatchStyle.h"
#include "ui/widgets/ColorPickerDialog.h"
#include "ui/widgets/DialogSize.h"
#include "ui/widgets/DialogStyle.h"

#include <QColor>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QLineF>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

// 滚轮+空格缩放的空格键态：只声明用到的 user32 导出函数，避免 windows.h 的宏与 Qt 头文件打架。
#ifdef Q_OS_WIN
extern "C" __declspec(dllimport) short __stdcall GetKeyState(int nVirtKey);
#endif

// 智能背景替换对话框装配（构造函数 + 结果页签）：自 BackEditDialog.cpp 分片拆出
// （MosaicPageCards 同款范式）。常量/帮手在 BackEditDialogKit.h；
// 手势/缩放/蒙板/撤销/结果刷新等行为域仍在 BackEditDialog.cpp。
#include "features/idphoto/ui/BackEditDialogKit.h"

namespace idui {


BackEditDialog::BackEditDialog(const QImage &image, const QString &specsDir, QWidget *parent)
    : QDialog(parent)
    , src_(image)
    , specsDir_(specsDir)
    , presets_(algo::defaultBackgroundPresets())
{
    setWindowTitle(tr("智能背景替换"));
    setModal(true);
    selected_ = presets_.isEmpty() ? algo::BackgroundPreset{} : presets_.first();
    initialPreset_ = selected_;
    // 视口宽固定收窄、高随源图；reload 不换源图 ⇒ 窗口尺寸一次定死。
    viewH_ = qBound(kMinViewH, src_.height() + 4, kMaxViewH);

    // Color.ini 联动（原版 FormShow 0x57F6E4 读 Color.ini 的口径）：纯色槽 1..5 的自定义色、
    // 自定义背景图（BackImage）跨会话记忆 —— 缺省回落出厂色板。
    const ColorIniState ini = loadColorIni();
    for (int i = 0; i < 5 && i < presets_.size(); ++i)
        if (ini.hasColor[i])
            presets_[i].color = ini.colors[i];
    if (!ini.backImage.isEmpty() && QFileInfo::exists(ini.backImage) && presets_.size() > 5)
        presets_[5].imageName = ini.backImage;
    selected_ = presets_.isEmpty() ? algo::BackgroundPreset{} : presets_.first();

    auto *root = new QVBoxLayout(this);
    root->setObjectName(QStringLiteral("BackEditRoot"));
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    const QString btnStyle = ui::dialogStyle::button();
    const QString softStyle = ui::dialogStyle::softButton();
    const QString accentStyle = ui::dialogStyle::accentButton();
    const QString okStyle = ui::dialogStyle::primaryButton();
    const QString cardStyle = ui::dialogStyle::card();
    const QString scrollStyle = ui::dialogStyle::canvasFrame(QStringLiteral("QScrollArea"));
    const QString badgeStyle = ui::dialogStyle::badge();
    const QString grayStyle = ui::dialogStyle::guide();
    const QString secStyle = ui::dialogStyle::status();
    const QString sepStyle = ui::dialogStyle::separator();

    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("PageControl1"));

    // ⚠️ BackHeadRow / BackResultHeadRow 两个 objectName 仍保留（c67 门禁按名定位）。
    auto *corner = new QWidget(tabs_);
    corner->setObjectName(QStringLiteral("BackCorner"));
    auto *cornerLay = new QHBoxLayout(corner);
    cornerLay->setObjectName(QStringLiteral("BackCornerRow"));
    cornerLay->setContentsMargins(0, 0, 0, 0);
    cornerLay->setSpacing(6);

    auto *tab1 = new QWidget;
    tab1->setObjectName(QStringLiteral("TabSheet1"));
    tab1->setStyleSheet(QStringLiteral("QWidget#TabSheet1{background:%1;}")
                            .arg(QLatin1String(theme::kSurface)));
    auto *tab1Outer = new QVBoxLayout(tab1);
    tab1Outer->setObjectName(QStringLiteral("BackHeadColumn"));
    tab1Outer->setContentsMargins(0, 0, 0, 0);
    tab1Outer->setSpacing(8);

    // 只 hide、不进布局；BackHeadRow 的 objectName 留给 c67 门禁。
    origBadges_ = new QWidget(corner);
    origBadges_->setObjectName(QStringLiteral("BackOrigBadges"));
    auto *headRow = new QHBoxLayout(origBadges_);
    headRow->setObjectName(QStringLiteral("BackHeadRow"));
    headRow->setContentsMargins(0, 0, 0, 0);
    headRow->setSpacing(6);
    tip_ = new QLabel(origBadges_);
    tip_->setObjectName(QStringLiteral("Lbl_Tip"));
    tip_->setStyleSheet(grayStyle);
    tip_->hide();
    radiusLbl_ = new QLabel(origBadges_);
    radiusLbl_->setObjectName(QStringLiteral("Lbl_Radius"));
    radiusLbl_->setStyleSheet(badgeStyle);
    headRow->addWidget(radiusLbl_);
    zoomLbl_ = new QLabel(origBadges_);
    zoomLbl_->setObjectName(QStringLiteral("Lbl_Zoom"));
    // 它是本框里唯一带 tooltip 的徽标：不写选择器，浅蓝底会漏给提示框，白字压浅蓝看不见。
    zoomLbl_->setStyleSheet(ui::dialogStyle::badge(QStringLiteral("QLabel#Lbl_Zoom")));
    headRow->addWidget(zoomLbl_);   // 初始文本由 updateFitZoom→applyZoom 落（贴合 = 100%）
    statusLbl_ = new QLabel(origBadges_);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    statusLbl_->setStyleSheet(badgeStyle);
    headRow->addWidget(statusLbl_);
    cornerLay->addWidget(origBadges_);

    auto *t1 = new QHBoxLayout;
    t1->setObjectName(QStringLiteral("BackColumns"));
    t1->setContentsMargins(0, 10, 0, 0);   // 与 BackResultColumns 同顶距：两页画布必须落在同一 y
    t1->setSpacing(10);

    QWidget *org = buildOrigPane(scrollStyle);
    // 两侧各空 ~70px。宽不随照片宽高比走（fitPhotoArea 钉 w = 整列宽），org 吃掉全部弹性。⚠️ 别改回「两侧 stretch + org stretch=0」：多出的两段 spacing 会挤坏布局。
    // ⚠️ AlignTop 不是 AlignVCenter：列高比画布多出的十几像素若平分上下，两页的余量不同 ⇒ 切页时整块画布上下跳。
    t1->addWidget(org, 1, Qt::AlignTop);

    t1->addLayout(buildToolColumn(cardStyle, btnStyle, softStyle, accentStyle), 0);
    tab1Outer->addLayout(t1, 1);

    // 「涂满粘合区域后点处理」⇒ 收进底部同一行，画布区多出整整一行的高度；Lbl_Hint / Lbl_Legend 的 objectName 与原文都保留（旧基线冻了它们的文字）。
    tabs_->addTab(tab1, tr("原图"));

    buildResultTab(corner, cornerLay, scrollStyle, btnStyle, badgeStyle, secStyle, sepStyle);
    tabs_->setCornerWidget(corner, Qt::TopRightCorner);
    connect(tabs_, &QTabWidget::currentChanged, this,
            [this](int idx) {
                origBadges_->setVisible(idx == 0);
                resultBadges_->setVisible(idx == 1);
            });
    resultBadges_->hide();

    root->addWidget(tabs_, 1);

    // ⚠️ 手动 QHBoxLayout：QDialogButtonBox 在 Windows 上把 AcceptRole 排到左边。
    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("OpsSep"));
    sep->setFrameShape(QFrame::HLine);
    sep->setFixedHeight(1);
    sep->setStyleSheet(ui::dialogStyle::separator());
    root->addWidget(sep);

    auto *opsRow = new QHBoxLayout;
    opsRow->setObjectName(QStringLiteral("BackEditOpsRow"));
    opsRow->setSpacing(8);
    const QString footStyle = ui::dialogStyle::status();
    auto *gesture = new QLabel(tr("按住左键拖动，松开结束"), this);
    gesture->setObjectName(QStringLiteral("Lbl_Gesture"));
    // 新手势是关键操作口径 ⇒ 单独用强调色，和后两条灰色补充信息分层
    gesture->setStyleSheet(ui::dialogStyle::section() + QStringLiteral("color:%1;")
                               .arg(QLatin1String(theme::kAccent)));
    auto *hint = new QLabel(tr("滚动滚轮可以调节魔术擦的大小。"), this);
    hint->setObjectName(QStringLiteral("Lbl_Hint"));
    hint->setStyleSheet(footStyle);
    auto *legend = new QLabel(tr("绿色 = 涂抹 · 蓝色 = 清除"), this);
    legend->setObjectName(QStringLiteral("Lbl_Legend"));
    legend->setStyleSheet(footStyle);
    auto *resultFoot = new QLabel(tr("确定后同步为默认背景"), this);
    resultFoot->setObjectName(QStringLiteral("Lbl_ResultFoot"));
    resultFoot->setStyleSheet(footStyle);
    resultFoot->hide();
    opsRow->addWidget(gesture);
    opsRow->addWidget(hint);
    opsRow->addWidget(legend);
    opsRow->addWidget(resultFoot);
    opsRow->addStretch(1);
    // 窄窗收敛开关在 okBtn_ 创建后按 sizeHint 实测（见下）。
    // 切到「抠出后」页时画笔说明换成选背景提示，避免全局操作栏说错话
    connect(tabs_, &QTabWidget::currentChanged, this,
            [this, gesture, hint, legend, resultFoot](int idx) {
                const bool orig = idx == 0;
                gesture->setVisible(orig);
                hint->setVisible(orig && hintsFull_);
                legend->setVisible(orig && hintsFull_);
                resultFoot->setVisible(!orig);
            });

    auto *cancel = new QPushButton(tr("取  消"), this);
    cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    cancel->setStyleSheet(btnStyle);
    cancel->setAutoDefault(false);
    okBtn_ = new QPushButton(tr("确  定"), this);
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setEnabled(false);
    okBtn_->setDefault(true);
    okBtn_->setStyleSheet(okStyle);
    // 原版确定时写 Color.ini（0x57FCDC）—— 连接顺序在 accept 前，先持久化再关窗。
    connect(okBtn_, &QPushButton::clicked, this, [this] { persistColorIni(); });
    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    // 窄窗（照片窄 ⇒ 视口贴宽后窗宽小）装不下三条提示 ⇒ 灰色补充两条自动收敛，
    // 关键操作口径（蓝色 gesture）恒在；阈值按控件 sizeHint 实测，不拍脑袋。
    const int opsNeed = gesture->sizeHint().width() + hint->sizeHint().width()
                        + legend->sizeHint().width() + cancel->sizeHint().width()
                        + okBtn_->sizeHint().width() + 8 * 4 + 20;
    hintsFull_ = kViewW + kChromeW >= opsNeed;
    hint->setVisible(hintsFull_);
    legend->setVisible(hintsFull_);
    opsRow->addWidget(cancel);
    opsRow->addWidget(okBtn_);
    root->addLayout(opsRow);

    connect(runBtn_, &QPushButton::clicked, this, [this] { tryRun(); });
    connect(undoBtn_, &QPushButton::clicked, this, &BackEditDialog::undo);
    connect(redoBtn_, &QPushButton::clicked, this, &BackEditDialog::redo);
    connect(reloadBtn_, &QPushButton::clicked, this, &BackEditDialog::reload);

    auto *scUndo = new QShortcut(QKeySequence::Undo, this);
    connect(scUndo, &QShortcut::activated, this, &BackEditDialog::undo);
    auto *scRedo = new QShortcut(QKeySequence::Redo, this);
    connect(scRedo, &QShortcut::activated, this, &BackEditDialog::redo);

    // 缩放快捷键（与右栏 −/+ 同口径）：Ctrl+= / Ctrl++ 放大，Ctrl+- 缩小，Ctrl+0 回贴合。
    auto addZoomShortcut = [this](const QKeySequence &ks, int delta) {
        auto *sc = new QShortcut(ks, this);
        connect(sc, &QShortcut::activated, this, [this, delta] {
            if (tabs_ && tabs_->currentIndex() == 0)
                zoomBy(delta);
        });
    };
    addZoomShortcut(QKeySequence(QStringLiteral("Ctrl+=")), 1);
    addZoomShortcut(QKeySequence(QStringLiteral("Ctrl++")), 1);
    addZoomShortcut(QKeySequence(QStringLiteral("Ctrl+-")), -1);
    auto *scZoomFit = new QShortcut(QKeySequence(QStringLiteral("Ctrl+0")), this);
    connect(scZoomFit, &QShortcut::activated, this, [this] {
        if (tabs_ && tabs_->currentIndex() == 0 && resetZoomBtn_)
            resetZoomBtn_->click();
    });

    setTipForEraseMode();
    refreshCanvas();
    refreshButtons();
    refreshPreview();
    syncStatus();

    // ⚠️ 宽度的真实约束是底部操作行（三条提示 + 取消/确定，c68 冻了文案），600 是量过 ops 行最小宽后取的值；门禁 c72/ops_fit 与 min_hint_fits 兜住别再缩。
    // DFM 原为 987×698 固定；现随源图自适应（视口贴照片 + 右栏/页签/操作行开销），
    // poScreenCenter（QDialog 默认对父窗口居中）。
    ui::disableMaximize(this);
    setFixedSize(kViewW + kChromeW, viewH_ + kChromeH);
    QTimer::singleShot(0, this, [this] {
        fitPhotoArea();
        refreshPreview();
    });
}

// ---- 以下三段为构造器的分块构建（每段一棵控件子树 + 自己的接线），代码原样搬移自构造函数。----

// 「原图」页：Pnl_Org 滚动区 + BackRubber 画布 + 手势/滚轮缩放接线（objectName 全为门禁锚点）。
QWidget *BackEditDialog::buildOrigPane(const QString &scrollStyle)
{
    auto *org = new QScrollArea;
    org->setObjectName(QStringLiteral("Pnl_Org"));
    org->setWidgetResizable(false);
    org->setAlignment(Qt::AlignCenter);   // 画布小于视口时居中（缩窗兜底）
    org->setMinimumSize(200, 300);
    orgArea_ = org;
    org->setStyleSheet(scrollStyle);
    // ⚠️ 真正生效点是 viewport 的控件级 QSS：BrushCanvas::paintEvent 硬画
    org->viewport()->setStyleSheet(
        ui::dialogStyle::canvasBackdrop(QStringLiteral("QWidget#qt_scrollarea_viewport")));
    canvas_ = new BrushCanvas;
    canvas_->setObjectName(QStringLiteral("BackRubber"));
    canvas_->setRadiusMax(100);
    canvas_->setRadius(12);
    {
        QSettings cfg = appconfig::settings(QStringLiteral("idphoto"));
        const int saved = cfg.value(QStringLiteral("backEditBrushRadius"), 12).toInt();
        if (saved >= 2 && saved <= 100)
            canvas_->setRadius(saved);
    }
    canvas_->setImageFrame(true);
    canvas_->setToolTip(tr("滚轮：笔刷大小 · Ctrl+滚轮 / 空格+滚轮：缩放 · 中键 / 空格+拖动：平移"));
    canvas_->onPick = [this](const QPointF &p) {
        beginStrokeGesture();
        onStroke(p);
    };
    canvas_->onDrag = [this](const QPointF &p) { onStroke(p); };
    canvas_->onRelease = [this] { endStrokeGesture(); };
    // 连续缩放（贴合=最小档 … 5×贴合=最大）：画布持源级缓冲，放大最近邻块状感（原版口径）。
    canvas_->setPixelated(true);
    // 滚轮+空格 = 缩放（替代 RG_Zoom 固定档位）：探针实时查空格键态，画布吞事件后回调 ±1 档。
    canvas_->spaceDown = [] {
#ifdef Q_OS_WIN
        return (GetKeyState(0x20 /*VK_SPACE*/) & 0x8000) != 0;   // 字面量：免 windows.h 宏
#else
        return false;
#endif
    };
    canvas_->onZoomRequest = [this](int delta, const QPointF &widgetPos) {
        if (!orgArea_)
            return;
        // 以指针为锚的缩放：锚 = 指针下的源图点；换档后由 applyZoom 回解滚动值，
        // 指针下的内容保持原地（超界由滚动范围自动钳制）。连续滚轮共享锚见 zoomAt。
        zoomAt(canvas_->mapTo(orgArea_->viewport(), widgetPos.toPoint()), delta);
    };
    // 中键 / 空格+左键拖动平移：画布只报滚动增量，滚动条归滚动区（高倍缩放看边缘）。
    canvas_->onPanRequest = [this](const QPointF &d) {
        if (!orgArea_)
            return;
        auto *hs = orgArea_->horizontalScrollBar();
        auto *vs = orgArea_->verticalScrollBar();
        hs->setValue(hs->value() + qRound(d.x()));
        vs->setValue(vs->value() + qRound(d.y()));
    };
    updateFitZoom();   // 开窗即贴合窗口（最小档）
    canvas_->onRadiusChanged = [this](int) {
        statusOverride_.clear();
        syncStatus();
        // 滚轮一次滚一格，值小不值得防抖；setRadius() 是门禁程序化驱动口、不在这里落盘 —— 门禁基线的出厂 12 不会被写脏。
        QSettings cfg = appconfig::settings(QStringLiteral("idphoto"));
        cfg.setValue(QStringLiteral("backEditBrushRadius"), radius());
    };
    org->setWidget(canvas_);
    return org;
}

// 右栏：工具（涂抹/清除）+ 操作（撤销|恢复|重载|缩放行）+ 处理（强调色）。
QLayout *BackEditDialog::buildToolColumn(const QString &cardStyle, const QString &btnStyle,
                                         const QString &softStyle, const QString &accentStyle)
{
    auto *side = new QVBoxLayout;
    side->setObjectName(QStringLiteral("BackToolColumn"));
    // 顶距由 BackColumns 的 10 提供（这里再加会与画布错开 10px）
    side->setContentsMargins(0, 0, 12, 0);
    side->setSpacing(6);

    auto *funBox = new QGroupBox(tr("工具"));
    funBox->setObjectName(QStringLiteral("RG_RubberFun"));
    funBox->setStyleSheet(cardStyle);
    funBox->setFixedWidth(140);   // DFM：RG_RubberFun 86 宽 —— 中文/「100%」文案 140 才不裁，四件等宽契约不变
    auto *funLay = new QVBoxLayout(funBox);
    funLay->setSpacing(2);
    auto *funPaint = new QRadioButton(tr("涂抹功能"));
    funPaint->setObjectName(QStringLiteral("RB_RubberFun0"));
    auto *funClear = new QRadioButton(tr("清除功能"));
    funClear->setObjectName(QStringLiteral("RB_RubberFun1"));
    funPaint->setChecked(eraseMode_ == 0);
    funClear->setChecked(eraseMode_ == 1);
    funRadios_ << funPaint << funClear;
    funLay->addWidget(funPaint);
    funLay->addWidget(funClear);
    connect(funPaint, &QRadioButton::clicked, this, &BackEditDialog::onEraseModeClicked);
    connect(funClear, &QRadioButton::clicked, this, &BackEditDialog::onEraseModeClicked);
    side->addWidget(funBox);

    auto *opBox = new QGroupBox;
    opBox->setObjectName(QStringLiteral("GB_Operate"));
    opBox->setStyleSheet(cardStyle);
    opBox->setFixedWidth(140);
    auto *opLay = new QGridLayout(opBox);
    opLay->setContentsMargins(0, 0, 0, 0);
    opLay->setSpacing(4);
    undoBtn_ = new QPushButton(tr("撤  销"));
    undoBtn_->setObjectName(QStringLiteral("Btn_Undo"));
    undoBtn_->setEnabled(false);
    undoBtn_->setStyleSheet(btnStyle);
    redoBtn_ = new QPushButton(tr("恢  复"));
    redoBtn_->setObjectName(QStringLiteral("Btn_Redo"));
    redoBtn_->setEnabled(false);
    redoBtn_->setStyleSheet(btnStyle);
    reloadBtn_ = new QPushButton(tr("重  载"));
    reloadBtn_->setObjectName(QStringLiteral("Btn_Reload"));
    reloadBtn_->setStyleSheet(softStyle);
    // 缩放行：− / 重置缩放 / +（滚轮+空格、Ctrl+滚轮、快捷键之外的可见入口）。
    zoomOutBtn_ = new QPushButton(QStringLiteral("−"));
    zoomOutBtn_->setObjectName(QStringLiteral("Btn_ZoomOut"));
    zoomOutBtn_->setAccessibleName(tr("缩小"));
    zoomOutBtn_->setToolTip(tr("缩小一档（Ctrl+-）"));
    zoomOutBtn_->setFixedSize(26, 26);
    zoomOutBtn_->setStyleSheet(btnStyle + QStringLiteral("QPushButton{padding:0;}"));
    resetZoomBtn_ = new QPushButton(tr("重置缩放"));
    resetZoomBtn_->setObjectName(QStringLiteral("Btn_ResetZoom"));
    resetZoomBtn_->setAccessibleName(QStringLiteral("重置缩放"));
    resetZoomBtn_->setToolTip(tr("回到贴合窗口并摇回左上（Ctrl+0）"));
    resetZoomBtn_->setFixedHeight(26);
    resetZoomBtn_->setStyleSheet(btnStyle + QStringLiteral("QPushButton{padding:0 2px;}"));
    zoomInBtn_ = new QPushButton(QStringLiteral("+"));
    zoomInBtn_->setObjectName(QStringLiteral("Btn_ZoomIn"));
    zoomInBtn_->setAccessibleName(tr("放大"));
    zoomInBtn_->setToolTip(tr("放大一档（Ctrl+=）"));
    zoomInBtn_->setFixedSize(26, 26);
    zoomInBtn_->setStyleSheet(btnStyle + QStringLiteral("QPushButton{padding:0;}"));
    // 竖排一行一个：三个操作钮全宽铺列（网格跨两列），内边距收窄统一视觉
    for (QPushButton *b : {undoBtn_, redoBtn_, reloadBtn_})
        b->setStyleSheet(softStyle + QStringLiteral(
                             "QPushButton{padding:3px 4px;}"));
    resetZoomBtn_->setEnabled(zoomLevel_ != 0);
    // 构造顺序：画布先于工具列，updateFitZoom 落档时这三枚还不存在 ⇒ 这里补一次初态。
    zoomOutBtn_->setEnabled(zoomLevel_ > 0);
    zoomInBtn_->setEnabled(zoomLevel_ < 4);
    // 图标：正常态取按钮文字色，禁用态取其禁用文字色（QSS 同源）， QIcon 双模式自动切换
    const QColor iconC(0x5F, 0x64, 0x6C);
    const QColor iconDis(0x9A, 0xA0, 0xA8);
    undoBtn_->setIcon(opIcon(0, iconC, iconDis));
    undoBtn_->setIconSize(QSize(16, 16));
    redoBtn_->setIcon(opIcon(1, iconC, iconDis));
    redoBtn_->setIconSize(QSize(16, 16));
    reloadBtn_->setIcon(opIcon(2, iconC, iconDis));
    reloadBtn_->setIconSize(QSize(16, 16));
    connect(resetZoomBtn_, &QPushButton::clicked, this, [this] {
        setZoom(0);
        if (orgArea_) {
            orgArea_->horizontalScrollBar()->setValue(0);
            orgArea_->verticalScrollBar()->setValue(0);
        }
    });
    connect(zoomOutBtn_, &QPushButton::clicked, this, [this] { zoomBy(-1); });
    connect(zoomInBtn_, &QPushButton::clicked, this, [this] { zoomBy(1); });
    opLay->addWidget(undoBtn_, 0, 0, 1, 2);
    opLay->addWidget(redoBtn_, 1, 0, 1, 2);
    opLay->addWidget(reloadBtn_, 2, 0, 1, 2);
    auto *zoomRow = new QHBoxLayout;
    zoomRow->setSpacing(4);
    zoomRow->addWidget(zoomOutBtn_);
    zoomRow->addWidget(resetZoomBtn_, 1);
    zoomRow->addWidget(zoomInBtn_);
    opLay->addLayout(zoomRow, 3, 0, 1, 2);
    side->addWidget(opBox);

    runBtn_ = new QPushButton(tr("处  理"));
    runBtn_->setObjectName(QStringLiteral("Btn_Run"));
    QFont runFont = runBtn_->font();
    runFont.setBold(true);
    runBtn_->setFont(runFont);
    runBtn_->setStyleSheet(accentStyle);
    runBtn_->setFixedWidth(140);   // DFM：Btn_Run 75 宽（加粗已是）—— 与三个框等宽
    side->addWidget(runBtn_);
    side->addStretch(1);
    return side;
}

// 「抠出后」页：Img_New 预览滚动区 + Pnl_Color 色板列（纯色/自定义/背景图三段）。
void BackEditDialog::buildResultTab(QWidget *corner, QHBoxLayout *cornerLay,
                                    const QString &scrollStyle, const QString &btnStyle,
                                    const QString &badgeStyle, const QString &secStyle,
                                    const QString &sepStyle)
{
    auto *tab2 = new QWidget;
    tab2->setObjectName(QStringLiteral("TabSheet2"));
    tab2->setStyleSheet(QStringLiteral("QWidget#TabSheet2{background:%1;}")
                            .arg(QLatin1String(theme::kSurface)));
    auto *tab2Outer = new QVBoxLayout(tab2);
    tab2Outer->setObjectName(QStringLiteral("BackResultHeadColumn"));
    tab2Outer->setContentsMargins(0, 0, 0, 0);
    tab2Outer->setSpacing(8);

    resultBadges_ = new QWidget(corner);
    resultBadges_->setObjectName(QStringLiteral("BackResultBadges"));
    auto *head2 = new QHBoxLayout(resultBadges_);
    head2->setObjectName(QStringLiteral("BackResultHeadRow"));
    head2->setContentsMargins(0, 0, 0, 0);
    head2->setSpacing(6);
    currentLbl_ = new QLabel(resultBadges_);
    currentLbl_->setObjectName(QStringLiteral("Lbl_Current"));
    currentLbl_->setStyleSheet(badgeStyle);
    head2->addWidget(currentLbl_);
    cornerLay->addWidget(resultBadges_);

    auto *t2 = new QHBoxLayout;
    t2->setObjectName(QStringLiteral("BackResultColumns"));
    t2->setContentsMargins(0, 10, 12, 0);
    t2->setSpacing(10);

    auto *newBox = new QScrollArea;
    newBox->setObjectName(QStringLiteral("Pnl_New"));
    newBox->setWidgetResizable(true);
    newBox->setMinimumSize(200, 300);
    newArea_ = newBox;
    newBox->setStyleSheet(scrollStyle);
    newBox->viewport()->setStyleSheet(
        ui::dialogStyle::canvasBackdrop(QStringLiteral("QWidget#qt_scrollarea_viewport")));
    newView_ = new QLabel;
    newView_->setObjectName(QStringLiteral("Img_New"));
    newView_->setAlignment(Qt::AlignCenter);
    newView_->setStyleSheet(ui::dialogStyle::status()
                            + QStringLiteral("font-size:12px;"));
    newBox->setWidget(newView_);
    t2->addWidget(newBox, 1, Qt::AlignTop);   // 与「原图」页同口径，见 BackColumns 处的注释

    // 右栏：DFM Pnl_Color 只有 134px，两个按钮和缩略全挤在角上、右下大片空白。
    auto *panel = new QWidget;
    panel->setObjectName(QStringLiteral("Pnl_Color"));
    panel->setFixedWidth(134);   // DFM：Pnl_Color 134 宽
    panel->setStyleSheet(ui::dialogStyle::panel(QStringLiteral("QWidget#Pnl_Color")));
    auto *pv = new QVBoxLayout(panel);
    pv->setContentsMargins(4, 10, 4, 4);   // DFM：槽位 x=4 起，125 宽按钮贴 134 面板
    pv->setSpacing(7);

    auto addSec = [panel, pv, &secStyle](const QString &text, const char *name) {
        auto *lb = new QLabel(text, panel);
        lb->setObjectName(QString::fromLatin1(name));
        lb->setStyleSheet(secStyle);
        pv->addWidget(lb);
    };
    auto addSep = [panel, pv, &sepStyle](const char *name) {
        auto *f = new QFrame(panel);
        f->setObjectName(QString::fromLatin1(name));
        f->setFrameShape(QFrame::HLine);
        f->setFixedHeight(1);
        f->setStyleSheet(sepStyle);
        pv->addWidget(f);
    };
    auto *colorRow = new QHBoxLayout;
    colorRow->setObjectName(QStringLiteral("SecColorRow"));
    colorRow->setSpacing(6);
    auto *imageRow = new QHBoxLayout;
    imageRow->setObjectName(QStringLiteral("SecImageRow"));
    imageRow->setSpacing(6);

    shapeBtns_ = buildPresetSwatches(presets_, specsDir_, panel, colorRow, imageRow,
                                     [this](int i) { selectPreset(i); });

    addSec(tr("纯色"), "Lbl_SecColor");
    pv->addLayout(colorRow);
    addSep("SecSep1");
    addSec(tr("自定义"), "Lbl_SecCustom");

    backColorBtn_ = new QPushButton(tr("背景颜色"));
    backColorBtn_->setObjectName(QStringLiteral("Btn_BackColor"));
    backColorBtn_->setEnabled(false);
    backColorBtn_->setToolTip(tr("自选颜色"));
    backColorBtn_->setStyleSheet(btnStyle);
    backColorBtn_->setFixedWidth(125);   // DFM：125×21
    connect(backColorBtn_, &QPushButton::clicked, this, [this] {
        const QColor init = selected_.kind == 0 ? QColor::fromRgb(selected_.color) : QColor(Qt::white);
        const QColor c = ColorPickerDialog::getColor(init, this, tr("背景颜色"));
        if (c.isValid())
            applyCustomColor(c.rgb());
    });
    pv->addWidget(backColorBtn_);

    backFileBtn_ = new QPushButton(tr("背景图片"));
    backFileBtn_->setObjectName(QStringLiteral("Btn_BackFile"));
    backFileBtn_->setEnabled(false);
    backFileBtn_->setToolTip(tr("自选背景图"));
    backFileBtn_->setStyleSheet(btnStyle);
    backFileBtn_->setFixedWidth(125);   // DFM：125×21
    connect(backFileBtn_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("背景图片"), QString(),
                                                          tr("图片文件 (*.jpg *.bmp)"));
        if (!path.isEmpty())
            applyCustomImage(path);
    });
    pv->addWidget(backFileBtn_);
    addSep("SecSep2");
    addSec(tr("背景图"), "Lbl_SecImage");
    pv->addLayout(imageRow);
    pv->addStretch(1);
    t2->addWidget(panel, 0, Qt::AlignTop);
    tab2Outer->addLayout(t2, 1);
    tabs_->addTab(tab2, tr("抠出后"));
}

// 本窗由此与「默认背景设置」（TFRM_BACKSET）联动；渐变没有对应色板项 ⇒ 退到基色。

} // namespace idui
