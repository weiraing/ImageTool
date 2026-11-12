#include "features/idphoto/ui/BackEditDialog.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/ui/DetailCanvas.h"
#include "features/idphoto/ui/SwatchStyle.h"
#include "ui/widgets/ColorPickerDialog.h"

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

namespace idui {

namespace {

constexpr int kTintPaint = 0xE05A5A;
constexpr int kTintClear = 0x5A8CE0;

QRgb tintHalf(QRgb c, int tint)
{
    return qRgb((qRed(c) + ((tint >> 16) & 0xFF)) / 2,
                (qGreen(c) + ((tint >> 8) & 0xFF)) / 2,
                (qBlue(c) + (tint & 0xFF)) / 2);
}

QImage blankGray(const QSize &size)
{
    QImage m(size, QImage::Format_Grayscale8);
    m.fill(0);
    return m;
}

// 笔画的圆盘包围盒（外扩 2px 兜住圆盘边缘的取整）
QRect strokeBBox(const algo::BackEraserStroke &s)
{
    const double r = s.radius < 1 ? 1 : double(s.radius);
    return QRect(int(s.pos.x() - r) - 2, int(s.pos.y() - r) - 2,
                 int(2 * r) + 5, int(2 * r) + 5);
}

void setPreviewLabel(QLabel *lbl, const QImage &img, const QString &emptyText)
{
    if (!lbl)
        return;
    if (img.isNull()) {
        lbl->setPixmap(QPixmap());
        lbl->setText(emptyText);
        return;
    }
    lbl->setText(QString());
    QPixmap pm = QPixmap::fromImage(img);
    const QSize avail = lbl->size();
    // 图片浮在中间、上下留出两条 #F0F1F3 灰带（KeepAspectRatio 保证不变形）。
    if (avail.width() > 48 && avail.height() > 48)
        pm = pm.scaled(avail, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    lbl->setPixmap(pm);
}

} // namespace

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

    auto *root = new QVBoxLayout(this);
    root->setObjectName(QStringLiteral("BackEditRoot"));
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    // 免得被全局 QSS 反超（硬规则 9）。
    const QString btnStyle = QStringLiteral(
        "QPushButton{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:3px 10px;min-height:20px;}"
        "QPushButton:hover{border-color:#2F6FEB;color:#1E5AD6;}"
        "QPushButton:pressed{background:#E9F0FE;}"
        "QPushButton:disabled{color:#9AA0A8;background:#F0F1F3;border-color:#E4E5E8;}");
    const QString softStyle = QStringLiteral(
        "QPushButton{background:transparent;border:1px solid transparent;border-radius:5px;"
        "padding:3px 10px;min-height:20px;color:#5F646C;}"
        "QPushButton:hover{background:#F0F1F3;}"
        "QPushButton:pressed{background:#E9F0FE;}"
        "QPushButton:disabled{color:#9AA0A8;background:transparent;}");
    const QString accentStyle = QStringLiteral(
        "QPushButton{background:#2F6FEB;color:#FFFFFF;border:1px solid #2F6FEB;"
        "border-radius:5px;padding:4px 10px;min-height:22px;font-weight:600;}"
        "QPushButton:hover{background:#1E5AD6;border-color:#1E5AD6;}"
        "QPushButton:pressed{background:#1747B0;border-color:#1747B0;}"
        "QPushButton:disabled{background:#F0F1F3;color:#9AA0A8;border-color:#E4E5E8;}");
    const QString okStyle = QStringLiteral(
        "QPushButton#Btn_Ok{background:#2F6FEB;color:#FFFFFF;border:1px solid #2F6FEB;"
        "border-radius:5px;padding:3px 14px;min-height:20px;font-weight:600;}"
        "QPushButton#Btn_Ok:hover{background:#1E5AD6;border-color:#1E5AD6;}"
        "QPushButton#Btn_Ok:pressed{background:#1747B0;border-color:#1747B0;}"
        "QPushButton#Btn_Ok:disabled{background:#F0F1F3;color:#9AA0A8;border-color:#E4E5E8;}");
    const QString cardStyle = QStringLiteral(
        "QGroupBox{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:6px;"
        "margin-top:7px;padding:6px 6px 4px 6px;}"
        "QGroupBox::title{subcontrol-origin:margin;left:8px;padding:0 4px;"
        "color:#5F646C;font-size:11px;}");
    const QString scrollStyle = QStringLiteral(
        "QScrollArea{background:#F0F1F3;border:1px solid #D2D4D9;border-radius:6px;}");
    const QString badgeStyle = QStringLiteral(
        "background:#E9F0FE;color:#2F6FEB;border-radius:4px;"
        "padding:2px 8px;font-size:11px;font-weight:600;");
    const QString grayStyle = QStringLiteral("color:#5F646C;font-size:12px;");
    const QString secStyle = QStringLiteral("color:#9AA0A8;font-size:11px;");
    const QString sepStyle = QStringLiteral(
        "QFrame{background:#ECEDEF;border:0;min-height:1px;max-height:1px;}");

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
    tab1->setStyleSheet(QStringLiteral("QWidget#TabSheet1{background:#FFFFFF;}"));
    auto *tab1Outer = new QVBoxLayout(tab1);
    tab1Outer->setObjectName(QStringLiteral("BackHeadColumn"));
    tab1Outer->setContentsMargins(0, 0, 0, 0);
    tab1Outer->setSpacing(8);

    //       只 hide、不删、不进布局；BackHeadRow 的 objectName 也留着给 c67 门禁。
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
    statusLbl_ = new QLabel(origBadges_);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    statusLbl_->setStyleSheet(badgeStyle);
    headRow->addWidget(statusLbl_);
    cornerLay->addWidget(origBadges_);

    auto *t1 = new QHBoxLayout;
    t1->setObjectName(QStringLiteral("BackColumns"));
    t1->setSpacing(10);

    auto *org = new QScrollArea;
    org->setObjectName(QStringLiteral("Pnl_Org"));
    org->setWidgetResizable(false);
    org->setAlignment(Qt::AlignCenter);   // 画布小于视口时居中（缩窗兜底）
    org->setMinimumSize(200, 300);
    orgArea_ = org;
    org->setStyleSheet(scrollStyle);
    // ⚠️ 真正生效点是 viewport 的控件级 QSS：BrushCanvas::paintEvent 硬画
    org->viewport()->setStyleSheet(QStringLiteral("background:#F0F1F3;"));
    canvas_ = new BrushCanvas;
    canvas_->setObjectName(QStringLiteral("BackRubber"));
    canvas_->setRadiusMax(100);
    canvas_->setRadius(12);
    {
        QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
        const int saved = cfg.value(QStringLiteral("backEditBrushRadius"), 12).toInt();
        if (saved >= 2 && saved <= 100)
            canvas_->setRadius(saved);
    }
    canvas_->setImageFrame(true);
    canvas_->onPick = [this](const QPointF &p) {
        beginStrokeGesture();
        onStroke(p);
    };
    canvas_->onDrag = [this](const QPointF &p) { onStroke(p); };
    canvas_->onRelease = [this] { endStrokeGesture(); };
    canvas_->onRadiusChanged = [this](int) {
        statusOverride_.clear();
        syncStatus();
        // 一次滚格一条小键，不值得为它建防抖定时器）。setRadius() 是门禁程序化
        // 驱动口，不在这里 —— 门禁基线的出厂 12 不会被写脏。
        QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
        cfg.setValue(QStringLiteral("backEditBrushRadius"), radius());
    };
    org->setWidget(canvas_);
    // 各空 ~70px。宽不再随照片宽高比走（fitPhotoArea 钉 w = 整列宽），org 吃掉
    // 全部弹性。⚠️ 别改回「两侧 stretch + org stretch=0」：多出的两段 spacing 会把
    t1->addWidget(org, 1, Qt::AlignVCenter);

    auto *side = new QVBoxLayout;
    side->setObjectName(QStringLiteral("BackToolColumn"));
    side->setContentsMargins(0, 10, 12, 0);
    side->setSpacing(6);

    auto *funBox = new QGroupBox(tr("工具"));
    funBox->setObjectName(QStringLiteral("RG_RubberFun"));
    funBox->setStyleSheet(cardStyle);
    funBox->setMinimumWidth(186);
    auto *funLay = new QVBoxLayout(funBox);
    funLay->setSpacing(2);
    auto *funPaint = new QRadioButton(tr("涂抹功能"));
    funPaint->setObjectName(QStringLiteral("RB_RubberFun0"));
    auto *funClear = new QRadioButton(tr("清除功能"));
    funClear->setObjectName(QStringLiteral("RB_RubberFun1"));
    funPaint->setChecked(rubberFun_ == 0);
    funClear->setChecked(rubberFun_ == 1);
    funRadios_ << funPaint << funClear;
    funLay->addWidget(funPaint);
    funLay->addWidget(funClear);
    connect(funPaint, &QRadioButton::clicked, this, &BackEditDialog::onRubberFunClicked);
    connect(funClear, &QRadioButton::clicked, this, &BackEditDialog::onRubberFunClicked);
    side->addWidget(funBox);

    auto *zoomBox = new QGroupBox(tr("放大"));
    zoomBox->setObjectName(QStringLiteral("RG_Zoom"));
    zoomBox->setStyleSheet(cardStyle);
    zoomBox->setMinimumWidth(186);
    // 竖向间距仍冻 2（c68 契约），横向 8 让两列不挤。
    auto *zoomLay = new QGridLayout(zoomBox);
    zoomLay->setHorizontalSpacing(8);
    zoomLay->setVerticalSpacing(2);
    zoomLay->setContentsMargins(0, 0, 0, 0);
    for (int i = 0; i < 4; ++i) {
        auto *rb = new QRadioButton(QStringLiteral("%1%").arg((i + 1) * 100));
        rb->setObjectName(QStringLiteral("RB_Zoom%1").arg(i + 1));
        rb->setChecked(i + 1 == zoom_);
        zoomRadios_ << rb;
        zoomLay->addWidget(rb, i / 2, i % 2, Qt::AlignLeft | Qt::AlignVCenter);
    }
    zoomLay->setColumnStretch(0, 1);
    zoomLay->setColumnStretch(1, 1);
    for (QRadioButton *rb : zoomRadios_)
        connect(rb, &QRadioButton::clicked, this, &BackEditDialog::onZoomClicked);
    side->addWidget(zoomBox);

    auto *opBox = new QGroupBox;
    opBox->setObjectName(QStringLiteral("GB_Operate"));
    opBox->setStyleSheet(cardStyle);
    opBox->setMinimumWidth(186);
    auto *opLay = new QVBoxLayout(opBox);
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
    opLay->addWidget(undoBtn_);
    opLay->addWidget(redoBtn_);
    opLay->addWidget(reloadBtn_);
    side->addWidget(opBox);

    runBtn_ = new QPushButton(tr("处  理"));
    runBtn_->setObjectName(QStringLiteral("Btn_Run"));
    QFont runFont = runBtn_->font();
    runFont.setBold(true);
    runBtn_->setFont(runFont);
    runBtn_->setStyleSheet(accentStyle);
    runBtn_->setMinimumWidth(186);
    side->addWidget(runBtn_);
    side->addStretch(1);
    t1->addLayout(side, 0);
    tab1Outer->addLayout(t1, 1);

    // 「涂满粘合区域后点处理」⇒ 收进底部同一行，画布区多出整整一行的高度。
    // Lbl_Hint / Lbl_Legend 的 objectName 与原文都保留（旧基线冻了它们的文字）。
    tabs_->addTab(tab1, tr("原图"));

    auto *tab2 = new QWidget;
    tab2->setObjectName(QStringLiteral("TabSheet2"));
    tab2->setStyleSheet(QStringLiteral("QWidget#TabSheet2{background:#FFFFFF;}"));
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
    newBox->viewport()->setStyleSheet(QStringLiteral("background:#F0F1F3;"));
    newView_ = new QLabel;
    newView_->setObjectName(QStringLiteral("Img_New"));
    newView_->setAlignment(Qt::AlignCenter);
    newView_->setStyleSheet(QStringLiteral("background:transparent;color:#9AA0A8;font-size:12px;"));
    newBox->setWidget(newView_);
    t2->addWidget(newBox, 1, Qt::AlignVCenter);

    // 右栏：DFM Pnl_Color 只有 134px，两个按钮和缩略全挤在角上、右下大片空白。
    auto *panel = new QWidget;
    panel->setObjectName(QStringLiteral("Pnl_Color"));
    panel->setFixedWidth(186);
    panel->setStyleSheet(QStringLiteral(
        "QWidget#Pnl_Color{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:6px;}"));
    auto *pv = new QVBoxLayout(panel);
    pv->setContentsMargins(10, 10, 10, 10);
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

    shapeBtns_.reserve(presets_.size());
    for (int i = 0; i < presets_.size(); ++i) {
        const algo::BackgroundPreset &p = presets_.at(i);
        auto *sw = new QPushButton;
        sw->setObjectName(QStringLiteral("Shape%1").arg(i + 1));
        sw->setAccessibleName(algo::backgroundPresetDisplayName(p));
        sw->setToolTip(algo::backgroundPresetDisplayName(p));
        sw->setCheckable(true);
        sw->setAutoExclusive(false);
        sw->setFocusPolicy(Qt::NoFocus);
        if (p.kind == 1) {
            sw->setFixedSize(39, 39);
            sw->setIconSize(QSize(35, 35));
            sw->setStyleSheet(swatchStyle(0, false));
            const QString img = algo::resolveBackgroundImage(specsDir_, p.imageName);
            if (!img.isEmpty())
                sw->setIcon(QIcon(img));
            imageRow->addWidget(sw);
        } else {
            sw->setFixedSize(22, 22);
            sw->setStyleSheet(swatchStyle(p.color, true));
            colorRow->addWidget(sw);
        }
        connect(sw, &QPushButton::clicked, this, [this, i] { selectPreset(i); });
        shapeBtns_ << sw;
    }
    colorRow->addStretch(1);
    imageRow->addStretch(1);

    addSec(tr("纯色"), "Lbl_SecColor");
    pv->addLayout(colorRow);
    addSep("SecSep1");
    addSec(tr("自定义"), "Lbl_SecCustom");

    backColorBtn_ = new QPushButton(tr("背景颜色"));
    backColorBtn_->setObjectName(QStringLiteral("Btn_BackColor"));
    backColorBtn_->setEnabled(false);
    backColorBtn_->setToolTip(tr("用取色器自选背景色"));
    backColorBtn_->setStyleSheet(btnStyle);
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
    backFileBtn_->setToolTip(tr("自选背景图，等比铺满裁切"));
    backFileBtn_->setStyleSheet(btnStyle);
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
    sep->setStyleSheet(QStringLiteral(
        "QFrame#OpsSep{background:#E4E5E8;border:0;min-height:1px;max-height:1px;}"));
    root->addWidget(sep);

    auto *opsRow = new QHBoxLayout;
    opsRow->setObjectName(QStringLiteral("BackEditOpsRow"));
    opsRow->setSpacing(8);
    const QString footStyle = QStringLiteral("color:#9AA0A8;font-size:11px;");
    auto *gesture = new QLabel(tr("按住左键拖动，松开结束"), this);
    gesture->setObjectName(QStringLiteral("Lbl_Gesture"));
    // 新手势是关键操作口径 ⇒ 单独用强调色，和后两条灰色补充信息分层
    gesture->setStyleSheet(QStringLiteral(
        "color:#2F6FEB;font-size:11px;font-weight:600;"));
    auto *hint = new QLabel(tr("滚动滚轮可以调节魔术擦的大小。"), this);
    hint->setObjectName(QStringLiteral("Lbl_Hint"));
    hint->setStyleSheet(footStyle);
    auto *legend = new QLabel(tr("红色 = 涂抹 · 蓝色 = 清除"), this);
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
    // 切到「抠出后」页时画笔说明换成选背景提示，避免全局操作栏说错话
    connect(tabs_, &QTabWidget::currentChanged, this,
            [gesture, hint, legend, resultFoot](int idx) {
                const bool orig = idx == 0;
                gesture->setVisible(orig);
                hint->setVisible(orig);
                legend->setVisible(orig);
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
    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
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

    setTipForRubberFun();
    refreshCanvas();
    refreshButtons();
    refreshPreview();
    syncStatus();

    // ⚠️ 宽度的真实约束是底部操作行（三条提示 + 取消/确定，c68 冻了文案），600 是
    // 量过 ops 行最小宽后取的值；门禁 c72/ops_fit 与 min_hint_fits 兜住别再缩。
    setFixedSize(600, 560);
    QTimer::singleShot(0, this, [this] {
        fitPhotoArea();
        refreshPreview();
    });
}

// 本窗由此与「默认背景设置」（TFRM_BACKSET）联动；渐变没有对应色板项 ⇒ 退到基色。
void BackEditDialog::setInitialBackground(algo::IdBgKind kind, QRgb color,
                                          const QString &imagePath)
{
    const algo::IdBgKind k = kind == algo::IdBgKind::Gradient ? algo::IdBgKind::Color : kind;
    const int idx = algo::matchBackgroundPreset(presets_, specsDir_, k, color, imagePath);
    statusOverride_.clear();
    if (idx >= 0) {
        initialIndex_ = idx;
        initialPreset_ = presets_.at(idx);
        selectPreset(idx);
    } else {
        algo::BackgroundPreset p;
        p.name = tr("当前默认");
        p.kind = k == algo::IdBgKind::Image ? 1 : 0;
        p.color = color;
        p.imageName = imagePath;
        initialPreset_ = p;
        initialIndex_ = -1;
        selectedIndex_ = -1;
        selected_ = p;
        for (QPushButton *b : shapeBtns_)
            b->setChecked(false);
        if (backColorBtn_)
            backColorBtn_->setEnabled(p.kind == 0);
        if (backFileBtn_)
            backFileBtn_->setEnabled(p.kind == 1);
        refreshPreview();
    }
    syncStatus();
}

void BackEditDialog::resizeEvent(QResizeEvent *e)
{
    QDialog::resizeEvent(e);
    fitPhotoArea();
    if (!preview_.isNull())
        refreshPreview();
}

// 宽不再随照片宽高比走（w = 整列宽），fitPhotoArea 只钉高。
// ⚠️ 视口高必须用「对话框高 - 页签行/操作栏」估算：早先用
void BackEditDialog::fitPhotoArea()
{
    if (!orgArea_ || src_.isNull())
        return;
    const int vh = qMax(120, height() - 108);
    // 44 = 右栏 186 + 右缘 12 + 间距 10 + 根 margin 20 - 取整，再 +4 让卡片 QSS
    // 边框（min-width 之外 +2）也装得下 —— 否则布局最小宽 602 > 窗宽 600，右栏被裁 2px。
    const int maxCol = qMax(200, width() - 186 - 48);
    const int w = qBound(180, maxCol, 760);
    int paneTop = vh;
    if (isVisible() && orgArea_->parentWidget()
        && orgArea_->parentWidget()->height() >= 120)
        paneTop = qMin(vh, orgArea_->parentWidget()->height());
    const int h = qMax(120, paneTop);
    orgArea_->setFixedSize(w, h);
    if (newArea_)
        newArea_->setFixedSize(w, h);
    // 画布铺满视口（比视口各边再让 1px 取整余量，保证 100% 恒不出滚动条）；
    const int availW = qMax(60, w - 4);
    const int availH = qMax(60, h - 4);
    if (canvas_)
        canvas_->setFixedSize(availW * zoom_, availH * zoom_);
}

int BackEditDialog::radius() const
{
    return canvas_ ? canvas_->radius() : 12;
}

void BackEditDialog::setRadius(int r)
{
    if (canvas_) {
        canvas_->setRadius(r);
        syncStatus();
    }
}

void BackEditDialog::setRubberFun(int fun)
{
    rubberFun_ = fun <= 0 ? 0 : 1;
    for (int i = 0; i < funRadios_.size(); ++i)
        funRadios_.at(i)->setChecked(i == rubberFun_);
    setTipForRubberFun();
}

void BackEditDialog::setTipForRubberFun()
{
    if (!tip_)
        return;
    tip_->setText(rubberFun_ == 0
                      ? tr("使用魔术擦,涂满前景和背景之间的粘合区域,然后点击\"处理\"按钮。")
                      : tr("使用魔术擦,清除前景和背景之间的粘合区域,然后点击\"处理\"按钮。"));
}

void BackEditDialog::onRubberFunClicked()
{
    rubberFun_ = funRadios_.at(1)->isChecked() ? 1 : 0;
    setTipForRubberFun();
}

void BackEditDialog::onZoomClicked()
{
    for (int i = 0; i < zoomRadios_.size(); ++i) {
        if (zoomRadios_.at(i)->isChecked()) {
            setZoom(i + 1);
            return;
        }
    }
}

void BackEditDialog::setZoom(int z)
{
    zoom_ = z < 1 ? 1 : (z > 4 ? 4 : z);
    for (int i = 0; i < zoomRadios_.size(); ++i)
        zoomRadios_.at(i)->setChecked(i + 1 == zoom_);
    refreshCanvas();
    fitPhotoArea();
    // >100% 时把视图摇到画布中心：放大后看到的应是照片中部，不是左上角。
    // 滚动条范围要等布局跑完才有值 ⇒ 投到下一帧；100% 时没有滚动条，不用摇。
    if (zoom_ > 1 && orgArea_) {
        QTimer::singleShot(0, this, [this] {
            if (!orgArea_)
                return;
            orgArea_->horizontalScrollBar()->setValue(
                orgArea_->horizontalScrollBar()->maximum() / 2);
            orgArea_->verticalScrollBar()->setValue(
                orgArea_->verticalScrollBar()->maximum() / 2);
        });
    }
}

QString BackEditDialog::backgroundName() const
{
    if (selectedIndex_ >= 0)
        return algo::backgroundPresetDisplayName(selected_);
    if (selected_.kind == 1)
        return QFileInfo(selected_.imageName).fileName();
    return QColor(selected_.color).name();
}

void BackEditDialog::syncStatus()
{
    if (radiusLbl_)
        radiusLbl_->setText(tr("笔刷 %1").arg(radius()));
    if (statusLbl_) {
        if (!statusOverride_.isEmpty())
            statusLbl_->setText(statusOverride_);
        else if (stale_)
            statusLbl_->setText(tr("已修改，请重新处理"));
        else if (!cutout_.isNull())
            statusLbl_->setText(tr("已抠图 · 可确定"));
        else if (strokes_.isEmpty())
            statusLbl_->setText(tr("尚未涂抹"));
        else
            statusLbl_->setText(tr("已涂 %1 笔").arg(strokeGroupCount()));
    }
    if (currentLbl_)
        currentLbl_->setText(tr("当前：%1").arg(backgroundName()));
}

// 旧抠图/合成图必须作废，否则确定会拿到一份和当前笔画不一致的坏结果。
void BackEditDialog::invalidateResult(bool backToOrig)
{
    if (!ran_)
        return;
    ran_ = false;
    stale_ = true;
    dirty_ = false;
    mask_ = QImage();
    cutout_ = QImage();
    preview_ = QImage();
    setPreviewLabel(newView_, QImage(),
                    tr("先在「原图」页涂满粘合区域，再点「处  理」"));
    if (backToOrig && tabs_)
        tabs_->setCurrentIndex(0);
    refreshButtons();
    syncStatus();
}

QImage BackEditDialog::rawMask() const
{
    return src_.isNull() ? QImage() : algo::paintEraserMask(src_.size(), strokes_);
}

void BackEditDialog::rebuildDisplay()
{
    if (src_.isNull()) {
        paintLayer_ = clearLayer_ = dispMask_ = srcArgb_ = tinted_ = zoomed_ = QImage();
        zoomedZoom_ = 0;
        return;
    }
    paintLayer_ = blankGray(src_.size());
    clearLayer_ = blankGray(src_.size());
    for (const algo::BackEraserStroke &s : strokes_) {
        const double r = s.radius < 1 ? 1 : double(s.radius);
        if (s.clear)
            algo::stampDisc(clearLayer_, s.pos, r, algo::kEraserSoft);
        else
            algo::stampDisc(paintLayer_, s.pos, r, algo::kEraserBg);
    }
    dispMask_ = blankGray(src_.size());
    algo::composeEraserMaskInto(dispMask_, paintLayer_, clearLayer_);
    srcArgb_ = src_.convertToFormat(QImage::Format_ARGB32);
    tinted_ = srcArgb_.copy();
    for (int y = 0; y < tinted_.height(); ++y) {
        const uchar *m = dispMask_.constScanLine(y);
        const QRgb *srow = reinterpret_cast<const QRgb *>(srcArgb_.constScanLine(y));
        QRgb *row = reinterpret_cast<QRgb *>(tinted_.scanLine(y));
        for (int x = 0; x < tinted_.width(); ++x) {
            if (m[x] == 0) {
                row[x] = srow[x];
                continue;
            }
            row[x] = tintHalf(srow[x], m[x] >= 0x80 && m[x] < 0xC0 ? kTintClear : kTintPaint);
        }
    }
    refreshZoomed();
}

void BackEditDialog::refreshZoomed()
{
    zoomed_ = tinted_.isNull() ? QImage() : algo::zoomNearest(tinted_, zoom_);
    zoomedZoom_ = zoom_;
}

void BackEditDialog::patchDisplay(const QRect &imgRect)
{
    // 兜底：中间层未就绪/尺寸不符 → 下一帧前的全量重建
    if (src_.isNull() || dispMask_.size() != src_.size()
        || srcArgb_.size() != src_.size() || tinted_.size() != src_.size()) {
        rebuildDisplay();
        return;
    }
    algo::composeEraserMaskInto(dispMask_, paintLayer_, clearLayer_, imgRect);
    const QRect cl = imgRect.intersected(dispMask_.rect());
    for (int y = cl.top(); y <= cl.bottom(); ++y) {
        const uchar *m = dispMask_.constScanLine(y);
        const QRgb *srow = reinterpret_cast<const QRgb *>(srcArgb_.constScanLine(y));
        QRgb *row = reinterpret_cast<QRgb *>(tinted_.scanLine(y));
        for (int x = cl.left(); x <= cl.right(); ++x) {
            if (m[x] == 0) {
                row[x] = srow[x];
                continue;
            }
            row[x] = tintHalf(srow[x], m[x] >= 0x80 && m[x] < 0xC0 ? kTintClear : kTintPaint);
        }
    }
    // 放大层补丁：最近邻是按位置映射的，对 bbox 局部 zoomNearest 与整图放大逐像素一致。
    // zoom 已换档时交给 refreshCanvas 的整图重建。
    if (zoomedZoom_ == zoom_ && !zoomed_.isNull()
        && zoomed_.size() == tinted_.size() * zoom_) {
        const QImage patch = algo::zoomNearest(tinted_.copy(cl), zoom_);
        QPainter p(&zoomed_);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(cl.topLeft() * zoom_, patch);
        p.end();
    }
}

void BackEditDialog::refreshCanvas()
{
    if (!canvas_)
        return;
    if (src_.isNull()) {
        canvas_->setImage(QImage());
        canvas_->setBrushScale(zoom_);
        return;
    }
    if (tinted_.size() != src_.size())
        rebuildDisplay();
    else if (zoomedZoom_ != zoom_ || zoomed_.size() != tinted_.size() * zoom_)
        refreshZoomed();
    canvas_->setImage(zoomed_);
    canvas_->setBrushScale(zoom_);
}

void BackEditDialog::refreshButtons()
{
    if (undoBtn_)
        undoBtn_->setEnabled(canUndo());
    if (redoBtn_)
        redoBtn_->setEnabled(canRedo());
    if (okBtn_)
        okBtn_->setEnabled(!preview_.isNull());
}

void BackEditDialog::refreshPreview()
{
    if (cutout_.isNull()) {
        preview_ = QImage();
        setPreviewLabel(newView_, preview_, tr("先在「原图」页涂满粘合区域，再点「处  理」"));
        return;
    }
    const algo::BackEditResult r = algo::presetToBackEditResult(selected_, specsDir_);
    preview_ = algo::composeBackEdit(cutout_, r);
    setPreviewLabel(newView_, preview_, tr("背景素材缺失"));
}

// 门禁直接调 addStroke()（不在手势里）时每条单独成组 ⇒ 旧 204 行契约不变。
void BackEditDialog::beginStrokeGesture()
{
    endStrokeGesture();
    groupOpen_ = true;
    activeCount_ = 0;
    lastGroupValid_ = false;
}

void BackEditDialog::endStrokeGesture()
{
    if (!groupOpen_)
        return;
    groupOpen_ = false;
    if (activeCount_ > 0)
        groups_ << activeCount_;
    activeCount_ = 0;
    lastGroupValid_ = false;
    refreshButtons();
    syncStatus();
}

void BackEditDialog::onStroke(const QPointF &pos)
{
    const QPointF p(pos.x() / zoom_, pos.y() / zoom_);
    const int r = radius();
    if (!groupOpen_ || !lastGroupValid_) {
        appendStroke(p, r);
        lastGroupPos_ = p;
        lastGroupValid_ = true;
    } else {
        // 快速拖动时鼠标事件稀疏 ⇒ 沿线段按半半径补点，保证笔迹不断线。
        const QPointF d = p - lastGroupPos_;
        const double len = QLineF(lastGroupPos_, p).length();
        const double step = qMax(1.0, double(r) * 0.5);
        const int n = qBound(1, int(len / step) + 1, 64);
        for (int i = 1; i <= n; ++i)
            appendStroke(lastGroupPos_ + d * (double(i) / n), r);
        lastGroupPos_ = p;
    }
    refreshCanvas();
    refreshButtons();
    syncStatus();
}

// 只落笔画、不刷屏：插值循环里可安全复用
bool BackEditDialog::appendStroke(const QPointF &pos, int radius)
{
    if (src_.isNull())
        return false;
    algo::BackEraserStroke s;
    s.pos = pos;
    s.radius = radius < 1 ? 1 : radius;
    s.clear = rubberFun_ != 0;
    strokes_ << s;
    redo_.clear();
    redoGroups_.clear();
    statusOverride_.clear();
    if (dispMask_.size() == src_.size()) {
        const double rr = s.radius < 1 ? 1 : double(s.radius);
        if (s.clear)
            algo::stampDisc(clearLayer_, s.pos, rr, algo::kEraserSoft);
        else
            algo::stampDisc(paintLayer_, s.pos, rr, algo::kEraserBg);
    }
    patchDisplay(strokeBBox(s));
    invalidateResult(true);
    if (groupOpen_)
        ++activeCount_;
    else
        groups_ << 1;
    return true;
}

void BackEditDialog::addStroke(const QPointF &pos, int radius)
{
    if (!appendStroke(pos, radius))
        return;
    refreshCanvas();
    refreshButtons();
    syncStatus();
}

void BackEditDialog::undo()
{
    if (strokes_.isEmpty())
        return;
    endStrokeGesture();
    const int n = groups_.isEmpty() ? 1 : groups_.takeLast();
    const int total = int(strokes_.size());
    const int take = qMin(n, total);
    const int from = total - take;
    // redo_ 是栈：逆序压入，redo() 的 takeLast() 才能按原顺序吐回来
    for (int i = total - 1; i >= from; --i)
        redo_ << strokes_.at(i);
    strokes_.remove(from, take);
    redoGroups_ << take;
    statusOverride_.clear();
    rebuildDisplay();   // 层里已有该组笔画，回退走全量（低频操作）
    refreshCanvas();
    invalidateResult(true);
    refreshButtons();
    syncStatus();
}

void BackEditDialog::redo()
{
    if (redo_.isEmpty())
        return;
    const int n = redoGroups_.isEmpty() ? 1 : redoGroups_.takeLast();
    const int take = qMin(n, int(redo_.size()));
    for (int i = 0; i < take; ++i)
        strokes_ << redo_.takeLast();
    groups_ << take;
    statusOverride_.clear();
    rebuildDisplay();
    refreshCanvas();
    invalidateResult(true);
    refreshButtons();
    syncStatus();
}

void BackEditDialog::reload()
{
    strokes_.clear();
    redo_.clear();
    groups_.clear();
    redoGroups_.clear();
    groupOpen_ = false;
    activeCount_ = 0;
    lastGroupValid_ = false;
    statusOverride_.clear();
    ran_ = false;
    stale_ = false;
    dirty_ = false;
    mask_ = QImage();
    cutout_ = QImage();
    preview_ = QImage();
    selected_ = initialPreset_;
    selectedIndex_ = initialIndex_;
    for (int i = 0; i < shapeBtns_.size(); ++i)
        shapeBtns_.at(i)->setChecked(i == initialIndex_);
    if (backColorBtn_)
        backColorBtn_->setEnabled(initialIndex_ < 0 && initialPreset_.kind == 0);
    if (backFileBtn_)
        backFileBtn_->setEnabled(initialIndex_ < 0 && initialPreset_.kind == 1);
    rebuildDisplay();
    refreshCanvas();
    if (tabs_)
        tabs_->setCurrentIndex(0);
    setPreviewLabel(newView_, QImage(), tr("先在「原图」页涂满粘合区域，再点「处  理」"));
    refreshButtons();
    syncStatus();
}

bool BackEditDialog::tryRun()
{
    if (src_.isNull() || strokes_.isEmpty()) {
        statusOverride_ = tr("请先涂抹粘合区域");
        syncStatus();
        return false;
    }
    mask_ = algo::processMask(algo::paintEraserMask(src_.size(), strokes_));
    cutout_ = algo::cutoutFromMask(src_, mask_);
    if (cutout_.isNull())
        return false;
    statusOverride_.clear();
    stale_ = false;
    ran_ = true;
    dirty_ = true;
    refreshPreview();
    refreshButtons();
    syncStatus();
    if (tabs_)
        tabs_->setCurrentIndex(1);
    // ⚠️ 只重贴、不把 refreshPreview() 挪到这里：refreshButtons() 依赖
    // preview_ 已生成才能启用「确定」（旧 204 行基线冻了 dlg/run/ok_enabled）。
    layout()->activate();
    if (!preview_.isNull())
        setPreviewLabel(newView_, preview_, tr("背景素材缺失"));
    return true;
}

void BackEditDialog::selectPreset(int index)
{
    if (index < 0 || index >= presets_.size())
        return;
    selectedIndex_ = index;
    selected_ = presets_.at(index);
    statusOverride_.clear();
    for (int i = 0; i < shapeBtns_.size(); ++i)
        shapeBtns_.at(i)->setChecked(i == index);
    // 复刻 Shape1MouseDown 的按钮开关：色板 → 开「背景颜色」、关「背景图片」
    if (backColorBtn_)
        backColorBtn_->setEnabled(selected_.kind == 0);
    if (backFileBtn_)
        backFileBtn_->setEnabled(selected_.kind == 1);
    refreshPreview();
    syncStatus();
}

void BackEditDialog::applyCustomColor(QRgb c)
{
    selectedIndex_ = -1;
    selected_ = algo::BackgroundPreset{};
    selected_.name = tr("自定义颜色");
    selected_.kind = 0;
    selected_.color = c;
    statusOverride_.clear();
    for (QPushButton *b : shapeBtns_)
        b->setChecked(false);
    if (backColorBtn_)
        backColorBtn_->setEnabled(true);
    if (backFileBtn_)
        backFileBtn_->setEnabled(false);
    refreshPreview();
    syncStatus();
}

bool BackEditDialog::applyCustomImage(const QString &path)
{
    if (path.isEmpty() || !QFileInfo::exists(path))
        return false;
    selectedIndex_ = -1;
    selected_ = algo::BackgroundPreset{};
    selected_.name = tr("自定义图片");
    selected_.kind = 1;
    selected_.imageName = path;
    statusOverride_.clear();
    for (QPushButton *b : shapeBtns_)
        b->setChecked(false);
    if (backColorBtn_)
        backColorBtn_->setEnabled(false);
    if (backFileBtn_)
        backFileBtn_->setEnabled(true);
    refreshPreview();
    syncStatus();
    return true;
}

} // namespace idui
