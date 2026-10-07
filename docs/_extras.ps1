$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing, UIAutomationClient, UIAutomationTypes, WindowsBase

# 附加产物 6 项的实跑验证：整套开关预置进 mosaic.ini，启动后只点「生成马赛克」+「保存结果」，
# 再看输出目录里到底多出哪些文件。
#   源图 = docs/_ovtest/0_src.jpg，outDir 未设 → 成品落在 docs/_ovtest/马赛克输出（scratch）
# ⚠️ 会改 build/config/mosaic.ini：跑之前先备份，跑完由调用方还原。
#
# 为什么不在界面上勾：QCheckBox 的 UIA ToggleState **滞后一拍**（实测 Invoke 之后读回来
# 还是点之前的值），拿它判断点没点上会误判；ini 是 binder 的真值来源，直接预置最稳。

$Base = "C:\Users\rain\Documents\ImageTool\docs\"
$iniPath = "C:\Users\rain\Documents\ImageTool\build\config\mosaic.ini"
$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$outDir = $Base + "_ovtest\马赛克输出"

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
Remove-Item -Recurse -Force $outDir -ErrorAction SilentlyContinue

# ---- 预置参数（其余键保持用户原样）----
$want = @{
  tileSize = "40"; tileUnit = "3"          # 40 块镶元 x 行 → 全尺寸几秒就出来
  individualTiles = "true"; splitMosaic = "true"; createMaskFile = "true"
  splitUnit = "0"; splitW = "1500"; splitH = "1200"   # 像素口径：每片上限 1500x1200
}
$lines = Get-Content -LiteralPath $iniPath -Encoding UTF8
foreach ($k in $want.Keys) {
  $hit = $false
  for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match ('^\s*' + [regex]::Escape($k) + '=')) {
      $lines[$i] = $k + "=" + $want[$k]; $hit = $true; break
    }
  }
  if (-not $hit) { Write-Output ("ini 里没有键: " + $k) }
}
[System.IO.File]::WriteAllLines($iniPath, $lines, (New-Object System.Text.UTF8Encoding($false)))
Write-Output "预置 ini 完成"

# ---- 启动 + 导航 + 生成 + 保存 ----
$proc = Start-Process -FilePath $exe -ArgumentList @($Base + "_ovtest\0_src.jpg") -PassThru
Start-Sleep -Seconds 7

$root = [System.Windows.Automation.AutomationElement]::RootElement
$cond = New-Object System.Windows.Automation.PropertyCondition(
  [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $cond)
if ($null -eq $win) { throw "window not found" }

function Find-ByName($name, $ct) {
  $c1 = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::NameProperty, $name)
  if ($null -eq $ct) { return $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c1) }
  $c2 = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::ControlTypeProperty, $ct)
  return $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
    (New-Object System.Windows.Automation.AndCondition($c1, $c2)))
}
function Click-ByName($name) {
  $el = Find-ByName $name $null
  if ($null -eq $el) { throw "control not found: $name" }
  $p = $null; $s = $null
  # 按钮必须走 Invoke：Qt 的导航栏是可勾选按钮，TogglePattern 只改勾选态、不发 clicked，
  # 页面根本不切（实测连点 6 次仍停在原模块）。页签则只有 SelectionItem。
  if ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) {
    $s.Select(); Write-Output ("select  " + $name); return
  }
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) {
    $p.Invoke(); Write-Output ("invoke  " + $name); return
  }
  throw "no pattern: $name"
}
$pcBar = New-Object System.Windows.Automation.PropertyCondition(
  [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
  [System.Windows.Automation.ControlType]::ProgressBar)
function Wait-Bar($label, $ms) {
  # 先等进度条出现，再等它走完（或整条消失 = 忙完收起）
  $t0 = Get-Date
  $appeared = $false
  while (((Get-Date) - $t0).TotalMilliseconds -lt $ms) {
    $bars = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $pcBar)
    if ($bars.Count -gt 0) {
      $appeared = $true
      $rv = $null
      if ($bars.Item(0).TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) {
        Write-Output ($label + " " + [int]$rv.Current.Value + "/" + [int]$rv.Current.Maximum)
        if ($rv.Current.Value -ge $rv.Current.Maximum) { Write-Output ($label + " 完成"); return }
      }
    } elseif ($appeared) {
      Write-Output ($label + " 进度条已收起 = 完成"); return
    }
    Start-Sleep -Milliseconds 1000
  }
  Write-Output ($label + " 超时 " + $ms + "ms")
}
function Dump-Dialogs($label) {
  $all = $root.FindAll([System.Windows.Automation.TreeScope]::Children, $cond)
  foreach ($w in $all) {
    if ($w.Current.NativeWindowHandle -eq $win.Current.NativeWindowHandle) { continue }
    Write-Output ($label + " 弹窗: [" + $w.Current.Name + "]")
    $bc = New-Object System.Windows.Automation.PropertyCondition(
      [System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)
    foreach ($b in $w.FindAll([System.Windows.Automation.TreeScope]::Descendants, $bc)) {
      $p = $null
      if ($b.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) {
        Write-Output ("   按下: " + $b.Current.Name); $p.Invoke(); break
      }
    }
    return $true
  }
  return $false
}

$nav = (Get-Content ($Base + "_nav.txt") -Encoding UTF8 | Select-Object -First 1).Trim()
for ($try = 1; $try -le 6; $try++) {
  Click-ByName $nav
  Start-Sleep -Seconds 2
  $tc = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::TabItem)
  $names = @()
  foreach ($e in $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $tc)) { $names += $e.Current.Name }
  Write-Output ("第 " + $try + " 次导航后 TabItem: " + ($names -join " | "))
  if ($names -contains "画布与镶元") { break }
}
# 素材库要等用户动手才扫（见 MosaicPage::ensureLibrary 的 libWake_）：
# 带源图启动时它已经扫完了，这里的等待只是兜底。
Wait-Bar "载库" 20000
Click-ByName "输出与高级"      # 附加产物那 5 个勾在 Tab3，不切页查不到

# 界面上确认预置值读进去了（读不到就说明 ini 没生效，别再往下跑）
$sp = Find-ByName "镶元尺寸" ([System.Windows.Automation.ControlType]::Spinner)
$rp = $null
if ($sp -ne $null -and $sp.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rp)) {
  Write-Output ("镶元尺寸 = " + $rp.Current.Value + "  量程 " + $rp.Current.Minimum + "~" + $rp.Current.Maximum)
}
foreach ($n in @("保存独立镶元", "分割马赛克图", "生成蒙板")) {
  $cb = Find-ByName $n ([System.Windows.Automation.ControlType]::CheckBox)
  if ($cb -eq $null) { Write-Output ($n + " = 查不到控件"); continue }
  $tp = $null; $st = "?"
  if ($cb.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tp)) { $st = $tp.Current.ToggleState }
  Write-Output ($n + " = " + $st)
}
foreach ($n in @("分割宽", "分割高")) {
  $s = Find-ByName $n ([System.Windows.Automation.ControlType]::Spinner)
  $r = $null
  if ($s -ne $null -and $s.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$r)) {
    Write-Output ($n + " = " + $r.Current.Value + "  可填=" + $s.Current.IsEnabled)
  }
}
Click-ByName "生成马赛克"
Wait-Bar "全尺寸生成" 300000
Start-Sleep -Seconds 2
Click-ByName "保存结果"
Wait-Bar "保存" 120000
for ($i = 0; $i -lt 10; $i++) { Start-Sleep -Seconds 2; Dump-Dialogs "保存后" | Out-Null }

# ---- 产物清单 ----
Write-Output "=== 输出目录 ==="
if (Test-Path -LiteralPath $outDir) {
  Get-ChildItem -LiteralPath $outDir -Recurse | ForEach-Object {
    $rel = $_.FullName.Substring($outDir.Length + 1)
    if ($_.PSIsContainer) { Write-Output ("DIR   " + $rel) }
    else { Write-Output ("FILE  " + $rel + "  " + [math]::Round($_.Length / 1024.0, 1) + " KB") }
  }
  Write-Output ("文件总数 " + (Get-ChildItem -LiteralPath $outDir -Recurse -File).Count)
} else {
  Write-Output "没有生成输出目录"
}
$proc.Refresh()
if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
Write-Output "done"
