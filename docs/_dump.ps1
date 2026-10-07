param(
  [string]$Nav = "",
  [string]$Tab = "",
  [int]$Wait = 6,
  [string]$Out = ""      # 留空则只启动 + 导航（供 -After 前的手动操作）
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
#   & docs\_dump.ps1 -Nav "手写模拟" -Tab "排版与笔迹" *>&1 | Out-File -Encoding utf8 -Append docs\_dump.log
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
# 输出行前缀 OVERFLOW，便于 grep；没有输出就是全部合规。
# ---------------------------------------------------------------------------
$tall = @($items | Where-Object { $_.ct -eq "Group" -and $_.nm -ne "" -and $_.h -gt 100 -and $_.w -ge 300 })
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

