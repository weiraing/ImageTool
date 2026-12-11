// EditPage 的实现分片 ⑥ —— 界面状态刷新（refreshXxx）与页面级辅助。
// ⚠️ setBusy 的等待光标必须压一次弹一次（cursorOverridden_ 记账），否则栈里永久留 Wait。

#include "features/edit/ui/EditPageInternal.h"
#include "features/edit/ui/ShapeDraw.h"


using namespace editpage;

void EditPage::releaseTransientMemory()
{
    if (busy_)
        return;
    clearFilterPreview();
    if (modelIdleTimer_)
        modelIdleTimer_->stop();
    if (sam_)
        sam_->releaseSessions();
    algo::releaseInpaintSessions();
}

void EditPage::scheduleModelRelease()
{
    if (busy_)
        return;
    if (!modelIdleTimer_) {
        modelIdleTimer_ = new QTimer(this);
        modelIdleTimer_->setSingleShot(true);
        modelIdleTimer_->setInterval(15 * 1000);
        connect(modelIdleTimer_, &QTimer::timeout, this, [this] {
            if (busy_)
                return;
            algo::releaseInpaintSessions();
        });
    }
    modelIdleTimer_->start();
}

void EditPage::refreshCanvas()
{
    const QImage &img = session_.image();
    canvas_->setImage(img);
    // 框为空（还没进过裁剪页 / 刚离开）时给个初始取景。有值时不动 ——
    // 用户正拖着框，不能被一次刷新顶掉。
    if (!img.isNull()
        && (canvas_->cropRect().isNull() || canvas_->cropRect().width() < 1))
        canvas_->setCropRect(initialCropRect());
    refreshInfoBar();
}

// 画布下方的信息条：图名 · 尺寸 · 当前缩放。与 refreshCanvas 分开，缩放变化只刷这一行 ——
// ⚠️ 不能顺手重设画布图：滤镜预览开着时会把 filterPreview_ 静默顶掉。
void EditPage::refreshInfoBar()
{
    const QImage &img = session_.image();
    const QImage &shown = filterPreviewOn_ ? filterPreview_ : img;
    if (!shown.isNull()) {
        const QString name = curPath_.isEmpty() ? tr("未命名") : QFileInfo(curPath_).fileName();
        canvasBar_->setInfo(QStringLiteral("%1  ·  %2 × %3  ·  %4%")
                                .arg(name)
                                .arg(shown.width())
                                .arg(shown.height())
                                .arg(qRound(canvas_->zoom() * 100)));
    } else {
        canvasBar_->setInfo(QString());
    }
}

void EditPage::commit(const edit::EditOp &op)
{
    if (session_.isEmpty())
        return;
    if (!session_.push(op))
        return;
    // ⚠️ 几何变换（含等尺寸的翻转/180°）后必须显式同步选区：画布只在「尺寸变了」时自清。
    if (op.type == edit::EditOp::Type::Rotate || op.type == edit::EditOp::Type::Flip) {
        syncMaskFromSession();
        canvas_->clearSmartPoints();
    }
    filterPreviewOn_ = false;
    filterPreview_ = QImage();
    refreshCanvas();
    refreshHistoryState();
    refreshCropFields();
    refreshRemoveEnabled();
}

bool EditPage::moveMode() const
{
    return miniMove_ && miniMove_->isChecked();
}
// 裁剪框的初始取景：整图居中的 2/3（两方向各 2/3，天然保持原图长宽比）。
QRectF EditPage::initialCropRect() const
{
    const QImage &img = session_.image();
    if (img.isNull())
        return QRectF();
    QRectF r(0, 0, img.width() * (2.0 / 3.0), img.height() * (2.0 / 3.0));
    r.moveCenter(QPointF(img.width() / 2.0, img.height() / 2.0));
    return r;
}
void EditPage::refreshHistoryState()
{
    const bool has = !session_.isEmpty();
    // 「移动」模式开着时，所有**改图**的入口一律置灰（见 miniMove_ 的 toggled）。
    const bool editable = !moveMode();
    const bool canUndo = has && session_.canUndo() && !busy_ && editable;
    const bool canRedo = has && session_.canRedo() && !busy_ && editable;

    miniUndo_->setEnabled(canUndo);
    miniRedo_->setEnabled(canRedo);
    if (saveImage_)
        saveImage_->setEnabled(has && !busy_ && editable);
    if (clearImage_)
        clearImage_->setEnabled(has && !busy_ && editable);

    if (removeRun_)
        removeRun_->setEnabled(has && !busy_ && !canvas_->maskEmpty() && editable);
    if (cropApply_)
        cropApply_->setEnabled(has && !busy_ && editable);
    if (miniRotL_) miniRotL_->setEnabled(has && !busy_ && editable);
    if (miniRotR_) miniRotR_->setEnabled(has && !busy_ && editable);
    if (miniFlipH_) miniFlipH_->setEnabled(has && !busy_ && editable);
    if (miniFlipV_) miniFlipV_->setEnabled(has && !busy_ && editable);
    // 「适应窗口 / 1:1 / 缩放」是看图的操作，移动模式下**保留**（否则没法换个视距接着拖）
    if (miniFit_) miniFit_->setEnabled(has);
    if (miniOneToOne_) miniOneToOne_->setEnabled(has);
    if (zoomSlider_) zoomSlider_->setEnabled(has);
    if (textApply_)
        textApply_->setEnabled(has && !busy_ && !textInput_->text().trimmed().isEmpty() && editable);
    if (filterApply_)
        filterApply_->setEnabled(has && !busy_ && editable);
}
void EditPage::refreshRemoveEnabled()
{
    if (!removeRun_)
        return;
    const bool has = !session_.isEmpty();
    const bool empty = canvas_->maskEmpty();
    removeRun_->setEnabled(has && !busy_ && !empty);
    removeRun_->setToolTip(empty ? tr("未选区") : tr("填补选区"));
    // 「修补时添加辅助选区」仅 AI 模式可用，非 AI 置灰；勾选态保留，切回 AI 模式恢复。
    // AiLama..AiAot 是枚举末尾连续段（Count 之前），区间判据跟随枚举增删自动成立。
    if (auxHole_) {
        const int m = removeGroup_ ? removeGroup_->checkedId() : -1;
        auxHole_->setEnabled(m >= int(algo::RemoveMode::AiLama) && m < int(algo::RemoveMode::Count));
    }
    if (removeInfo_) {
        // ⚠️ 勾了「自动去除」后卡底提示要跟着变（这条优先级放在画笔/智能笔提示之前）。
        if (!empty)
            removeInfo_->setText(tr("选区已就绪，选一种去除模式后点「移除」。"));
        else if (autoRemove_ && autoRemove_->isChecked())
            removeInfo_->setText(tr("选好之后一松手就会自动去除。"));
        else if (canvas_->selectTool() == EditCanvas::SelectTool::SmartPen)
            // 智能笔不涂，是「点」——卡底提示得跟着换，否则用户会拿着智能笔去涂。
            removeInfo_->setText(tr("在要抹掉的主体上点一下，智能笔会自动圈出它；\n右键点一下是「这个不要」。"));
        else
            removeInfo_->setText(tr("先选出要抹掉的地方，再点「移除」。"));
    }
}
void EditPage::refreshBrushSizeRow()
{
    if (!brushSizeRow_)
        return;
    // 两个条件都要判：① 停在抹除页（切回抹除页时把上次状态带回来）；② 选区工具 = 画笔或橡皮。
    // ⚠️ 判据只看 selectGroup_->checkedId()，不看 canvas_->selectTool() ——
    //    后者在别的页会被 applyToolToCanvas 改掉，拿它判会「刚进抹除页」闪一下。
    const int sel = selectGroup_ ? selectGroup_->checkedId() : -1;
    const bool show = (tool() == Tool::Remove) && (sel == kSelectBrush || sel == kSelectEraser);
    if (brushSizeLabel_)
        brushSizeLabel_->setText(tr(sel == kSelectEraser ? "橡皮大小" : "画笔大小"));
    brushSizeRow_->setVisible(show);
}
void EditPage::refreshCropFields()
{
    if (!cropW_ || !cropH_)
        return;
    const QRectF r = canvas_->cropRect();
    const bool ok = !r.isNull() && r.width() >= 1 && r.height() >= 1;
    cropW_->setEnabled(ok);
    cropH_->setEnabled(ok);
    if (cropApply_)
        cropApply_->setEnabled(ok && !busy_ && !session_.isEmpty());
    if (!ok)
        return;

    ignoreCropFields_ = true;
    cropW_->setValue(qRound(r.width()));
    cropH_->setValue(qRound(r.height()));
    ignoreCropFields_ = false;

    if (!session_.isEmpty()) {
        const QString name = curPath_.isEmpty() ? tr("未命名") : QFileInfo(curPath_).fileName();
        const QImage &img = session_.image();
        canvasBar_->setInfo(tr("%1  ·  裁剪为 %2 × %3  ·  原图 %4 × %5")
                                .arg(name)
                                .arg(qRound(r.width())).arg(qRound(r.height()))
                                .arg(img.width()).arg(img.height()));
    }
}
void EditPage::syncZoomUi()
{
    if (!zoomSlider_)
        return;
    const double z = canvas_->zoom();
    const double lo = std::log(EditCanvas::kMinZoom);
    const double hi = std::log(EditCanvas::kMaxZoom);
    const int v = int(qBound(0.0, (std::log(qMax(1e-6, z)) - lo) / (hi - lo) * 1000.0, 1000.0));
    loading_ = true;
    zoomSlider_->setValue(v);
    loading_ = false;
    zoomLabel_->setText(QStringLiteral("%1%").arg(qRound(z * 100)));
}
void EditPage::refreshControlTitle()
{
    // ⚠️ 下标 = int(tool()) —— 必须与 Tool 枚举逐项对齐，否则标题与当前工具串页。
    static const char *const defs[] = {
        "裁剪",
        "抹除",
        "绘制",
        "滤镜",
        "文字",
    };
    const int idx = int(tool());
    if (idx < 0 || idx >= int(sizeof(defs) / sizeof(defs[0])))
        return;
    controlTitle_->setText(tr(defs[idx]));
}
void EditPage::setBusy(bool busy)
{
    busy_ = busy;

    if (busy) {
        busyStartMs_ = QDateTime::currentMSecsSinceEpoch();
        if (!busyTimer_) {
            busyTimer_ = new QTimer(this);
            busyTimer_->setInterval(200);
            connect(busyTimer_, &QTimer::timeout, this, [this] {
                if (!busy_)
                    return;
                const double s = double(QDateTime::currentMSecsSinceEpoch() - busyStartMs_) / 1000.0;
                canvasBar_->setInfo(tr("处理中… 已用 %1 秒").arg(s, 0, 'f', 1));
            });
        }
        busyTimer_->start();
        canvasBar_->setInfo(tr("处理中… 已用 %1 秒").arg(0.0, 0, 'f', 1));
    } else if (busyTimer_) {
        busyTimer_->stop();
    }

    // ⚠️ 光标必须压一次弹一次（setOverrideCursor 是压栈），否则栈里永久留 Wait，跑完鼠标还在转。
    //    用 cursorOverridden_ 记账：重复 setBusy(true) 不多压、没压过不弹（弹空栈会弹掉别人的光标）。
    if (busy) {
        if (!cursorOverridden_) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            cursorOverridden_ = true;
        }
    } else if (cursorOverridden_) {
        QApplication::restoreOverrideCursor();
        cursorOverridden_ = false;
    }
    refreshHistoryState();
}

QImage EditPage::renderShapeList(const QVector<EditCanvas::Shape> &shapes, const QSize &size) const
{
    QImage overlay(size, QImage::Format_ARGB32);
    overlay.fill(Qt::transparent);

    QPainter p(&overlay);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);

    for (const EditCanvas::Shape &s : shapes) {
        QPen pen(s.color, s.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        switch (s.tool) {
        case EditCanvas::DrawTool::Line:
            p.drawLine(s.a, s.b);
            break;
        case EditCanvas::DrawTool::FreeLine:
            if (s.points.size() > 1)
                p.drawPolyline(s.points.constData(), s.points.size());
            break;
        case EditCanvas::DrawTool::Rect:
            p.drawRect(QRect(s.a, s.b).normalized());
            break;
        case EditCanvas::DrawTool::Ellipse:
            p.drawEllipse(QRect(s.a, s.b).normalized());
            break;
        case EditCanvas::DrawTool::Arrow:
            editshape::drawArrow(p, s.a, s.b);
            break;
        case EditCanvas::DrawTool::None:
            break;
        }
    }
    p.end();
    return overlay;
}
double EditPage::cropRatioValue(int index) const
{
    if (index < 0 || index >= kCropRatioCount)
        return -1.0;
    return kCropRatios[index].value;
}

