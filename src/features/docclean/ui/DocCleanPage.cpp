#include "features/docclean/ui/DocCleanPage.h"

#include "ui/Theme.h"
#include "core/image/Filters.h"
#include "core/config/AppConfig.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include "features/docclean/DocDetect.h"
#include "ui/ImageCanvas.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasPane.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/ImageListPanel.h"
#include "ui/widgets/ParamCard.h"
#include "ui/widgets/OutputCard.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QTransform>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <algorithm>

namespace {

const char *statusColorName(int status)
{
    return status == 2 ? theme::kSuccess
         : status == 1 ? theme::kWarning
                       : theme::kText;
}

// 橡皮笔迹贴回：遮罩 alpha 处按不透明度往结果上混白。尺寸不符（几何参数改了结果尺寸）直接原样返回 —— 调用方负责按同条件丢弃失效遮罩。
QImage applyEraseMask(const QImage &src, const QImage &mask)
{
    if (mask.isNull() || mask.size() != src.size())
        return src;
    QImage out = src.convertToFormat(src.hasAlphaChannel() ? QImage::Format_ARGB32
                                                           : QImage::Format_RGB32);
    const int w = out.width(), h = out.height();
    for (int y = 0; y < h; ++y) {
        const QRgb *m = reinterpret_cast<const QRgb *>(mask.constScanLine(y));
        QRgb *d = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int a = qAlpha(m[x]);
            if (a == 0)
                continue;
            const int b = 255 - a;
            d[x] = qRgba((255 * a + qRed(d[x]) * b) / 255,
                         (255 * a + qGreen(d[x]) * b) / 255,
                         (255 * a + qBlue(d[x]) * b) / 255,
                         qAlpha(d[x]));
        }
    }
    return out;
}

QPolygonF defaultCropQuad(const QImage &img)
{
    const double w = double(img.width()), h = double(img.height());
    constexpr double m = 0.05;
    return QPolygonF{QPointF(w * m, h * m), QPointF(w * (1 - m), h * m),
                     QPointF(w * (1 - m), h * (1 - m)), QPointF(w * m, h * (1 - m))};
}

QImage applyItemEdits(const QImage &src, int rotate, bool inverted, const QRectF &crop,
                      const QPolygonF &quad, const algo::DocParams &p)
{
    QImage img = src;
    if (img.isNull())
        return img;
    if (rotate)
        img = img.transformed(QTransform().rotate(90.0 * rotate));
    if (inverted)
        img = algo::invert(img);
    if (!crop.isEmpty()) {
        img = p.cropMode == algo::CropMode::LeaveBlank
                  ? algo::cropRectLeaveBlank(img, crop)
                  : algo::cropRect(img, crop);
    }
    if (quad.size() == 4) {
        img = p.cropMode == algo::CropMode::LeaveBlank
                  ? algo::perspectiveCorrectLeaveBlank(img, quad)
                  : algo::perspectiveCorrect(img, quad);
    }
    return img;
}

// 输出文件命名：<目录>/<前缀><原名><后缀>.<扩展名>。扩展名：按原图 → 沿用源扩展名（透明强制 png、jpeg 归一 jpg）；规格化 → 「透明 or PNG」为 png 否则 jpg。单张与批量共用。
QString buildOutputPath(const QString &dir, const QString &srcPath, const algo::DocParams &p,
                        bool pngFormat, const QString &suffix)
{
    const QFileInfo info(srcPath);
    QString ext;
    if (p.paper == algo::PaperSize::Original) {
        ext = info.suffix().toLower();
        if (p.transparentOn)
            ext = QStringLiteral("png");
        if (ext == QLatin1String("jpeg"))
            ext = QStringLiteral("jpg");
    } else {
        ext = (p.transparentOn || pngFormat) ? QStringLiteral("png") : QStringLiteral("jpg");
    }
    return dir + QLatin1Char('/') + info.completeBaseName() + suffix + QLatin1Char('.')
           + ext;
}

} // namespace

DocCleanPage::~DocCleanPage() = default;

DocCleanPage::DocCleanPage(QWidget *parent)
    : SidebarPage(DocCleanPage::tr("文档漂白与矫正"), parent)
{
    setShellModule(binder_.module());
    buildWorkArea();
    buildParamPages();
    buildActions();

    connect(&previewWatcher_, &QFutureWatcher<QImage>::finished, this, [this] {
        if (!previewJob_.isFinished())
            return;
        if (previewPending_) {
            previewPending_ = false;
            previewRunning_ = false;
            schedulePreview();
            return;
        }
        previewRunning_ = false;
        if (previewJob_.resultCount() == 0) {
            syncToolEnabled();
            return;
        }
        QImage out = previewJob_.result();
        // 迟到的旧任务：落在已换图之后的回调里会把 A 的结果当成 B 的上屏/入打印 —— 按归属丢弃
        if (out.isNull() || curPath_.isEmpty() || curPath_ != previewPath_) {
            syncToolEnabled();
            return;
        }
        // 橡皮笔迹贴回：遮罩与结果同尺寸才有效；几何参数改了结果尺寸 ⇒ 旧笔迹坐标失效，丢弃。
        {
            Item &cur = item(curPath_);
            if (!cur.eraseMask.isNull()) {
                if (cur.eraseMask.size() == out.size())
                    out = applyEraseMask(out, cur.eraseMask);
                else
                    cur.eraseMask = {};
            }
        }
        lastResult_ = out;
        if (!baseEditing_ && !cropEditing_) {
            showResultOnCanvas();
            setStatus(curPath_, 1);
        }
        syncToolEnabled();
    });

    setupParamDebounce(120);
    setupParamSaving();   // 落盘：统一 300ms 防抖 + 退出兜底（与预览这条链路分开）
    connect(this, &WorkbenchPage::paramSettled, this, [this] { schedulePreview(); });

    connect(files_, &ImageListPanel::imageChanged, this, &DocCleanPage::onImageChanged);
    connect(files_, &ImageListPanel::imagesChanged, this, &DocCleanPage::onImagesChanged);
    connect(files_, &ImageListPanel::folderChanged, this, [this](const QString &dir) {
        if (dir.isEmpty())
            canvasBar_->setInfo(QString());
    });
    // 图片只在换图 / 改窗口尺寸时自动适应窗口，用户侧滚轮、平移、1:1 全被挡掉。

    // 焦点在输入框里时让给控件自己的 Ctrl+Z，别抢用户的文本编辑。
    const auto inTextEdit = [] {
        return qobject_cast<QLineEdit *>(QApplication::focusWidget()) != nullptr;
    };
    const QList<QKeySequence> historyKeys{
        QKeySequence(QKeySequence::Undo), QKeySequence(QKeySequence::Redo),
        QKeySequence(QStringLiteral("Ctrl+Shift+Z"))};
    for (const QKeySequence &seq : historyKeys) {
        auto *sc = new QShortcut(seq, this);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        const bool isUndo = (seq == QKeySequence(QKeySequence::Undo));
        connect(sc, &QShortcut::activated, this, [this, isUndo, inTextEdit] {
            if (inTextEdit())
                return;
            if (isUndo)
                undoEdit();
            else
                redoEdit();
        });
    }

    // Esc：裁切编辑中 = 放弃本次裁切；几何编辑中 = 收笔回漂白结果；否则 = 中断批量（见 onBatchStop）
    auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, this, [this] {
        if (erasing_)
            eraserBtn_->setChecked(false);
        else if (cropEditing_)
            cancelCrop();
        else if (baseEditing_)
            applyCurrentToCanvas();
        else
            onBatchStop();
    });

    binder_.bind("contrast", contrast_);
    binder_.bind("gamma", gamma_);
    binder_.bind("autoQuant", autoQuant_);
    binder_.bind("sharpen", sharpen_);
    binder_.bind("grayEnhStrength", grayEnhStrength_);
    binder_.bind("reduceNoiseStrength", reduceNoiseStrength_);
    binder_.bind("bleachOn", bleachOn_);
    binder_.bind("bleachMode", bleachMode_);
    binder_.bind("bleachAlgo", bleachAlgo_);
    binder_.bind("strength", strength_);
    binder_.bind("depth", depth_);
    binder_.bind("colorThreshold", colorThr_);
    binder_.bind("cropMode", cropMode_);
    binder_.bind("despeckle", despeckle_);
    binder_.bind("despeckleRadius", despeckleRadius_);
    binder_.bind("transparent", transparent_);
    binder_.bind("paper", paper_);
    binder_.bind("landscape", landscape_);
    binder_.bind("dpi", dpi_);
    binder_.bind("outFormat", outFormat_);
    binder_.bind("suffix", outCard_->suffixEdit());
    // 输出目录属于「用户选的路径」而不是参数 → 重置时保留
    binder_.bindPath("outDir", outCard_->pickedDirPtr());
    binder_.bind("outMode", outCard_->modeCombo());

    syncToolEnabled();
    binder_.captureDefaults();
    loadSettings();
}

// 参数存进软件运行目录下的 config/docclean.ini（便携、可整包拷走，不写注册表）；绑定表与出厂默认都在构造函数里交给 ParamBinder。


void DocCleanPage::applyState(const QHash<QString, QVariant> &state)
{
    // 控件赋值会触发一串参数连锁反应，ParamBinder 内部 LoadingGuard 挡住期间一切 save()，别把中间状态写回去。
    binder_.apply(state);
    onParamChanged();
}

void DocCleanPage::loadSettings()
{
    // 输出目录绑在 outCard_ 的 pickedDir 上由 load() 直接回填，避免 applyState 触发防抖把未赋值的 outDir 写回。
    const QHash<QString, QVariant> state = binder_.load();
    applyState(state);
    // 旧配置迁移（仅服务 outMode 还没进 ini 的老配置）：outMode 出现前 outDir 非空 = 「指定路径」语义，别让升级把
    // 老用户输出悄悄改到「漂白输出」子目录。⚠️ 必须放在 applyState() 之后，否则会被回填的出厂默认（子目录）盖掉。
    {
        QSettings s = appconfig::settings(binder_.module());
        if (!s.contains(QStringLiteral("outMode")) && !outCard_->pickedDir().isEmpty())
            outCard_->modeCombo()->setCurrentIndex(2);
    }
    outCard_->refresh();
}

void DocCleanPage::saveSettings()
{
    binder_.save();
}

// 参数重置：确认后把参数恢复为出厂默认值（只有输出目录保留）
void DocCleanPage::onResetParams()
{
    if (!binder_.reset(this, DocCleanPage::tr("文档漂白矫正")))
        return;
}


DocCleanPage::Item &DocCleanPage::item(const QString &path)
{
    auto it = items_.find(path);
    if (it == items_.end()) {
        Item fresh;
        fresh.path = path;
        it = items_.insert(path, fresh);
    }
    return it.value();
}

QImage DocCleanPage::buildDisplay(const Item &it) const
{
    return applyItemEdits(it.base.isNull() ? algo::loadImage(it.path) : it.base, it.rotate,
                          it.inverted, it.crop, QPolygonF(), params_);
}

QImage DocCleanPage::buildUncropped(const Item &it) const
{
    Item copy = it;
    copy.crop = QRectF();
    return buildDisplay(copy);
}

QPolygonF DocCleanPage::currentCropQuad() const
{
    return items_.value(curPath_).quad;
}

QRectF DocCleanPage::currentCropRect() const
{
    return items_.value(curPath_).crop;
}

void DocCleanPage::applyCurrentToCanvas()
{
    // 预览一算完 showResultOnCanvas() 就把漂白结果顶回画布（结果恒显）。
    baseEditing_ = false;
    if (!resultShown_)
        refreshBaseView();
    schedulePreview();
}

void DocCleanPage::refreshBaseView()
{
    if (curPath_.isEmpty()) {
        srcCanvas_->setImage({});
        lastResult_ = {};
        resultShown_ = false;
        syncToolEnabled();
        return;
    }
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;
    const QImage display = buildDisplay(it);
    srcCanvas_->setImage(display);
    resultShown_ = false;
    srcCanvas_->setQuad({});
    srcCanvas_->setCropRect({});
    srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
    // 当前选区不再叠在基底上（唯一入口是点「裁剪」），免得把过渡画面当成可编辑态。
    if (!display.isNull()) {
        canvasBar_->setInfo(QStringLiteral("%1   %2 × %3 px")
                                .arg(QFileInfo(it.path).fileName())
                                .arg(display.width())
                                .arg(display.height()));
    }
    syncToolEnabled();
}

void DocCleanPage::ensureBaseView()
{
    if (cropEditing_)
        return;
    baseEditing_ = true;
    if (resultShown_)
        refreshBaseView();
}

void DocCleanPage::showResultOnCanvas()
{
    if (lastResult_.isNull())
        return;
    resultShown_ = true;
    srcCanvas_->setQuad({});
    srcCanvas_->setCropRect({});
    srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
    srcCanvas_->setImage(lastResult_);
    canvasBar_->setInfo(DocCleanPage::tr("漂白结果   %1 × %2 px")
                            .arg(lastResult_.width())
                            .arg(lastResult_.height()));
}

void DocCleanPage::syncToolEnabled()
{
    // · 橡皮 = 作用在漂白结果上 ⇒ 结果已上屏才可用（裁剪编辑态/基底过渡态一律置灰）。
    const bool hasBase = !curPath_.isEmpty() && !item(curPath_).base.isNull();
    if (cropBtn_)
        cropBtn_->setEnabled(hasBase);
    if (finishCropBtn_)
        finishCropBtn_->setEnabled(cropEditing_ && hasBase);
    if (eraserBtn_)
        eraserBtn_->setEnabled(hasBase && resultShown_ && !cropEditing_);
}

void DocCleanPage::pushUndo()
{
    if (curPath_.isEmpty())
        return;
    const Item &it = item(curPath_);
    undoStack_.append(EditSnapshot{it.rotate, it.inverted, it.quad, it.crop});
    if (undoStack_.size() > 50)
        undoStack_.removeFirst();
    redoStack_.clear();
}

void DocCleanPage::undoEdit()
{
    if (undoStack_.isEmpty() || curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    redoStack_.append(EditSnapshot{it.rotate, it.inverted, it.quad, it.crop});
    const EditSnapshot s = undoStack_.takeLast();
    it.rotate = s.rotate;
    it.inverted = s.inverted;
    it.quad = s.quad;
    it.crop = s.crop;
    it.eraseMask = {};   // 几何状态回退 ⇒ 结果坐标系的橡皮笔迹全部失效
    applyCurrentToCanvas();
    syncToolEnabled();
}

void DocCleanPage::redoEdit()
{
    if (redoStack_.isEmpty() || curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    undoStack_.append(EditSnapshot{it.rotate, it.inverted, it.quad, it.crop});
    const EditSnapshot s = redoStack_.takeLast();
    it.rotate = s.rotate;
    it.inverted = s.inverted;
    it.quad = s.quad;
    it.crop = s.crop;
    it.eraseMask = {};   // 几何状态变化 ⇒ 结果坐标系的橡皮笔迹全部失效
    applyCurrentToCanvas();
    syncToolEnabled();
}

// 标题行按钮位置恒定，用户不会看到按钮跳位；⚠️ cropBtn_ 恒启用（模式出口），checked 高亮表示正在裁剪。
void DocCleanPage::setCropEditActive(bool editing)
{
    cropEditing_ = editing;
    if (editing)
        baseEditing_ = true;
    syncToolEnabled();
}

void DocCleanPage::cancelCrop()
{
    // 2026-11-28 起取消入口只有两处：再点一次「裁剪」（开关钮回弹）或 Esc —— 都汇到
    // setChecked(false)，onCropToggle 的回弹分支负责「不写回 + 回退进裁剪时的快照」。
    if (!cropBtn_ || !cropBtn_->isChecked())
        return;
    cropBtn_->setChecked(false);
}

void DocCleanPage::onFinishCrop()
{
    if (!cropBtn_ || !cropBtn_->isChecked())
        return;
    // 确认裁剪：savingCrop_ 让回弹分支走「写回四边形」——2026-11-28 起再次点「裁剪」= 取消，
    // 写回只能走这里（按钮或画布上的 Enter）。
    savingCrop_ = true;
    cropBtn_->setChecked(false);
    savingCrop_ = false;
}

void DocCleanPage::schedulePreview()
{
    if (curPath_.isEmpty() || batchRunning_)
        return;
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;   // base 还在后台解码；解码完成回主线程后会再调到这里
    if (previewRunning_) {
        previewPending_ = true;
        return;
    }
    // 捕获值副本（QImage 隐式共享浅拷贝）：工作线程只读，主线程后续写会先分离
    const QImage base = it.base;
    const int rotate = it.rotate;
    const bool inverted = it.inverted;
    const QRectF crop = it.crop;
    const QPolygonF quad = it.quad;
    const algo::DocParams p = params_;
    previewPath_ = it.path;
    previewRunning_ = true;
    // 「四点校正/自动检测 → 漂白流水线」整条搬后台：全分辨率透视重采样在主线程跑会让 12MP 图每次调参冻结几百毫秒
    previewJob_ = QtConcurrent::run([base, rotate, inverted, crop, quad, p] {
        const QImage img = applyItemEdits(base, rotate, inverted, crop, quad, p);
        if (img.isNull())
            return QImage();
        return algo::runDocPipeline(img, p);
    });
    previewWatcher_.setFuture(previewJob_);
}

void DocCleanPage::onParamChanged()
{
    baseEditing_ = false;
    touchParams();
}

void DocCleanPage::onImageChanged(const QString &path)
{
    if (!curPath_.isEmpty() && curPath_ != path) {
        auto it = items_.find(curPath_);
        if (it != items_.end())
            it.value().base = {};
    }
    curPath_ = path;
    baseLoading_.clear();
    baseEditing_ = false;
    // 几何快照不跨图：撤销/重做栈是「当前图」语义，换图后套到别的图上是静默破坏
    undoStack_.clear();
    redoStack_.clear();
    // 上一张的预览结果立即作废（画布/打印/橡皮启用判定都读它）—— 不作废的话，命中缓存分支会让画布/打印多显示上一张 ~1 个预览周期
    lastResult_ = {};
    resultShown_ = false;
    if (!item(path).base.isNull()) {
        applyCurrentToCanvas();
        return;
    }
    if (path.isEmpty()) {
        srcCanvas_->setImage({});
        syncToolEnabled();
        return;
    }
    // 后台解码：全分辨率原图同步解码要 0.5~2s，点一下图就冻住不可接受；
    // 解码期间保留上一张画面，别摆出「点击或拖入图片」空态；完成后回主线程换图 + 预览。
    baseLoading_ = path;
    syncToolEnabled();
    canvasBar_->setInfo(DocCleanPage::tr("正在读取 %1 …").arg(QFileInfo(path).fileName()));
    const QPointer<DocCleanPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        const QImage img = algo::loadImage(path);
        // 投递给 qApp 而不是 self：QPointer 判空之后、传参之前对象仍可能刚好析构，post 给必死的接收者是 UB（与 EditPageActions 同口径）；落地段开头守卫兜住。
        QMetaObject::invokeMethod(qApp, [self, path, img] {
            if (!self)
                return;
            if (self->baseLoading_ == path)
                self->baseLoading_.clear();
            if (self->curPath_ != path)
                return;   // 期间用户已经点了别的图
            if (img.isNull()) {
                self->canvasBar_->setInfo(DocCleanPage::tr("无法读取该图片"));
                return;
            }
            self->item(path).base = img;
            self->applyCurrentToCanvas();
        }, Qt::QueuedConnection);
    });
}

void DocCleanPage::onImagesChanged()
{
    // 列表里已移除的图：清掉缓存条目（base 是 12MP 级 QImage，常驻只会吃内存；磁盘文件被替换后旧 quad/crop/eraseMask 再套回来是静默错误）
    const QStringList alive = files_->currentImages();
    for (auto it = items_.begin(); it != items_.end();) {
        if (!alive.contains(it.key()))
            it = items_.erase(it);
        else
            ++it;
    }

    const int count = files_->currentImages().size();
    if (curPath_.isEmpty())
        canvasBar_->setInfo(count > 0
                                ? DocCleanPage::tr("列表内 %1 张图片，点击图片即可看到漂白结果").arg(count)
                                : DocCleanPage::tr("列表里还没有图片"));
}


namespace {

// 传 base 尺寸在二次旋转时坐标就错了。矩形结果 normalized() 保证 w/h 为正。
QTransform rotateTransform(int rotateSteps, const QSize &imgSize)
{
    QTransform t;
    switch (((rotateSteps % 4) + 4) % 4) {
    case 1:
        t.translate(imgSize.height(), 0);
        t.rotate(90.0);
        break;
    case 3:
        t.translate(0, imgSize.width());
        t.rotate(-90.0);
        break;
    case 2:
        t.rotate(180.0);
        t.translate(imgSize.width(), imgSize.height());
        break;
    default:
        break;
    }
    return t;
}

QPolygonF remapQuad(const QPolygonF &quad, const QTransform &t)
{
    QPolygonF out(quad.size());
    for (int i = 0; i < quad.size(); ++i)
        out[i] = t.map(quad[i]);
    return out;
}

QRectF remapCrop(const QRectF &crop, const QTransform &t)
{
    if (crop.isEmpty())
        return {};
    const QPolygonF poly = t.map(QPolygonF(crop));
    return poly.boundingRect().normalized();
}

}   // namespace

void DocCleanPage::onRotateLeft()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    const QSize disp = (it.rotate % 2 == 0) ? it.base.size() : it.base.size().transposed();
    const QTransform t = rotateTransform(-1, disp);
    it.rotate = (it.rotate + 3) % 4;
    it.quad = remapQuad(it.quad, t);
    it.crop = remapCrop(it.crop, t);
    it.eraseMask = {};   // 结果坐标系整体转了 ⇒ 橡皮笔迹失效（180° 时尺寸不变，必须显式清）
    applyCurrentToCanvas();
}

void DocCleanPage::onRotateRight()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    const QSize disp = (it.rotate % 2 == 0) ? it.base.size() : it.base.size().transposed();
    const QTransform t = rotateTransform(1, disp);
    it.rotate = (it.rotate + 1) % 4;
    it.quad = remapQuad(it.quad, t);
    it.crop = remapCrop(it.crop, t);
    it.eraseMask = {};
    applyCurrentToCanvas();
}

void DocCleanPage::onInvert()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    it.inverted = !it.inverted;
    it.eraseMask = {};   // 尺寸不变但内容反了 ⇒ 遮罩坐标失效，显式清
    applyCurrentToCanvas();
}


void DocCleanPage::onEraserToggled(bool on)
{
    // 进橡皮必须作用在「漂白结果」上：结果还没上屏（刚换图/预览没算完/在裁剪编辑态）就不进。
    if (on && (curPath_.isEmpty() || lastResult_.isNull() || cropEditing_ || batchRunning_)) {
        if (eraserBtn_->isChecked())
            eraserBtn_->setChecked(false);
        erasing_ = false;
        return;
    }
    erasing_ = on;
    srcCanvas_->setBrushMode(on);
    if (on) {
        srcCanvas_->setBrushRadius(eraserRadius_);
        canvasBar_->setInfo(DocCleanPage::tr("橡皮  R=%1 px（滚轮调节）").arg(eraserRadius_));
    } else if (resultShown_) {
        // 退出橡皮：信息条回「漂白结果」口径。⚠️ 不重设画布图像 —— 笔迹已实时涂进画布，页面侧由遮罩记录，重设反而会拿未涂的 lastResult_ 把画面洗回没擦的样子。
        canvasBar_->setInfo(DocCleanPage::tr("漂白结果   %1 × %2 px")
                                .arg(lastResult_.width()).arg(lastResult_.height()));
    }
    syncToolEnabled();
}

void DocCleanPage::onBrushStroke(const QPointF &from, const QPointF &to)
{
    if (curPath_.isEmpty())
        return;
    const QSize sz = srcCanvas_->image().size();
    if (sz.isEmpty())
        return;
    Item &it = item(curPath_);
    if (it.eraseMask.isNull() || it.eraseMask.size() != sz) {
        it.eraseMask = QImage(sz, QImage::Format_ARGB32_Premultiplied);
        it.eraseMask.fill(Qt::transparent);
    }
    QPainter mp(&it.eraseMask);
    ui::stampBrushStroke(mp, from, to, srcCanvas_->brushRadius(), QBrush(Qt::white));
    mp.end();
    if (it.status == 2)
        setStatus(curPath_, 1);
}

void DocCleanPage::onCropToggle()
{
    if (curPath_.isEmpty())
        return;
    Item &it = item(curPath_);
    if (cropBtn_->isChecked()) {
        if (erasing_)
            eraserBtn_->setChecked(false);
        ensureBaseView();
        const QImage src = it.base.isNull() ? QImage() : buildUncropped(it);
        if (src.isNull()) {
            // 还没 pushUndo / setCropEditActive(true)，回弹分支的 cropEditing_ 守卫
            // 会保证它不吃掉上一步快照。
            cropBtn_->setChecked(false);
            return;
        }
        pushUndo();
        baseEditing_ = true;
        resultShown_ = false;
        srcCanvas_->setEditMode(ImageCanvas::EditMode::None);
        srcCanvas_->setImage(src);
        srcCanvas_->setCropRect({});
        srcCanvas_->setQuad(defaultCropQuad(src));
        srcCanvas_->setEditMode(ImageCanvas::EditMode::QuadCrop);
        // 拿到焦点 Enter 才能到达画布（按钮都是 NoFocus，进来时焦点可能还在别处）。
        srcCanvas_->setFocus();
        canvasBar_->setInfo(DocCleanPage::tr("拖动调整裁剪区域   %1 × %2 px")
                                .arg(src.width()).arg(src.height()));
        setCropEditActive(true);
    } else {
        // 回弹分支（2026-11-28 合并语义）：savingCrop_ =「确认裁剪」写回；其余（再点「裁剪」
        // / Esc）= 取消 —— 不写回 item，并回退进裁剪时 pushUndo 的那份快照。
        // cropEditing_ 保证只有真正进过编辑态（pushUndo 过）才回退：ensureBaseView 后
        // src 为空的早退路径没 pushUndo，不能吃掉上一步。
        if (savingCrop_) {
            savingCrop_ = false;
            const QPolygonF q = srcCanvas_->quad();
            const QRectF bb = q.boundingRect();
            if (q.size() == 4 && bb.width() > 8 && bb.height() > 8) {
                it.quad = q;
                it.crop = QRectF();   // 统一走透视拉直，不再叠加一次矩形裁切
                it.eraseMask = {};    // 结果几何变了 ⇒ 结果坐标系的橡皮笔迹失效
                setStatus(curPath_, 1);
            }
        } else if (cropEditing_) {
            undoEdit();
        }
        setCropEditActive(false);
        srcCanvas_->setQuad({});
        srcCanvas_->setCropRect({});
        applyCurrentToCanvas();
    }
}


void DocCleanPage::onPickOutDir()
{
    const QString dir = ui::pickDirectory(this, DocCleanPage::tr("选择输出目录"), outputDir());
    if (!dir.isEmpty()) {
        outCard_->setPickedDir(dir);
        saveSettings();
    }
}

int DocCleanPage::outMode() const
{
    return outCard_ ? outCard_->modeIndex() : 0;
}

QStringList DocCleanPage::collectWorkSet() const
{
    QStringList targets = files_->currentImages();
    if (outMode() == DocCleanPage::OutModeRenameInPlace)
        targets = algo::filterOutSuffixedProducts(targets, {outCard_->suffixEdit()->text()});
    return targets;
}

// 目录按钮的文字/可用性与卡片底部说明统一由 ui::OutputCard::refresh() 管（三档各自的措辞与目录口径见 buildFileCard()）。

bool DocCleanPage::ensureRenameSuffix(bool warn)
{
    // ⚠️ 判据是「后缀为空」才拦：旧条件写反了，默认后缀 _漂白 反被判成危险、一次都存不了。
    if (outMode() != DocCleanPage::OutModeRenameInPlace || !outCard_
        || !outCard_->suffixEdit()->text().isEmpty())
        return true;
    if (warn)
        QMessageBox::warning(this, DocCleanPage::tr("后缀为空"),
                             DocCleanPage::tr("「原路径重命名」需要文件名后缀（如 _漂白），"
                                              "否则输出会直接覆盖源文件。\n"
                                              "请在「文件输出」卡里填写后缀，或改用其它输出方式。"));
    return false;   // 静默模式（自动保存）只跳过这次写盘，不弹窗打断实时预览
}

// 目录口径本体在 ui::OutputCard::outputDir()（本页经 OutputSpec::dirOverride 整条接管）—— 这里只负责把「源图」基准喂给它。
QString DocCleanPage::outputDir() const
{
    const QString base = curPath_.isEmpty() ? files_->currentFolder() : curPath_;
    return outCard_->outputDir(base);
}

QString DocCleanPage::outputPath(const Item &it) const
{
    return buildOutputPath(outputDir(), it.path, params_,
                           outFormat_ && outFormat_->currentIndex() == 0,
                           outCard_->suffixEdit()->text());
}

void DocCleanPage::setStatus(const QString &path, int status)
{
    if (path.isEmpty())
        return;
    item(path).status = status;
    files_->setStatusColor(path, QColor(QLatin1String(statusColorName(status))));
}

void DocCleanPage::saveCurrentAsync(bool interactive)
{
    if (savingBusy_ || batchRunning_ || curPath_.isEmpty())
        return;
    if (!ensureRenameSuffix(interactive))
        return;
    const Item &it = item(curPath_);
    if (it.base.isNull())
        return;
    struct Cap {
        QImage base;
        int rotate;
        bool inverted;
        QRectF crop;
        QPolygonF quad;
        algo::DocParams p;
        QImage eraseMask;
    };
    const Cap cap{it.base, it.rotate, it.inverted, it.crop, it.quad, params_, it.eraseMask};
    const QString srcPath = it.path;
    const QString outPath = outputPath(it);
    QDir().mkpath(outputDir());
    int dpi = params_.paper == algo::PaperSize::Original ? 0 : params_.dpi;

    savingBusy_ = true;
    if (interactive) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        setBatchRunning(true);
    }

    const QPointer<DocCleanPage> self(this);
    QThreadPool::globalInstance()->start([self, cap, srcPath, outPath, dpi, interactive] {
        QImage img = applyItemEdits(cap.base, cap.rotate, cap.inverted, cap.crop,
                                    cap.quad, cap.p);
        bool ok = !img.isNull();
        if (ok)
            img = algo::runDocPipeline(img, cap.p);
        // 橡皮笔迹与结果尺寸不符（画完又改了几何参数）⇒ 笔迹失效：清遮罩、回「未保存」，让用户在画布上看到笔迹消失（与预览完成处同一语义），而不是静默把输出写成没擦过的样子。
        bool maskDropped = false;
        if (ok && !cap.eraseMask.isNull() && cap.eraseMask.size() != img.size()) {
            maskDropped = true;
            img = applyEraseMask(img, {});
        } else if (ok) {
            img = applyEraseMask(img, cap.eraseMask);
        }
        if (ok)
            ok = algo::saveWithDpi(img, outPath, dpi);
        QMetaObject::invokeMethod(qApp, [self, ok, srcPath, outPath, interactive, maskDropped] {
            if (interactive)
                QApplication::restoreOverrideCursor();
            if (!self)
                return;
            self->savingBusy_ = false;
            if (interactive)
                self->setBatchRunning(false);   // 必须归还：不归还则存一次后按钮全灰
            if (maskDropped) {
                if (self->curPath_ == srcPath)
                    self->items_[srcPath].eraseMask = {};
                self->setStatus(srcPath, 1);
                if (self->curPath_ == srcPath)
                    self->applyCurrentToCanvas();   // 画布同步回到无笔迹状态
            } else if (ok)
                self->setStatus(srcPath, 2);
            else if (interactive)
                QMessageBox::warning(self.data(), DocCleanPage::tr("保存失败"), outPath);
        }, Qt::QueuedConnection);
    });
}

void DocCleanPage::onSaveOne()
{
    saveCurrentAsync();
}

void DocCleanPage::onPrint()
{
    const QImage img = lastResult_;
    if (img.isNull()) {
        QMessageBox::information(this, DocCleanPage::tr("打印"), DocCleanPage::tr("当前没有可打印的结果图"));
        return;
    }
    ui::printImageCentered(this, img, DocCleanPage::tr("打印结果"));
}


void DocCleanPage::setBusy(bool running)
{
    batchRunning_ = running;
    setBatchRunning(running);
}

void DocCleanPage::onBatchRun()
{
    if (!ensureRenameSuffix())
        return;
    const QStringList targets = collectWorkSet();
    if (targets.isEmpty() || batchRunning_)
        return;
    QDir().mkpath(outputDir());
    setBusy(true);
    batchStop_ = false;
    // 跑批期间只靠操作区按钮禁用 + 左栏冻结表达忙碌，结束只保留失败弹窗。

    struct Snap {
        QString path;
        int rotate;
        bool inverted;
        QPolygonF quad;
        QRectF crop;
        QImage eraseMask;
        QString outDir;   // 按目标图逐张解析（「源图旁」口径跟各自的目录走，不能整批共用）
    };
    QVector<Snap> snaps;
    snaps.reserve(targets.size());
    for (const QString &path : targets) {
        Snap s;
        s.path = path;
        s.rotate = 0;
        s.inverted = false;
        const auto found = items_.constFind(path);
        if (found != items_.constEnd()) {
            s.rotate = found->rotate;
            s.inverted = found->inverted;
            s.quad = found->quad;
            s.crop = found->crop;
            s.eraseMask = found->eraseMask;
        }
        s.outDir = outCard_->outputDir(path);
        snaps.push_back(s);
    }

    const algo::DocParams p = params_;
    const QString outDir = outputDir();
    const QString suffix = outCard_->suffixEdit()->text();
    const bool normalize = p.paper != algo::PaperSize::Original;
    const bool pngFormat = outFormat_ && outFormat_->currentIndex() == 0;
    int dpi = normalize ? p.dpi : 0;

    QPointer<DocCleanPage> self(this);
    QThreadPool::globalInstance()->start([self, snaps, p, outDir, suffix, pngFormat, dpi] {
        int failed = 0;
        for (int i = 0; i < snaps.size(); ++i) {
            if (!self || self->batchStop_.load())
                break;
            const Snap &s = snaps[i];
            // 与预览/单张保存走同一条链（applyItemEdits / buildOutputPath），只是跑在后台线程、不能碰控件，参数都提前抓好值。
            QImage img = applyItemEdits(algo::loadImage(s.path), s.rotate, s.inverted, s.crop,
                                        s.quad, p);
            bool ok = !img.isNull();
            if (ok) {
                img = algo::runDocPipeline(img, p);
                img = applyEraseMask(img, s.eraseMask);
                if (!s.outDir.isEmpty())
                    QDir().mkpath(s.outDir);
                const QString outPath = buildOutputPath(s.outDir, s.path, p, pngFormat, suffix);
                ok = algo::saveWithDpi(img, outPath, dpi);
            }
            if (!ok)
                ++failed;
            const bool saved = ok;
            QMetaObject::invokeMethod(qApp, [self, s, saved] {
                if (!self)
                    return;
                if (saved)
                    self->setStatus(s.path, 2);
            }, Qt::QueuedConnection);
        }
        if (!self)
            return;
        QMetaObject::invokeMethod(qApp, [self, failed] {
            if (!self)
                return;
            self->setBusy(false);
            if (!self->batchStop_.load() && failed)
                QMessageBox::warning(self.data(), DocCleanPage::tr("批量完成"),
                                     DocCleanPage::tr("有 %1 张处理失败").arg(failed));
        }, Qt::QueuedConnection);
    });
}

void DocCleanPage::onBatchStop()
{
    batchStop_ = true;
    if (batchStopFlag_)
        batchStopFlag_->store(true);
}
