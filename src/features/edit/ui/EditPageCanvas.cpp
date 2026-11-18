// EditPage 的实现分片 ⑤ —— 画布回调：只改「选区 / 形状 / 框」这类中间状态，改图统一走 commit()。
// ⚠️ 选区是文档状态：一次选区确定 → pushSelectionStep；撤销/重做后 → syncMaskFromSession 推回画布。

#include "features/edit/ui/EditPageInternal.h"


using namespace editpage;

void EditPage::onShapeFinished()
{
    if (session_.isEmpty())
        return;
    // 画完即落图：一笔 = 一步可撤销操作（撤销走顶部按钮 / Ctrl+Z）。
    const QVector<EditCanvas::Shape> one{canvas_->finishedShape()};
    edit::EditOp op;
    op.type = edit::EditOp::Type::Text;
    op.textOverlay = renderShapeList(one, session_.image().size());
    op.label = tr("绘制");
    session_.push(op);
    refreshCanvas();
    refreshHistoryState();
    if (drawInfo_)
        drawInfo_->setText(tr("已落到图上；Ctrl+Z 可撤回这一笔。"));
}
void EditPage::onTextBoxChanged(const QRectF &r)
{
    const bool ok = !r.isNull() && r.width() >= 8 && r.height() >= 8;
    if (textApply_)
        textApply_->setEnabled(ok && canvas_->hasImage() && !busy_
                               && !textInput_->text().trimmed().isEmpty());
    if (textInfo_) {
        textInfo_->setText(ok
            ? tr("位置已框好（%1 × %2），点「添加文字」落上去。")
                  .arg(qRound(r.width())).arg(qRound(r.height()))
            : tr("在上面填好内容与样式，再到画布上拖一个矩形。"));
    }
}

void EditPage::onMaskChanged()
{
    refreshRemoveEnabled();
}
void EditPage::onMaskCommitted()
{
    pushSelectionStep();
    maybeAutoRemove();
}
// 「选择完成后自动去除水印」—— 一次选区确定就顺手跑一次移除。⚠️ 三条闸门缺一不可：
// 勾着且不忙且不在「移动」模式；mask 非空（橡皮蹭空白处不该自动弹移除）；走同一个 onRemoveRun()。
void EditPage::maybeAutoRemove()
{
    if (!autoRemove_ || !autoRemove_->isChecked())
        return;
    if (session_.isEmpty() || busy_ || moveMode())
        return;
    if (canvas_->maskEmpty())
        return;
    onRemoveRun();
}
// 把画布当前的选区记成一步可撤销的「选择」。判据是与文档当前选区比「真的变了没有」——
// 橡皮在没选中的地方蹭一下（选区没变）就不记，免得撤销栈里多出空步。
void EditPage::pushSelectionStep()
{
    if (session_.isEmpty() || busy_ || moveMode())
        return;
    const QImage cur = canvas_->mask();
    if (cur.size() != session_.image().size())
        return;                        // 尺寸对不上（理论上不该发生）——宁可不记
    const QImage &prev = session_.mask();
    const bool prevEmpty = prev.isNull() || prev.size() != cur.size();
    if (prevEmpty ? algo::maskIsEmpty(cur) : (prev == cur))
        return;
    edit::EditOp op;
    op.type = edit::EditOp::Type::Select;
    op.mask = cur;
    op.label = tr("选择");
    if (!session_.push(op))
        return;
    refreshHistoryState();
    refreshRemoveEnabled();
}
// 撤销 / 重做之后，把「选区」这一层同步回画布。⚠️ 不能一律 clearMask ——
// 选区是文档状态，撤销一次选区操作后红色叠加必须跟着回退。
void EditPage::syncMaskFromSession()
{
    const QImage &m = session_.mask();
    if (m.isNull() || m.size() != session_.image().size())
        canvas_->clearMask();
    else
        canvas_->setMask(m);
}
void EditPage::onCropRectChanged(const QRectF &r)
{
    Q_UNUSED(r);
    refreshCropFields();
}
void EditPage::onCropNewDrawFinished()
{
    if (loading_ || !cropRatio_ || cropRatio_->currentIndex() == 0)
        return;
    ignoreCropRatioApply_ = true;
    cropRatio_->setCurrentIndex(0);
    ignoreCropRatioApply_ = false;
}
void EditPage::onZoomChanged(double z)
{
    syncZoomUi();
    // 缩放百分比写在画布下方的信息条里，刷它就够 —— 不能调 refreshCanvas()。
    refreshInfoBar();
    Q_UNUSED(z);
}
