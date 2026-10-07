# -*- coding: utf-8 -*-
"""_cardcenter.py —— 量卡片内容的**上下留白**（顶距 / 内容块 / 底距）。

读 `docs/_layoutaudit.log`（`docs/_layoutaudit.ps1` 批量 dump 11 页的产物），对每张卡片算：

    顶距   = 卡内第一个叶子控件的 y  − 卡片可见上边框
    内容块 = 卡内最后一个叶子的 (y+h) − 卡内第一个叶子的 y
    底距   = 卡片可见下边框          − 卡内最后一个叶子控件的 (y+h)

用户口径（2026-10-08 定稿）：**内容自上而下顶对齐，不做垂直居中**。
所以判据是「同一模块内所有卡片的**顶距一致**」（卡高统一、内容顶对齐 → 顶距只由
margins + 边框内衬决定，与卡内有几行无关）；「内容块」用来判断卡高有没有浪费。

⚠️ 2026-10-08 踩过的两个坑（都在这份脚本里修掉了）：
  ① **折行 val**：`_dump.ps1` 打的是 `{ct,-12} | {nm,-22} | val='{val}' | x=.. y=.. w=.. h=..`，
     val 带 `\n` 时（多行 hint 标签）这条记录**跨两个物理行**，且**只有第二行**带 `x=… h=…`。
     按「一行一条」的正则去匹配会**整条跳过**多行 hint，于是把上一行当成卡内末行
     → 底距被算大 40~60px，报出 3 处假警报（文档漂白/输出规格、批量压缩/编码选项、
     马赛克/匹配与优先级，真值都是对称的）。修法：先攒缓冲、遇到带 `x=` 的行才收记录。
  ② **UIA 矩形的基准随控件类型变**：裸 QCheckBox 的墨迹在自己 30px 的框里偏上（下留 6px），
     单行 QLabel 的墨迹只有 21px 而行槽位 36px。所以「顶距/底距」会有 ±3px 的假偏差，
     判据容差取 2px；要**像素级**确认某一张卡，用 `docs/_cardpix.py`（从截图量边框）。

用法（Bash）：
    python docs/_cardcenter.py [日志路径]        # 默认 docs/_layoutaudit.log
"""
import io
import re
import sys

# 一条完整记录（可能跨多个物理行）：类型 | 名称 | val='…' | x= y= w= h=
# re.S 让 val 里的 \n 能被吃掉；`(.*)` 贪婪但后面必须跟 `' | x=`，
# 所以只有最后一个引号才会被当成 val 的收尾。
# ⚠️ 用 search 不用 match：缓冲里可能混着 `total elements: 117` 这类页级行，
#    加 `^` 锚点会让**所有**记录都匹配不上（整份日志一条都收不到，报「量不到」）。
REC = re.compile(
    r"(?P<ct>\w+)\s*\|\s*(?P<nm>.*?)\s*\|\s*val='(?P<val>.*)'\s*\|\s*"
    r"x=(?P<x>-?\d+) y=(?P<y>-?\d+) w=(?P<w>-?\d+) h=(?P<h>-?\d+)",
    re.S,
)
CARDS = re.compile(r"^cards:\s*\d+\s*\[(.*)\]\s*$")

# 下面是 **DPI 1.0** 的基准值（逻辑像素 = 物理像素）；实际用时会按检测到的缩放乘上去。
# ⚠️ 显示缩放会变（本机在 1.0 与 1.5 之间切过），所有「物理像素」常数都跟着变 ——
#    2026-10-08 就因为没注意这个，拿 1.5 的常数去量 1.0 的布局，整轮结论全错。
# 可见边框相对卡片 widget 矩形的内缩：顶 = QSS `QGroupBox{margin-top:7px}`（只作用在顶部），
# 底 = 0（没有 margin-bottom）。所以**拿 widget 矩形当边框会偏 7px**。
BORDER_TOP_L = 7
BORDER_BOTTOM_L = 1
# 裸 QCheckBox 的行槽位（2026-10-08 起卡片里是 18：样式表 `ParamCard QCheckBox`）。
# 全局 `QCheckBox { min-height: 24px }` 的墨迹只有 16px 高，上下各留 4px 空气，
# 卡片最后一行是勾选框时底留白就凭空多 4px —— 所以卡片内压到 18（空气 1+1）。
# 压完之后 UIA 报的 h 就等于行槽位（18），这里的还原量变成 0；
# 保留这段逻辑是为了「哪天又调回 24」时不会把顶/底距算歪。
# 实测（2026-10-08，证件照/规格与抠图）：`规格模板` 首行 ComboBox 在 274、
# `抠图` 首行 CheckBox 报 277 —— 但两者的行槽位都是 274，布局其实是齐的。
CHECKBOX_SLOT_L = 18
CHECKBOX_H_L = 16


def detect_scale(pages):
    """从 dump 里反推显示缩放（1.0 / 1.25 / 1.5 …）。

    锚点：**侧栏「功能模块」那几个 QCheckBox 是全场最高的复选框**（1.0 下 32 物理、
    1.5 下 48），卡内复选框只有 20 / 30 —— 取「最大复选框高 ÷ 32」即可。
    没有任何复选框时退回 1.5（历史默认）。
    """
    hs = [e["h"] for p in pages for e in p["elems"] if e["ct"] == "CheckBox" and e["h"] > 0]
    if not hs:
        return 1.5
    return round(max(hs) / 32.0, 2)


def fmt_scale(s):
    return ("%.2f" % s).rstrip("0").rstrip(".")


def slot_rect(e, which, scale):
    """把控件矩形还原到**行槽位**（返回 y 或 y+h）。

    裸 QCheckBox 的 UIA 矩形只是**勾选框自身**（逻辑 20px 高），它**居中**在
    逻辑 24px 的行槽位里 → 上下各内缩 2px。不还原就会把「首行/末行是勾选框」的
    卡片误判成「顶距/底距不一致」（实测：证件照 `规格模板` 首行 ComboBox 在 274、
    `抠图` 首行 CheckBox 报 277，但两者行槽位都是 274，布局其实是齐的）。

    ⚠️ 只有**比槽位矮**的勾选框才需要还原；勾选框比槽位高时（理论上不该有）
    直接返回原矩形，避免把内容推出去。
    """
    y, h = e["y"], e["h"]
    if e["ct"] == "CheckBox":
        slot = round(CHECKBOX_SLOT_L * scale)
        if h < slot:
            pad = (slot - h) / 2.0
            y, h = y - pad, h + 2 * pad
    return y if which == "top" else y + h


def parse(path):
    """→ [{'title': '模块 / Tab', 'cards': [名字…], 'elems': [dict…]}]

    ⚠️ `_layoutaudit.log` 有 `=== 模块 / Tab` 页头，`_dump.ps1` 单页输出**没有** ——
    没有页头时按「整份文件就是一页」处理（否则一张卡都认不出来，静默报 0 张）。
    """
    pages = []
    cur = {"title": "(单页 dump)", "cards": [], "elems": []}
    buf = []
    with io.open(path, encoding="utf-8", errors="replace") as fh:
        for raw in fh:
            line = raw.rstrip("\n")
            if line.startswith("==="):
                if cur["elems"] or cur["cards"]:
                    pages.append(cur)
                cur = {"title": line[3:].strip(), "cards": [], "elems": []}
                buf = []
                continue
            m = CARDS.match(line)
            if m:
                cur["cards"] = [s.strip() for s in m.group(1).split("/") if s.strip()]
                buf = []
                continue
            buf.append(line)
            m = REC.search("\n".join(buf))
            if m:
                buf = []
                cur["elems"].append({k: (v if k in ("ct", "nm", "val") else int(v))
                                     for k, v in m.groupdict().items()})
                continue
            # 安全阀：攒了 6 行还凑不出一条记录，说明是页级元信息（`total elements:` /
            # `overflow check:` 之类），丢掉重来 —— 否则它们会一直污染缓冲。
            if len(buf) >= 6:
                buf = []
    if cur["elems"] or cur["cards"]:
        pages.append(cur)
    return pages


def card_rect(page, name):
    """同名 Group 里取**面积最大**的那个 = 卡片本身（其余同名的是卡内半栏容器）。
    `_dump.ps1` 用「不包含另一个同名 tall Group」判卡片，两者结果一致；
    面积法不用再去比包含关系。"""
    best = None
    for e in page["elems"]:
        if e["ct"] != "Group" or e["nm"] != name:
            continue
        if best is None or e["w"] * e["h"] > best["w"] * best["h"]:
            best = e
    return best


def measure(page, name, scale=1.5):
    card = card_rect(page, name)
    if card is None:
        return None
    bt = round(BORDER_TOP_L * scale)        # 可见上边框相对卡片 widget 顶的内缩
    bb = round(BORDER_BOTTOM_L * scale)     # 可见下边框相对卡片 widget 底的内缩
    cx0, cy0 = card["x"], card["y"]
    cx1, cy1 = card["x"] + card["w"], card["y"] + card["h"]
    inner = []
    for e in page["elems"]:
        if e["ct"] == "Group":
            continue                       # 半栏容器不是内容，叶子才是
        if e["w"] <= 0 or e["h"] <= 0:
            continue
        # 卡片是网格排布、互不重叠，按中心点归属即可
        ex, ey = e["x"] + e["w"] / 2.0, e["y"] + e["h"] / 2.0
        if cx0 <= ex <= cx1 and cy0 <= ey <= cy1:
            inner.append(e)
    if not inner:
        return None
    first = min(inner, key=lambda e: slot_rect(e, "top", scale))
    last = max(inner, key=lambda e: slot_rect(e, "bottom", scale))
    return {
        "card": card,
        "top": first["y"] - cy0,
        "bottom": cy1 - (last["y"] + last["h"]),
        # 相对**可见边框**（QSS 画出来的那条线）：卡片 widget 矩形不是边框所在 ——
        # 实测（DPI 1.0）上边框在 widget_y + 7，下边框在 widget_y + h − 1，
        # 因为 QSS `QGroupBox{margin-top:7px}` 只作用在顶部。
        # 行槽位已用 slot_rect() 还原（裸 CheckBox 会内缩）。
        "top_b": slot_rect(first, "top", scale) - cy0 - bt,
        "bottom_b": cy1 - slot_rect(last, "bottom", scale) - bb,
        "first": first,
        "last": last,
        "n": len(inner),
    }


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "docs/_layoutaudit.log"
    pages = parse(path)
    scale = detect_scale(pages)
    total = 0
    print("卡片内容对齐检查（物理像素；显示缩放 ×%s）" % fmt_scale(scale))
    print("口径 = **顶对齐**（用户 2026-10-08 明确：不要垂直居中，内容自上而下排）：")
    print("  · 同一模块（同一个 ParamTabs）内所有卡片的「顶距」应当**一致** —— 卡高统一、内容顶对齐，")
    print("    顶距只由 margins + 边框内衬决定，与卡内有几行无关。顶距不一致 = 有卡片被居中或被拉伸了。")
    print("  · 「内容块」= 卡高 − 顶距 − 底距，用来判断卡高是否浪费（卡高应 ≈ 本模块最高卡的内容块 + 固定留白）。")
    print("  · 顶距/底距相对**可见边框**：顶 = 首行 y − (卡 y + %d)，底 = (卡 y + 卡 h − %d) − 末行 (y+h)。"
          % (round(BORDER_TOP_L * scale), round(BORDER_BOTTOM_L * scale)))
    print()
    for page in pages:
        rows = [(nm, measure(page, nm, scale)) for nm in page["cards"]]
        if not rows:
            continue
        print("=== %s" % page["title"])
        tops = []
        for nm, m in rows:
            if m is None:
                print("  %-14s  <量不到>" % nm)
                continue
            total += 1
            tops.append(m["top_b"])
            block = m["card"]["h"] - m["top_b"] - m["bottom_b"]
            print("  %-14s 卡 h=%-4d 顶距=%-4d 内容块=%-4d 底距=%-4d  首行 %s '%s'"
                  % (nm, m["card"]["h"], m["top_b"], block, m["bottom_b"],
                     m["first"]["ct"], m["first"]["nm"][:16].replace("\n", "\\n")))
        if tops:
            print("  → 本模块顶距 %s，极差 %d %s"
                  % (tops, max(tops) - min(tops),
                     "" if max(tops) - min(tops) <= 2 else "  <<< 顶距不一致"))
        print()
    print("共 %d 张卡片" % total)
    return 0


if __name__ == "__main__":
    sys.exit(main())
