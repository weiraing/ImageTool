#include "ui/UiUtils.h"

#include "core/config/AppConfig.h"
#include "core/io/ImageIO.h"
#include "ui/Theme.h"

#include <QAbstractSpinBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QThreadPool>

namespace ui {

namespace {

// 宿主控件右侧「非输入区」的宽度 —— 单位标签要摆在它左边，输入区留白也要避开它。
//   · 可编辑 QComboBox 的下拉箭头：Theme 样式表 `QComboBox::drop-down { width: 16px; }`
//   · QSpinBox / QDoubleSpinBox 的上下按钮：`width: 15px` + 1px 左边框 = 16
// 两者恰好同为 16，所以一个常量够用。⚠️ 改样式表里的宽度时这里要一起改，
// 否则单位会压到箭头/按钮上（或离得太远）。
constexpr int kTrailingWidth = 16;
constexpr int kUnitGap = 6;

// 宿主控件的输入区：可编辑下拉框和数字框内部都挂着一个 QLineEdit。
// ⚠️ QAbstractSpinBox::lineEdit() 是 **protected** 的（QSpinBox / QDoubleSpinBox 也没公开它），
//    所以数字框只能靠 findChild 取到内部那个 lineEdit；下拉框有公开的 lineEdit()。
QLineEdit *hostLineEdit(QWidget *host)
{
    if (auto *combo = qobject_cast<QComboBox *>(host))
        return combo->lineEdit();
    if (qobject_cast<QAbstractSpinBox *>(host))
        return host->findChild<QLineEdit *>();
    return nullptr;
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
    label->setGeometry(host->width() - kTrailingWidth - kUnitGap - w,
                       (host->height() - h) / 2, w, h);
    label->raise();   // 盖在 lineEdit 之上（同父同层，后建的本来就在上面，这里只是保险）

    // 输入区会一直铺到箭头/按钮左边 —— 不给它留白，长数字就会钻到单位底下。
    // 用输入框自己的几何反推「距宿主右边缘还有多远」，这样不受样式表内边距影响。
    if (QLineEdit *le = hostLineEdit(host)) {
        const QRect g = le->geometry();
        const int rightGap = host->width() - (g.x() + g.width());
        const int need = kTrailingWidth + kUnitGap + w + 4 - rightGap;
        le->setTextMargins(0, 0, qMax(0, need), 0);
    }
}

// 监听宿主的尺寸变化 / 标签的换字，随时把单位摆回去。
// 生命周期挂在宿主上（构造时传 parent）—— 宿主一析构，它和标签一起走。
class UnitSuffixPlacer : public QObject
{
public:
    UnitSuffixPlacer(QWidget *host, QLabel *label)
        : QObject(host), host_(host), label_(label)
    {
        host->installEventFilter(this);
        label->installEventFilter(this);   // setText → LayoutRequest（宽度变了）
    }

    void place() { placeUnitSuffix(host_, label_); }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (obj == host_) {
            switch (ev->type()) {
            case QEvent::Resize:
            case QEvent::Show:
            case QEvent::StyleChange:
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
        }
        return QObject::eventFilter(obj, ev);
    }

private:
    QWidget *host_;
    QLabel *label_;
};

// QComboBox / QAbstractSpinBox 两种宿主的公共实现：建标签、设字体与样式、
// 给宿主加宽、挂事件过滤器、先摆一次。
QLabel *attachUnitSuffixImpl(QWidget *host, const QString &unit)
{
    auto *label = new QLabel(unit, host);
    label->setObjectName(QStringLiteral("UnitSuffix"));   // 名字保留，便于排查
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // 只是「画」在框里：鼠标事件穿透（点它等于点输入框），也不进焦点链。
    label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    label->setFocusPolicy(Qt::NoFocus);

    // 比正文小一号（应用字体是 9pt 微软雅黑 → 这里 8pt）。
    // ⚠️ 字号在代码里定，不能只靠样式表 —— attachUnitSuffix 要立刻量它的宽度来给
    //    宿主加宽，样式表的字体要等 polish 之后才生效，那时已经量晚了。
    QFont f = host->font();
    if (f.pointSizeF() > 1.0)
        f.setPointSizeF(f.pointSizeF() - 1.0);
    label->setFont(f);

    // ⚠️ 颜色/字号走**控件自己的样式表**，不用全局 `QLabel#UnitSuffix`：
    //    实测挂在 QComboBox / QAbstractSpinBox 下的 QLabel 收不到全局的 ID 选择器
    //    （`#UnitSuffix` / `QLabel#UnitSuffix` 都不生效），于是颜色被
    //    `QGroupBox QLabel{color:{{text}}}` 按默认深色画出来了（实测像素 #1B1B1B）。
    //    控件级样式表优先级最高，且不受这条规则影响，最稳。
    label->setStyleSheet(QStringLiteral("color: %1; background: transparent;"
                                        " font-size: 8pt; padding: 0px;")
                             .arg(QLatin1String(Theme::kTextMuted)));

    // 给宿主右侧腾出单位的位置：单位不进控件自己的文字，定宽时自然没把它算进去。
    // hugEditableCombo() / hugSpin() 都用 setFixedWidth 定宽 → 这里读 maximumWidth() 拿基准再加。
    // ⚠️ extra **不含 kTrailingWidth** —— hugSpin 的 kSpinChrome(42) 与 hugEditableCombo 的 +48
    //    里都已经算过箭头/按钮的宽度，这里再加一次会让控件凭空宽 16px：整行（addRow）看不出问题，
    //    一放进「一行两列 / 三列」就顶破卡片右边界，输入框右边框被裁（用户反馈过「内存块」那一格）。
    const QFontMetrics fm(f);
    const int extra = kUnitGap + fm.horizontalAdvance(unit) + 4;
    if (host->maximumWidth() != QWIDGETSIZE_MAX
        && host->minimumWidth() == host->maximumWidth()) {
        host->setFixedWidth(host->maximumWidth() + extra);
    } else {
        host->setMinimumWidth(host->sizeHint().width() + extra);
    }

    new UnitSuffixPlacer(host, label);   // 自己注册事件过滤器，宿主析构时一起回收
    placeUnitSuffix(host, label);        // 先摆一次（首次 show 前宿主尺寸可能还是默认值，之后会被纠正）
    return label;
}

} // namespace

void requestThumbnail(const QString &path, const QSize &max, const QPointer<QObject> &owner,
                      std::function<void(const QImage &)> onReady)
{
    // 缩略图是「发出去就不管」的任务 → 用 QThreadPool::start，不必造一个用不到的 QFuture
    QThreadPool::globalInstance()->start([path, max, owner, onReady = std::move(onReady)] {
        const QImage thumb = algo::loadThumbnail(path, max);
        QMetaObject::invokeMethod(owner.data(), [onReady, thumb] { onReady(thumb); },
                                  Qt::QueuedConnection);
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

    btn->setText(QCoreApplication::translate("UiUtils", "%1：%2").arg(prefix, name));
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

    const QString base = sourcePath.isEmpty() ? AppConfig::rootDir()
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
    // setText 会发 LayoutRequest 让 UnitSuffixPlacer 重排，但那依赖事件送达；
    // 这里直接再摆一次，保证「换单位」立刻生效（标签宽度是随文字变的）。
    if (QWidget *host = label->parentWidget())
        placeUnitSuffix(host, label);
}

bool printImageCentered(QWidget *parent, const QImage &img, const QString &dialogTitle)
{
    QPrinter printer(QPrinter::HighResolution);
    QPrintDialog dialog(&printer, parent);
    dialog.setWindowTitle(dialogTitle);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    QPainter painter(&printer);
    const QRectF page = painter.viewport();
    QSizeF size(img.size());
    size.scale(page.size(), Qt::KeepAspectRatio);
    const QPointF topLeft((page.width() - size.width()) / 2.0,
                          (page.height() - size.height()) / 2.0);
    painter.drawImage(QRectF(topLeft, size), img);
    return true;
}

} // namespace ui
