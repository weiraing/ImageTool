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
#include <QWheelEvent>

// 滚轮+空格缩放的空格键态：只声明用到的 user32 导出函数，避免 windows.h 的宏与 Qt 头文件打架。
#ifdef Q_OS_WIN
extern "C" __declspec(dllimport) short __stdcall GetKeyState(int nVirtKey);
#endif

namespace idui {

namespace {

// 窗口与展示区几何（用户口径：窗口随照片自适应，图片四周不留空缺）。
// 视口 = 夹在 [300,718]×[300,590] 的「源图 + 4」（+4 = QSS 1px 边框 ×2，保证贴合档整图
// 不出滚动条）；窗宽 = 视口宽 + 182（右侧 140 工具列 + 间距 + 边距，c73 门禁冻这个关系）
// ⇒ [482,900]；窗高 = 视口高 + 108（页签行 + 底部操作行 + 边距）⇒ [408,698]。
constexpr int kMaxDialogH = 698;   // DFM 高度上限（超高照片钳此值）
constexpr int kMaxViewH = 590;     // 视口高上限
constexpr int kMinViewH = 300;     // 视口高下限（右栏工具列的硬约束）
constexpr int kChromeH = 108;      // 视口之外的窗高开销（页签行 + 底部操作行 + 边距）
constexpr int kViewW = 450;       // 图像区视口宽（用户口径：定值 300×1.5，照片 contain 缩放贴合）
constexpr int kChromeW = 182;     // 视口之外的窗宽开销（右栏 + 间距 + 边距 + 窗框）
// 缩放停靠点（×贴合档）：贴合窗口 = 最小档，最大 = 5×初始（用户口径）。五档几何步进；
// 档位入口 = 滚轮+空格（画布）/ 窗体滚轮，「重置缩放」回贴合档。
constexpr double kZoomStops[5] = {1.0, 1.5, 2.25, 3.5, 5.0};

// 右栏操作钮图标（撤销/恢复/重载/重置缩放）：32×32 绘制、16×16 显示（2× 超采样），
// 线条取按钮文字色，禁用态给浅色 —— 不引外部资源，几何即语义。
// kind：0=撤销(↶) 1=恢复(↷) 2=重载(⟳) 3=重置缩放(取景框)
QPixmap opIconPixmap(int kind, const QColor &c)
{
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(c, 3.0);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    if (kind == 0 || kind == 1) {
        // 上半圆弧：撤销 = 左端箭头向下，恢复 = 右端箭头向下（镜像）
        p.drawArc(QRectF(7, 5, 18, 18), 0 * 16, 180 * 16);
        QPolygonF head;
        if (kind == 0) {
            head << QPointF(7, 22) << QPointF(2.6, 14.5) << QPointF(11.4, 14.5);
        } else {
            head << QPointF(25, 22) << QPointF(20.6, 14.5) << QPointF(29.4, 14.5);
        }
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        p.drawPolygon(head);
    } else if (kind == 2) {
        // 圆弧留缺口，缺口端一枚顺时针箭头（⟳）
        p.drawArc(QRectF(7, 5, 18, 18), 30 * 16, 300 * 16);
        QPolygonF head;
        head << QPointF(27.5, 5.5) << QPointF(19.5, 3.5) << QPointF(25.5, 11.5);
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        p.drawPolygon(head);
    } else {
        // 取景框四角 + 中心块（重置回贴合窗口）
        p.drawPolyline(QVector<QPointF>{QPointF(4, 12), QPointF(4, 5), QPointF(12, 5)});
        p.drawPolyline(QVector<QPointF>{QPointF(20, 5), QPointF(28, 5), QPointF(28, 12)});
        p.drawPolyline(QVector<QPointF>{QPointF(28, 20), QPointF(28, 27), QPointF(20, 27)});
        p.drawPolyline(QVector<QPointF>{QPointF(12, 27), QPointF(4, 27), QPointF(4, 20)});
        p.fillRect(QRectF(12.5, 12.5, 7, 7), c);
    }
    p.end();
    return pm;
}

QIcon opIcon(int kind, const QColor &normal, const QColor &disabled)
{
    QIcon icon;
    icon.addPixmap(opIconPixmap(kind, normal), QIcon::Normal);
    icon.addPixmap(opIconPixmap(kind, disabled), QIcon::Disabled);
    return icon;
}

// 涂抹/清除的画布染色（原版截图实测：涂抹=绿色 Transparent，一组皮肤串里另有红/蓝变体）。
constexpr int kTintPaint = 0x00FF00;   // clLime（涂抹标记的显示染色，原版皮肤=绿色 Transparent）

QRgb tintHalf(QRgb c, int tint)
{
    return qRgb((qRed(c) + ((tint >> 16) & 0xFF)) / 2,
                (qGreen(c) + ((tint >> 8) & 0xFF)) / 2,
                (qBlue(c) + (tint & 0xFF)) / 2);
}

// 显示染色：仅 0xFF 涂抹标记染绿；0x80（已擦除）与 0x00 显示原图（原版清除=恢复原状）。
QImage retint(const QImage &srcArgb, const QImage &markLayer, const QRect &region = QRect())
{
    QImage out = region.isEmpty() ? srcArgb.copy() : srcArgb.copy(region);
    const QRect rc = region.isEmpty() ? srcArgb.rect() : region.intersected(srcArgb.rect());
    const int dx = rc.left(), dy = rc.top();
    for (int y = rc.top(); y <= rc.bottom(); ++y) {
        const uchar *m = markLayer.constScanLine(y);
        const QRgb *srow = reinterpret_cast<const QRgb *>(srcArgb.constScanLine(y));
        QRgb *row = reinterpret_cast<QRgb *>(out.scanLine(y - dy));
        for (int x = rc.left(); x <= rc.right(); ++x)
            if (m[x] == 0xFF)
                row[x - dx] = tintHalf(srow[x], kTintPaint);
    }
    return out;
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
    // 目标尺寸取滚动区**外框**而非 label 当前尺寸 —— label 会被上一张 pixmap 撑大
    // （widgetResizable 按内容放大），按它缩放 = 大图永远缩不回去、滚动条常驻，
    // 「抠出后」页曾只能滚动看局部。减 2px = QSS 1px 边框 ×2；label 钉成视口大小，
    // KeepAspectRatio 居中（灰带浮底同旧观感），任何尺寸都不再出滚动条。
    QSize avail = lbl->size();
    if (QScrollArea *box = qobject_cast<QScrollArea *>(lbl->parentWidget()->parentWidget()))
        avail = box->size() - QSize(2, 2);
    if (avail.width() > 48 && avail.height() > 48)
        pm = pm.scaled(avail, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    lbl->setFixedSize(avail);
    lbl->setPixmap(pm);
}

} // namespace

namespace {

// 最近邻整数倍放大（任意倍数）：原版显示缓冲是整数最近邻采样；100% 时 1:1 原尺寸
// （原版截图实测：AutoSize 图贴 TScrollBox，无 ×3 —— FormShow 的 ×3 仅是画布控件初值）。
// Color.ini（原版 TFRM_BACK 的色板持久化，口径见 CUT15 §1.6）：Color1..5 = 纯色槽
// （R/G/B 分键），BackImage = 自定义背景图路径，CurColor = 上次选中槽位。
// 落在 AppConfig 根目录（IMTOOL_ROOT 测试重定向天然生效）。
QString colorIniPath()
{
    return AppConfig::rootDir() + QStringLiteral("/Color.ini");
}

struct ColorIniState
{
    QRgb colors[5];
    bool hasColor[5];
    QString backImage;
    bool exists = false;
};

ColorIniState loadColorIni()
{
    ColorIniState st;
    for (int i = 0; i < 5; ++i) {
        st.colors[i] = 0xFFFFFFFF;
        st.hasColor[i] = false;
    }
    QSettings s(colorIniPath(), QSettings::IniFormat);
    st.exists = QFileInfo::exists(colorIniPath());
    for (int i = 1; i <= 5; ++i) {
        const QVariant r = s.value(QStringLiteral("Palette/Color%1/R").arg(i));
        const QVariant g = s.value(QStringLiteral("Palette/Color%1/G").arg(i));
        const QVariant b = s.value(QStringLiteral("Palette/Color%1/B").arg(i));
        if (r.isValid() && g.isValid() && b.isValid()) {
            st.colors[i - 1] = qRgb(r.toInt(), g.toInt(), b.toInt());
            st.hasColor[i - 1] = true;
        }
    }
    st.backImage = s.value(QStringLiteral("State/BackImage")).toString();
    return st;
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

    // 免得被全局 QSS 反超。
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
    zoomLbl_->setStyleSheet(badgeStyle);
    headRow->addWidget(zoomLbl_);   // 初始文本由 updateFitZoom→applyZoom 落（贴合 = 100%）
    statusLbl_ = new QLabel(origBadges_);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    statusLbl_->setStyleSheet(badgeStyle);
    headRow->addWidget(statusLbl_);
    cornerLay->addWidget(origBadges_);

    auto *t1 = new QHBoxLayout;
    t1->setObjectName(QStringLiteral("BackColumns"));
    t1->setSpacing(10);

    QWidget *org = buildOrigPane(scrollStyle);
    // 两侧各空 ~70px。宽不随照片宽高比走（fitPhotoArea 钉 w = 整列宽），org 吃掉全部弹性。⚠️ 别改回「两侧 stretch + org stretch=0」：多出的两段 spacing 会挤坏布局。
    t1->addWidget(org, 1, Qt::AlignVCenter);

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

    setTipForRubberFun();
    refreshCanvas();
    refreshButtons();
    refreshPreview();
    syncStatus();

    // ⚠️ 宽度的真实约束是底部操作行（三条提示 + 取消/确定，c68 冻了文案），600 是量过 ops 行最小宽后取的值；门禁 c72/ops_fit 与 min_hint_fits 兜住别再缩。
    // DFM 原为 987×698 固定；现随源图自适应（视口贴照片 + 右栏/页签/操作行开销），
    // poScreenCenter（QDialog 默认对父窗口居中）。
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
    // 连续缩放（贴合=最小档 … 3×贴合=最大）：画布持源级缓冲，放大最近邻块状感（原版口径）。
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
        // 以指针为锚的缩放：锚 = 指针下的源图点（画布坐标/当前档）+ 其视口位置；换档后由
        // applyZoom 回解滚动值，指针下的内容保持原地（超界由滚动范围自动钳制）。
        zoomAnchorVp_ = canvas_->mapTo(orgArea_->viewport(), widgetPos.toPoint());
        zoomAnchorSrc_ = QPointF(widgetPos.x() / zoomFactor_, widgetPos.y() / zoomFactor_);
        zoomAnchorValid_ = true;
        setZoom(zoomLevel_ + delta);
    };
    updateFitZoom();   // 开窗即贴合窗口（最小档）
    canvas_->onRadiusChanged = [this](int) {
        statusOverride_.clear();
        syncStatus();
        // 滚轮一次滚一格，值小不值得防抖；setRadius() 是门禁程序化驱动口、不在这里落盘 —— 门禁基线的出厂 12 不会被写脏。
        QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
        cfg.setValue(QStringLiteral("backEditBrushRadius"), radius());
    };
    org->setWidget(canvas_);
    return org;
}

// 右栏：工具（涂抹/清除）+ 操作（撤销|恢复/重载|重置缩放 2×2）+ 处理（强调色）。
QLayout *BackEditDialog::buildToolColumn(const QString &cardStyle, const QString &btnStyle,
                                         const QString &softStyle, const QString &accentStyle)
{
    auto *side = new QVBoxLayout;
    side->setObjectName(QStringLiteral("BackToolColumn"));
    side->setContentsMargins(0, 10, 12, 0);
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
    funPaint->setChecked(rubberFun_ == 0);
    funClear->setChecked(rubberFun_ == 1);
    funRadios_ << funPaint << funClear;
    funLay->addWidget(funPaint);
    funLay->addWidget(funClear);
    connect(funPaint, &QRadioButton::clicked, this, &BackEditDialog::onRubberFunClicked);
    connect(funClear, &QRadioButton::clicked, this, &BackEditDialog::onRubberFunClicked);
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
    // 滚轮+空格缩放（替代原版 RG_Zoom 固定档位钮）的复位口：一键回 100% 并把视图摇回左上。
    resetZoomBtn_ = new QPushButton(tr("重置缩放"));
    resetZoomBtn_->setObjectName(QStringLiteral("Btn_ResetZoom"));
    resetZoomBtn_->setAccessibleName(QStringLiteral("重置缩放"));
    resetZoomBtn_->setStyleSheet(softStyle);
    // 竖排一行一个：四钮全宽铺列（网格跨两列），内边距收窄统一视觉
    for (QPushButton *b : {undoBtn_, redoBtn_, reloadBtn_, resetZoomBtn_})
        b->setStyleSheet(softStyle + QStringLiteral(
                             "QPushButton{padding:3px 4px;}"));
    resetZoomBtn_->setEnabled(zoomLevel_ != 0);
    // 图标：正常态取按钮文字色，禁用态取其禁用文字色（QSS 同源）， QIcon 双模式自动切换
    const QColor iconC(0x5F, 0x64, 0x6C);
    const QColor iconDis(0x9A, 0xA0, 0xA8);
    undoBtn_->setIcon(opIcon(0, iconC, iconDis));
    undoBtn_->setIconSize(QSize(16, 16));
    redoBtn_->setIcon(opIcon(1, iconC, iconDis));
    redoBtn_->setIconSize(QSize(16, 16));
    reloadBtn_->setIcon(opIcon(2, iconC, iconDis));
    reloadBtn_->setIconSize(QSize(16, 16));
    resetZoomBtn_->setIcon(opIcon(3, iconC, iconDis));
    resetZoomBtn_->setIconSize(QSize(16, 16));
    connect(resetZoomBtn_, &QPushButton::clicked, this, [this] {
        setZoom(0);
        if (orgArea_) {
            orgArea_->horizontalScrollBar()->setValue(0);
            orgArea_->verticalScrollBar()->setValue(0);
        }
    });
    opLay->addWidget(undoBtn_, 0, 0, 1, 2);
    opLay->addWidget(redoBtn_, 1, 0, 1, 2);
    opLay->addWidget(reloadBtn_, 2, 0, 1, 2);
    opLay->addWidget(resetZoomBtn_, 3, 0, 1, 2);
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
    panel->setFixedWidth(134);   // DFM：Pnl_Color 134 宽
    panel->setStyleSheet(QStringLiteral(
        "QWidget#Pnl_Color{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:6px;}"));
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
    backFileBtn_->setToolTip(tr("自选背景图，等比铺满裁切"));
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

// 原版 FormMouseWheelDown 0x5802E4 / Up 0x580324：窗体级滚轮 = 缩放 z±1（画布上的滚轮归
// TBackRubber = 半径，BrushCanvas::wheelEvent 已处理并 accept）。向下滚 = 放大（原版 Down → Min(4, idx+1)）。
void BackEditDialog::wheelEvent(QWheelEvent *e)
{
    if (src_.isNull() || tabs_->currentIndex() != 0) {
        e->ignore();
        return;
    }
    const int d = e->angleDelta().y() < 0 ? 1 : -1;
    setZoom(zoomLevel_ + d);
    e->accept();
}

// 两块展示区统一视口 kViewW×viewH_（宽固定收窄，照片 contain 缩放贴合，左右不留空缺）；
// 两页同宽同高，切页与处理前后布局零变化（用户口径）。画布尺寸 = 源图 × zoomFactor_（连续
// 缩放，贴合=最小档），由 refreshCanvas 钉 —— 超界走滚动条（原版口径）。
void BackEditDialog::fitPhotoArea()
{
    if (orgArea_)
        orgArea_->setFixedSize(kViewW, viewH_);
    if (newArea_)
        newArea_->setFixedSize(kViewW, viewH_);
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

void BackEditDialog::setZoom(int level)
{
    // 缩放档 [0,4]：0 = 贴合窗口（最小档），4 = 5×贴合（最大档）；入口 = 滚轮+空格（画布）/
    // 窗体滚轮（原版 FormMouseWheelDown/Up 方向）。「重置缩放」= 回贴合档。
    zoomLevel_ = level < 0 ? 0 : (level > 4 ? 4 : level);
    applyZoom();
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
    return algo::paintEraserMask(src_.size(), strokes_);
}

// 既有抠图 matte 进场：alpha = 底稿抠图；其边缘生成预置绿圈（仅显示指示）。
void BackEditDialog::setBaseMatte(const QImage &matte)
{
    if (matte.isNull() || src_.isNull() || matte.size() != src_.size())
        return;
    baseMatte_ = matte.convertToFormat(QImage::Format_ARGB32);
    seedMask_ = algo::matteEdgeBand(baseMatte_, 12);   // 带宽 = 出厂笔刷半径 12
    rebuildDisplay();
    refreshCanvas();
    syncStatus();
}

void BackEditDialog::rebuildDisplay()
{
    if (src_.isNull()) {
        markLayer_ = srcArgb_ = tinted_ = QImage();
        return;
    }
    // 单标记层按笔画时间顺序盖章（后到优先），预置绿圈铺底 —— 撤销/重载只动笔画层，绿圈常驻。
    markLayer_ = seedMask_.isNull() ? blankGray(src_.size())
                                    : seedMask_.convertToFormat(QImage::Format_Grayscale8);
    for (const algo::BackEraserStroke &s : strokes_) {
        const double r = s.radius < 1 ? 1 : double(s.radius);
        algo::stampDisc(markLayer_, s.pos, r, s.clear ? algo::kEraserSoft : algo::kEraserBg);
    }
    srcArgb_ = src_.convertToFormat(QImage::Format_ARGB32);
    tinted_ = retint(srcArgb_, markLayer_);
}

// 贴合窗口档 = contain（视口内框 QSS 边框 ×2 扣除后与源图的较小比）——缩放最小档；最大 3×。
// kViewW/viewH_ 是常量布局值，直接算，不等布局跑完（构造期即可用）。
void BackEditDialog::updateFitZoom()
{
    if (src_.isNull())
        return;
    fitZoom_ = qMin(double(kViewW - 2) / src_.width(), double(viewH_ - 2) / src_.height());
    applyZoom();
}

void BackEditDialog::applyZoom()
{
    zoomFactor_ = fitZoom_ * kZoomStops[zoomLevel_];
    if (zoomLbl_)
        zoomLbl_->setText(tr("缩放 %1%").arg(int(kZoomStops[zoomLevel_] * 100 + 0.5)));
    if (resetZoomBtn_)
        resetZoomBtn_->setEnabled(zoomLevel_ != 0);
    refreshCanvas();
    // 滚动定位投到下一帧：滚动条范围要等布局跑完才有值。
    // ① 指针锚（滚轮+空格）：换档后同一源图点仍留在同一视口位置 —— 放大以指针为中心；
    // ② 无锚的程序化换档：摇到画布中心（放大后看到的应是照片中部，不是左上角）；
    // ③ 贴合档整图装得下无滚动条（重置摇回左上在按钮 lambda 里）。
    if (orgArea_) {
        QTimer::singleShot(0, this, [this] {
            if (!orgArea_)
                return;
            auto *hs = orgArea_->horizontalScrollBar();
            auto *vs = orgArea_->verticalScrollBar();
            if (zoomAnchorValid_) {
                hs->setValue(qRound(zoomAnchorSrc_.x() * zoomFactor_) - zoomAnchorVp_.x());
                vs->setValue(qRound(zoomAnchorSrc_.y() * zoomFactor_) - zoomAnchorVp_.y());
                zoomAnchorValid_ = false;
            } else if (zoomLevel_ > 0) {
                hs->setValue(hs->maximum() / 2);
                vs->setValue(vs->maximum() / 2);
            }
        });
    }
}

void BackEditDialog::refreshCanvas()
{
    if (!canvas_)
        return;
    if (src_.isNull()) {
        canvas_->setImage(QImage());
        return;
    }
    if (tinted_.size() != src_.size())
        rebuildDisplay();
    // 画布持源级缓冲，widget = 源图 × zoomFactor，画布内部按 widget/img 比例等比显示
    // （放大最近邻块状感、缩小时平滑）。toImage 直出源图坐标 ⇒ onStroke 不再做档位折算；
    // 光标半径 = radius(源图像素) × brushScale(默认 1) × dst/img 比(=zoomFactor)。
    // qRound 而非 qCeil：贴合档受约束维 = 视口内框的浮点表示可能偏大 1ulp，qCeil 会多出
    // 1px 触发滚动条（qRound 回到整值）；另一维远小于边界，四舍五入无副作用。
    canvas_->setFixedSize(qRound(src_.width() * zoomFactor_), qRound(src_.height() * zoomFactor_));
    canvas_->setImage(tinted_);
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
    // 画布持源级缓冲 ⇒ toImage 直出源图坐标（半径语义 = 源图像素，任何缩放档一致）。
    const QPointF p = pos;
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
    if (markLayer_.size() == src_.size()) {
        const double rr = s.radius < 1 ? 1 : double(s.radius);
        algo::stampDisc(markLayer_, s.pos, rr, s.clear ? algo::kEraserSoft : algo::kEraserBg);
        // 只重染本笔 bbox：region 版 retint 返回区域副本，CompositionMode_Source 写回
        // tinted_ 对应区域（画布经 refreshCanvas 的 setImage 重新共享新缓冲），免全量重建。
        const QRect cl = strokeBBox(s).intersected(markLayer_.rect());
        const QImage patch = retint(srcArgb_, markLayer_, cl);
        QPainter p(&tinted_);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(cl.topLeft(), patch);
        p.end();
    }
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
    // 原版口径：背景在进对话框前已抠好（baseMatte），处理 = 把涂抹/清除的修边合并进既有抠图。
    if (src_.isNull())
        return false;
    // 单标记层按笔画时间顺序盖章（后到优先）：涂抹 0xFF → 补抠背景；清除 0x80 → 恢复人像。
    const QImage strokeMask =
        algo::processMask(algo::paintEraserMask(src_.size(), strokes_, seedMask_));
    cutout_ = algo::composeAdjustedCutout(src_, baseMatte_, strokeMask);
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
    okBtn_->setFocus();   // 原版 Btn_Ok.SetFocus
    // ⚠️ 只重贴、不把 refreshPreview() 挪到这里：refreshButtons() 依赖 preview_ 已生成才能启用「确定」（旧 204 行基线冻了 dlg/run/ok_enabled）。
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
    lastCustomImage_ = path;   // Color.ini 的 BackImage 槽（确定时落盘）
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

// 原版写 Color.ini（0x57FCDC）：五个纯色槽 + 上次选中槽位 + 自定义背景图路径。
void BackEditDialog::persistColorIni()
{
    QSettings s(colorIniPath(), QSettings::IniFormat);
    for (int i = 0; i < 5 && i < presets_.size(); ++i) {
        const QRgb c = presets_.at(i).color;
        s.setValue(QStringLiteral("Palette/Color%1/R").arg(i + 1), qRed(c));
        s.setValue(QStringLiteral("Palette/Color%1/G").arg(i + 1), qGreen(c));
        s.setValue(QStringLiteral("Palette/Color%1/B").arg(i + 1), qBlue(c));
    }
    // CurColor：1..8 = 色板槽位；自定义（未选中任何槽）= 6+（原版自定义走 Image 槽分支）。
    s.setValue(QStringLiteral("State/CurColor"),
               selectedIndex_ >= 0 ? selectedIndex_ + 1 : 6);
    s.setValue(QStringLiteral("State/BackImage"),
               selected_.kind == 1 ? selected_.imageName : lastCustomImage_);
    s.sync();
}

} // namespace idui
