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
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QSvgRenderer>

namespace {

// 语义名 → 编译进二进制的 Phosphor 图标资源（:/icons 前缀；Phosphor Icons v2.1.1, MIT）。
QString iconResource(const QString &name)
{
    static const QHash<QString, QString> kMap = {
        {"doc", "regular/doc"},             {"compress", "regular/compress"},
        {"mosaic", "regular/mosaic"},       {"idcard", "regular/idcard"},
        {"shape", "regular/shape"},
        // seam（内容感知缩放导航）：四角外扩箭头 + 中央相框/控制点 + 相片内容 + AI 闪星
        //（用户给定稿，外扩箭头带 54 视窗；描边家族先例见 hwsim 的 link）。
        {"seam", "regular/seam"},
        // 图像风格化导航：用户给定稿（照片 + 魔法棒闪光），保留原稿 960×750 视窗；填色走 currentColor。
        {"style", "regular/style"},
        // 风格化类型平铺钮：lineArt = 画框 + 折线山景 + 笔尖；triangleArt = 画布里的低多边形面片。
        {"lineArt", "regular/lineArt"}, {"triangleArt", "regular/triangleArt"},
        {"superres", "regular/superres"},
        // 超分四模式专用：放大=图片向右下展开、抠图=虚线选区里的主体剪影、
        // 人像=带星的脸、上色=颜料滴入图片（局部变色）。只为这四枚按钮用，不动通用字形。
        {"modeUpscale", "regular/modeUpscale"}, {"modeMatting", "regular/modeMatting"},
        {"modeFace", "regular/modeFace"},       {"modeColorize", "regular/modeColorize"},
        // sliders = 双轨调节杆（图像处理模块条新字形）：压缩/缩放/转格式都是「拧参数」，
        // 别用 compress 顶替 —— 那是「压缩」标签页自己的字形。
        {"sliders", "regular/sliders"},
        {"add", "regular/add"},             {"folder", "regular/folder"},
        {"remove", "regular/remove"},
        // close = 取消/放弃语义的「叉」：字形就是 Phosphor X（复用 winClose 的资源，不另开条目）。
        {"close", "regular/winClose"},
        // closeBold = 加粗叉号（图像处理页预览标题行「关闭预览」）：winClose 的 16/256 描边
        // 与同排 fill 家族实心块并肩显细，另起一件 36/256 圆帽版（先例见 confirm）。
        {"closeBold", "regular/closeBold"},
        {"clear", "regular/clear"},
        {"rotateR", "regular/rotateR"},     {"rotateL", "regular/rotateL"},
        {"rotateFree", "regular/rotateFree"},
        {"invert", "regular/invert"},       {"fit", "regular/fit"},
        {"ruler", "regular/ruler"},         {"corners", "regular/corners"},
        {"check", "regular/check"},         {"crop", "regular/crop"},
        // confirm = 加粗对勾（超分标题行「确定」钮）：check 描边太细，与实心箭头并肩显小。
        {"confirm", "regular/confirm"},
        // gridFill = 实心圆角砖四块（马赛克预览标题行「网格」钮）：regular/grid 是描边空心环，
        // 与同排 undoArc/确定（实心）并肩显细；列表面板的视图切换仍用 outline 版（与 list 一对）。
        {"gridFill", "fill/grid"},
        // editFill = 实心铅笔（形状拼图「编辑子图」钮）：原 iosEdit 是 24 盒 iOS 描边家族，
        // 墨重不齐。Phosphor pen-fill 正版家族件（资源本就躺在 fill/ 里，此前无登记）。
        {"editFill", "fill/pen"},
        // docFill = 实心文件文本（手写模拟「导入 TXT / DOCX」钮）：原 doc 描边件同排显细。
        {"docFill", "fill/doc"},
        // sampleFill = 文字行 + 四芒星（手写模拟「填入示例」钮）：示例文稿一键填入语义，
        // 与 docFill（导入文件）区分。
        {"sampleFill", "fill/sample"},
        // livePreview = 预览窗 + 实时刷新角（马赛克「实时预览」开关钮，2026-11-29 用户给定稿
        // 放大到 256；笔画粗细随家族调整）。checkable，勾选态白图标压强调底。
        {"livePreview", "regular/livePreview"},
        // link = 链环：hwsim 边距行中缝的「联动」开关（两参数锁在一起一起动）。描边字形，走 stroke="currentColor"。
        {"link", "regular/link"},
        {"undo", "regular/undo"},           {"run", "fill/run"},
        {"stop", "fill/stop"},              {"pause", "regular/pause"},
        {"save", "regular/save"},
        {"computer", "regular/computer"},   {"drive", "regular/drive"},
        {"image", "regular/image"},         {"refresh", "regular/refresh"},
        {"chevronDown", "fill/chevronDown"}, {"chevronUp", "fill/chevronUp"},
        // 模块条折叠/展开一对（由 chevronDown 旋转/镜像而来，带宽一致）。
        {"chevronLeft", "fill/chevronLeft"}, {"chevronRight", "fill/chevronRight"},
        // 超分页视图切换三枚：透镜（放大镜）/ 滑块（分割线 + 双向箭头手柄）/ 分屏（两张图并排）。
        {"lens", "fill/lens"},              {"slider", "fill/slider"},
        {"sideView", "fill/sideView"},
        // imageSwap = 双相框 + 上下循环箭头（内容感知缩放「原图 / 处理结果」切换钮）：
        // 表达同一张图两种状态互换，不做左右并排对照。
        {"imageSwap", "regular/imageSwap"},
        {"showSeams", "regular/showSeams"},
        {"up", "regular/up"},               {"print", "regular/print"},
        {"info", "regular/info"},           {"help", "regular/help"},
        {"pen", "regular/pen"},             {"font", "regular/font"},
        {"tag", "regular/tag"},
        {"load", "regular/load"},           {"upLevel", "regular/upLevel"},
        {"list", "regular/list"},           {"grid", "regular/grid"},
        {"winMin", "regular/winMin"},       {"winMax", "regular/winMax"},
        {"winRestore", "regular/winRestore"}, {"winClose", "regular/winClose"},
        {"eraser", "regular/eraser"},       {"brush", "regular/brush"},
        {"polygon", "regular/polygon"},     {"lasso", "regular/lasso"},
        // 顶部工具标签栏 5 个（tabXxx）：从原版线稿逐像素描边还原，按并集 bbox 铺满 viewBox 保相对大小。
        // ⚠️ 必须新开一套 tabXxx 名字：crop/text/filter 还被别处用着（filter 即 sparkle）。
        {"tabCrop", "regular/tabCrop"},     {"tabRemove", "regular/tabRemove"},
        {"tabDraw", "regular/tabDraw"},     {"tabFilter", "regular/tabFilter"},
        {"tabText", "regular/tabText"},
        // 抹除页「选区工具」一排（selXxx）：从原版软件图标逐像素描边还原的矢量。
        // ⚠️ 不能改 brush/eraser/square（还被别处用）；别照名字猜形状：selLasso 是「实心环+绳+末端小球」。
        {"selPen", "regular/selPen"},       {"selEraser", "regular/selEraser"},
        {"selRect", "regular/selRect"},     {"selPolygon", "regular/selPolygon"},
        {"selLasso", "regular/selLasso"},
        // 智能笔（selSmartPen）：与 selXxx 同比例描边还原、自身 bbox 居中，22px 下视觉重量与那排一致；
        // 形状 = 实心菱形笔头 + 四角星 + 两点 —— 别照名字猜。
        {"selSmartPen", "regular/selSmartPen"},
        // polySel / lassoFree：已无调用方，字形与登记留着备用（抽象选区语义）。
        {"polySel", "regular/polySel"},     {"lassoFree", "regular/lassoFree"},
        {"text", "regular/text"},           {"magic", "regular/magic"},
        // convert = 双向对转箭头（格式转换 tab）：⇄ 的通用转换语义；magic 魔法棒语义太飘。
        {"convert", "regular/convert"},
        {"move", "regular/move"},           {"line", "regular/line"},
        {"squiggle", "regular/squiggle"},   {"square", "regular/square"},
        {"circle", "regular/circle"},       {"arrowRight", "regular/arrowRight"},
        // 印章页类型标签（circle/square 同源风格新画）：ellipse = 横椭圆环；sealScript = 方框 + 篆划。
        {"ellipse", "regular/ellipse"},     {"sealScript", "regular/sealScript"},
        {"redo", "regular/redo"},           {"undo2", "regular/undo2"},
        // ⚠️ 撤销/重做有两套字形，别混用：undo2/redo = 直/圆圈箭头（工具栏「选择」语义）；
        //   undoArc/redoArc = 带弧度回转箭头（小工具条「撤销/重做」）。
        {"undoArc", "regular/undoArc"},     {"redoArc", "regular/redoArc"},
        {"zoomin", "regular/zoomin"},       {"zoomout", "regular/zoomout"},
        // eye = 「预览处理」按钮（试跑查看处理结果）；zoomin 是裸加号，别拿来当预览用。
        {"eye", "regular/eye"},
        {"fitSize", "regular/fitSize"},     {"oneToOne", "regular/oneToOne"},
        {"edit", "regular/pencil"},         {"filter", "regular/sparkle"},
        // 镜像一对：三角形被镜像轴一分为二、一半实心一半描边（flipH 竖轴 / flipV 横轴）。
        // ⚠️ 左右镜像不能借用 invert：那字形在文档漂白页是「反色」、裁剪卡里是「反转比例」。
        {"flipH", "regular/flipH"},         {"flipV", "regular/flipV"},
        // 缩放入口一对：fitFrame = 指向四角的四个箭头（箭头两翼夹角 90°）；actualSize = 「1:1」加下划线。
        // ⚠️ 别拿 fitSize 当「适应窗口」（渲染出来是字母 T，同 move/text 的坑）；oneToOne 为对齐「1:1」观感而新画。
        {"fitFrame", "regular/fitFrame"},   {"actualSize", "regular/actualSize"},
        {"moveAll", "regular/moveAll"},
        {"stamp", "regular/stamp"},
        // 印章页四类：印章轮廓（圆/椭/方 + 五角星；私章 = 长方印面 + 「印」字轮廓），别用几何图形顶替。
        {"stampRound", "regular/stampRound"},
        {"stampEllipse", "regular/stampEllipse"},
        {"stampSquare", "regular/stampSquare"},
        {"stampPersonal", "regular/stampPersonal"},
        // 超分页图片列表紧凑标题行的功能图标：iOS 圆角描边风格，与共用 Phosphor 字形分开，
        // 免得改这一行把别的页面的 add/folder/remove/clear 也换掉。
        {"iosAdd", "ios/add"},                 {"iosFolder", "ios/folder"},
        {"iosRemove", "ios/remove"},           {"iosClear", "ios/clear"},
        // iosEdit 2026-11-28 起无调用方（形状页换 editFill），字形与登记留作备用（polySel 同例）。
        {"iosImage", "ios/image"},             {"iosEdit", "ios/edit"},
        {"iosChevronLeft", "ios/chevronLeft"}, {"iosChevronRight", "ios/chevronRight"},
        // 图片列表「切换视图」也走同一套 iOS 描边字形（原先借用 Phosphor 的实心 grid/list，
        // 与同排四个 ios 图标粗细不齐）。
        {"iosGrid", "ios/grid"},               {"iosList", "ios/list"},
    };
    return kMap.value(name);
}

// 彩色图标的语义取色表：每功能域一色（侧栏 8 模块 8 色）；看图/控制类统一青灰蓝不抢戏；
// 未登记的回退墨色（窗口控制键等显式传色场景不经此表）。色值取 500~600 亮度档。
QColor autoIconColor(const QString &name)
{
    static const QColor kSteel(0x5E, 0x81, 0xAC);
    static const QHash<QString, QColor> kMap = {
        {"idcard", QColor(0x2F, 0x6F, 0xED)},
        {"doc", QColor(0x12, 0xA1, 0x9A)},
        {"compress", QColor(0x6E, 0x6E, 0xF7)},
        {"sliders", QColor(0x6E, 0x6E, 0xF7)},   // 图像处理模块条：沿用原 compress 槽位的靛蓝
        {"mosaic", QColor(0xED, 0x89, 0x36)},
        {"pen", QColor(0x12, 0xA1, 0x50)},
        {"shape", QColor(0xE5, 0x49, 0x9A)},
        {"seam", QColor(0x12, 0xA1, 0x9A)},   // 内容感知缩放导航：refresh 槽位的青绿，别与裁剪橙撞色
        {"style", QColor(0x7B, 0x4B, 0xC7)},   // 图像风格化导航：紫罗兰，和超分紫错开一个色阶
        {"superres", QColor(0x8B, 0x5C, 0xF6)},
        {"edit", QColor(0xE0, 0x55, 0x4D)},
        {"stamp", QColor(0xC0, 0x39, 0x2B)},
        {"add", QColor(0x2E, 0x9E, 0x5B)},
        {"folder", QColor(0xE8, 0x96, 0x0C)},
        {"remove", QColor(0xD6, 0x45, 0x45)},
        {"clear", QColor(0xD6, 0x45, 0x45)},
        {"close", QColor(0xD6, 0x45, 0x45)},
        {"closeBold", QColor(0xD6, 0x45, 0x45)},
        {"save", QColor(0x2F, 0x6F, 0xED)},
        {"check", QColor(0x2E, 0x9E, 0x5B)},
        {"image", QColor(0x3E, 0x8B, 0xFF)},
        {"computer", QColor(0x2F, 0x6F, 0xED)},
        {"drive", kSteel},
        {"refresh", QColor(0x12, 0xA1, 0x9A)},
        {"load", QColor(0x2F, 0x6F, 0xED)},
        {"print", kSteel},
        {"info", QColor(0x2F, 0x6F, 0xED)},
        {"help", kSteel},
        {"crop", QColor(0xED, 0x89, 0x36)},      {"tabCrop", QColor(0xED, 0x89, 0x36)},
        {"eraser", QColor(0xE5, 0x49, 0x9A)},    {"tabRemove", QColor(0xE5, 0x49, 0x9A)},
        {"brush", QColor(0x8B, 0x5C, 0xF6)},     {"tabDraw", QColor(0x8B, 0x5C, 0xF6)},
        {"filter", QColor(0xD9, 0x90, 0x00)},    {"tabFilter", QColor(0xD9, 0x90, 0x00)},
        {"magic", QColor(0x8B, 0x5C, 0xF6)},
        {"convert", QColor(0x8B, 0x5C, 0xF6)},   // 格式转换 tab：沿用 magic 槽位的紫
        {"text", QColor(0x6E, 0x6E, 0xF7)},      {"tabText", QColor(0x6E, 0x6E, 0xF7)},
        {"font", QColor(0x6E, 0x6E, 0xF7)},
        {"rotateL", kSteel}, {"rotateR", kSteel}, {"rotateFree", kSteel},
        {"undo", kSteel}, {"undo2", kSteel}, {"redo", kSteel},
        {"undoArc", kSteel}, {"redoArc", kSteel},
        {"fit", kSteel}, {"fitFrame", kSteel}, {"fitSize", kSteel},
        {"oneToOne", kSteel}, {"actualSize", kSteel},
        {"zoomin", kSteel}, {"zoomout", kSteel}, {"eye", kSteel},
        {"move", kSteel}, {"moveAll", kSteel},
        {"list", kSteel}, {"grid", kSteel}, {"up", kSteel}, {"upLevel", kSteel},
        {"invert", kSteel}, {"ruler", kSteel}, {"corners", kSteel},
        {"square", kSteel}, {"circle", kSteel}, {"line", kSteel}, {"squiggle", kSteel},
        {"ellipse", kSteel}, {"sealScript", kSteel},
        {"stampRound", QColor(0xC0, 0x39, 0x2B)},
        {"stampEllipse", QColor(0xC0, 0x39, 0x2B)},
        {"stampSquare", QColor(0xC0, 0x39, 0x2B)},
        {"stampPersonal", QColor(0xC0, 0x39, 0x2B)},
        {"arrowRight", kSteel}, {"polygon", kSteel}, {"lasso", kSteel}, {"lassoFree", kSteel},
        {"polySel", kSteel}, {"selPen", kSteel}, {"selEraser", kSteel}, {"selRect", kSteel},
        {"selPolygon", kSteel}, {"selLasso", kSteel}, {"selSmartPen", kSteel},
        {"flipH", kSteel}, {"flipV", kSteel},
        // run/stop 只在强调底上用（白图标，显式传色）；chevronDown/Up 走 QSS 的 arrowUrl；
    };
    return kMap.value(name);
}

QPixmap glyphPixmap(const QString &name, int px, const QColor &color,
                    qreal opacity = 1.0);
// 箭头 PNG 落盘缓存的生成器版本：绘图代码变了就 bump，旧文件名对不上就自动作废。
// ⚠️ 不能只靠「文件存在就复用」：曾写过全透明 PNG 被 exists() 短路永久复用 → 所有箭头消失且永不自愈。
constexpr int kArrowPngGen = 2;

bool validArrowPng(const QString &file)
{
    const QImage img(file);
    if (img.isNull())
        return false;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            if (qAlpha(img.pixel(x, y)) > 0)
                return true;
    return false;
}

// 位图 → 落盘缓存 → QSS url()。key 必须含「内容 + 颜色 + 尺寸」全部要素（改绘图代码 bump kArrowPngGen）。
QString pixmapUrl(const QString &key, const QPixmap &pm)
{
    static QHash<QString, QString> cache;
    if (cache.contains(key))
        return cache.value(key);

    // 缓存目录跟着软件走（cache/theme），不再写系统临时目录 —— 便携、可随时删掉重建
    const QString dir = appconfig::moduleCacheDir(QStringLiteral("theme"));
    const QString file = QStringLiteral("%1/%2-v%3.png").arg(dir, key).arg(kArrowPngGen);
    if (!validArrowPng(file)) {
        // 原子落盘：先写 .tmp 再改名 —— 半路崩掉不会留下一个被下次启动误信的半截文件。
        const QString tmp = file + QStringLiteral(".tmp");
        if (pm.save(tmp, "PNG")) {
            QFile::remove(file);
            QFile::rename(tmp, file);
        }
        QFile::remove(tmp);
    }
    const QString url = QStringLiteral("url(%1)").arg(file);
    cache.insert(key, url);
    return url;
}

QString arrowUrl(const QString &glyph, const QColor &color, int displayPx)
{
    // 走 glyphPixmap 的 SVG 渲染（内部已 2x 超采样），落盘成 QSS 能用的 PNG。
    return pixmapUrl(QStringLiteral("%1-%2-%3").arg(glyph, color.name().mid(1)).arg(displayPx),
                     glyphPixmap(glyph, displayPx, color));
}

QPixmap radioDotPixmap(const QColor &color, int px)
{
    // 2x 超采样后标回逻辑尺寸，与 glyphPixmap 同口径
    QImage img(px * 2, px * 2, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(img.rect().adjusted(1, 1, -1, -1));
    p.end();
    img.setDevicePixelRatio(2.0);
    return QPixmap::fromImage(img);
}

// 把矢量图标画成透明底位图（SVG 编译进二进制，运行时不落盘）。
// opacity < 1 = 禁用态淡化：光换 kTextMuted 灰看不出差别，须叠一层 alpha 才有「不能点」观感。
QPixmap glyphPixmap(const QString &name, int px, const QColor &color, qreal opacity)
{
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);

    QFile f(QStringLiteral(":/icons/%1.svg").arg(iconResource(name)));
    if (!f.open(QIODevice::ReadOnly))
        return pm;   // 语义名还没进映射表：透明位图兜底，别让调用方崩

    QByteArray svg = f.readAll();
    svg.replace(QByteArrayLiteral("fill=\"currentColor\""),
                "fill=\"" + color.name(QColor::HexRgb).toUtf8() + "\"");
    svg.replace(QByteArrayLiteral("stroke=\"currentColor\""),
                "stroke=\"" + color.name(QColor::HexRgb).toUtf8() + "\"");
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
    if (opacity < 1.0) {
        QPainter fade(&img);
        fade.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        fade.fillRect(img.rect(), QColor(0, 0, 0, qRound(opacity * 255)));
        fade.end();
    }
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
        {"{{accent}}", theme::kAccent},
        {"{{accentHover}}", theme::kAccentHover},
        {"{{accentPressed}}", theme::kAccentPressed},
        {"{{accentSoft}}", theme::kAccentSoft},
        {"{{accentSoftDeep}}", theme::kAccentSoftDeep},
        {"{{window}}", theme::kWindowBg},
        {"{{zebra}}", theme::kListZebra},
        {"{{canvas}}", theme::kCanvasBg},
        {"{{surface}}", theme::kSurface},
        {"{{sidebar}}", theme::kSidebarBg},
        {"{{hover}}", "#F0F1F4"},
        {"{{border}}", theme::kBorder},
        {"{{borderStrong}}", theme::kBorderStrong},
        {"{{text}}", theme::kText},
        {"{{secondary}}", theme::kTextSecondary},
        {"{{muted}}", theme::kTextMuted},
        {"{{warning}}", theme::kWarning},
        {"{{success}}", theme::kSuccess},
        {"{{danger}}", theme::kDanger},
        {"{{dangerSoft}}", theme::kDangerSoft},
    };
    for (const auto &t : tokens)
        s.replace(QLatin1String(t.first), QLatin1String(t.second));

    const QColor arrowColor(theme::kTextSecondary);
    s.replace(QLatin1String("{{arrowDown}}"), arrowUrl(QStringLiteral("chevronDown"), arrowColor, 10));
    s.replace(QLatin1String("{{arrowUp}}"), arrowUrl(QStringLiteral("chevronUp"), arrowColor, 8));
    // 勾选框的选中对勾：accent 底上的白 check（原生样式在 QSS 接管下画不出勾选态，见 style.qss indicator 段注释；同箭头机制现画 + 落盘缓存）
    s.replace(QLatin1String("{{checkMark}}"),
              arrowUrl(QStringLiteral("check"), QColor(theme::kSurface), 11));
    // 禁用+勾选：45% 透明对勾（iconDual 禁用态同口径）
    s.replace(QLatin1String("{{checkMarkDisabled}}"),
              arrowUrl(QStringLiteral("check"), QColor(theme::kTextMuted), 11));
    s.replace(QLatin1String("{{radioDot}}"),
              pixmapUrl(QStringLiteral("dot-%1-8").arg(QColor(theme::kAccent).name().mid(1)),
                        radioDotPixmap(QColor(theme::kAccent), 8)));
    // 禁用+勾选：灰点（同 checkMarkDisabled 口径，别让灰底上还亮着一颗 accent 圆点）
    s.replace(QLatin1String("{{radioDotDisabled}}"),
              pixmapUrl(QStringLiteral("dot-%1-8").arg(QColor(theme::kTextMuted).name().mid(1)),
                        radioDotPixmap(QColor(theme::kTextMuted), 8)));
    return s;
}

} // namespace

QIcon theme::icon(const QString &name, int px, const QColor &color)
{
    // color 无效 = 自动取色（autoIconColor，未登记回退墨色）；⚠️ 缓存键必须用解析后的颜色：无效 QColor 的 name() 是 #000000，会跟显式黑色撞键。
    const QColor sema = autoIconColor(name);
    const QColor ink = color.isValid() ? color
                                       : (sema.isValid() ? sema : QColor(kText));
    static QHash<QString, QIcon> cache;
    const QString key = QStringLiteral("%1|%2|%3").arg(name).arg(px).arg(ink.name());
    if (cache.contains(key))
        return cache.value(key);

    QPixmap pm = glyphPixmap(name, px, ink);
    cache.insert(key, QIcon(pm));
    return cache.value(key);
}

QIcon theme::iconDual(const QString &name, int px, const QColor &normal, const QColor &disabled)
{
    static QHash<QString, QIcon> cache;
    // normal 无效 = 自动取色（语义色表），与 icon() 同一条规则；disabled 恒为调用方给的灰。
    const QColor sema = autoIconColor(name);
    const QColor ink = normal.isValid() ? normal
                                        : (sema.isValid() ? sema : QColor(kText));
    const QString key = QStringLiteral("%1|%2|%3|%4")
                            .arg(name).arg(px).arg(ink.name(), disabled.name());
    if (cache.contains(key))
        return cache.value(key);

    QIcon ic;
    ic.addPixmap(glyphPixmap(name, px, ink), QIcon::Normal);
    ic.addPixmap(glyphPixmap(name, px, disabled, 0.45), QIcon::Disabled);
    cache.insert(key, ic);
    return cache.value(key);
}

QPushButton *theme::iconButton(const QString &iconKey, const QString &tip, int side, int iconPx)
{
    auto *b = new QPushButton;
    b->setIcon(icon(iconKey, iconPx));
    b->setIconSize(QSize(iconPx, iconPx));
    b->setFixedSize(side, side);
    b->setProperty("iconOnly", true);
    b->setCursor(Qt::PointingHandCursor);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    return b;
}

QPushButton *theme::glyphButton(const QString &iconKey, const QString &text, const QString &tip)
{
    auto *b = new QPushButton(text);
    b->setIcon(icon(iconKey, 15));
    b->setIconSize(QSize(15, 15));
    b->setToolTip(tip);
    b->setAccessibleName(text);
    return b;
}

QPushButton *theme::accentButton(const QString &iconKey, const QString &text, const QString &tip)
{
    auto *b = new QPushButton(text);
    // 强调底上的图标必须是白色；但禁用态底色会变成浅灰，白图标会「消失」，禁用态要换灰。
    QIcon ic;
    ic.addPixmap(glyphPixmap(iconKey, 15, QColor(Qt::white)), QIcon::Normal);
    ic.addPixmap(glyphPixmap(iconKey, 15, QColor(kTextMuted)), QIcon::Disabled);
    b->setIcon(ic);
    b->setIconSize(QSize(15, 15));
    b->setProperty("accent", true);
    b->setToolTip(tip);
    b->setAccessibleName(text);
    return b;
}

void theme::apply(QApplication *app)
{
    QFont font(QStringLiteral("Microsoft YaHei UI"), 9);
    app->setFont(font);

    // 复选框/单选钮的勾选填充色只看 QPalette::Accent（Qt 6.6 角色），默认取系统强调色、与 kAccent 不同调；
    // 把 Accent 与 Highlight 一并对齐主题色，原生控件、文本选区、列表选中统一成同一种蓝。
    QPalette pal = app->palette();
    pal.setColor(QPalette::Accent, QColor(kAccent));
    pal.setColor(QPalette::Highlight, QColor(kAccent));
    pal.setColor(QPalette::HighlightedText, QColor(kSurface));
    app->setPalette(pal);

    app->setStyleSheet(buildStyleSheet());
}

namespace {
// strict=false（全局默认）：有焦点的控件自己处理滚轮；不在滚动区里也不拦。
// strict=true（印章页口径）：有焦点也拦、滚动区外也吞 —— 页面要求一律不靠滚轮换值。
class WheelGuard : public QObject {
public:
    explicit WheelGuard(bool strict = false) : strict_(strict) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel)
            return false;
        auto *w = qobject_cast<QWidget *>(watched);
        if (!w || (!strict_ && w->hasFocus()))
            return false;
        for (QWidget *p = w->parentWidget(); p; p = p->parentWidget()) {
            if (auto *area = qobject_cast<QAbstractScrollArea *>(p)) {
                // 滚轮送到 area 自身会被吞掉，只有 viewport 才驱动滚动条
                QApplication::sendEvent(area->viewport(), event);
                return true;
            }
        }
        return strict_;
    }

private:
    bool strict_;
};
WheelGuard g_wheelGuard;
WheelGuard g_strictWheelGuard{true};
}

void theme::applyWheelGuard(QWidget *root)
{
    for (QComboBox *box : root->findChildren<QComboBox *>())
        box->installEventFilter(&g_wheelGuard);
    for (QAbstractSpinBox *spin : root->findChildren<QAbstractSpinBox *>())
        spin->installEventFilter(&g_wheelGuard);
}

void theme::applyStrictComboWheelGuard(QWidget *root)
{
    for (QComboBox *box : root->findChildren<QComboBox *>())
        box->installEventFilter(&g_strictWheelGuard);
}
