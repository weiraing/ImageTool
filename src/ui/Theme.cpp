#include "ui/Theme.h"

#include "core/config/AppConfig.h"

#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QFile>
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

const char *kStyleTemplate = R"CSS(QWidget {
    color: {{text}};
    background: {{window}};
    font-size: 12px;
}
QMainWindow, QDialog { background: {{window}}; }

/* ---------- 左侧导航 ---------- */
#Sidebar {
    background: {{sidebar}};
    border-right: 1px solid {{border}};
}
#Brand { background: transparent; }
#BrandMark {
    background: {{accent}};
    border-radius: 8px;
    color: #FFFFFF;
    font-size: 15px;
    font-weight: 700;
}
#BrandTitle {
    font-size: 13px;
    font-weight: 700;
    color: {{text}};
    background: transparent;
}
#BrandSub {
    font-size: 10px;
    color: {{muted}};
    background: transparent;
}
#NavSection {
    font-size: 10px;
    color: {{muted}};
    background: transparent;
    padding-left: 8px;
    letter-spacing: 1px;
}
#NavFooter {
    font-size: 10px;
    color: {{muted}};
    background: transparent;
    padding: 0 8px;
}
QPushButton[navItem="true"] {
    text-align: left;
    padding: 7px 10px 7px 11px;
    border: none;
    border-left: 3px solid transparent;
    border-radius: 7px;
    background: transparent;
    font-size: 12px;
    color: {{text}};
}
QPushButton[navItem="true"]:hover { background: {{hover}}; }
QPushButton[navItem="true"]:checked {
    background: {{accentSoft}};
    border-left: 3px solid {{accent}};
    color: {{accentHover}};
    font-weight: 600;
}

/* ---------- 顶部参数区（Tab） ---------- */
#PageTitle { font-size: 14px; font-weight: 700; background: transparent; }
#PageSubtitle { font-size: 11px; color: {{muted}}; background: transparent; }

QTabWidget::pane {
    background: {{surface}};
    border: 1px solid {{border}};
    border-radius: 8px;
    top: -1px;
}
QTabBar { background: transparent; qproperty-drawBase: 0; }
QTabBar::tab {
    background: transparent;
    border: 1px solid transparent;
    border-bottom: none;
    padding: 4px 12px;
    margin-right: 2px;
    color: {{secondary}};
    font-size: 12px;
    min-width: 42px;
}
QTabBar::tab:hover { color: {{text}}; background: {{hover}}; border-top-left-radius: 6px; border-top-right-radius: 6px; }
QTabBar::tab:selected {
    background: {{surface}};
    border-color: {{border}};
    border-top-left-radius: 6px;
    border-top-right-radius: 6px;
    color: {{accentHover}};
    font-weight: 600;
}

/* ---------- 左侧目录树 ---------- */
#FolderTree {
    background: {{surface}};
    border: 1px solid {{border}};
    border-radius: 0px;   /* 目录区域用直角（用户要求），与右侧工作区的圆角面板形成区分 */
    outline: none;
    font-size: 12px;
    padding: 4px 2px;
    show-decoration-selected: 1;
}
#FolderTree::item { padding: 2px 3px; border-radius: 0px; }
#FolderTree::item:hover { background: {{hover}}; }
#FolderTree::item:selected { background: {{accentSoft}}; color: {{accentHover}}; }

/* ---------- 面板 / 卡片 ---------- */
#Card, #Panel {
    background: {{surface}};
    border: 1px solid {{border}};
    border-radius: 8px;
}
#PanelTitle {
    font-size: 11px;
    font-weight: 600;
    color: {{secondary}};
    background: transparent;
    padding: 0 2px;
}
#Hint { font-size: 11px; color: {{muted}}; background: transparent; }
/* 参数行里「左右各一半」用的半栏容器：只负责布局，不能把全局 QWidget 的灰底画出来 */
#RowHalf { background: transparent; }
/* 「只负责布局的裸行容器」统一挂这个 —— **凡是在白色卡片/面板上自己 new QWidget 拼一行，
   都必须标上它**，否则会命中全局 `QWidget { background: {{window}} }`，在白底上刷出一整条
   窗口灰横带（用户反馈过多次：「这两个参数取消底色」）。
   名字来自最早的使用场景（右上操作列），但现在卡片内部也在用，别被名字限制：
   docclean 的两条按钮行 / hwsim 的页码行 / mosaic 的预设三按钮行 / superres 的模式行
   （SuperResPage.cpp 的 makeParamRow）。
   ⚠️ 与 #RowHalf 的区别只是**布局语义**（那个专指「左右严格对半」的栏），底色规则完全相同。 */
#ActionRow { background: transparent; }
#EmptyHint {
    font-size: 12px;
    color: {{muted}};
    background: {{surface}};
    border: 1px dashed {{borderStrong}};
    border-radius: 8px;
    padding: 12px;
}
#EmptyHint:hover { border-color: {{accent}}; color: {{accent}}; }

QGroupBox {
    background: {{surface}};
    border: 1px solid {{border}};
    border-radius: 6px;
    margin-top: 7px;
    padding: 4px 8px 6px 8px;
    font-size: 11px;
    font-weight: 600;
    color: {{secondary}};
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 7px;
    padding: 0 3px;
    /* 标题直接浮在卡片边框线上，不要再用 surface 色画一个白底「切」出来 */
    background: transparent;
}
QGroupBox QGroupBox, QGroupBox QLabel, QGroupBox QCheckBox { color: {{text}}; font-size: 12px; font-weight: 400; }
/* 卡片内的控件被禁用时（如「WebP 无损」在输出格式不是 WebP 时不可用）文字转灰。
   上面那条规则把 color 写死成 {{text}}，不随 enabled 变化 —— 不加这条的话
   禁用控件看起来和可用的一模一样，用户不知道「为什么点不了」。
   特异性 (0,1,2) 高于上面的 (0,0,2)，能稳定覆盖。 */
QGroupBox QLabel:disabled, QGroupBox QCheckBox:disabled, QGroupBox QRadioButton:disabled { color: {{muted}}; }

/* ---------- 通用控件 ---------- */
/* 行高基调：所有「行内控件」的**外框总高统一 24 逻辑像素**（见 kRowControlHeight 注释）。
   min-height 是内容区高度，要把各自的 border + 上下 padding 扣掉：
     QPushButton   24 - 2(border) - 4(padding 2×2) = 18
     QLineEdit 等  24 - 2(border) - 0(padding 0×2) = 22
     QCheckBox 等  24 - 0 - 0                       = 24
   这样滑块行、复选框行、下拉行、按钮行的行高才会一致，卡片里不会出现「某几行特别矮」。 */
QPushButton {
    background: {{surface}};
    border: 1px solid {{borderStrong}};
    border-radius: 5px;
    padding: 2px 8px;
    min-height: 18px;
}
QPushButton:hover { border-color: {{accent}}; color: {{accentHover}}; }
QPushButton:pressed { background: {{accentSoft}}; }
QPushButton:disabled { color: {{muted}}; background: {{window}}; border-color: {{border}}; }
QPushButton[iconOnly="true"] { padding: 0px; border-radius: 6px; }
QPushButton[flat="true"] { border-color: transparent; background: transparent; }
/* 紧凑文字按钮（画布标题行右端的「1:1」）。
   基础规则是 padding: 2px 8px + min-height 18 → 实际外框 18+4+2 = 24 高；
   而同一行 iconOnly 的图标按钮是 18+0+2 = 20 —— 两个并排就参差 4px。
   这里把上下内边距压掉，让文字按钮也落在 20，与「目录」行的图标按钮同高。 */
QPushButton[compact="true"] { padding: 0px 7px; min-height: 18px; }
QPushButton[flat="true"]:hover { background: {{hover}}; border-color: {{border}}; }

/* 强调色按钮（模块主操作：开始处理 / 保存）：白字 + 强调底。
   必须排在基础 QPushButton 规则之后 —— 「属性选择器 + 伪类」的特异性高于单个伪类，
   因此能稳定盖住上面的 :hover / :pressed / :disabled，而不用 !important。 */
QPushButton[accent="true"] {
    background: {{accent}};
    border: 1px solid {{accent}};
    color: #FFFFFF;
}
QPushButton[accent="true"]:hover {
    background: {{accentHover}};
    border-color: {{accentHover}};
    color: #FFFFFF;
}
QPushButton[accent="true"]:pressed {
    background: {{accentPressed}};
    border-color: {{accentPressed}};
    color: #FFFFFF;
}
/* 禁用态（批量运行期间）：转成与其它禁用按钮一致的浅灰底 + 灰字 */
QPushButton[accent="true"]:disabled {
    background: {{window}};
    border-color: {{border}};
    color: {{muted}};
}

/* 可切换的次级按钮（画布标题行右端的「网格」开关）：
   勾选态用强调色底 + 白字，一眼能看出开没开 —— QPushButton 默认没有
   :checked 外观（基础规则与勾选态完全一样，等于没有状态反馈）。
   同样排在基础规则之后，靠「属性选择器 + 伪类」的特异性覆盖 :hover / :pressed。 */
QPushButton[toggle="true"]:checked {
    background: {{accent}};
    border-color: {{accent}};
    color: #FFFFFF;
}
QPushButton[toggle="true"]:checked:hover {
    background: {{accentHover}};
    border-color: {{accentHover}};
}
QPushButton[toggle="true"]:checked:pressed {
    background: {{accentPressed}};
    border-color: {{accentPressed}};
}

/* ---------- 自绘标题栏（无边框窗口）---------- */
/* 放在 QPushButton 规则之后：两者特异性相同（属性选择器 = 伪类），靠顺序取胜 */
#TitleBar {
    background: {{surface}};
    border-bottom: 1px solid {{border}};
}
/* 纯布局容器，必须显式透明，否则全局 QWidget 的灰底会画出来 */
#WinBtns { background: transparent; }
QPushButton[winBtn="true"] {
    background: transparent;
    border: none;
    border-radius: 0px;
    padding: 0px;
    min-width: 38px;  max-width: 38px;
    min-height: 30px; max-height: 30px;
}
QPushButton[winBtn="true"]:hover { background: {{hover}}; }
QPushButton[winBtn="true"]:pressed { background: {{borderStrong}}; }
/* 关闭按钮悬停用柔和的红，与系统一致（ID 选择器特异性更高，会盖住上面那条 hover） */
#WinCloseBtn:hover { background: #FCE8E6; }
#WinCloseBtn:pressed { background: #F6D0CB; }

QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: {{surface}};
    border: 1px solid {{borderStrong}};
    border-radius: 5px;
    padding: 0px 5px;
    min-height: 22px;
    selection-background-color: {{accent}};
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color: {{accent}}; }

/* 多行文本框（手写模拟的文字输入）：与单行输入框同一套外框，但 min-height 交给布局决定 */
QPlainTextEdit, QTextEdit {
    background: {{surface}};
    border: 1px solid {{borderStrong}};
    border-radius: 6px;
    padding: 4px 6px;
    selection-background-color: {{accent}};
}
QPlainTextEdit:focus, QTextEdit:focus { border-color: {{accent}}; }
/* ⚠️ 下拉框 / 数字框的箭头必须**自己给图片**，不能指望原生样式补。
   本项目没调 setStyle，用的是 Windows 11 原生样式，它的箭头画在 drawComplexControl 里；
   而样式表只要接管了 ::drop-down / ::up-button 这类「容器」子控件，QStyleSheetStyle 就
   完全接管绘制、**不再回退去画箭头** —— 实测即使一条 ::*-arrow 规则都不写，箭头依然空白
   （表现为下拉框右侧、数字框右侧各留一条空槽）。去掉容器样式能让原生箭头回来，
   但下拉框会变回 3D 立体按钮、和扁平主题冲突。
   所以图片由 Theme::apply() 用矢量图标现画成 PNG 落到临时目录，再用 {{arrowDown}}/{{arrowUp}}
   替换进来（见 arrowUrl()）。 */
QComboBox::drop-down { width: 16px; border: none; background: transparent; }
QComboBox::down-arrow { image: {{arrowDown}}; width: 10px; height: 10px; }
QComboBox QAbstractItemView { border: 1px solid {{border}}; border-radius: 5px; padding: 2px; }

/* ⚠️ 「框内右侧小字淡化单位」（ui::attachUnitSuffix）**不在这里定颜色**。
   实测挂在 QComboBox / QAbstractSpinBox 底下的 QLabel 收不到全局样式表里的 ID 选择器 ——
   `#UnitSuffix` / `QLabel#UnitSuffix` 都不命中（`QComboBox QLabel` 这类后代选择器也不命中），
   于是颜色被 `QGroupBox QLabel{color:{{text}}}` 按默认深色画出来（实测像素 #1B1B1B）。
   改为在 attachUnitSuffix 里给标签挂**控件级样式表**（优先级最高、不受全局规则影响）。
   别「顺手」把这条规则挪回全局样式表，会静默失效。 */

QSpinBox::up-button, QDoubleSpinBox::up-button {
    subcontrol-origin: border;
    subcontrol-position: top right;
    width: 15px;
    border: none;
    border-left: 1px solid {{border}};
    background: {{window}};
}
QSpinBox::down-button, QDoubleSpinBox::down-button {
    subcontrol-origin: border;
    subcontrol-position: bottom right;
    width: 15px;
    border: none;
    border-left: 1px solid {{border}};
    background: {{window}};
}
QSpinBox::up-button:hover, QSpinBox::down-button:hover { background: {{accentSoft}}; }
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: {{arrowUp}}; width: 8px; height: 8px; }
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: {{arrowDown}}; width: 8px; height: 8px; }

/* min-height 撑起整行高度（见上面 QPushButton 处说明）；指示器本身仍由原生样式绘制，
   它会在这一行里垂直居中，看起来就是「方框上下留白」。 */
QCheckBox, QRadioButton { spacing: 4px; background: transparent; min-height: 24px; }
/* ⚠️ indicator 的尺寸**不要**写进样式表。
   只给 `::indicator { width/height }` 时，QStyleSheetStyle 会把绘制转交原生样式，
   而原生样式拿到的是一个偏移过的子控件矩形 —— 方框**左边框中段会整段消失**
   （看起来像「⊐」）。若改成 border/background 全自绘，边框是好了，但**勾选态的对勾会丢**
   （样式表画不出 check mark）。所以：尺寸与绘制统统交给原生样式，只调色板让配色跟上主题。 */
QCheckBox::indicator, QRadioButton::indicator { }
QLabel { background: transparent; }

/* QSlider 定义了 groove/sub-page/handle 等子控件后，Qt 会把全局 QWidget 的
   background 也刷到滑块自身上，表现为一条灰色底槽 —— 这里显式覆盖为透明，
   只保留 3px 的轨道线与蓝色已选段。 */
QSlider { background: transparent; min-height: 24px; }
QSlider::groove:horizontal { height: 3px; border-radius: 2px; background: {{borderStrong}}; }
QSlider::sub-page:horizontal { background: {{accent}}; border-radius: 2px; }
QSlider::handle:horizontal {
    width: 10px; height: 10px; margin: -4px 0;
    border-radius: 5px; background: {{surface}}; border: 2px solid {{accent}};
}
QSlider::handle:horizontal:hover { border-color: {{accentHover}}; }

QListView, QTreeView, QTableView {
    background: {{surface}};
    border: 1px solid {{border}};
    border-radius: 8px;
    outline: none;
    font-size: 11px;
}
QListView::item, QTreeView::item { padding: 2px 4px; border-radius: 6px; }
QListView::item:hover, QTreeView::item:hover { background: {{hover}}; }
QListView::item:selected, QTreeView::item:selected { background: {{accentSoft}}; color: {{accentHover}}; }
QHeaderView::section {
    background: {{window}}; border: none; border-bottom: 1px solid {{border}};
    padding: 3px 6px; font-size: 11px; color: {{muted}};
}
QTreeView { alternate-background-color: {{sidebar}}; }

/* ---------- 结果表空态提示 ----------
   超分页把它当 `results_->viewport()` 的子控件、跟随视口尺寸居中铺满
   （见 SuperResPage::updateEmptyHint / eventFilter），用来承载原来落在运行日志里的
   「必要信息」：引擎未就绪的原因、当前目录待处理张数。表格有结果行时自动隐藏。
   ⚠️ 不要复用 #EmptyHint —— 那个是「虚线框拖放区」的画法（虚线边框 + 面底 + 12px 内边距），
   浮在表格中间很怪；这里只要纯文字 + 透明底，让表格自己的白底透出来。
   ⚠️ 鼠标穿透（WA_TransparentForMouseEvents）在 C++ 里设，不是样式能管的事。 */
#TableEmptyHint { font-size: 12px; color: {{muted}}; background: transparent; }

/* 进度条必须有可见边框（用户要求：整个项目的进度条边框可见）。
   轨道底色和边框要拉开一档：{{border}} 太浅，20px 高的条几乎看不出边界。
   chunk 用「上浅下深」的强调色渐变：20px 高时能看出一点立体感，
   6px 高的细条上也只是一条颜色略亮的线，不刺眼。 */
QProgressBar {
    background: {{border}}; border: 1px solid {{borderStrong}}; border-radius: 4px;
    height: 6px; text-align: center; font-size: 10px; color: {{secondary}};
}
QProgressBar::chunk {
    border-radius: 3px;
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                                stop:0 #5C90F2, stop:1 {{accent}});
}
/* 画布标题行里的进度条（CanvasPane::progressBar）。
   上面那条基础规则写死了 `height: 6px`，会盖掉代码里的 setFixedHeight ——
   而这一行只有 20 高（和「适应窗口 / 1:1」两个按钮同高），进度条得跟着，
   否则缩成细细一条、和旁边的按钮明显不搭。
   ⚠️ 属性选择器的特异性高于裸类型选择器，排在这后面就能覆盖，不用 !important。 */
QProgressBar[inHead="true"] {
    height: 20px;
    border-radius: 6px;
    /* 轨道比基础规则再浅一档：这一行是浅灰底，轨道太深会像第三个按钮 */
    background: #E7E9ED;
}
QProgressBar[inHead="true"]::chunk { border-radius: 5px; }
/* 进度条左边的百分比数字（CanvasPane 的 #HeadProgressText）。
   放在条子外面是刻意的：条子内部的文字会被蓝色填充块盖住 ——
   Qt 把文字画在 chunk 之上，深色字压在蓝底上、白色字压在浅轨道上，
   总有一头看不清。挪出来之后两头都读得清。
   宽度由代码钉住（32），数字在 0%→100% 之间跳变时整行不会抖。 */
#HeadProgressText {
    font-size: 11px;
    color: {{secondary}};
}

/* ---------- 画布窗格标题行的开关（实时预览 / 网格 等）----------
   与「适应窗口」图标按钮同款：边框 + 底色（用户要求：凡是图片上/旁边的
   功能按键都要有边界和底色）。选中态用强调色描边与字色。 */
QCheckBox[inHead="true"] {
    background: {{surface}};
    border: 1px solid {{borderStrong}};
    border-radius: 5px;
    padding: 0px 8px;
    min-height: 18px;
    spacing: 0px;
    /* 去掉 Qt 默认的虚线焦点框：外面已经有一圈圆角边框，再套一层虚线很脏
       （启动时焦点落在第一个开关上，那个虚线框会一直挂在那儿）。
       焦点改由下面的 :focus 描边表达，键盘用户照样看得见。 */
    outline: none;
}
/* ⚠️ indicator 必须**同时**写 width/height 和 border/background 三样。
   只写 `width: 0; height: 0;`（原来的写法）时，QStyleSheetStyle 会把绘制
   转交原生样式，而原生样式拿到的是一个塌成 0 宽的子控件矩形 —— 它照样在
   那个位置上画出一个复选框方框，正好**压在第一个字上**
   （症状：「对比原图」的「对」上叠着一个深色小方框，看起来像渲染花了）。
   补上 border/background 之后由样式表自己画（0×0、无边框、透明 = 什么都不画），
   才不会落到原生分支去。 */
QCheckBox[inHead="true"]::indicator {
    width: 0px; height: 0px;
    margin: 0px;
    border: none;
    background: transparent;
}
QCheckBox[inHead="true"]:hover { border-color: {{accent}}; }
QCheckBox[inHead="true"]:focus { border-color: {{accent}}; }
QCheckBox[inHead="true"]:checked {
    /* 勾选态给个浅蓝底 + 强调描边：光换字色的话，一眼看不出开没开
       （指示器已被压成 0 宽，没有对勾可看）。
       不学 QPushButton[toggle] 的「实心蓝底 + 白字」—— 那套是给「网格 / 实时预览」
       这类模式开关的，压在进度条旁边会和填充块抢视觉。
       ⚠️ 不加 font-weight: 600。这枚 chip 没有固定宽度，字一粗整枚就变宽，
          它右边的进度条与两个按钮会跟着左右挪几个像素 —— 每勾一次抖一下。
          状态已经由底色 + 描边 + 字色三重表达，不需要再加粗。 */
    background: {{accentSoft}};
    color: {{accentHover}};
    border-color: {{accent}};
}
/* 禁用态（超分页没选中结果行时「对比原图」不可点）：
   不加这条会和可用态一模一样，用户不知道「为什么点不了」。 */
QCheckBox[inHead="true"]:disabled {
    background: {{window}};
    border-color: {{border}};
    color: {{muted}};
}

QScrollArea { border: none; background: transparent; }
QScrollArea > QWidget > QWidget { background: transparent; }
QSplitter::handle { background: {{window}}; }
QSplitter::handle:horizontal { width: 8px; }
QSplitter::handle:vertical { height: 8px; }
QSplitter::handle:hover { background: {{accentSoft}}; }

QScrollBar:vertical { background: transparent; width: 10px; margin: 2px 2px 2px 0; }
QScrollBar::handle:vertical { background: {{borderStrong}}; border-radius: 4px; min-height: 30px; }
QScrollBar::handle:vertical:hover { background: {{muted}}; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0 2px 2px 2px; }
QScrollBar::handle:horizontal { background: {{borderStrong}}; border-radius: 4px; min-width: 30px; }
QScrollBar::handle:horizontal:hover { background: {{muted}}; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; background: none; border: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollBar::up-arrow, QScrollBar::down-arrow, QScrollBar::left-arrow, QScrollBar::right-arrow {
    width: 0; height: 0; background: none; border: none;
}

QStatusBar {
    background: {{surface}};
    color: {{secondary}};
    font-size: 11px;
    border-top: 1px solid {{border}};
}
QStatusBar::item { border: none; }
QToolTip {
    background: {{text}}; color: #FFFFFF; border: none;
    padding: 4px 7px; border-radius: 5px; font-size: 11px;
}
QMessageBox { background: {{surface}}; }

/* ---------- 目录树的路径输入框 ----------
   可直接输入路径回车跳转；非聚焦时弱化成提示文字的观感（本次会话新增） */
QLineEdit#TreePath {
    background: {{surface}};
    border: 1px solid {{border}};
    border-radius: 0px;
    padding: 0px 6px;
    min-height: 20px;
    color: {{secondary}};
    font-size: 11px;
}
QLineEdit#TreePath:focus {
    border-color: {{accent}};
    color: {{text}};
}
/* 「输入的路径不存在」的警示边框：控件只切 [warn] 属性，颜色集中在主题里 */
QLineEdit#TreePath[warn="true"] {
    border-color: {{warning}};
}
)CSS";

QString buildStyleSheet()
{
    QString s = QString::fromUtf8(kStyleTemplate);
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
