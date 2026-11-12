#include "features/idphoto/ui/RubberDialog.h"

#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QCursor>
#include <QEvent>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygon>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QSettings>

#include <algorithm>

namespace idui {

namespace {

// 左右两块画布同边长 ⇒ 两栏完全对称；95 源像素 × 4 = 380 ⇒ 恒 4 倍放大。
constexpr int kCanvasSide = 380;

// Shape_Color 的替身：可点击的「色块 + #RRGGBB」按钮。原 DFM 只有一块 TShape，
// 换色必须先切「取色功能」再点图；这里直接开系统取色器，少两步、颜色值也看得见。
class ColorSwatch : public QWidget
{
public:
    explicit ColorSwatch(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(112, 26);
        setCursor(Qt::PointingHandCursor);
        setToolTip(tr("点击选择替换色"));
    }
    QRgb color = qRgb(255, 255, 255);
    std::function<void()> onClick;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QColor fill = QColor::fromRgba(color);
        p.setPen(QColor(Theme::kBorderStrong));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        if (hover_) {
            p.setPen(QPen(QColor(Theme::kAccent), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 4, 4);
        }
        const int luma = (qRed(color) * 299 + qGreen(color) * 587
                          + qBlue(color) * 114) / 1000;
        const QColor ink = luma < 140 ? QColor(255, 255, 255) : QColor(32, 34, 38);
        const QString hex = QStringLiteral("#%1").arg(
            QString::number(color & 0xFFFFFFu, 16)
                .rightJustified(6, QLatin1Char('0')).toUpper());
        p.setPen(ink);
        p.drawText(QRect(8, 0, width() - 24, height()), Qt::AlignVCenter, hex);
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        QPolygon tri;
        const int ax = width() - 13, ay = height() / 2 - 2;
        tri << QPoint(ax, ay) << QPoint(ax + 6, ay) << QPoint(ax + 3, ay + 4);
        p.drawPolygon(tri);
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && onClick)
            onClick();
    }
    void enterEvent(QEnterEvent *) override { hover_ = true; update(); }
    void leaveEvent(QEvent *) override { hover_ = false; update(); }

private:
    bool hover_ = false;
};

// 按下/拖动 = 移动红框中心（原版「移动红色方框」）；滚轮 = 调笔刷半径。
// 故意不用 Q_OBJECT（std::function 回调，免 moc），形制同 ShoulderCanvas / ClothCanvas。
class OverviewCanvas : public QWidget
{
public:
    explicit OverviewCanvas(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setCursor(Qt::PointingHandCursor);
    }

    void setImage(const QImage &img)
    {
        img_ = img;
        update();
    }
    void setRegion(const QRectF &region) { region_ = region; update(); }
    std::function<void(const QPointF &)> onFrameMove;
    std::function<void(int)> onWheelDelta;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(Theme::kCanvasBg));
        if (img_.isNull()) {
            dst_ = QRectF();
            return;
        }
        const double s = std::min(double(width()) / img_.width(),
                                  double(height()) / img_.height());
        dst_ = QRectF((width() - img_.width() * s) / 2.0,
                      (height() - img_.height() * s) / 2.0,
                      img_.width() * s, img_.height() * s);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(dst_, img_);
        // 红框（源坐标）映射到显示层再画；框外压暗：外矩形挖洞 + OddEvenFill 一次成型。
        // ⚠️ 半透明刷分两块画会在重叠处叠深（硬规则 20），必须单路径。
        const QRectF disp(dst_.left() + region_.left() * s,
                          dst_.top() + region_.top() * s,
                          region_.width() * s, region_.height() * s);
        QPainterPath shade;
        shade.addRect(QRectF(rect()));
        shade.addRect(disp);
        shade.setFillRule(Qt::OddEvenFill);
        p.fillPath(shade, Theme::kCropShade);
        p.setPen(QPen(QColor(255, 255, 255, 220), 3));
        p.drawRect(disp);
        p.setPen(QPen(QColor(226, 45, 45), 1));
        p.drawRect(disp);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton || img_.isNull())
            return;
        moving_ = true;
        if (onFrameMove)
            onFrameMove(toSource(e->position()));
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (moving_ && onFrameMove)
            onFrameMove(toSource(e->position()));
    }
    void mouseReleaseEvent(QMouseEvent *) override { moving_ = false; }
    void wheelEvent(QWheelEvent *e) override
    {
        // ⚠️ 没接线时必须 ignore()，这里 accept() 会把滚动整个吃掉。
        if (!onWheelDelta) {
            e->ignore();
            return;
        }
        onWheelDelta(e->angleDelta().y() > 0 ? 1 : -1);
        e->accept();
    }

private:
    QPointF toSource(const QPointF &widgetPos) const
    {
        if (dst_.isEmpty() || img_.isNull())
            return {};
        const double s = dst_.width() / img_.width();
        return QPointF((widgetPos.x() - dst_.left()) / s,
                       (widgetPos.y() - dst_.top()) / s);
    }

    QImage img_;
    QRectF region_;
    QRectF dst_;
    bool moving_ = false;
};

class MagnifyCanvas : public QWidget
{
public:
    explicit MagnifyCanvas(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setFixedSize(kCanvasSide, kCanvasSide);
    }

    void setImage(const QImage &img) { img_ = img; update(); }
    void setRegion(const QRectF &region) { region_ = region; update(); }
    void setBrushRadius(int r) { radius_ = r; update(); }
    void setEraseMode(bool on) { erase_ = on; update(); }

    std::function<void(const QPointF &)> onPick;
    std::function<void(const QPointF &)> onDrag;
    std::function<void(int)> onWheelDelta;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(Theme::kCanvasBg));
        if (img_.isNull() || region_.isEmpty())
            return;
        const QImage crop = img_.copy(region_.toRect());
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(rect(), crop);
        const QPoint cur = mapFromGlobal(QCursor::pos());
        if (underMouse() && rect().contains(cur)) {
            if (erase_) {
                const double zoom = double(width()) / region_.width();
                const QPointF c(cur);
                const double r = radius_ * zoom;
                p.setPen(QPen(QColor(32, 34, 38), 1));
                p.drawEllipse(c, r + 1, r + 1);
                p.setPen(QPen(QColor(255, 255, 255), 1));
                p.drawEllipse(c, r, r);
            } else {
                for (int i = 0; i < 2; ++i) {
                    p.setPen(QPen(i == 0 ? QColor(32, 34, 38) : QColor(255, 255, 255),
                                  i == 0 ? 3 : 1));
                    const int s = 8;
                    p.drawLine(cur - QPoint(s, 0), cur + QPoint(s, 0));
                    p.drawLine(cur - QPoint(0, s), cur + QPoint(0, s));
                }
            }
        }
        // 与左侧滚动区同一圈边框（自绘，不套中间层，免得被全局 QWidget 刷灰）
        p.setPen(QColor(Theme::kBorderStrong));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton || img_.isNull())
            return;
        pressing_ = true;
        if (onPick)
            onPick(toSrc(e->pos()));
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        update();
        if (pressing_ && onDrag)
            onDrag(toSrc(e->pos()));
    }
    void mouseReleaseEvent(QMouseEvent *) override { pressing_ = false; }
    void wheelEvent(QWheelEvent *e) override
    {
        if (onWheelDelta)
            onWheelDelta(e->angleDelta().y() > 0 ? 1 : -1);
        e->accept();
    }

private:
    QPointF toSrc(const QPointF &widgetPos) const
    {
        return QPointF(region_.left() + widgetPos.x() / width() * region_.width(),
                       region_.top() + widgetPos.y() / height() * region_.height());
    }

    QImage img_;
    QRectF region_;
    int radius_ = 10;
    bool erase_ = true;
    bool pressing_ = false;
};

} // namespace

RubberDialog::RubberDialog(const QImage &image, QWidget *parent)
    : QDialog(parent)
    , src_(image)
{
    {
        QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
        const int savedR = cfg.value(QStringLiteral("rubberBrushRadius"), 10).toInt();
        if (savedR >= 2 && savedR <= 50)
            radius_ = savedR;
        // ⚠️ 不能用 value(key, 0u) + toUInt(&ok)：缺键时返回的默认 QVariant 也是
        // valid ⇒ ok 恒真、初始色变黑（实测 rdlg/color/default 0）。用 contains 判。
        if (cfg.contains(QStringLiteral("rubberColor")))
            color_ = QRgb(cfg.value(QStringLiteral("rubberColor")).toUInt());
    }
    setWindowTitle(RubberDialog::tr("精细橡皮擦"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto *hint = new QLabel(RubberDialog::tr(
        "拖动红框选区域，右侧涂抹擦除；滚动滚轮可调笔刷大小。"));
    hint->setObjectName(QStringLiteral("Lbl_Hint"));
    hint->setStyleSheet(QStringLiteral("color:#5F646C;font-size:12px;"));
    root->addWidget(hint);

    //    与原版 DFM 一致：ScrollBox_Img(8,30,484x644) / GB_Fun(505,39) / Panel_Rub(504,115)
    auto *columns = new QHBoxLayout;
    columns->setObjectName(QStringLiteral("DialogColumns"));
    columns->setSpacing(10);
    auto *leftCol = new QVBoxLayout;
    leftCol->setObjectName(QStringLiteral("LeftColumn"));
    leftCol->setSpacing(6);
    auto *rightCol = new QVBoxLayout;
    rightCol->setObjectName(QStringLiteral("RightColumn"));
    rightCol->setSpacing(8);
    columns->addLayout(leftCol);
    columns->addLayout(rightCol);

    const QString headStyle = QStringLiteral(
        "color:#5F646C;font-size:11px;font-weight:600;");

    auto *ovHead = new QLabel(RubberDialog::tr("① 原图 · 拖动红框选区域"), this);
    ovHead->setObjectName(QStringLiteral("Lbl_Overview"));
    ovHead->setStyleSheet(headStyle);
    leftCol->addWidget(ovHead);
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("ScrollArea_Img"));
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea{border:1px solid #D2D4D9;border-radius:6px;background:#FFFFFF;}"));
    auto *ov = static_cast<OverviewCanvas *>(overview_ = new OverviewCanvas(this));
    ov->setObjectName(QStringLiteral("ScrollBox_Img"));
    ov->setImage(src_);
    scroll->setWidget(overview_);
    scroll->setFixedWidth(kCanvasSide);
    scroll->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    scroll->setMinimumHeight(240);
    scroll->setAlignment(Qt::AlignCenter);
    leftCol->addWidget(scroll, 1);

    auto *funGb = new QGroupBox(RubberDialog::tr("功能选择"), this);
    funGb->setObjectName(QStringLiteral("GB_Fun"));
    auto *funLay = new QVBoxLayout(funGb);
    funLay->setContentsMargins(8, 4, 8, 6);
    funLay->setSpacing(6);

    auto *modeRow = new QHBoxLayout;
    modeRow->setSpacing(6);

    eraseMode_ = new QRadioButton(RubberDialog::tr("擦除功能"), funGb);
    eraseMode_->setObjectName(QStringLiteral("RB_Erase"));
    eraseMode_->setChecked(true);
    colorMode_ = new QRadioButton(RubberDialog::tr("取色功能"), funGb);
    colorMode_->setObjectName(QStringLiteral("RB_Color"));
    const QString segStyle = QStringLiteral(
        "QRadioButton{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:2px 8px;spacing:4px;min-height:18px;}"
        "QRadioButton:checked{background:#E9F0FE;border-color:#2F6FEB;"
        "color:#1E5AD6;font-weight:600;}"
        "QRadioButton:hover{border-color:#2F6FEB;}"
        "QRadioButton:pressed{background:#E9F0FE;}"
        "QRadioButton:disabled{color:#9AA0A8;background:#F0F1F3;border-color:#E4E5E8;}");
    eraseMode_->setStyleSheet(segStyle);
    colorMode_->setStyleSheet(segStyle);
    modeRow->addWidget(eraseMode_);
    modeRow->addWidget(colorMode_);

    // 不额外插 QWidget 布局项 —— modeRow 的项序仍是门禁冻的那套「色块之后只剩 stretch」。
    auto *colorLbl = new QLabel(RubberDialog::tr("替换色"), funGb);
    colorLbl->setObjectName(QStringLiteral("Lbl_Color"));
    colorLbl->setStyleSheet(QStringLiteral(
        "color:#5F646C;font-size:11px;border-left:1px solid #D2D4D9;"
        "padding-left:8px;margin-left:4px;"));
    modeRow->addWidget(colorLbl);
    swatch_ = new ColorSwatch(funGb);
    swatch_->setObjectName(QStringLiteral("Shape_Color"));
    modeRow->addWidget(swatch_);
    modeRow->addStretch(1);
    funLay->addLayout(modeRow);

    // 第二行只留提示条，回到原版 GB_Fun 的「蓝色提示 + 滚轮调大小」口径。
    auto *optRow = new QHBoxLayout;
    optRow->setSpacing(6);
    tipLbl_ = new QLabel(funGb);
    tipLbl_->setObjectName(QStringLiteral("Lbl_Tip"));
    tipLbl_->setWordWrap(false);
    tipLbl_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tipLbl_->setStyleSheet(QStringLiteral(
        "background:#E9F0FE;color:#2F6FEB;padding:3px 8px;border-radius:4px;font-size:11px;"));
    optRow->addWidget(tipLbl_, 1);
    funLay->addLayout(optRow);
    rightCol->addWidget(funGb);

    auto *zoomHeadRow = new QHBoxLayout;
    zoomHeadRow->setSpacing(8);
    auto *zoomHead = new QLabel(RubberDialog::tr("② 局部放大 4× · 在此涂抹"), this);
    zoomHead->setObjectName(QStringLiteral("Lbl_Zoom"));
    zoomHead->setStyleSheet(headStyle);
    zoomHeadRow->addWidget(zoomHead);
    zoomHeadRow->addStretch(1);
    statusLbl_ = new QLabel(this);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    statusLbl_->setStyleSheet(QStringLiteral("color:#9AA0A8;font-size:11px;"));
    zoomHeadRow->addWidget(statusLbl_);
    rightCol->addLayout(zoomHeadRow);

    mag_ = new MagnifyCanvas(this);
    mag_->setObjectName(QStringLiteral("Rub"));
    rightCol->addWidget(mag_, 0, Qt::AlignLeft);

    auto *opsRow = new QHBoxLayout;
    opsRow->setSpacing(6);
    auto *opsGb = new QGroupBox(this);
    opsGb->setObjectName(QStringLiteral("GB_Operate"));
    opsGb->setStyleSheet(QStringLiteral(
        "QGroupBox#GB_Operate{border:0;background:transparent;margin:0;padding:0;}"));
    auto *ops = new QHBoxLayout(opsGb);
    ops->setContentsMargins(0, 0, 0, 0);
    ops->setSpacing(4);
    const QString btnStyle = QStringLiteral(
        "QPushButton{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:3px 8px;min-height:20px;}"
        "QPushButton:hover{border-color:#2F6FEB;color:#1E5AD6;}"
        "QPushButton:pressed{background:#E9F0FE;}"
        "QPushButton:disabled{color:#9AA0A8;background:#F0F1F3;border-color:#E4E5E8;}");
    undoBtn_ = new QPushButton(RubberDialog::tr("撤 销"), opsGb);
    undoBtn_->setObjectName(QStringLiteral("Btn_Undo"));
    undoBtn_->setToolTip(RubberDialog::tr("撤销（Ctrl+Z）"));
    undoBtn_->setEnabled(false);
    undoBtn_->setStyleSheet(btnStyle);
    redoBtn_ = new QPushButton(RubberDialog::tr("恢 复"), opsGb);
    redoBtn_->setObjectName(QStringLiteral("Btn_Redo"));
    redoBtn_->setToolTip(RubberDialog::tr("恢复（Ctrl+Y）"));
    redoBtn_->setEnabled(false);
    redoBtn_->setStyleSheet(btnStyle);
    auto *reloadBtn = new QPushButton(RubberDialog::tr("重 载"), opsGb);
    reloadBtn->setObjectName(QStringLiteral("Btn_Reload"));
    reloadBtn->setToolTip(RubberDialog::tr("清空所有擦除，回到原图"));
    // 重载是「清场」的次要动作，别用实心按钮盖过右侧的主操作
    reloadBtn->setStyleSheet(btnStyle + QStringLiteral(
        "QPushButton#Btn_Reload{border-color:transparent;background:transparent;color:#5F646C;}"
        "QPushButton#Btn_Reload:hover{border-color:#D2D4D9;background:#FFFFFF;color:#1E5AD6;}"
        "QPushButton#Btn_Reload:pressed{background:#E9F0FE;}"
        "QPushButton#Btn_Reload:disabled{color:#9AA0A8;background:transparent;"
        "border-color:transparent;}"));
    ops->addWidget(undoBtn_);
    ops->addWidget(redoBtn_);
    ops->addWidget(reloadBtn);
    opsRow->addWidget(opsGb);
    opsRow->addStretch(1);
    auto *cancel = new QPushButton(RubberDialog::tr("取  消"), this);
    cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    cancel->setStyleSheet(btnStyle);
    okBtn_ = new QPushButton(RubberDialog::tr("确  定"), this);
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setStyleSheet(QStringLiteral(
        "QPushButton#Btn_Ok{background:#2F6FEB;color:#FFFFFF;border:1px solid #2F6FEB;"
        "border-radius:5px;padding:3px 12px;min-height:20px;font-weight:600;}"
        "QPushButton#Btn_Ok:hover{background:#1E5AD6;border-color:#1E5AD6;}"
        "QPushButton#Btn_Ok:pressed{background:#1747B0;border-color:#1747B0;}"
        "QPushButton#Btn_Ok:disabled{background:#E4E5E8;color:#9AA0A8;"
        "border-color:#E4E5E8;}"));
    okBtn_->setEnabled(false);
    okBtn_->setDefault(true);
    opsRow->addWidget(cancel);
    opsRow->addWidget(okBtn_);
    rightCol->addLayout(opsRow);

    root->addLayout(columns);

    // 红框边长固定 95 源像素 = 放大画布 380 的 1/4 ⇒ **恒 4 倍放大**（原版 TRubber 的
    // 精修语义；边长随图缩放会让大图上放大倍率 <1，精细度尽失）。
    regionSide_ = std::min(95.0, std::min(double(src_.width()), double(src_.height())));
    auto *mg = static_cast<MagnifyCanvas *>(mag_);
    setRegionCenter(QPointF(src_.width() / 2.0, src_.height() / 2.0));
    ov->onFrameMove = [this](const QPointF &c) { setRegionCenter(c); };
    mg->onPick = [this](const QPointF &p) { onPick(p); };
    mg->onDrag = [this](const QPointF &p) { onDrag(p); };
    mg->onWheelDelta = [this](int d) { setRadius(radius_ + d); };

    static_cast<ColorSwatch *>(swatch_)->onClick = [this] {
        const QColor c = ColorPickerDialog::getColor(QColor(color_), this,
                                                RubberDialog::tr("选择替换色"));
        if (!c.isValid())
            return;
        color_ = c.rgb();
        saveColor();
        syncColorSwatch();
    };
    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(undoBtn_, &QPushButton::clicked, this, &RubberDialog::onUndo);
    connect(redoBtn_, &QPushButton::clicked, this, &RubberDialog::onRedo);
    connect(reloadBtn, &QPushButton::clicked, this, &RubberDialog::onReload);
    connect(colorMode_, &QRadioButton::toggled, this, [this](bool on) {
        if (on)
            syncMode();
    });
    connect(eraseMode_, &QRadioButton::toggled, this, [this](bool on) {
        if (on)
            syncMode();
    });
    auto *undoShortcut = new QShortcut(QKeySequence(QKeySequence::Undo), this);
    connect(undoShortcut, &QShortcut::activated, this, &RubberDialog::onUndo);
    auto *redoShortcut = new QShortcut(QKeySequence(QKeySequence::Redo), this);
    connect(redoShortcut, &QShortcut::activated, this, &RubberDialog::onRedo);

    setRadius(radius_);
    syncColorSwatch();
    syncMode();
    refresh();
    syncButtons();

    // 大图 1:1 时视口只显示左上角，默认居中的红框会跑到视野外 ⇒ 首帧把滚动条拨到中间。
    // singleShot(0) 等布局算完 maximum；门禁不跑事件循环，不影响离线契约输出。
    QTimer::singleShot(0, this, [scroll] {
        auto center = [](QScrollBar *b) {
            if (b && b->maximum() > b->minimum())
                b->setValue((b->minimum() + b->maximum()) / 2);
        };
        center(scroll->horizontalScrollBar());
        center(scroll->verticalScrollBar());
    });

    resize(796, 580);
}

void RubberDialog::setRadius(int r)
{
    radius_ = std::clamp(r, 2, 50);
    static_cast<MagnifyCanvas *>(mag_)->setBrushRadius(radius_);
    QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
    cfg.setValue(QStringLiteral("rubberBrushRadius"), radius_);
}

void RubberDialog::syncMode()
{
    const bool erase = eraseMode_->isChecked();
    static_cast<MagnifyCanvas *>(mag_)->setEraseMode(erase);
    // 滑杆删除后，提示条要重新把「滚轮调大小」讲清楚（原版 Lbl_Tip 就是这个口径）。
    tipLbl_->setText(erase
        ? RubberDialog::tr("按住左键涂抹擦除，滚动滚轮调节笔刷大小")
        : RubberDialog::tr("点击图像拾取颜色，也可点色块选色"));
    mag_->setToolTip(erase ? RubberDialog::tr("涂抹擦除；滚轮调大小")
                           : RubberDialog::tr("点击图像取替换色"));
    drawing_ = false;
}

void RubberDialog::setRegionCenter(const QPointF &center)
{
    const double half = regionSide_ / 2.0;
    const double cx = std::clamp(center.x(), half, std::max(half, double(src_.width()) - half));
    const double cy = std::clamp(center.y(), half, std::max(half, double(src_.height()) - half));
    region_ = QRectF(cx - half, cy - half, regionSide_, regionSide_);
    static_cast<OverviewCanvas *>(overview_)->setRegion(region_);
    static_cast<MagnifyCanvas *>(mag_)->setRegion(region_);
}

QVector<algo::EraserStroke> RubberDialog::strokes() const
{
    QVector<algo::EraserStroke> out;
    for (const Gesture &g : gestures_) {
        for (const QPointF &p : g.pts) {
            algo::EraserStroke st;
            st.pos = p;
            st.radius = g.radius;
            st.color = g.color;
            out << st;
        }
    }
    return out;
}

void RubberDialog::onPick(const QPointF &pos)
{
    const int x = int(pos.x() + 0.5);
    const int y = int(pos.y() + 0.5);
    if (x < 0 || y < 0 || x >= src_.width() || y >= src_.height())
        return;
    if (colorMode_->isChecked()) {
        // 取色：采样进入时的原图（不是涂抹中的预览图）
        const QImage s = src_.format() == QImage::Format_ARGB32
                             ? src_
                             : src_.convertToFormat(QImage::Format_ARGB32);
        color_ = reinterpret_cast<const QRgb *>(s.constScanLine(y))[x];
        syncColorSwatch();
        saveColor();
        return;
    }
    Gesture g;
    g.pts << pos;
    g.radius = radius_;
    g.color = color_;
    gestures_ << g;
    drawing_ = true;
    redo_.clear();
    refresh();
    syncButtons();
}

void RubberDialog::onDrag(const QPointF &pos)
{
    if (!drawing_ || gestures_.isEmpty())
        return;
    Gesture &g = gestures_.last();
    if (!g.pts.isEmpty() && (pos - g.pts.constLast()).manhattanLength() < 2.0)
        return;
    g.pts << pos;
    refresh();
}

void RubberDialog::onUndo()
{
    if (gestures_.isEmpty())
        return;
    redo_ << gestures_.takeLast();
    drawing_ = false;
    refresh();
    syncButtons();
}

void RubberDialog::onRedo()
{
    if (redo_.isEmpty())
        return;
    gestures_ << redo_.takeLast();
    refresh();
    syncButtons();
}

void RubberDialog::onReload()
{
    gestures_.clear();
    redo_.clear();
    drawing_ = false;
    refresh();
    syncButtons();
}

void RubberDialog::refresh()
{
    const QImage preview = algo::eraserPaint(src_, strokes());
    static_cast<OverviewCanvas *>(overview_)->setImage(preview);
    static_cast<MagnifyCanvas *>(mag_)->setImage(preview);
}

void RubberDialog::syncButtons()
{
    undoBtn_->setEnabled(!gestures_.isEmpty());
    redoBtn_->setEnabled(!redo_.isEmpty());
    okBtn_->setEnabled(!gestures_.isEmpty());
    statusLbl_->setText(gestures_.isEmpty()
        ? RubberDialog::tr("尚未修改")
        : RubberDialog::tr("已擦除 %1 笔").arg(gestures_.size()));
}

void RubberDialog::syncColorSwatch()
{
    if (auto *sw = static_cast<ColorSwatch *>(swatch_)) {   // ColorSwatch 无 Q_OBJECT ⇒ 只能 static_cast
        sw->color = color_;
        sw->update();
    }
}

void RubberDialog::saveColor()
{
    QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
    cfg.setValue(QStringLiteral("rubberColor"), uint(color_));
}

} // namespace idui
