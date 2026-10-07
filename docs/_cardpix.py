# -*- coding: utf-8 -*-
"""_cardpix.py —— 从**截图**里量「卡片内上下留白」（像素级，绕开 UIA 矩形基准不一致的问题）。

为什么需要：`_dump.ps1` 给的是 UIA 的 BoundingRectangle，基准随控件类型而变 ——
裸 QCheckBox / 单行 QLabel 的**墨迹**比所在行槽位内缩 3~4px，两行 hint 又是 42px，
拿「首行控件的墨迹顶」减「末行控件的墨迹底」会量出 0~5px 的假偏差。
真正要保证的是**视觉**：卡片可见边框 → 首行墨迹、末行墨迹 → 卡片可见边框。

做法（两步，缺一不可）：
  ① **用右侧 25% 条带找边框行**：QGroupBox 的标题画在左边且**骑在顶边框线上**，
     全宽扫描时「标题 + 顶边框」会连成一条 16px 高的墨迹带，看不出边框在哪；
     右 25% 没有标题，顶/底边框各自成为一条干净的全宽细带。
  ② **用全宽（左右各内缩 4px 避开竖边框）找内容带**，丢掉与边框行重叠的那条（= 标题带）。

用法（Bash）：
    python docs/_cardpix.py <png> <x> <y> <w> <h> [名字]
        x y w h 是卡片**控件矩形**在**图片坐标**里的位置。
        ⚠️ 图片坐标 = UIA 屏幕坐标 − 窗口客户区原点 + 截图内客户区偏移。
        本机实测（2000×1258 截图、客户区 1980×1209、窗口原点 333,144）：
            img_x = screen_x − 323     img_y = screen_y − 132
        即截图内客户区左上角在 (10, 12)。**换窗口尺寸/换机器都要重新标定**：
        拿任一已知控件（如卡片本身）比 dump 的 x/y 与图里量到的边框位置即可。
        另一条更好用的判据：卡片 widget 矩形高 h，可见边框应落在
        `y + 8.75`（上，因 QSS `margin-top:7px`）与 `y + h − 2.25`（下）。

⚠️ 需要 PIL → 用 `D:/Develop/miniconda3/python.exe` 跑。
"""
import sys

try:
    from PIL import Image
except ImportError:
    sys.exit("需要 PIL：用 D:/Develop/miniconda3/python.exe 跑本脚本")

INK = 235          # 卡片底白(255)、页面底浅灰(~240) 都不算墨；边框(~208) 与文字算墨
INSET = 4          # 全宽扫描时左右各内缩，避开卡片自己的竖边框


def bands_of(px, x0, x1, y0, y1):
    """返回 [(y_start, y_end, peak), …]：连续「有墨」的行段。"""
    out, cur, peak = [], None, 0
    for yy in range(y0, y1):
        n = sum(1 for xx in range(x0, x1) if px[xx, yy] < INK)
        if n:
            peak = max(peak, n)
            cur = [yy, yy] if cur is None else [cur[0], yy]
        elif cur is not None:
            out.append((cur[0], cur[1], peak))
            cur, peak = None, 0
    if cur is not None:
        out.append((cur[0], cur[1], peak))
    return out


def main():
    if len(sys.argv) < 6:
        print(__doc__)
        return 2
    png = sys.argv[1]
    x, y, w, h = (int(v) for v in sys.argv[2:6])
    label = sys.argv[6] if len(sys.argv) > 6 else "card"

    im = Image.open(png).convert("L")
    W, H = im.size
    px = im.load()
    x0, x1 = max(0, x), min(W, x + w)
    y0, y1 = max(0, y), min(H, y + h)

    # ① 右 25% 条带 → 边框行
    # ⚠️ 扫描范围必须**收在卡片 widget 矩形内**：卡片边框落在 y+8.75（上）与 y+h−2.25（下），
    #    都在矩形里。往外扩（曾写成 ±12）会把**下面那排画布窗格的边框**也当成卡片底边框
    #    （实测：卡片底边框 391..393，下面画布顶边框 406 → 误取 406，上/下留白算成 29/12）。
    sx0 = x0 + int(w * 0.75)
    strip = bands_of(px, sx0, x1 - INSET, y0, y1)
    # 全宽的边框带特征：含墨像素数 ≈ 条带宽（横线横跨整条）
    borders = [b for b in strip if b[2] >= (x1 - INSET - sx0) * 0.9]
    if len(borders) < 2:
        print("%s  ⚠️ 右条带里没认出两条全宽边框（认出 %d 条）—— 卡片坐标或 INK 阈值不对？"
              % (label, len(borders)))
        for b in strip:
            print("     %4d..%4d h=%-3d peak=%d" % (b[0], b[1], b[1] - b[0] + 1, b[2]))
        return 1
    top_b, bot_b = borders[0], borders[-1]

    # ② 全宽（内缩）→ 内容带，丢掉与边框行重叠的（标题带）
    full = bands_of(px, x0 + INSET, x1 - INSET, y0, y1)
    content = [b for b in full if b[0] > top_b[1] and b[1] < bot_b[0]]

    print("%s   图片区域 x=%d..%d y=%d..%d" % (label, x0, x1, y0, y1))
    print("  顶边框 y=%d..%d   底边框 y=%d..%d" % (top_b[0], top_b[1], bot_b[0], bot_b[1]))
    print("  内容带：")
    for b in content:
        print("     %4d .. %4d   h=%-3d  peak=%d" % (b[0], b[1], b[1] - b[0] + 1, b[2]))
    if len(content) < 2:
        print("  ⚠️ 内容带不足 2 条，量不了上下留白")
        return 1
    top_gap = content[0][0] - top_b[1] - 1
    bot_gap = bot_b[0] - content[-1][1] - 1
    print()
    print("  上留白（顶边框底 → 首行墨迹顶）= %d" % top_gap)
    print("  下留白（末行墨迹底 → 底边框顶）= %d" % bot_gap)
    print("  差 = %d %s" % (abs(top_gap - bot_gap), "OK" if abs(top_gap - bot_gap) <= 3 else "<<<"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
