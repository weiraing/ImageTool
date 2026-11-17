#pragma once

#include <QImage>
#include <QString>
#include <QVector>
#include "features/edit/Inpaint.h"

namespace edit {

struct EditOp {
    enum class Type {
        Remove,
        Crop,
        Rotate,
        Flip,
        Filter,
        Text,      // 文字：绘制一段文字（结果图随 op 一起存，避免重放时依赖字体环境）
        Select,
    };

    Type type = Type::Remove;
    QString label;

    // -- Remove / Select（必须持独立副本：画布上的掩码还会被继续编辑）
    QImage mask;
    algo::RemoveMode removeMode = algo::RemoveMode::Texture;  // 直接存枚举：杜绝序数外泄（UI checkedId 与枚举序数一一对应，C2）
    int removeDilate = 0;
    bool removeAuxHole = true;   // 修补时添加辅助选区（与 RemoveOptions::auxHole 同口径）

    QRect cropRect;

    int quarter = 1;
    bool horizontal = true;
    QString filterId;

    // -- Text（文字工具：把结果图直接存下来，避免重放受字体/DPI 影响）
    QImage textOverlay;
};

class EditSession
{
public:
    void setBaseImage(const QImage &img);

    bool push(const EditOp &op);

    // 记录一步结果已算好的操作：语义同 push() 但不调 applyOp（抹除已在后台算过，别再重算一遍）。
    // ⚠️ 契约：result 必须恰为 applyOp(current_, op) 的结果，拿不准就别用；不符时自动退回 push()。
    bool pushComputed(const EditOp &op, const QImage &result);

    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < ops_.size(); }
    void undo();
    void redo();

    // 当前结果（游标处）。返回引用，调用方不要长期持有。
    const QImage &image() const { return current_; }
    bool isEmpty() const { return base_.isNull(); }

    // 当前选区（Grayscale8，与 image() 同尺寸；空 QImage = 没有选区）。
    // 选区是文档状态的一部分：随 Select 前进、随 Remove/几何变换丢掉、随撤销回退（见 advanceMask）。
    const QImage &mask() const { return currentMask_; }

    int cursor() const { return cursor_; }


    // 文档代号：每次换基础图 / 清空 / 重置都 +1。给异步落点用的 —— 抹除/智能笔在后台
    // 跑的几十秒里用户可能已经换了图，落点比对它就能识别「这一份结果是给旧文档算的」。
    int generation() const { return generation_; }

private:
    void replayTo(int n);
    static QImage applyOp(const QImage &src, const EditOp &op);
    static QImage advanceMask(const QImage &mask, const EditOp &op, const QImage &after);

    QImage base_;
    QImage current_;
    QImage currentMask_;    // 当前选区（空 = 没有）；随游标一起回退
    QVector<EditOp> ops_;
    int cursor_ = 0;        // 已应用的操作数（0 = 只有基础图）
    int generation_ = 0;
};

} // namespace edit
