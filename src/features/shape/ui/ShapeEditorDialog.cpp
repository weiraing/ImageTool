#include "features/shape/ui/ShapeEditorDialog.h"

#include "core/config/AppConfig.h"
#include "features/shape/ShapeMask.h"   // shapecollage::heartShapePath（兜底心形 = 引擎同一份几何）

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QIcon>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>
#include <QtMath>

#include <initializer_list>

namespace shapeui {

namespace {

// 绘图区边长（逻辑像素；QImage 与控件一一对应，不做缩放）。
constexpr int kCanvasSize = 300;

// Preset 下拉的项序号：0 = Custom（自己画），1..10 = 原版 10 个形状，**末项** = 「打开文件夹」
// ⚠️ 判「打开文件夹」一律用 index == count() - 1，别写死序号（表增删形状末项序号会变）。
constexpr int kPresetCustom = 0;

// 预设图尺寸（逻辑像素，原版实测）：组合框当前项图标 **32**、弹出条目图标 **21**（⚠️ 两者共用
constexpr int kPresetComboIconPx = 32;
constexpr int kPresetPopupIconPx = 21;
constexpr int kPresetComboMinWidthPx = 109;
constexpr int kPresetPopupFontPx = 12;

// 预设形状的一个条目：mask 文件名 + tooltip 名（原版这些项**只有图标没有文字**，名字只做 tooltip）。
// name 直接存 tr() 过的 QString —— 表在成员函数里 tr() 上下文才对（见 buildPresetItems）。
struct PresetDef { const char *file; QString name; };

// 原版真实 mask 的目录（随软件分发的只读素材：<exe>/data/shape/shapes/）。
QString shapesDir()
{
    return AppConfig::moduleDataDir(QStringLiteral("shape")) + QStringLiteral("/shapes");
}


QPainterPath pawPath(const QRectF &r)
{
    QPainterPath p;
    const qreal cx = r.center().x(), t = r.top(), w = r.width(), h = r.height();
    p.addEllipse(QPointF(cx, t + h * 0.72), w * 0.25, h * 0.19);
    const qreal tx[4] = { -0.27, -0.10, 0.10, 0.27 };
    const qreal ty[4] = { 0.42, 0.27, 0.27, 0.42 };
    for (int i = 0; i < 4; ++i)
        p.addEllipse(QPointF(cx + w * tx[i], t + h * ty[i]), w * 0.105, h * 0.115);
    return p;
}

QPainterPath catPath(const QRectF &r)
{
    QPainterPath p;
    const qreal cx = r.center().x(), t = r.top(), w = r.width(), h = r.height();
    p.addEllipse(QPointF(cx, t + h * 0.70), w * 0.30, h * 0.28);
    p.addEllipse(QPointF(cx, t + h * 0.33), w * 0.21, h * 0.19);
    for (int s = -1; s <= 1; s += 2) {
        QPainterPath ear;
        ear.moveTo(cx + s * w * 0.19, t + h * 0.25);
        ear.lineTo(cx + s * w * 0.13, t + h * 0.05);
        ear.lineTo(cx + s * w * 0.03, t + h * 0.20);
        ear.closeSubpath();
        p.addPath(ear);
    }
    QPainterPath tail;
    tail.moveTo(cx + w * 0.26, t + h * 0.80);
    tail.cubicTo(cx + w * 0.48, t + h * 0.80, cx + w * 0.48, t + h * 0.50,
                 cx + w * 0.33, t + h * 0.48);
    tail.cubicTo(cx + w * 0.43, t + h * 0.60, cx + w * 0.36, t + h * 0.74,
                 cx + w * 0.22, t + h * 0.72);
    tail.closeSubpath();
    p.addPath(tail);
    return p;
}

QPainterPath butterflyPath(const QRectF &r)
{
    QPainterPath p;
    const QPointF c = r.center();
    const qreal w = r.width(), h = r.height();
    for (int s = -1; s <= 1; s += 2) {
        QPainterPath wing;
        wing.addEllipse(QPointF(0, 0), w * 0.21, h * 0.19);
        QTransform tr;
        tr.translate(c.x() + s * w * 0.19, c.y() - h * 0.17);
        tr.rotate(s * -22);
        p.addPath(tr.map(wing));
    }
    for (int s = -1; s <= 1; s += 2) {
        QPainterPath wing;
        wing.addEllipse(QPointF(0, 0), w * 0.16, h * 0.15);
        QTransform tr;
        tr.translate(c.x() + s * w * 0.16, c.y() + h * 0.20);
        tr.rotate(s * 18);
        p.addPath(tr.map(wing));
    }
    p.addEllipse(c, w * 0.045, h * 0.30);
    return p;
}

QPainterPath puzzlePath(const QRectF &r)
{
    QPainterPath p;
    const qreal l = r.left(), t = r.top(), w = r.width(), h = r.height();
    const qreal k = qMin(w, h) * 0.15;
    p.addRect(l + k * 0.6, t + k * 0.6, w - k * 1.2, h - k * 1.2);
    p.addEllipse(QPointF(l + w * 0.5, t + k * 0.6), k, k);
    p.addEllipse(QPointF(l + w - k * 0.6, t + h * 0.5), k, k);
    return p;
}

QPainterPath starPath(const QRectF &r)
{
    QPainterPath p;
    const QPointF c = r.center();
    const qreal R = qMin(r.width(), r.height()) * 0.5;
    const qreal rr = R * 0.382;
    for (int i = 0; i < 10; ++i) {
        const qreal a = -M_PI / 2.0 + i * M_PI / 5.0;
        const qreal rad = (i % 2 == 0) ? R : rr;
        const QPointF pt(c.x() + rad * std::cos(a), c.y() + rad * std::sin(a));
        if (i == 0)
            p.moveTo(pt);
        else
            p.lineTo(pt);
    }
    p.closeSubpath();
    return p;
}

QPainterPath moonPath(const QRectF &r)
{
    QPainterPath big;
    big.addEllipse(r);
    QPainterPath small;
    small.addEllipse(QRectF(r.left() + r.width() * 0.26, r.top() - r.height() * 0.06,
                            r.width(), r.height()));
    return big.subtracted(small);
}

void addPoly(QPainterPath &p, const QRectF &r, std::initializer_list<QPointF> pts)
{
    QPainterPath q;
    int i = 0;
    for (const QPointF &n : pts) {
        const QPointF pt(r.left() + n.x() * r.width(), r.top() + n.y() * r.height());
        if (i++ == 0)
            q.moveTo(pt);
        else
            q.lineTo(pt);
    }
    q.closeSubpath();
    p.addPath(q);
}

QPainterPath worldPath(const QRectF &r)
{
    QPainterPath p;
    addPoly(p, r, { { 0.06, 0.16 }, { 0.24, 0.10 }, { 0.30, 0.22 }, { 0.26, 0.34 },
                    { 0.22, 0.48 }, { 0.17, 0.40 }, { 0.10, 0.30 } });
    addPoly(p, r, { { 0.24, 0.52 }, { 0.30, 0.56 }, { 0.31, 0.74 }, { 0.26, 0.90 },
                    { 0.22, 0.74 } });
    addPoly(p, r, { { 0.46, 0.14 }, { 0.60, 0.10 }, { 0.66, 0.18 }, { 0.58, 0.26 },
                    { 0.48, 0.24 } });
    addPoly(p, r, { { 0.46, 0.30 }, { 0.58, 0.28 }, { 0.62, 0.44 }, { 0.56, 0.64 },
                    { 0.48, 0.52 } });
    addPoly(p, r, { { 0.62, 0.12 }, { 0.90, 0.10 }, { 0.94, 0.24 }, { 0.86, 0.34 },
                    { 0.76, 0.30 }, { 0.70, 0.40 }, { 0.64, 0.30 } });
    addPoly(p, r, { { 0.76, 0.66 }, { 0.90, 0.62 }, { 0.94, 0.74 }, { 0.82, 0.80 },
                    { 0.74, 0.74 } });
    return p;
}

// 手绘兜底：**只在 mask 文件缺失/读不出时**才走。按**文件名基名**匹配（别按数组下标，表增删会漂移）；
// 只覆盖原版下拉那 10 个（其余形状返回空 path = 一块白图，不崩）。
QPainterPath fallbackPath(const QString &base, const QRectF &box)
{
    if (base == QLatin1String("heart") || base == QLatin1String("heart-outline"))
        return shapecollage::heartShapePath(box);   // 与引擎 ShapeKind::Heart 同一份几何
    if (base == QLatin1String("circle")) {
        QPainterPath p;
        p.addEllipse(box);
        return p;
    }
    if (base == QLatin1String("pawprint"))
        return pawPath(box);
    if (base == QLatin1String("cat"))
        return catPath(box);
    if (base == QLatin1String("butterfly"))
        return butterflyPath(box);
    if (base == QLatin1String("puzzle"))
        return puzzlePath(box);
    if (base == QLatin1String("star") || base == QLatin1String("star2"))
        return starPath(box);
    if (base == QLatin1String("moon"))
        return moonPath(box);
    if (base == QLatin1String("world"))
        return worldPath(box);
    return {};
}

// 形状的「黑白图」（暗色 = 形状内部，与算法层约定一致）：正常路径直接读预设目录的 mask PNG，读不出退回手绘。
//    不用为 alpha 特判。换素材时按这条复查（别引入「透明=暗」的图）。
QImage shapeMaskImage(const QString &file)
{
    const QImage fromFile(shapesDir() + QLatin1Char('/') + file);
    if (!fromFile.isNull())
        return fromFile;

    const QString base = QFileInfo(file).completeBaseName().mid(5);
    QImage img(200, 200, QImage::Format_RGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (base == QLatin1String("heart-outline")) {
        p.setPen(QPen(Qt::black, 6));
        p.setBrush(Qt::NoBrush);
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::black);
    }
    p.drawPath(fallbackPath(base, QRectF(10, 10, 180, 180)));
    return img;
}

// 下拉项的小图标（白底黑形状，与原版一致）。⚠️ 按 64x64 渲染再缩放（别退回 40：32 逻辑在
QIcon shapeIcon(const QString &file)
{
    static QHash<QString, QIcon> cache;
    const auto hit = cache.constFind(file);
    if (hit != cache.constEnd())
        return hit.value();

    constexpr int kIcon = 64;
    QImage pm(kIcon, kIcon, QImage::Format_RGB32);
    pm.fill(Qt::white);
    const QImage mask = shapeMaskImage(file);
    if (!mask.isNull()) {
        const QImage scaled = mask.scaled(kIcon, kIcon, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPainter p(&pm);
        p.drawImage((kIcon - scaled.width()) / 2, (kIcon - scaled.height()) / 2, scaled);
    }
    const QIcon icon(QPixmap::fromImage(pm));
    cache.insert(file, icon);
    return icon;
}

} // namespace


ShapeCanvas::ShapeCanvas(QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(kCanvasSize, kCanvasSize);
    setCursor(Qt::CrossCursor);
    image_ = QImage(kCanvasSize, kCanvasSize, QImage::Format_RGB32);
    image_.fill(Qt::white);
}

void ShapeCanvas::setImage(const QImage &img)
{
    QImage canvas(kCanvasSize, kCanvasSize, QImage::Format_RGB32);
    canvas.fill(Qt::white);
    if (!img.isNull()) {
        const QImage scaled = img.scaled(kCanvasSize, kCanvasSize, Qt::KeepAspectRatio,
                                         Qt::SmoothTransformation);
        QPainter p(&canvas);
        p.drawImage((kCanvasSize - scaled.width()) / 2,
                    (kCanvasSize - scaled.height()) / 2, scaled);
    }
    image_ = canvas;
    update();
    emit edited();
}

void ShapeCanvas::clearImage()
{
    image_.fill(Qt::white);
    update();
    emit edited();
}

void ShapeCanvas::setBrushSize(int px)
{
    brushSize_ = qBound(1, px, 100);
}

void ShapeCanvas::setEraser(bool on)
{
    eraser_ = on;
}

QSize ShapeCanvas::sizeHint() const
{
    return QSize(kCanvasSize, kCanvasSize);
}

void ShapeCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.drawImage(0, 0, image_);
    p.setPen(QPen(QColor(0x9A, 0x9A, 0x9A), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void ShapeCanvas::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    drawing_ = true;
    last_ = e->position();
    strokeTo(last_);
}

void ShapeCanvas::mouseMoveEvent(QMouseEvent *e)
{
    if (!drawing_)
        return;
    strokeTo(e->position());
}

void ShapeCanvas::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton)
        drawing_ = false;
}

void ShapeCanvas::strokeTo(const QPointF &pos)
{
    QPainter p(&image_);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(eraser_ ? Qt::white : Qt::black, brushSize_, Qt::SolidLine,
                  Qt::RoundCap, Qt::RoundJoin));
    if (last_ == pos)
        p.drawPoint(pos);
    else
        p.drawLine(last_, pos);
    p.end();
    last_ = pos;
    update();
    emit edited();
}


ShapeEditorDialog::ShapeEditorDialog(const QImage &initial, QWidget *parent)
    : QDialog(parent)
{
    buildUi();
    if (!initial.isNull())
        canvas_->setImage(initial);
}

QImage ShapeEditorDialog::resultImage() const
{
    return canvas_ ? canvas_->image() : QImage();
}

void ShapeEditorDialog::buildUi()
{
    setWindowTitle(tr("订制拼贴形状"));
    setSizeGripEnabled(false);

    canvas_ = new ShapeCanvas;

    brushBtn_ = new QPushButton(tr("笔刷"));
    brushBtn_->setCheckable(true);
    brushBtn_->setChecked(true);
    brushBtn_->setMinimumWidth(96);
    brushBtn_->setMinimumHeight(30);
    brushBtn_->setAccessibleName(tr("笔刷"));
    brushBtn_->setToolTip(tr("用黑色画形状：黑色部分 = 形状内部"));

    eraserBtn_ = new QPushButton(tr("橡皮擦"));
    eraserBtn_->setCheckable(true);
    eraserBtn_->setMinimumWidth(96);
    eraserBtn_->setMinimumHeight(30);
    eraserBtn_->setAccessibleName(tr("橡皮擦"));
    eraserBtn_->setToolTip(tr("擦掉画过的部分（等于用白色画）"));

    toolGroup_ = new QButtonGroup(this);
    toolGroup_->addButton(brushBtn_, 0);
    toolGroup_->addButton(eraserBtn_, 1);

    auto *sizeBox = new QGroupBox(tr("笔刷大小"));
    sizeSlider_ = new QSlider(Qt::Vertical);
    sizeSlider_->setRange(1, 100);
    sizeSlider_->setValue(50);
    sizeSlider_->setAccessibleName(tr("笔刷大小"));
    sizeSlider_->setToolTip(tr("笔刷直径，1..100 像素"));
    sizeSpin_ = new QSpinBox;
    sizeSpin_->setRange(1, 100);
    sizeSpin_->setValue(50);
    sizeSpin_->setAccessibleName(tr("笔刷大小数值"));
    {
        auto *v = new QVBoxLayout(sizeBox);
        v->addWidget(sizeSlider_, 1, Qt::AlignHCenter);
        v->addWidget(sizeSpin_);
    }

    auto *left = new QVBoxLayout;
    left->setSpacing(8);
    left->addWidget(brushBtn_);
    left->addWidget(eraserBtn_);
    left->addWidget(sizeBox, 1);

    presetCombo_ = new QComboBox;
    presetCombo_->setAccessibleName(tr("Preset"));
    buildPresetItems();   // Custom + 原版那 10 个形状 + 「打开文件夹」

    // 弹出条目文字用**基准字号**、组合框**当前项**用 20px 大标签。⚠️⚠️ 两者必须分开设，只能靠
    //    item 的 Qt::FontRole：给 view 挂样式表没用（被组合框自己的样式表盖过）；别「简化」成
    {
        QFont popupFont = presetCombo_->font();
        popupFont.setPixelSize(kPresetPopupFontPx);
        for (int i = 0; i < presetCombo_->count(); ++i)
            presetCombo_->setItemData(i, popupFont, Qt::FontRole);
    }

    // ⚠️⚠️ 下拉必须**一次显示全部项**：maxVisibleItems 默认 10，末项「打开文件夹」要滚才看得见
    presetCombo_->setMaxVisibleItems(presetCombo_->count());

    // ⚠️⚠️ 预设图**必须**显式放大（默认 iconSize 16，比原版小一大截 —— 用户反馈过）。
    // ⚠️ 顺序不能反：setIconSize() 会把 view 的 iconSize 一起改掉 —— 先给组合框 32，再把 view 压到 21。
    presetCombo_->setMinimumWidth(kPresetComboMinWidthPx);   // 原版 164 物理宽，别让布局把它压窄
    presetCombo_->setIconSize(QSize(kPresetComboIconPx, kPresetComboIconPx));
    if (QAbstractItemView *popup = presetCombo_->view())
        popup->setIconSize(QSize(kPresetPopupIconPx, kPresetPopupIconPx));

    // 组合框**当前项**的文字放大：原版这个框是「预设预览」，字明显更大（实测 ≈20 逻辑）。
    presetCombo_->setStyleSheet(QStringLiteral("font-size: 20px;"));

    auto *presetBox = new QGroupBox(tr("Preset"));
    {
        auto *v = new QVBoxLayout(presetBox);
        v->addWidget(presetCombo_);
    }

    auto *loadBtn = new QPushButton(tr("装载"));
    loadBtn->setAccessibleName(tr("装载形状"));
    loadBtn->setToolTip(tr("载入图片当形状，暗色为形状内部"));
    auto *saveBtn = new QPushButton(tr("储存"));
    saveBtn->setAccessibleName(tr("储存形状"));
    saveBtn->setToolTip(tr("把当前形状存成 PNG"));

    auto *fileBox = new QGroupBox(tr("文件"));
    {
        auto *v = new QVBoxLayout(fileBox);
        v->addWidget(loadBtn);
        v->addWidget(saveBtn);
    }

    auto *resetBtn = new QPushButton(tr("重置"));
    resetBtn->setAccessibleName(tr("重置"));
    resetBtn->setToolTip(tr("清空绘图区"));

    auto *right = new QVBoxLayout;
    right->setSpacing(8);
    right->addWidget(presetBox);
    right->addWidget(fileBox);
    right->addWidget(resetBtn);
    right->addStretch(1);

    auto *mid = new QHBoxLayout;
    mid->setSpacing(14);
    mid->addLayout(left);
    mid->addWidget(canvas_);
    mid->addLayout(right);

    auto *doneBtn = new QPushButton(tr("完成"));
    doneBtn->setDefault(true);
    doneBtn->setMinimumWidth(120);
    doneBtn->setMinimumHeight(28);
    doneBtn->setAccessibleName(tr("完成"));
    auto *bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(doneBtn);
    bottom->addStretch(1);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);
    root->addLayout(mid, 1);
    root->addLayout(bottom);

    connect(toolGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        canvas_->setEraser(id == 1);
    });
    connect(sizeSlider_, &QSlider::valueChanged, sizeSpin_, &QSpinBox::setValue);
    connect(sizeSpin_, QOverload<int>::of(&QSpinBox::valueChanged),
            sizeSlider_, &QSlider::setValue);
    connect(sizeSlider_, &QSlider::valueChanged, this, [this](int v) {
        canvas_->setBrushSize(v);
    });
    connect(presetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ShapeEditorDialog::onPresetChanged);
    connect(loadBtn, &QPushButton::clicked, this, &ShapeEditorDialog::onLoad);
    connect(saveBtn, &QPushButton::clicked, this, &ShapeEditorDialog::onSave);
    connect(resetBtn, &QPushButton::clicked, this, &ShapeEditorDialog::onReset);
    connect(doneBtn, &QPushButton::clicked, this, &QDialog::accept);
}

// 建预设下拉：Custom + **原版那 10 个形状** + 打开文件夹（共 12 项）。
void ShapeEditorDialog::buildPresetItems()
{
    static const PresetDef kDefs[] = {
        {"mask-heart.png",         tr("心形")},
        {"mask-heart-outline.png", tr("心形轮廓")},
        {"mask-circle.png",        tr("圆形")},
        {"mask-pawprint.png",      tr("爪印")},
        {"mask-cat.png",           tr("猫")},
        {"mask-butterfly.png",     tr("蝴蝶")},
        {"mask-puzzle.png",        tr("拼图")},
        // ⚠️ 五角星 = mask-star2.png **不是 mask-star.png**：与原版弹窗第 8 项图标像素匹配。
        {"mask-star2.png",         tr("五角星")},
        {"mask-moon.png",          tr("月牙")},
        {"mask-world.png",         tr("世界地图")},
    };

    presetFiles_.clear();
    presetNames_.clear();
    for (const PresetDef &d : kDefs) {
        const QString file = QString::fromLatin1(d.file);
        if (!QFileInfo::exists(shapesDir() + QLatin1Char('/') + file))
            continue;
        presetFiles_ << file;
        presetNames_ << d.name;
    }
    // ⚠️ **故意不扫目录**：下拉只列 kDefs 那 10 个（原版口径）；目录里另有 49 个官网 mask 是
    //    「装载」按钮的素材。想加进下拉 ⇒ 往 kDefs 加一行，别改成扫目录（会一次冒出 59 项）。

    presetCombo_->addItem(tr("Custom"));
    for (int i = 0; i < presetFiles_.size(); ++i) {
        presetCombo_->addItem(shapeIcon(presetFiles_.at(i)), QString());   // 原版这些项只有图标、没有文字
        presetCombo_->setItemData(presetCombo_->count() - 1, presetNames_.at(i), Qt::ToolTipRole);
    }
    // 最后一项 = 「打开文件夹」（原版这里是 More，点它开浏览器跳官网形状库）。
    // 它是个**动作项**而不是预设：选中后由 onPresetChanged 复位回 Custom 并打开目录。
    presetCombo_->addItem(tr("打开文件夹"));
}

void ShapeEditorDialog::onPresetChanged(int index)
{
    if (index == kPresetCustom)
        return;
    if (index == presetCombo_->count() - 1) {
        // 「打开文件夹」是**动作项**不是预设：先复位回 Custom（否则阻塞期间一直停在选中态）再开目录。
        // ⚠️ 判它一律用 count()-1，别写死序号。
        presetCombo_->setCurrentIndex(kPresetCustom);
        openShapesFolder();
        return;
    }

    const int i = index - 1;
    if (i < 0 || i >= presetFiles_.size())
        return;
    canvas_->setImage(shapeMaskImage(presetFiles_.at(i)));
}

// 「打开文件夹」：用资源管理器打开预设形状目录（<exe>/data/shape/shapes/）。
// 原版这一项（More）是**跳浏览器**去官网形状库；本软件不带联网动作，本地化成打开目录 ——
// 用户把自定义形状 PNG 丢进去即可（与马赛克模块 FinalAction::OpenFolder 同一约定）。
void ShapeEditorDialog::openShapesFolder()
{
    const QString dir = shapesDir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void ShapeEditorDialog::onReset()
{
    if (QMessageBox::question(this, tr("重置"),
                              tr("你是否确定要重置绘图区？")) != QMessageBox::Yes)
        return;
    canvas_->clearImage();
}

void ShapeEditorDialog::onLoad()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("装载形状"), shapesDir(),
        tr("所有图片档案 (*.png *.jpg *.jpeg *.bmp *.webp *.gif *.tif *.tiff)"));
    if (path.isEmpty())
        return;
    QImage img;
    if (!img.load(path)) {
        QMessageBox::warning(this, tr("装载形状"),
                             tr("读不出这张图片：%1").arg(QFileInfo(path).fileName()));
        return;
    }
    canvas_->setImage(img);
}

void ShapeEditorDialog::onSave()
{
    const QString path = QFileDialog::getSaveFileName(
        this, tr("储存形状为..."), QStringLiteral("shape.png"), tr("PNG 图片 (*.png)"));
    if (path.isEmpty())
        return;
    if (!canvas_->image().save(path, "PNG"))
        QMessageBox::warning(this, tr("储存形状"), tr("写不进去：%1").arg(path));
}

} // namespace shapeui
