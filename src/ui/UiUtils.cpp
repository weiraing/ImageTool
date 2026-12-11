#include "ui/UiUtils.h"

#include "core/config/AppConfig.h"
#include "core/io/ImageIO.h"
#include "ui/Theme.h"
#include "ui/widgets/ParamCard.h"

#include <QAbstractSpinBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPrintDialog>
#include <QPrinter>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QDesktopServices>
#include <QDir>
#include <QSizePolicy>
#include <QThreadPool>
#include <QUrl>

namespace ui {

QScrollArea *wrapParamScroll(QWidget *page)
{
    auto *scroll = new QScrollArea;
    scroll->setObjectName(QStringLiteral("ParamScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidgetResizable(true);
    scroll->setWidget(page);
    return scroll;
}

namespace {

// 宿主控件右侧「非输入区」的宽度：可编辑下拉框的下拉箭头与数字框上下按钮恰好同为 16px。
// ⚠️ 改样式表里的宽度时这里要一起改，否则单位会压到箭头/按钮上。
constexpr int kTrailingWidth = 16;
// 无按钮宿主：单位贴右缘，只让开边框+内衬。
constexpr int kEdgePad = 3;
constexpr int kUnitGap = 2;
// 紧凑框（unitCompact）：单位留一点呼吸空隙（贴死边框观感太挤），省下的宽度仍大头给数字。
constexpr int kEdgePadCompact = 2;
constexpr int kUnitGapCompact = 2;
// 数值居中区域的右界 = 单位左缘 - 这个间隔（数值在「框左缘～单位左缘」一段内居中，见 placeUnitSuffix）。
constexpr int kNumUnitGap = 2;

// 宿主右侧要避让的宽度：带箭头/按钮的按按钮区算，NoButtons 数字框只留贴边内衬。
int trailingWidthFor(const QWidget *host)
{
    if (host->property("unitCompact").toBool())
        return kEdgePadCompact;
    if (const auto *spin = qobject_cast<const QAbstractSpinBox *>(host))
        return spin->buttonSymbols() == QAbstractSpinBox::NoButtons ? kEdgePad : kTrailingWidth;
    return kTrailingWidth;
}

// 宿主控件的输入区（可编辑下拉框和数字框内部都挂着一个 QLineEdit）。
// ⚠️ QAbstractSpinBox::lineEdit() 是 protected，数字框只能靠 findChild 取；下拉框有公开 lineEdit()。
QLineEdit *hostLineEdit(QWidget *host)
{
    if (auto *combo = qobject_cast<QComboBox *>(host))
        return combo->lineEdit();
    if (qobject_cast<QAbstractSpinBox *>(host))
        return host->findChild<QLineEdit *>();
    return nullptr;
}

// 输入区（内部 QLineEdit）「右边线 - 文本区右缘」的右内衬标定值存这个属性：QSS border+padding
// 与 QLineEdit 内部文本余量都不体现在 contentsRect 上，没法按几何反推（实测会白空 ~9px）。
constexpr char kUnitInsetProp[] = "unitInsetCalibrated";

// 标定右内衬：清零 text margin、临时切右对齐（此时最右墨迹列 = 文本区右缘，与文本内容无关），
// grab 实扫后恢复原对齐。数字墨色深、边框浅灰，阈值可分；空输入框量不到就不设标定值。
void calibrateUnitInset(QLineEdit *le)
{
    le->ensurePolished();
    le->setTextMargins(0, 0, 0, 0);
    const Qt::Alignment savedAlign = le->alignment();
    le->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const QPixmap pm = le->grab();
    const QImage img = pm.toImage();
    const double dpr = pm.devicePixelRatio() > 0 ? pm.devicePixelRatio() : 1.0;
    int glyphRight = -1;   // 最右「墨迹」列（设备像素）
    for (int x = img.width() - 1; x >= 0 && glyphRight < 0; --x) {
        for (int y = 0; y < img.height(); ++y) {
            if (qGray(img.pixelColor(x, y).rgba()) < 150) {
                glyphRight = x;
                break;
            }
        }
    }
    le->setAlignment(savedAlign);
    if (glyphRight < 0)
        return;
    const int textRight = int(glyphRight / dpr);   // le 本地坐标（逻辑 px）
    le->setProperty(kUnitInsetProp, qMax(0, le->width() - 1 - textRight));
}

// 把「单位」标签摆到宿主内部右侧（箭头/按钮左边），并给输入区右侧留出它的宽度。
// 单独抽出来是因为它有两个触发源：宿主尺寸变化、以及标签自己换了文字（宽度变了）。
void placeUnitSuffix(QWidget *host, QLabel *label)
{
    if (!host || !label)
        return;

    const QFontMetrics fm(label->font());
    const int w = fm.horizontalAdvance(label->text());
    const int h = qMin(label->sizeHint().height(), qMax(12, host->height() - 4));
    const bool compact = host->property("unitCompact").toBool();
    const int trailing = trailingWidthFor(host);
    const int gap = compact ? kUnitGapCompact : kUnitGap;
    label->setGeometry(host->width() - trailing - gap - w,
                       (host->height() - h) / 2, w, h);
    label->raise();

    if (QLineEdit *le = hostLineEdit(host)) {
        const QVariant inset = le->property(kUnitInsetProp);
        if (!inset.isValid())
            return;   // 未标定（兜底路径）：只摆标签，text margin 等标定后再设
        // 数值在「输入框左缘 ～ 单位左缘 - kNumUnitGap」一段内居中：右 text margin 把文本区
        // 右界钉到那里，AlignHCenter 自然落在剩下的区间。⚠️ margin-free 文本区右缘不能按
        // contentsRect 反推（会白空 ~9px，见 kUnitInsetProp 注释），用标定值换算。
        const int areaRight = le->x() + le->width() - 1 - inset.toInt();
        const int need = areaRight - (label->x() - kNumUnitGap);
        le->setTextMargins(0, 0, qMax(0, need), 0);
    }
}

// 监听宿主的尺寸变化 / 标签的换字，随时把单位摆回去。
// 生命周期挂在宿主上（构造时传 parent）—— 宿主一析构，它和标签一起走。
class UnitSuffixPlacer : public QObject
{
public:
    UnitSuffixPlacer(QWidget *host, QLabel *label)
        : QObject(host), host_(host), label_(label), lineEdit_(hostLineEdit(host))
    {
        host->installEventFilter(this);
        label->installEventFilter(this);
        // 宿主 Resize 早于内部 lineEdit 重排：只听宿主会让 rightGap 按旧几何算，单位让位偏小。
        if (lineEdit_)
            lineEdit_->installEventFilter(this);
    }

    void place()
    {
        if (placing_)
            return;
        placing_ = true;
        if (lineEdit_ && !lineEdit_->property(kUnitInsetProp).isValid())
            calibrateUnitInset(lineEdit_);
        placeUnitSuffix(host_, label_);
        placing_ = false;
    }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (obj == host_) {
            switch (ev->type()) {
            case QEvent::Resize:
                place();
                break;
            case QEvent::Show:
            case QEvent::StyleChange:
                // QSS 的 polish 时序可能晚于首次标定（attach 发生在构造期），Show/StyleChange
                // 时内衬才算数 —— 作废标定值重测一次。
                if (lineEdit_)
                    lineEdit_->setProperty(kUnitInsetProp, QVariant());
                place();
                break;
            default:
                break;
            }
        } else if (obj == label_) {
            switch (ev->type()) {
            case QEvent::LayoutRequest:
            case QEvent::FontChange:
                place();
                break;
            default:
                break;
            }
        } else if (obj == lineEdit_ && ev->type() == QEvent::Resize) {
            place();
        }
        return QObject::eventFilter(obj, ev);
    }

private:
    QWidget *host_;
    QLabel *label_;
    QLineEdit *lineEdit_;
    bool placing_ = false;
};

QLabel *attachUnitSuffixImpl(QWidget *host, const QString &unit)
{
    auto *label = new QLabel(unit, host);
    label->setObjectName(QStringLiteral("UnitSuffix"));
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // 只是「画」在框里：鼠标事件穿透（点它等于点输入框），也不进焦点链。
    label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    label->setFocusPolicy(Qt::NoFocus);

    // 比正文小一号（9pt → 8pt）。⚠️ 字号在代码里定：要立刻量宽度给宿主加宽。
    QFont f = host->font();
    if (f.pointSizeF() > 1.0)
        f.setPointSizeF(f.pointSizeF() - 1.0);
    label->setFont(f);

    // ⚠️ 颜色/字号走控件自己的样式表：挂在 QComboBox/QAbstractSpinBox 下的 QLabel 收不到全局
    //    ID 选择器，会被 QGroupBox QLabel 按默认深色画；控件级样式表优先级最高，最稳。
    label->setStyleSheet(QStringLiteral("color: %1; background: transparent;"
                                        " font-size: 8pt; padding: 0px;")
                             .arg(QLatin1String(theme::kTextMuted)));

    // 数值水平居中；居中区域由 placeUnitSuffix 用右 text margin 收到「单位左缘前」——
    // 有单位 = 在「框左缘～单位左缘」一段内居中（宽值如 115.00 不会挤到单位），无单位 = 全框居中。
    if (QLineEdit *le = hostLineEdit(host))
        le->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);

    // 给宿主右侧腾出单位的位置（hugSpin/hugEditableCombo 定宽时没算单位 → 读 maximumWidth 作基准再加）。
    // ⚠️ extra 不含避让宽度（kTrailingWidth/kEdgePad，见 trailingWidthFor）—— 那两处已算过，再加会顶破一行两列/三列的卡片右边界。
    const QFontMetrics fm(f);
    const int extra = kUnitGap + fm.horizontalAdvance(unit) + 2;   // +2 防裁字余量（已按「尽量窄」收紧）
    if (host->maximumWidth() != QWIDGETSIZE_MAX
        && host->minimumWidth() == host->maximumWidth()) {
        host->setFixedWidth(host->maximumWidth() + extra);
    } else {
        host->setMinimumWidth(host->sizeHint().width() + extra);
    }

    auto *placer = new UnitSuffixPlacer(host, label);   // 自己注册事件过滤器，宿主析构时一起回收
    placer->place();
    return label;
}

} // namespace

QString tipNamed(const QString &name, const QString &desc)
{
    return QLatin1String("<b>") + name.toHtmlEscaped() + QLatin1String("</b><br>")
           + desc.toHtmlEscaped();
}

void requestThumbnail(const QString &path, const QSize &max, const QPointer<QObject> &owner,
                      std::function<void(const QImage &)> onReady)
{
    QThreadPool::globalInstance()->start([path, max, owner, onReady = std::move(onReady)] {
        const QImage thumb = algo::loadThumbnail(path, max);
        // 投递给 qApp 而不是 owner.data()：判空与传参之间对象可能析构（R07 同类）；
        // 落地时经 QPointer 守卫兜底
        QMetaObject::invokeMethod(qApp, [owner, onReady, thumb] {
            if (owner)
                onReady(thumb);
        }, Qt::QueuedConnection);
    });
}

void syncDirButton(QPushButton *btn, const QString &dir, const QString &prefix,
                   const QString &emptyText)
{
    if (!btn)
        return;

    // 目录名的「末段」才是按钮上要显示的；像 "C:/" 这种取不出末段的也按「没选」处理。
    const QString name = QFileInfo(dir).fileName();
    if (name.isEmpty()) {
        btn->setText(emptyText);
        btn->setToolTip(QString());
        return;
    }

    btn->setText(QString::fromUtf8("%1：%2").arg(prefix, name));
    btn->setToolTip(dir);
}

QString pickDirectory(QWidget *parent, const QString &title, const QString &startDir)
{
    return QFileDialog::getExistingDirectory(parent, title, startDir);
}

QString defaultOutputDir(const QString &picked, const QString &sourcePath,
                         const QString &subdirName)
{
    if (!picked.isEmpty())
        return picked;

    const QString base = sourcePath.isEmpty() ? appconfig::rootDir()
                                              : QFileInfo(sourcePath).absolutePath();
    return base + QLatin1Char('/') + subdirName;
}

QLabel *attachUnitSuffix(QComboBox *combo, const QString &unit)
{
    return combo ? attachUnitSuffixImpl(combo, unit) : nullptr;
}

QLabel *attachUnitSuffix(QAbstractSpinBox *spin, const QString &unit)
{
    return spin ? attachUnitSuffixImpl(spin, unit) : nullptr;
}

void setUnitSuffix(QLabel *label, const QString &unit)
{
    if (!label)
        return;
    label->setText(unit);
    // setText 会发 LayoutRequest 让 UnitSuffixPlacer 重排，但那依赖事件送达；立即重排兜底
    // （标定值存在输入区属性上，这里读得到，text margin 一步到位）。
    if (QWidget *host = label->parentWidget())
        placeUnitSuffix(host, label);
}

void stampBrushStroke(QPainter &p, const QPointF &from, const QPointF &to,
                      double radius, const QBrush &brush)
{
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(brush);
    const double step = std::max(1.0, radius / 4.0);
    const QLineF seg(from, to);
    const int n = int(std::ceil(seg.length() / step));
    for (int i = 0; i <= n; ++i)
        p.drawEllipse(seg.pointAt(double(i) / std::max(n, 1)), radius, radius);
}

bool printImageCentered(QWidget *parent, const QImage &img, const QString &dialogTitle,
                        const QString &printerName)
{
    QPrinter printer(QPrinter::HighResolution);
    if (!printerName.isEmpty())
        printer.setPrinterName(printerName);
    QPrintDialog dialog(&printer, parent);
    dialog.setWindowTitle(dialogTitle);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    QPainter painter(&printer);
    // 打印机打开失败（脱机/驱动问题）时绘制调用全部静默无效，不能当成功报给调用方
    if (!painter.isActive())
        return false;
    const QRectF page = painter.viewport();
    QSizeF size(img.size());
    size.scale(page.size(), Qt::KeepAspectRatio);
    const QPointF topLeft((page.width() - size.width()) / 2.0,
                          (page.height() - size.height()) / 2.0);
    painter.drawImage(QRectF(topLeft, size), img);
    return true;
}

namespace {

// 跟着按钮的 EnabledChange 事件换图标的过滤器（QSS 接管绘制后 QIcon::Disabled 不会被画，
// 只能在状态变化时主动换图标，见 UiUtils.h 里 paintIconOnState）。
class IconStateFilter : public QObject
{
public:
    IconStateFilter(QAbstractButton *btn, const QString &glyph, int px,
                    QColor normal, QColor disabled, QColor checked)
        : QObject(btn), btn_(btn), glyph_(glyph), px_(px)
        , normal_(std::move(normal)), disabled_(std::move(disabled))
        , checked_(std::move(checked))
    {
        // 选中态没有对应的 QEvent，只能挂按钮自己的 toggled 信号。
        if (btn_ && checked_.isValid()) {
            btn_->setCheckable(true);
            connect(btn_, &QPushButton::toggled, this, [this] { apply(); });
        }
        apply();
    }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (ev->type() == QEvent::EnabledChange)
            apply();
        return QObject::eventFilter(obj, ev);
    }

private:
    void apply()
    {
        if (!btn_)
            return;
        QColor c = normal_;
        if (!btn_->isEnabled())
            c = disabled_;
        else if (checked_.isValid() && btn_->isChecked())
            c = checked_;
        btn_->setIcon(theme::iconDual(glyph_, px_, c, disabled_));
    }

    QPointer<QAbstractButton> btn_;
    QString glyph_;
    int px_;
    QColor normal_;
    QColor disabled_;
    QColor checked_;
};

} // namespace

void paintIconOnState(QAbstractButton *btn, const QString &glyph, int px,
                      const QColor &normal, const QColor &disabled,
                      const QColor &checked)
{
    if (!btn)
        return;
    btn->setIconSize(QSize(px, px));
    new IconStateFilter(btn, glyph, px, normal, disabled, checked);
}

// 单色图标 + 三态换色：常态主文字色、悬停灰度再亮一档、按下强调色、禁用淡化。
// QSS 接管后 QIcon 的 Mode 不生效，跟 IconStateFilter 一样靠事件主动换。
class MonoIconStateFilter : public QObject
{
public:
    MonoIconStateFilter(QPushButton *btn, const QString &glyph, int px, bool offWhenChecked,
                        bool accentWhenChecked)
        : QObject(btn), btn_(btn), glyph_(glyph), px_(px), offWhenChecked_(offWhenChecked),
          accentWhenChecked_(accentWhenChecked)
    {
        btn_->setAttribute(Qt::WA_Hover, true);
        btn_->installEventFilter(this);
        connect(btn_, &QPushButton::pressed, this, [this] { press_ = true; apply(); });
        connect(btn_, &QPushButton::released, this, [this] { press_ = false; apply(); });
        connect(btn_, &QPushButton::toggled, this, [this] { apply(); });
        apply();
    }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (obj == btn_) {
            if (ev->type() == QEvent::HoverEnter) {
                hover_ = true;
                apply();
            } else if (ev->type() == QEvent::HoverLeave) {
                hover_ = false;
                press_ = false;
                apply();
            } else if (ev->type() == QEvent::EnabledChange) {
                apply();
            }
        }
        return QObject::eventFilter(obj, ev);
    }

private:
    void apply()
    {
        if (!btn_)
            return;
        QColor ink;
        if (offWhenChecked_) {
            // checked=折叠(关闭态灰)；未 checked=展开(启用态强调色)。
            if (!btn_->isEnabled())
                ink = QColor(theme::kTextMuted);
            else if (!btn_->isChecked())
                ink = QColor(press_ ? theme::kAccentPressed
                                    : hover_ ? theme::kAccentHover : theme::kAccent);
            else
                ink = QColor(press_ ? theme::kAccent
                                    : hover_ ? theme::kTextSecondary : theme::kTextMuted);
        } else {
            ink = QColor(theme::kTextSecondary);
            if (!btn_->isEnabled())
                ink = QColor(theme::kTextMuted);
            else if (press_)
                ink = QColor(theme::kAccent);
            else if (hover_)
                ink = QColor(theme::kText);
            else if (accentWhenChecked_ && btn_->isChecked())
                ink = QColor(theme::kAccent);   // 「开着」的状态本身要有色，别只靠底色
        }
        btn_->setIcon(theme::icon(glyph_, px_, ink));
    }

public:
    void setGlyph(const QString &glyph)
    {
        if (glyph_ == glyph)
            return;
        glyph_ = glyph;
        apply();
    }

private:
    QPointer<QPushButton> btn_;
    QString glyph_;
    int px_;
    bool offWhenChecked_ = false;
    bool accentWhenChecked_ = false;
    bool hover_ = false;
    bool press_ = false;
};

void paintMonoIconOnInteraction(QPushButton *btn, const QString &glyph, int px,
                                bool offWhenChecked, bool accentWhenChecked)
{
    if (!btn)
        return;
    btn->setIconSize(QSize(px, px));
    new MonoIconStateFilter(btn, glyph, px, offWhenChecked, accentWhenChecked);
}

// 过滤器是按钮的子对象（构造函数里 QObject(btn)），按类型找回来改字形。
void setMonoIconGlyph(QPushButton *btn, const QString &glyph)
{
    if (!btn)
        return;
    const QObjectList kids = btn->children();
    for (QObject *child : kids) {
        if (auto *filter = dynamic_cast<MonoIconStateFilter *>(child)) {
            filter->setGlyph(glyph);
            return;
        }
    }
}

void setSwatchIcon(QPushButton *btn, const QColor &color, const QString &tip)
{
    if (!btn)
        return;
    constexpr int kSide = 14;
    const qreal dpr = btn->devicePixelRatioF();
    QPixmap pm(qRound(kSide * dpr), qRound(kSide * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(color);
    QPainter p(&pm);
    p.setPen(QColor(0, 0, 0, 70));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(0.5, 0.5, kSide - 1.0, kSide - 1.0));
    p.end();

    btn->setIcon(QIcon(pm));
    btn->setIconSize(QSize(kSide, kSide));
    btn->setToolTip(tip);
}

void hugCombo(QComboBox *combo, int minWidth)
{
    ParamCard::hugContents(combo);
    combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    combo->setMinimumWidth(minWidth);
}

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

} // namespace ui
