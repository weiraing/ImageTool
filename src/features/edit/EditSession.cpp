#include "features/edit/EditSession.h"

#include "features/edit/Filters.h"
#include "features/edit/Inpaint.h"
#include "features/edit/Transform.h"

#include <QPainter>

#include <algorithm>
#include <cstring>
#include <utility>

namespace edit {

namespace {

// before / after 必须同尺寸。返回像素发生变化的区域包围盒；完全相同则返回空矩形。
// 32 位同格式的两图逐行直接比内存（大头），只有出现差异的行才逐像素收两端列；其余格式走 pixel() 慢路径。
QRect changedBounds(const QImage &before, const QImage &after)
{
    const int w = before.width();
    const int h = before.height();
    const bool fast = before.format() == after.format() && before.depth() == 32;
    int top = -1, bottom = -1, left = w, right = -1;
    for (int y = 0; y < h; ++y) {
        if (fast) {
            if (std::memcmp(before.constScanLine(y), after.constScanLine(y), size_t(w) * 4) == 0)
                continue;
        } else {
            bool same = true;
            for (int x = 0; x < w && same; ++x)
                same = before.pixel(x, y) == after.pixel(x, y);
            if (same)
                continue;
        }
        // 这一行确有差异：从两端收到第一处不同，得到本行的列范围
        int x0 = 0;
        while (before.pixel(x0, y) == after.pixel(x0, y))
            ++x0;
        int x1 = w - 1;
        while (x1 > x0 && before.pixel(x1, y) == after.pixel(x1, y))
            --x1;
        if (top < 0)
            top = y;
        bottom = y;
        left = std::min(left, x0);
        right = std::max(right, x1);
    }
    return top < 0 ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
}

// 带结果的步骤入栈后调用：把 before → after 的差异折成补丁存进 op（恒 ARGB32），并释放已经用不上的
// 大块输入。此后重放这一步只是把补丁贴回去（见 blitResult）。
void attachResult(EditOp *op, const QImage &before, const QImage &after)
{
    QRect r = changedBounds(before, after);
    // 整步没改动任何像素（比如空掩码的抹除）：存 1×1 的原样补丁 —— 贴回去等于什么都没做，同样不必重算。
    if (r.isEmpty())
        r = QRect(0, 0, 1, 1);
    op->resultRect = r;
    op->result = after.copy(r).convertToFormat(QImage::Format_ARGB32);
    op->mask = QImage();
    op->overlay = QImage();
}

// 重放带结果的步骤：把补丁原样贴回 src。落点对不上（理论上不会）就原样返回。
// src 按值传入：重放途中这张图往往只有会话自己持有，这时 scanLine 不触发写时复制，省掉整图拷贝。
QImage blitResult(QImage src, const EditOp &op)
{
    if (op.resultRect.size() != op.result.size() || !src.rect().contains(op.resultRect))
        return src;
    const QImage patch = op.result.convertToFormat(QImage::Format_ARGB32);
    src = src.convertToFormat(QImage::Format_ARGB32);
    const int x0 = op.resultRect.left() * 4;
    const int y0 = op.resultRect.top();
    for (int y = 0; y < patch.height(); ++y)
        std::memcpy(src.scanLine(y0 + y) + x0, patch.constScanLine(y), size_t(patch.width()) * 4);
    return src;
}

bool keepsResult(EditOp::Type type)
{
    return type == EditOp::Type::Remove || type == EditOp::Type::Filter || type == EditOp::Type::Overlay;
}

} // namespace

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
    return commit(op, nullptr);
}

bool EditSession::pushComputed(const EditOp &op, const QImage &result)
{
    // 传进来的结果只有在「恰好是 applyOp(current_, op) 会算出的那张」时才敢直接用：
    //   · 掩码尺寸对不上当前图的 Remove，applyOp 那一支会原样返回输入图，result 未必如此；
    //   · 抹除 / 滤镜之外的类型，applyOp 没有「外部结果」一说。
    // 不满足就退回 push()（多算一遍比算错强）。
    bool usable = !result.isNull() && result.size() == current_.size();
    if (usable && op.type == EditOp::Type::Remove)
        usable = !op.mask.isNull() && op.mask.size() == current_.size();
    else if (op.type != EditOp::Type::Filter)
        usable = false;
    return commit(op, usable ? &result : nullptr);
}

// push / pushComputed 的公共落点：precomputed 非空 = 调用方已经把这一步的结果算好了。
bool EditSession::commit(const EditOp &op, const QImage *precomputed)
{
    if (base_.isNull())
        return false;
    while (ops_.size() > cursor_)
        ops_.removeLast();

    ops_.append(op);
    cursor_ = ops_.size();
    EditOp &stored = ops_.last();

    // 增量应用：只把这一步叠在当前结果上，不用从头重放。会话里的图恒为 ARGB32（结果补丁按 4 字节/像素贴）。
    const QImage before = current_;
    current_ = precomputed ? precomputed->convertToFormat(QImage::Format_ARGB32) : applyOp(current_, op);
    // 带结果的步骤：把结果折成补丁随身带走，撤销 / 重做重放时不再跑算法
    if (keepsResult(stored.type))
        attachResult(&stored, before, current_);
    currentMask_ = advanceMask(currentMask_, stored, current_);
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

// 从底图重放前 n 步。现算型步骤各是一趟整图几何变换；带结果的步骤只是贴补丁（std::move：重放途中的
// 中间图没有第二个持有者，连续贴补丁不必每步整图拷贝）。
void EditSession::replayTo(int n)
{
    current_ = base_;
    currentMask_ = QImage();
    for (int i = 0; i < n && i < ops_.size(); ++i) {
        const EditOp &op = ops_[i];
        current_ = applyOp(std::move(current_), op);
        currentMask_ = advanceMask(currentMask_, op, current_);
    }
}

// 选区层随一步操作怎么变：Select 换成本步快照；Remove/几何变换丢掉（坐标系已变）；
// Filter/Overlay 不改几何、原样保留。⚠️ 末尾尺寸兜底：宁可丢选区也不放尺寸不符的掩码流出去。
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
    case EditOp::Type::Overlay:
        break;
    }
    if (!mask.isNull() && mask.size() != after.size())
        return QImage();
    return mask;
}

QImage EditSession::applyOp(QImage src, const EditOp &op)
{
    if (src.isNull())
        return src;

    // 入栈后带结果的步骤自带补丁：只贴不算
    if (!op.result.isNull())
        return blitResult(std::move(src), op);

    switch (op.type) {
    case EditOp::Type::Remove:
        // 掩码尺寸必须和当前图一致（填充算法要求严格相等），不符则原样返回。
        if (op.mask.isNull() || op.mask.size() != src.size())
            return src;
        {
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
        // 产品里走不到这里（滤镜结果恒由界面经 pushComputed 交进来）；留给直接 push 的调用方。
        {
            QImage out = op.enhance ? algo::autoEnhance(src) : src;
            if (!op.filterId.isEmpty())
                out = algo::applyFilter(out, op.filterId, op.intensity);
            return out;
        }
    case EditOp::Type::Overlay:
        if (op.overlay.isNull() || op.overlay.size() != src.size())
            return src;
        {
            QImage out = src.convertToFormat(QImage::Format_ARGB32);
            QPainter p(&out);
            p.drawImage(0, 0, op.overlay);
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
