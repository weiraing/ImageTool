param(
  [string]$Nav = "",
  [string]$Tab = "",
  [int]$Wait = 6,
  [string]$Out = "",      # 留空则只启动 + 导航（供 -After 前的手动操作）
  [int]$W = 0,            # >0：启动后把窗口改到这么宽（**物理像素** = 逻辑 × DPI 缩放）
  [int]$H = 0             # >0：同上，高度。用来量「窗口压到最小宽度」时的布局
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase

# ============================================================================
# _dump.ps1 —— 把运行中的界面控件树连**取值**一起打出来（UIA ValuePattern）。
#
# 为什么需要它：Qt 的 QSpinBox 被卡片裁掉时**值照样是对的**，只是画不出来
# （实测：宽 52 时 red=122 只画出「12」）。只看截图会误判成「值错了」或
# 「没裁」。用 ValuePattern 读到 122 就能立刻分清「值对但显示被裁」还是「值真错了」。
#
# 用法（PowerShell 工具不回显 stdout，必须重定向到文件再 Read）：
#   & docs\_dump.ps1 -Nav "手写模拟" *>&1 | Out-File -Encoding utf8 docs\_dump.log
#   & docs\_dump.ps1 -Nav "手写模拟" -Tab "字体与排版" *>&1 | Out-File -Encoding utf8 -Append docs\_dump.log
#   & docs\_dump.ps1 -Nav "手写模拟" -Tab "笔迹与预设" *>&1 | Out-File -Encoding utf8 -Append docs\_dump.log
# ============================================================================

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds $Wait

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 30; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { throw "ImageTool exited early" }
  if ($proc.MainWindowHandle -ne 0) { $hwnd = $proc.MainWindowHandle; break }
  Start-Sleep -Milliseconds 400
}
if ($hwnd -eq [IntPtr]::Zero) { throw "no main window" }

# 可选：把窗口改到指定尺寸再量。⚠️ 参数是**物理像素**（本机 DPI 缩放 1.5 → 逻辑 1040 宽
# 要传 1560）。窗口自带 setMinimumSize，比它还小的请求会被 Qt 夹回最小值 —— 正好用来
# 量「最小窗口」下的布局（卡片会被压到下限宽度，两列行放不放得下就看这一次）。
if ($W -gt 0 -and $H -gt 0) {
  Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32Resize {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool repaint);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
  # ⚠️ 不声明 DPI 感知的话，本进程是 DPI 虚拟化的：传进来的 1560 会被系统当成「逻辑像素」
  #    再乘 1.5 → 实际把窗口放到 2340 物理宽，和预期完全不是一回事。
  [void][W32Resize]::SetProcessDPIAware()
  $rr = New-Object W32Resize+RECT
  [void][W32Resize]::GetWindowRect($hwnd, [ref]$rr)
  Write-Output ("resize: before {0}x{1} @ {2},{3}" -f ($rr.Right - $rr.Left), ($rr.Bottom - $rr.Top), $rr.Left, $rr.Top)
  $ok = [W32Resize]::MoveWindow($hwnd, 40, 40, $W, $H, $true)
  Start-Sleep -Milliseconds 900
  [void][W32Resize]::GetWindowRect($hwnd, [ref]$rr)
  Write-Output ("resize: after  {0}x{1} @ {2},{3} (MoveWindow={4})" -f ($rr.Right - $rr.Left), ($rr.Bottom - $rr.Top), $rr.Left, $rr.Top, $ok)
}

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "window element not found" }

$click = {
  param($name)
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "control not found: $name" }
  $p = $null; $s = $null; $e = $null; $t = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) { $s.Select() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern, [ref]$e)) { $e.Expand() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$t)) { $t.Toggle() }
  Start-Sleep -Seconds 2
}
if ($Nav -ne "") { & $click $Nav }
if ($Tab -ne "") { & $click $Tab }

# 全树遍历：类型 / 名称 / 值 / 矩形（物理像素；÷1.5 = 逻辑像素）
# ⚠️ 高度 h 与 y 必须一起打：只报 w/x 时「行高对不对、控件有没有被压扁」看不出来
$all = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
Write-Output ("total elements: " + $all.Count)
$items = New-Object System.Collections.ArrayList
foreach ($e in $all) {
  $ct = $e.Current.ControlType.ProgrammaticName.Replace("ControlType.", "")
  $nm = $e.Current.Name
  $r = $e.Current.BoundingRectangle
  $val = ""
  $vp = $null
  if ($e.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) { $val = $vp.Current.Value }
  # ⚠️ 量程（RangeValuePattern）必须一起打：「值读出来是对的」**不代表用户输得进去** ——
  #    QSpinBox 是逐键校验的，setRange 上限太小时多出来的那一位会被静默吞掉，
  #    ValuePattern 读到的值看起来毫无异常（实测「镶元尺寸」setRange(1,400) 时想输 2014
  #    只得到 201，界面不报错、也不提示，只能靠量程字段看出上限被卡在 3 位数）。
  $rv = $null
  if ($e.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) {
    $val = "$val  [$($rv.Current.Minimum)~$($rv.Current.Maximum)]"
  }
  if ($ct -match "Spinner|Edit|ComboBox|Button|CheckBox|Group|TabItem|Text") {
    Write-Output ("{0,-12} | {1,-22} | val='{2}' | x={3} y={4} w={5} h={6}" -f $ct, $nm, $val, [int]$r.X, [int]$r.Y, [int]$r.Width, [int]$r.Height)
    [void]$items.Add([pscustomobject]@{
      ct = $ct; nm = $nm
      x = [int]$r.X; y = [int]$r.Y; w = [int]$r.Width; h = [int]$r.Height
    })
  }
}

# ---------------------------------------------------------------------------
# 自动检查：**控件有没有顶破卡片**（用户规则「元素不要遮挡」）。
#
# 为什么必须自动化：QHBoxLayout 遇到 setFixedWidth 的控件（hugContents 后的下拉框、
# hugSpin 后的数字框）**不会把它压缩**，超出份额时只是默默溢出，Qt 不报错、不打印任何
# 东西，界面上表现为右边框/下拉箭头被卡片裁掉（实测「¼ 镶元」右边缘 1232 > 卡内右 1228）。
# 肉眼看截图分不清「画对了」和「被裁了」—— 必须比坐标。
#
# 判据：卡内内容区右边界 = 卡片 x + w - 20（QGroupBox 边框 + 内边距）。
# ⚠️ **必须留 1px 容差**：真实内边距是 13 逻辑像素 = 19.5 物理像素（1.5× 缩放），
#    内容右边界落在 .5 上，随卡片 x 的**子像素位置**四舍五入到 -19 或 -20 —— 同一份布局，
#    窗口挪几像素就会从「OK」变成「超出 1px」。实测：卡片 x=663 时报 OK，x=691 时报 6 处超出 1px，
#    两次的 w / 内容宽完全一样。所以判据写成 `> 内右 + 1`，只有 ≥2px 才是真的被裁。
#    （别把容差再放大：真裁掉半个字大约是 8~16px，2px 以上一定有问题。）
# 卡片识别：名字非空、h > 100 的 Group，且**自己不包含另一个同样命名的同类 Group**
# —— 模块外层容器（「马赛克拼图」「文档漂白与矫正」w≈1698）包着所有卡片，被这条排掉；
# 卡片内部只有 h≈36 的半栏容器（够不着 h > 100），所以卡片本身会保留。
# 注意方向：是「容器包含卡片」，不是「卡片包含容器」，写反了会把卡片全排掉、只剩容器。
# ⚠️ 宽度阈值必须跟着卡片宽度走：手写模拟合并成「6 张卡一行」后每张只有 222 物理像素
#    （148 逻辑 × 1.5），原来写 -ge 300 会**一张卡都认不出来** → 报 cards: 0、
#    overflow check: OK (0)，和「全部合规」长得一模一样（最危险的假阴性）。
#    下半栏容器（204 物理宽、h=39）靠 h > 100 排除，不靠宽度；操作区那个 234 宽的
#    Group 靠「名字为空」排除（它是普通 QWidget，QGroupBox 的标题才会成为 UIA 名字）。
# 输出行前缀 OVERFLOW，便于 grep；没有输出就是全部合规。
# ---------------------------------------------------------------------------
$tall = @($items | Where-Object { $_.ct -eq "Group" -and $_.nm -ne "" -and $_.h -gt 100 -and $_.w -ge 180 })
$cards = New-Object System.Collections.ArrayList
foreach ($g in $tall) {
  $holds = $false
  foreach ($o in $tall) {
    if ($o.nm -eq $g.nm -and $o.x -eq $g.x -and $o.y -eq $g.y) { continue }
    if ($o.x -ge $g.x -and $o.y -ge $g.y `
        -and ($o.x + $o.w) -le ($g.x + $g.w) -and ($o.y + $o.h) -le ($g.y + $g.h)) {
      $holds = $true
      break
    }
  }
  if (-not $holds) { [void]$cards.Add($g) }
}
$cards = @($cards)
# 先报「认出了哪几张卡片」：卡片识别失败时下面的循环会**一条都不报**，
# 看起来和「全部合规」一模一样 —— 那是最危险的假阴性。
Write-Output ("cards: " + $cards.Count + " [" + (($cards | ForEach-Object { $_.nm }) -join " / ") + "]")
$bad = 0
foreach ($it in $items) {
  if ($it.w -le 0 -or $it.h -le 0) { continue }
  $cx = $it.x + [int]($it.w / 2)
  $cy = $it.y + [int]($it.h / 2)
  $card = $null
  foreach ($c in $cards) {
    if ($cx -ge $c.x -and $cx -le ($c.x + $c.w) -and $cy -ge $c.y -and $cy -le ($c.y + $c.h)) {
      if ($null -eq $card -or ($c.w * $c.h) -lt ($card.w * $card.h)) { $card = $c }
    }
  }
  if ($null -eq $card) { continue }
  if ($it.x -eq $card.x -and $it.y -eq $card.y -and $it.w -eq $card.w -and $it.h -eq $card.h) { continue }
  # 排除卡片的**祖先**容器（页面外层 Group 的中心点也落在某张卡片里，
  # 不排掉就会报出「右=1978 > 卡内右=1228」这种假警报）。
  if ($it.x -le $card.x -and $it.y -le $card.y `
      -and ($it.x + $it.w) -ge ($card.x + $card.w) `
      -and ($it.y + $it.h) -ge ($card.y + $card.h)) { continue }
  $limit = $card.x + $card.w - 20
  $right = $it.x + $it.w
  if ($right -gt $limit + 1) {
    $bad++
    Write-Output ("OVERFLOW   | {0,-10} '{1}' 右={2} > 卡[{3}]内右={4}  超出 {5}px" -f $it.ct, $it.nm, $right, $card.nm, $limit, ($right - $limit))
  }
}
if ($bad -eq 0) { Write-Output "overflow check: OK (0)" } else { Write-Output "overflow check: $bad 处超出卡片" }

# ---------------------------------------------------------------------------
# 自动检查 2：**控件有没有顶破自己的半栏**（比「顶破卡片」更细的一层）。
#
# 为什么还要这一层：上面那条比的是**卡片**内右边界，而 addPairRow 的两个半栏是
# QSizePolicy::Ignored + stretch 1 → 宽度被**强制**成 (卡内宽−gap)/2（三卡页 = 204 物理像素），
# 与内容无关。半栏内容一旦超宽，控件就溢出**自己的半栏**、被右边那一栏后画上去盖住 ——
# 可它的右边界仍在卡片里，上面那条照样报 OK。
# 实测（2026-10-07，用户报「内存一个参数边框显示不出来」）：马赛克「性能」卡的
# 「内存上限」数字框 右=1337，而卡片内右=1519 → `overflow check: OK (0)`，
# 但它的右半栏从 1315 就开始画了，右边框 + 上下箭头全被盖掉。
#
# 判据：对每个**叶子**控件，找同一 y 上它右边第一个「半栏容器」，越过其左边界 1px 以上就是溢出。
# 半栏容器的识别复用上面的办法：**自己不包含任何别的 Group** —— 卡片/页面容器都包着 Group，
# 半栏里只有标签和控件（都是叶子），一刀切开，也不用去猜宽度阈值
# （两卡页的半栏能有 400 宽，按宽度过滤会把它们全漏掉）。
# 三个坑（都会静默给出假结果，都实测过）：
#   ① 反过来遍历 Group 往前扫不行 —— 窗口级 / 卡片级 Group 也横跨整行，
#      31 处命中里 28 处是这类误报；
#   ② 不能用「相邻行 y 相同」界定同一行 —— 单位后缀那种垂直居中的子标签
#      y 会比所在行偏 9px（Text 'MB' y=313 vs 行 y=304），一遇到就提前结束扫描，
#      **真溢出反而漏掉**；必须按 y 建索引，与行的连续性无关；
#   ③ 批量 dump 多个页面时索引还得按页面分（跨页同 y 会互相污染，85 处里 84 处误报）。
#      本脚本一次只 dump 一页，所以这里不需要分。
# ---------------------------------------------------------------------------
$half = New-Object System.Collections.ArrayList
foreach ($g in $items) {
  if ($g.ct -ne "Group" -or $g.w -le 0) { continue }
  $holds = $false
  foreach ($o in $items) {
    if ($o.ct -ne "Group") { continue }
    if ($o.x -eq $g.x -and $o.y -eq $g.y -and $o.w -eq $g.w -and $o.h -eq $g.h) { continue }
    if ($o.x -ge $g.x -and $o.y -ge $g.y `
        -and ($o.x + $o.w) -le ($g.x + $g.w) -and ($o.y + $o.h) -le ($g.y + $g.h)) {
      $holds = $true
      break
    }
  }
  if (-not $holds) { [void]$half.Add($g) }
}
# 同样先报「认出了几个半栏容器」：识别失败时下面的循环一条都不报，
# 和「全部合规」长得一模一样（最危险的假阴性）。
Write-Output ("half containers: " + $half.Count)
$halfBad = 0
foreach ($it in $items) {
  if ($it.ct -eq "Group" -or $it.w -le 0) { continue }
  $right = $it.x + $it.w
  $gx = $null
  foreach ($g in $half) {
    if ($g.y -ne $it.y) { continue }
    if ($g.x -le $it.x) { continue }        # 跳过自己所在的那个容器
    if ($null -eq $gx -or $g.x -lt $gx) { $gx = $g.x }
  }
  if ($null -ne $gx -and ($right - $gx) -gt 1) {
    $halfBad++
    Write-Output ("HALF OVERFLOW | {0,-10} '{1}' 右={2} > 半栏左={3}  压到隔壁 {4}px" -f $it.ct, $it.nm, $right, $gx, ($right - $gx))
  }
}
if ($halfBad -eq 0) { Write-Output "half check: OK (0)" } else { Write-Output "half check: $halfBad 处压到隔壁半栏" }

