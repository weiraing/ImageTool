#include "ui/Theme.h"

#include "core/config/AppConfig.h"

#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QFile>
#include <QDebug>
#include <QFont>
#include <QHash>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QSvgRenderer>

namespace {

// 语义名 → 编译进二进制的 Phosphor 图标资源（:/icons 前缀，见 CMakeLists 的
// qt_add_resources；图标来自 Phosphor Icons v2.1.1，MIT）。
// 风格口径：**regular 圆角描边为主**（轻量、不压字）；只把「尺寸极小靠形状识别」的
// chevronDown/chevronUp（下拉框/数字框箭头 ~10px，描边会糊）和 play/stop（强调色按钮
// 上的白色实心形状更有份量）保留 fill。窗口标题栏按钮同样是 regular。
// 新增图标：从 @phosphor-icons/core 取 assets/regular/<name>.svg（⚠️ regular 无风格后缀，
// fill 是 <name>-fill.svg）存到 resources/icons/regular/<语义名>.svg，再在下面登记一行。
QString iconResource(const QString &name)
{
    static const QHash<QString, QString> kMap = {
        {"doc", "regular/doc"},             {"compress", "regular/compress"},
        {"mosaic", "regular/mosaic"},       {"idcard", "regular/idcard"},
        {"superres", "regular/superres"},   // 图像超分与增强（sparkle：AI 增强）
        {"add", "regular/add"},             {"folder", "regular/folder"},
        {"remove", "regular/remove"},       {"clear", "regular/clear"},
        {"rotateR", "regular/rotateR"},     {"rotateL", "regular/rotateL"},
        {"invert", "regular/invert"},       {"fit", "regular/fit"},
        {"ruler", "regular/ruler"},         {"corners", "regular/corners"},
        {"check", "regular/check"},         {"crop", "regular/crop"},
        {"undo", "regular/undo"},           {"run", "fill/run"},
        {"stop", "fill/stop"},              {"save", "regular/save"},
        {"computer", "regular/computer"},   {"drive", "regular/drive"},
        {"image", "regular/image"},         {"refresh", "regular/refresh"},
        {"chevronDown", "fill/chevronDown"}, {"chevronUp", "fill/chevronUp"},
        {"up", "regular/up"},               {"print", "regular/print"},
        {"info", "regular/info"},           {"help", "regular/help"},
        {"pen", "regular/pen"},             {"font", "regular/font"},
        {"load", "regular/load"},           {"upLevel", "regular/upLevel"},
        {"winMin", "regular/winMin"},       {"winMax", "regular/winMax"},
        {"winRestore", "regular/winRestore"}, {"winClose", "regular/winClose"},
    };
    return kMap.value(name);
}

QPixmap glyphPixmap(const QString &name, int px, const QColor &color);   // 定义在本文件下方
QString arrowUrl(const QString &glyph, const QColor &color, int displayPx)
{
    static QHash<QString, QString> cache;
    const QString key = QStringLiteral("%1|%2|%3").arg(glyph, color.name()).arg(displayPx);
    if (cache.contains(key))
        return cache.value(key);

    // 缓存目录跟着软件走（cache/theme），不再写系统临时目录 —— 便携、可随时删掉重建
    const QString dir = AppConfig::moduleCacheDir(QStringLiteral("theme"));
    const QString file = QStringLiteral("%1/%2-%3-%4.png")
                             .arg(dir, glyph, color.name().mid(1))
                             .arg(displayPx);
    if (!QFile::exists(file)) {
        // 走 glyphPixmap 的 SVG 渲染（内部已 2x 超采样），落盘成 QSS 能用的 PNG
        glyphPixmap(glyph, displayPx, color).save(file, "PNG");
    }
    const QString url = QStringLiteral("url(%1)").arg(file);
    cache.insert(key, url);
    return url;
}

// 把矢量图标画成一张透明底的位图（SVG 编译进二进制，运行时不落盘、不用带资源文件）
QPixmap glyphPixmap(const QString &name, int px, const QColor &color)
{
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);

    QFile f(QStringLiteral(":/icons/%1.svg").arg(iconResource(name)));
    if (!f.open(QIODevice::ReadOnly))
        return pm;   // 语义名还没进映射表：透明位图兜底，别让调用方崩

    QByteArray svg = f.readAll();
    // Phosphor 的 path 不自带 fill（继承根节点 currentColor）→ 注入目标色
    svg.replace(QByteArrayLiteral("fill=\"currentColor\""),
                "fill=\"" + color.name(QColor::HexRgb).toUtf8() + "\"");
    QSvgRenderer renderer(svg);
    if (!renderer.isValid())
        return pm;

    // 2x 超采样后标回逻辑尺寸：高分屏与缩小场景都不糊
    QImage img(px * 2, px * 2, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    renderer.render(&p, QRectF(0, 0, px * 2, px * 2));
    p.end();
    img.setDevicePixelRatio(2.0);
    return QPixmap::fromImage(img);
}

// 全局样式表的真源在 resources/theme/style.qss（{{token}} 占位，见文件头注释），
// 经 qrc 编进 exe 后从这里读 —— C++ 里不再内嵌任何 CSS 文本。
constexpr const char *kStyleResource = ":/theme/style.qss";


QString buildStyleSheet()
{
    QFile file{QLatin1String(kStyleResource)};
    QString s;
    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
        s = QString::fromUtf8(file.readAll());
    else
        qWarning("Theme: style sheet resource %s missing (qrc not linked?)", kStyleResource);
    const QPair<const char *, const char *> tokens[] = {
        {"{{accent}}", Theme::kAccent},
        {"{{accentHover}}", Theme::kAccentHover},
        {"{{accentPressed}}", Theme::kAccentPressed},
        {"{{accentSoft}}", Theme::kAccentSoft},
        {"{{window}}", Theme::kWindowBg},
        {"{{surface}}", Theme::kSurface},
        {"{{sidebar}}", Theme::kSidebarBg},
        {"{{hover}}", "#F0F1F4"},
        {"{{border}}", Theme::kBorder},
        {"{{borderStrong}}", Theme::kBorderStrong},
        {"{{text}}", Theme::kText},
        {"{{secondary}}", Theme::kTextSecondary},
        {"{{muted}}", Theme::kTextMuted},
        {"{{warning}}", Theme::kWarning},
        {"{{success}}", Theme::kSuccess},
    };
    for (const auto &t : tokens)
        s.replace(QLatin1String(t.first), QLatin1String(t.second));

    // 下拉框 / 数字框的箭头：没有现成图片资源，用矢量图标现画成 PNG 再替换进来
    const QColor arrowColor(Theme::kTextSecondary);
    s.replace(QLatin1String("{{arrowDown}}"), arrowUrl(QStringLiteral("chevronDown"), arrowColor, 10));
    s.replace(QLatin1String("{{arrowUp}}"), arrowUrl(QStringLiteral("chevronUp"), arrowColor, 8));
    return s;
}

} // namespace

QIcon Theme::icon(const QString &name, int px, const QColor &color)
{
    static QHash<QString, QIcon> cache;
    const QString key = QStringLiteral("%1|%2|%3").arg(name).arg(px).arg(color.name());
    if (cache.contains(key))
        return cache.value(key);

    QPixmap pm = glyphPixmap(name, px, color);
    cache.insert(key, QIcon(pm));
    return cache.value(key);
}

QPushButton *Theme::iconButton(const QString &glyph, const QString &tip, int side)
{
    auto *b = new QPushButton;
    b->setIcon(icon(glyph, 16));
    b->setIconSize(QSize(16, 16));
    b->setFixedSize(side, side);
    b->setProperty("iconOnly", true);
    b->setCursor(Qt::PointingHandCursor);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    return b;
}

QPushButton *Theme::windowButton(const QString &glyph, const QString &tip)
{
    // 自绘标题栏上的窗口按钮：无边框、无圆角、悬停才出底色（与系统标题栏一致的手感）。
    // 尺寸走样式表（min/max-width/height），因为 QSS 的 min-height 会覆盖 setFixedSize 的 min。
    auto *b = new QPushButton;
    b->setIcon(icon(glyph, 14, QColor(kTextSecondary)));
    b->setIconSize(QSize(14, 14));
    b->setProperty("winBtn", true);
    b->setCursor(Qt::ArrowCursor);
    b->setFocusPolicy(Qt::NoFocus);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    return b;
}

QPushButton *Theme::glyphButton(const QString &glyph, const QString &text, const QString &tip)
{
    auto *b = new QPushButton(text);
    b->setIcon(icon(glyph, 15));
    b->setIconSize(QSize(15, 15));
    // 没给提示就不设：按钮上已经写着名字，悬停再重复一遍是噪声
    b->setToolTip(tip);
    b->setAccessibleName(text);
    return b;
}

QPushButton *Theme::accentButton(const QString &glyph, const QString &text, const QString &tip)
{
    auto *b = new QPushButton(text);
    // 强调底上的图标必须是白色；但禁用态底色会变成浅灰，白图标会「消失」，
    // 所以这里给 QIcon 另备一套 Disabled 位图（不能用 QIcon 自动淡化的 Normal 图）。
    QIcon ic;
    ic.addPixmap(glyphPixmap(glyph, 15, QColor(Qt::white)), QIcon::Normal);
    ic.addPixmap(glyphPixmap(glyph, 15, QColor(kTextMuted)), QIcon::Disabled);
    b->setIcon(ic);
    b->setIconSize(QSize(15, 15));
    b->setProperty("accent", true);
    b->setToolTip(tip);
    b->setAccessibleName(text);
    return b;
}

void Theme::apply(QApplication *app)
{
    QFont font(QStringLiteral("Microsoft YaHei UI"), 9);
    app->setFont(font);

    // 复选框/单选钮的指示器由原生样式绘制（见样式表里 ::indicator 的说明）。
    // 它的「勾选填充色」既不看样式表、也不看 QPalette::Highlight，而是取
    // QPalette::Accent（Qt 6.6 新增角色，Windows 11 样式用它）——默认值来自系统
    // 强调色（实测 #005393 深蓝），和本项目的 kAccent 蓝明显不同调。
    // 把 Accent 与 Highlight 一并对齐主题色，原生控件、文本选区、列表选中统一成同一种蓝。
    QPalette pal = app->palette();
    pal.setColor(QPalette::Accent, QColor(kAccent));
    pal.setColor(QPalette::Highlight, QColor(kAccent));
    pal.setColor(QPalette::HighlightedText, QColor(kSurface));
    app->setPalette(pal);

    app->setStyleSheet(buildStyleSheet());
}

namespace {
class WheelGuard : public QObject {
protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel)
            return false;
        auto *w = qobject_cast<QWidget *>(watched);
        if (!w || w->hasFocus())
            return false;
        for (QWidget *p = w->parentWidget(); p; p = p->parentWidget()) {
            if (auto *area = qobject_cast<QAbstractScrollArea *>(p)) {
                QApplication::sendEvent(area, event);
                return true;
            }
        }
        return false;
    }
};
WheelGuard g_wheelGuard;
}

void Theme::applyWheelGuard(QWidget *root)
{
    for (QComboBox *box : root->findChildren<QComboBox *>())
        box->installEventFilter(&g_wheelGuard);
    for (QAbstractSpinBox *spin : root->findChildren<QAbstractSpinBox *>())
        spin->installEventFilter(&g_wheelGuard);
}
