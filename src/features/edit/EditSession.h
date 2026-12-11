#pragma once

#include <QImage>
#include <QRect>
#include <QString>
#include <QVector>
#include "features/edit/Inpaint.h"

namespace edit {

// 一步可撤销操作。历史靠**重放**还原（undo / redo 从底图把前 n 步重新应用一遍，见 EditSession::replayTo），
// 所以每一步都得能逐字节重现。分两类：
//   · 现算型（裁剪 / 旋转 / 翻转 / 选区）：输入又小又确定，重放时照输入再算一遍；
//   · 带结果的（抹除 / 滤镜 / 叠加层）：入栈时把**这一步的结果**折成补丁留在 op 里（resultRect + result），
//     重放只贴补丁、不碰算法 —— 抹除的纹理填充带随机种子、模型修补一张要几秒，重算既对不上又卡界面。
struct EditOp {
    enum class Type {
        Remove,
        Crop,
        Rotate,
        Flip,
        Filter,    // 一键增强 / 滤镜（结果由界面在后台算好，经 pushComputed 交进来）
        Overlay,   // 往图上叠一层：画笔笔迹、文字
        Select,
    };

    Type type = Type::Remove;

    // -- 输入（只在第一次应用时读；入栈后，带结果的步骤会把用不上的大块输入释放掉）
    QImage mask;                                                // Remove / Select：须持独立副本（画布上的掩码还会被继续编辑）
    algo::RemoveMode removeMode = algo::RemoveMode::Texture;    // 直接存枚举：杜绝序数外泄（UI checkedId 与枚举序数一一对应，C2）
    int removeDilate = 0;
    bool removeAuxHole = true;                                  // 修补时添加辅助选区（与 RemoveOptions::auxHole 同口径）
    QRect cropRect;
    int quarter = 1;
    bool horizontal = true;
    bool enhance = false;      // Filter：先做一键增强
    QString filterId;          // Filter：滤镜 id，空 = 不叠滤镜
    int intensity = 100;
    QImage overlay;            // Overlay：与图同尺寸的 ARGB32 叠加层

    // -- 结果补丁（EditSession 入栈时填）：此后重放这一步 = 把 result 原样贴到 resultRect
    QRect resultRect;
    QImage result;
};

class EditSession
{
public:
    void setBaseImage(const QImage &img);

    // 记一步，并增量应用到当前结果上。
    bool push(const EditOp &op);

    // 记一步「结果已经在后台算好」的操作：语义同 push()，但不调 applyOp 重算（抹除 / 滤镜在后台
    // 刚跑完，UI 线程再算一遍界面就冻住了）。⚠️ 契约：result 必须是「在当前图上应用 op」的结果且与当前图
    // 同尺寸（Remove 另要求掩码尺寸对得上）；拿不准就别用 —— 不满足时自动退回 push()。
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
    bool commit(const EditOp &op, const QImage *precomputed);
    void replayTo(int n);
    static QImage applyOp(QImage src, const EditOp &op);
    static QImage advanceMask(const QImage &mask, const EditOp &op, const QImage &after);

    QImage base_;
    QImage current_;
    QImage currentMask_;    // 当前选区（空 = 没有）；随游标一起回退
    QVector<EditOp> ops_;
    int cursor_ = 0;        // 已应用的操作数（0 = 只有基础图）
    int generation_ = 0;
};

} // namespace edit
