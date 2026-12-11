#include "features/idphoto/ui/BackEditDialog.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/ui/DetailCanvas.h"
#include "ui/SwatchStyle.h"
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
#include "features/idphoto/ui/BackEditDialogKit.h"

namespace idui {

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
    zoomBy(d);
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

void BackEditDialog::setEraseMode(int fun)
{
    eraseMode_ = fun <= 0 ? 0 : 1;
    for (int i = 0; i < funRadios_.size(); ++i)
        funRadios_.at(i)->setChecked(i == eraseMode_);
    setTipForEraseMode();
}

void BackEditDialog::setTipForEraseMode()
{
    if (!tip_)
        return;
    tip_->setText(eraseMode_ == 0
                      ? tr("使用魔术擦,涂满前景和背景之间的粘合区域,然后点击\"处理\"按钮。")
                      : tr("使用魔术擦,清除前景和背景之间的粘合区域,然后点击\"处理\"按钮。"));
}

void BackEditDialog::onEraseModeClicked()
{
    eraseMode_ = funRadios_.at(1)->isChecked() ? 1 : 0;
    setTipForEraseMode();
}

void BackEditDialog::setZoom(int level)
{
    // 缩放档 [0,4]：0 = 贴合窗口（最小档），4 = 5×贴合（最大档）；入口 = 滚轮+空格（画布）/
    // Ctrl+滚轮 / 右栏 −/+ / 快捷键 / 窗体滚轮。「重置缩放」= 回贴合档。
    zoomLevel_ = level < 0 ? 0 : (level > 4 ? 4 : level);
    applyZoom();
}

void BackEditDialog::zoomBy(int delta)
{
    if (!orgArea_)
        return;
    zoomAt(orgArea_->viewport()->rect().center(), delta);
}

void BackEditDialog::zoomAt(const QPoint &viewportPos, int delta)
{
    if (src_.isNull() || !orgArea_ || !canvas_ || delta == 0)
        return;
    const int target = qBound(0, zoomLevel_ + delta, 4);
    if (target == zoomLevel_)
        return;   // 到顶/到底不再换档，免得重复钉锚把视图蹭偏
    // 一次连点/连续滚轮共享同一个锚：第一次按当前一致态算好，后续换档沿用。
    // 否则第二次会拿「zoomFactor_ 已变、滚动还没落地」的中间态重算，越点越偏。
    if (!zoomPending_) {
        const QPoint wp = canvas_->mapFrom(orgArea_->viewport(), viewportPos);
        zoomAnchorVp_ = viewportPos;
        zoomAnchorSrc_ = QPointF(qBound(0.0, double(wp.x()) / zoomFactor_, double(src_.width())),
                                 qBound(0.0, double(wp.y()) / zoomFactor_, double(src_.height())));
        zoomAnchorValid_ = true;
        zoomPending_ = true;
    }
    setZoom(target);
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
    if (zoomLbl_) {
        zoomLbl_->setText(tr("缩放 %1%").arg(int(kZoomStops[zoomLevel_] * 100 + 0.5)));
        // 徽标是「相对贴合」的百分比，容易被读成像素 1:1 —— tooltip 补上真实像素比。
        zoomLbl_->setToolTip(tr("相对贴合窗口的缩放；当前显示为原图的 %1%")
                                 .arg(qRound(zoomFactor_ * 100.0)));
    }
    if (resetZoomBtn_)
        resetZoomBtn_->setEnabled(zoomLevel_ != 0);
    if (zoomOutBtn_)
        zoomOutBtn_->setEnabled(zoomLevel_ > 0);
    if (zoomInBtn_)
        zoomInBtn_->setEnabled(zoomLevel_ < 4);
    refreshCanvas();
    // 滚动定位投到下一帧：滚动条范围要等布局跑完才有值。
    // ① 指针锚（Ctrl/空格+滚轮）：换档后同一源图点仍留在同一视口位置 —— 放大以指针为中心；
    // ② 无锚的程序化换档：摇到画布中心（放大后看到的应是照片中部，不是左上角）；
    // ③ 贴合档整图装得下无滚动条（重置摇回左上在按钮 lambda 里）。
    // ⚠️ 连点 ± 会排多个定时器：序号只让最后一次落地，否则旧锚被后一个「回正中」覆盖。
    const int serial = ++zoomSerial_;
    if (!orgArea_) {
        zoomPending_ = false;
        return;
    }
    QTimer::singleShot(0, this, [this, serial] {
        if (!orgArea_ || serial != zoomSerial_)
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
        zoomPending_ = false;
    });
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
    // 光标半径 = radius(源图像素) × dst/img 比(=zoomFactor)。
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
    s.clear = eraseMode_ != 0;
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
