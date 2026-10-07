# 布局溢出审计（2026-10-07）：把每个模块的每个 Tab 的控件树 dump 到**一个**日志里。
#
# 为什么需要它：ParamCard::addPairRow() 的两个半栏是 QSizePolicy::Ignored + stretch 1
# → **强制各 50%**（三卡页 = 204 物理像素）。半栏里「名称 + 控件」的固有宽度一旦 > 204，
# 控件就会溢出自己的半栏、盖到右边那一栏上，输入框的右边框被后画的控件糊掉。
# 这是**类问题**（「分辨率」「内存块」都踩过），所以要有一次性扫全站的手段，
# 不能等用户一格一格报。
#
# 两个检查（「顶破卡片」+「顶破半栏」）**已内建在 _dump.ps1 里**，本脚本只负责批量 dump，
# 所以判读方式是直接 grep 日志（原先外挂的 docs/_layoutcheck.py 已删）：
#   & docs\_layoutaudit.ps1 *>&1 | Out-File -Encoding utf8 docs\_layoutaudit_run.log
#   grep -nE "^cards:|^overflow check|^half check|OVERFLOW" docs\_layoutaudit.log
# ⚠️ 必须连 `cards: N` 一起看：卡片一张都认不出来时（阈值不匹配）两个检查都报 `OK (0)`，
#    和「全部合规」长得一模一样（最危险的假阴性）。
# ⚠️ 卡片左边界（`Group | <卡名>` 的 x）应当**全站一致**（当前 = 570）——
#    某个 Tab 的卡片明显偏右 = 行内弹性项位置错了（见 ParamTabs::PageInfo::gap）。
$ErrorActionPreference = "Continue"
$out = "C:\Users\rain\Documents\ImageTool\docs\_layoutaudit.log"
$dump = "C:\Users\rain\Documents\ImageTool\docs\_dump.ps1"

"--- layout audit ---" | Out-File -Encoding utf8 $out

$pages = @(
  @("证件照制作",     "规格与抠图"),
  @("证件照制作",     "色彩与输出"),
  @("文档漂白矫正",   "调整矫正"),
  @("文档漂白矫正",   "后处理与输出"),
  @("批量压缩",       "压缩设置"),
  @("马赛克拼图",     "画布与镶元"),
  @("马赛克拼图",     "匹配与颜色"),
  @("马赛克拼图",     "输出与高级"),
  @("手写模拟",       "字体与排版"),
  @("手写模拟",       "笔迹与预设"),
  @("图像超分与增强", "处理设置")
)

foreach ($p in $pages) {
  ("=== " + $p[0] + " / " + $p[1]) | Out-File -Encoding utf8 -Append $out
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 600
  try {
    & $dump -Nav $p[0] -Tab $p[1] *>&1 | Out-File -Encoding utf8 -Append $out
  } catch {
    ("EXC " + $_.Exception.Message) | Out-File -Encoding utf8 -Append $out
  }
}

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
"done" | Out-File -Encoding utf8 -Append $out
