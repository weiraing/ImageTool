#pragma once

#include <QImage>
#include <QPair>
#include <QPoint>
#include <QSize>

namespace algo {

// 「调整肩膀高低」（复刻 TFRM_SHOULDER）：工作图上压 4 个 16×16 可拖标识牌（1 右肩内 2 右肩外 3 左肩内 4 左肩外），摆好后把两侧肩膀拉到同一水平线（midY）、脖子不动。
// 坐标口径 = 标识牌左上角（DFM Left/Top），取中心 (+8,+8) 才是肩膀点。⚠️ 人像是镜像的：被摄者右肩出现在画面左侧 ⇒ 1/2 在画面左半边（外侧更靠左缘）、3/4 在右半边。
struct ShoulderFlags {
    QPoint innerR;
    QPoint outerR;
    QPoint innerL;
    QPoint outerL;
};

inline QPoint shoulderPoint(const QPoint &markerTopLeft)
{
    return markerTopLeft + QPoint(8, 8);
}

// 两处校验（逐条照 Btn_ShoulderClick 的两处判断与两条提示文案）。
enum class ShoulderError {
    None = 0,
    // 原版提示「肩膀外侧不能高于肩膀内侧，\r请重新调整位置！」
    OuterAboveInner = 1,
    // 原版提示「肩膀倾斜严重，无法校正！」
    TooSlanted = 2,
};

ShoulderError validateShoulderFlags(const ShoulderFlags &f);
int shoulderMidY(const ShoulderFlags &f);

// 矫正：把两侧肩膀拉到同一水平线（midY）、脖子（内侧点）不动。逐条照 Btn_ShoulderClick 四段结构：右肩区重映射（每列两条目标行线性拉伸读回、按 y 线性插值，x 靠内侧修正量归零）→ 右肩 1-2-4-2-1 平滑...
// ⚠️ 采样读原图、写输出图 ⇒ 重映射非就地（仅平滑就地）；⚠️ 越界一律夹取（门禁冻结口径）。返回空图 = 校验不过 / 图非法。
QImage correctShoulders(const QImage &src, const ShoulderFlags &f);

// 标识牌初始摆放（复刻 TFrm_Shoulder.FormShow 公式，全按 DFM Left/Top）：外侧行取 estRightY/estLeftY，内侧点 x 取 3/4 插值、y 取 min(两外侧 y, H*3/4)，in...
// ⚠️ 原码估计失败（任一 < 0）时整段跳过不摆牌；本实现必须有牌可拖 ⇒ 失败半边回退成 min(H-1, H*3/4 + H/8)（内侧行上限严格在外侧之上 ⇒ 默认摆位自身过校验；CUT14 §6 行为增强）。
ShoulderFlags defaultShoulderFlags(const QSize &imageSize, int estRightY, int estLeftY);

// 肩膀外侧行的估计。返回 (右外侧 y, 左外侧 y)；失败 = (−1,−1)（原软件对应函数未复刻，本实现为自定启发式，见 CUT14 §6）。
// 用与智能裁剪/肤色优化同一条肤色判据（algo::isSkinLike）取肤色包围盒（脸+脖子），肩膀行估在脖子下方 bottom + round((bottom−top)*0.55)（≈ 半个头高）；左右两半各估一次，找不到肤色 ⇒...
QPair<int, int> estimateShoulderRows(const QImage &src);

} // namespace algo
