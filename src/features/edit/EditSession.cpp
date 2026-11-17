#include "features/edit/EditSession.h"

#include "features/edit/Filters.h"
#include "features/edit/Inpaint.h"
#include "features/edit/Transform.h"

#include <QPainter>

#include <algorithm>

namespace edit {

void EditSession::setBaseImage(const QImage &img)
{
    base_ = img.convertToFormat(QImage::Format_ARGB32);
    current_ = base_;
    currentMask_ = QImage();
    ops_.clear();
    cursor_ = 0;
    ++generation_;
}

bool EditSession::push(const EditOp &op)
{
    if (base_.isNull())
        return false;
    while (ops_.size() > cursor_)
        ops_.removeLast();

    ops_.append(op);
    cursor_ = ops_.size();

    // 增量应用：只把这一步叠在当前结果上，不用从头重放
    current_ = applyOp(current_, op);
    currentMask_ = advanceMask(currentMask_, op, current_);
    return true;
}

// 与 push() 的唯一差别：不调 applyOp，直接用调用方算好的图（详见头文件里的契约说明）。
bool EditSession::pushComputed(const EditOp &op, const QImage &result)
{
    if (base_.isNull())
        return false;

    // 只有「掩码尺寸对得上当前图的 Remove」才敢直接用传进来的结果（applyOp 的该分支
    // 在掩码缺失/尺寸不符时会原样返回输入图，result 未必如此）；否则退回 push()（多算比算错强）。
    if (op.type != EditOp::Type::Remove || op.mask.isNull()
        || op.mask.size() != current_.size()
        || result.isNull() || result.size() != current_.size())
        return push(op);

    while (ops_.size() > cursor_)
        ops_.removeLast();

    ops_.append(op);
    cursor_ = ops_.size();

    current_ = result;
    currentMask_ = advanceMask(currentMask_, op, current_);
    return true;
}

void EditSession::undo()
{
    if (!canUndo())
        return;
    --cursor_;
    replayTo(cursor_);
}

void EditSession::redo()
{
    if (!canRedo())
        return;
    ++cursor_;
    replayTo(cursor_);
}

void EditSession::replayTo(int n)
{
    current_ = base_;
    currentMask_ = QImage();
    for (int i = 0; i < n && i < ops_.size(); ++i) {
        const EditOp &op = ops_[i];
        current_ = applyOp(current_, op);
        currentMask_ = advanceMask(currentMask_, op, current_);
    }
}

// 选区层随一步操作怎么变：Select 换成本步快照；Remove/几何变换丢掉（坐标系已变）；
// Filter/Text 不改几何、原样保留。⚠️ 末尾尺寸兜底：宁可丢选区也不放尺寸不符的掩码流出去。
QImage EditSession::advanceMask(const QImage &mask, const EditOp &op, const QImage &after)
{
    switch (op.type) {
    case EditOp::Type::Select:
        if (op.mask.isNull())
            return QImage();
        return op.mask.size() == after.size() ? op.mask : QImage();
    case EditOp::Type::Remove:
    case EditOp::Type::Crop:
    case EditOp::Type::Rotate:
    case EditOp::Type::Flip:
        return QImage();
    case EditOp::Type::Filter:
    case EditOp::Type::Text:
        break;
    }
    if (!mask.isNull() && mask.size() != after.size())
        return QImage();
    return mask;
}

QImage EditSession::applyOp(const QImage &src, const EditOp &op)
{
    if (src.isNull())
        return src;

    switch (op.type) {
    case EditOp::Type::Remove: {
        // 掩码尺寸必须和当前图一致（填充算法要求严格相等），不符则原样返回。
        if (op.mask.isNull() || op.mask.size() != src.size())
            return src;
        algo::RemoveOptions o;
        o.mode = op.removeMode;
        o.dilate = op.removeDilate;
        o.auxHole = op.removeAuxHole;
        return algo::removeRegion(src, op.mask, o);
    }
    case EditOp::Type::Crop:
        return algo::cropTo(src, op.cropRect);
    case EditOp::Type::Rotate:
        return algo::rotateQuarter(src, op.quarter);
    case EditOp::Type::Flip:
        return algo::flipImage(src, op.horizontal);
    case EditOp::Type::Filter:
        return algo::applyFilter(src, op.filterId, 100);
    case EditOp::Type::Text: {
        if (op.textOverlay.isNull() || op.textOverlay.size() != src.size())
            return src;
        QImage out = src.convertToFormat(QImage::Format_ARGB32);
        QPainter p(&out);
        p.drawImage(0, 0, op.textOverlay);
        p.end();
        return out;
    }
    case EditOp::Type::Select:
        // 选区步骤**不动图**：它只改 currentMask_（见 advanceMask）。
        // ⚠️ 这个分支不能省 —— 本 switch 没有 default，漏一个枚举值就是 -Wswitch 警告。
        return src;
    }
    return src;
}

} // namespace edit
