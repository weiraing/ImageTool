#include "ui/UndoStack.h"

#include <utility>

namespace ui {

qsizetype UndoStack::totalBytes() const
{
    qsizetype n = 0;
    for (const PageSnapshot &s : items_)
        n += s.bytes();
    return n;
}

bool UndoStack::push(PageSnapshot s, qsizetype budget)
{
    // 与「当前」比而不是与「栈顶」比：撤销之后再做一次等价操作，正确行为是不占一步，
    // 且**不能**因此把 redo 尾巴截掉（状态没变，那条尾巴依然有效）。
    if (index_ >= 0 && index_ < items_.size() && items_[index_].sameAs(s))
        return false;
    if (index_ + 1 < items_.size())
        items_.resize(index_ + 1);
    items_.append(std::move(s));
    index_ = int(items_.size()) - 1;
    trim(budget);
    return true;
}

void UndoStack::trim(qsizetype budget)
{
    while (items_.size() > kMinKeep && totalBytes() > budget) {
        items_.removeFirst();
        --index_;
    }
    if (index_ < -1)
        index_ = -1;
    if (index_ >= int(items_.size()))
        index_ = int(items_.size()) - 1;
}

const PageSnapshot *UndoStack::undo()
{
    --index_;
    if (index_ < 0) {
        ++index_;
        return nullptr;
    }
    return &items_[index_];
}

const PageSnapshot *UndoStack::redo()
{
    ++index_;
    if (index_ >= int(items_.size())) {
        --index_;
        return nullptr;
    }
    return &items_[index_];
}

} // namespace ui
