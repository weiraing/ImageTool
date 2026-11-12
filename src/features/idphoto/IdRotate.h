#pragma once

#include <QImage>

#include <vector>

namespace algo {

// 倾斜矫正（证照之星「旋转」菜单五项）：90°/180° 直接复用 core/image/Filters 的无损实现；
// 本项目以 RetinaFace 五点的眼线角等效。原版实测口径（tmp/_origtilt/ 取证）：转完画布
// 扩到旋转外接矩形、出界补底恒纯白；没检到脸 / ASM 拟合失败 → 「错误信息」框

// 任意角度旋转（度，正 = 顺时针，与对话框滑杆 −45..45 同向）。degrees == 0 原样返回（别名，上层零拷贝前提）；
// 旋转出界的角用源图 (0,0) 像素色补底（证件照多为纯色背景；自定，rotategate 冻结）。
QImage rotateArbitrary(const QImage &src, double degrees);
// 白补底版：自动倾斜矫正专用（原版实测补底 = 纯白，与源角色无关）。
QImage rotateArbitrary(const QImage &src, double degrees, QRgb fill);

// 自动倾斜矫正建议角（度，正 = 顺时针）：RetinaFace 五点的眼线角取负 = 拉平眼线所需旋转。
// ok=false = 没检到人脸 / 模型或运行时缺失（上层按原版口径弹失败框，不旋转）。
struct DeskewResult {
    bool ok = false;
    double deg = 0.0;
};
DeskewResult autoDeskewFace(const QImage &src);

} // namespace algo
