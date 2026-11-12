#pragma once

#include <QHash>
#include <QImage>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <QVector>

namespace ui {

// 一步可撤销的快照 —— 「上一步 / 下一步」真正保存的东西：工作图 + 裁剪框 + 测量区 + 参数
// 四样一起存（工作图由四者共同决定，唯一真源 algo::runIdPipeline；只存位图会图像回退而参数不一致）。
struct PageSnapshot
{
    QImage image;
    QRectF crop;
    bool matting = false;
    bool aiMatting = false;
    QPolygonF region;
    QHash<QString, QVariant> params;
    QString label;

    bool isEmpty() const
    {
        return image.isNull() && crop.isNull() && region.isEmpty() && params.isEmpty();
    }
    bool sameAs(const PageSnapshot &o) const
    {
        return image == o.image && crop == o.crop && matting == o.matting
            && aiMatting == o.aiMatting && region == o.region && params == o.params;
    }
    qsizetype bytes() const { return image.sizeInBytes(); }
};

// 撤销栈：只做栈语义（截断 redo 尾 / 游标 / 边界），不碰任何界面。
class UndoStack
{
public:
    static constexpr qsizetype kBudgetBytes = 192LL << 20;
    static constexpr int kMinKeep = 2;

    void clear()
    {
        items_.clear();
        index_ = -1;
    }

    bool push(PageSnapshot s, qsizetype budget = kBudgetBytes);
    void trim(qsizetype budget = kBudgetBytes);

    bool canUndo() const { return index_ > 0; }
    bool canRedo() const { return index_ >= 0 && index_ + 1 < items_.size(); }

    const PageSnapshot *undo();
    const PageSnapshot *redo();

    int count() const { return int(items_.size()); }
    int index() const { return index_; }
    bool isEmpty() const { return items_.isEmpty(); }
    const PageSnapshot &current() const { return items_[index_]; }
    QString labelAt(int i) const { return items_[i].label; }

private:
    qsizetype totalBytes() const;

    QVector<PageSnapshot> items_;
    int index_ = -1;
};

} // namespace ui
