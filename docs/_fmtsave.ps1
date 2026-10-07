param([int]$Fmt = 9, [string]$Out = "docs/_fmtsave.txt")

# 一次性验证：界面上选 TIFF / PSD，走完「生成马赛克 → 保存结果」，看落盘文件对不对。
# 参数 Fmt = algo::OutFileFormat 的枚举值（9 = TIFF，10 = PSD）。
# ⚠️ 会改 build/config/mosaic.ini 的 fileFormat，跑完由调用方还原。

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing, UIAutomationClient, UIAutomationTypes, WindowsBase

$Base = "C:\Users\rain\Documents\ImageTool\docs\"
$iniPath = "C:\Users\rain\Documents\ImageTool\build\config\mosaic.ini"
$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$outDir = $Base + "_ovtest\马赛克输出"

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
Remove-Item -Recurse -Force $outDir -ErrorAction SilentlyContinue

$want = @{ fileFormat = "$Fmt"; tileSize = "40"; tileUnit = "3" }
$lines = Get-Content -LiteralPath $iniPath -Encoding UTF8
foreach ($k in $want.Keys) {
  for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match ('^\s*' + [regex]::Escape($k) + '=')) {
      $lines[$i] = $k + "=" + $want[$k]; break
    }
  }
}
[System.IO.File]::WriteAllLines($iniPath, $lines, (New-Object System.Text.UTF8Encoding($false)))
Write-Output ("预置 fileFormat=" + $Fmt)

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
  $t0 = Get-Date
  $appeared = $false
  while (((Get-Date) - $t0).TotalMilliseconds -lt $ms) {
    $bars = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $pcBar)
    if ($bars.Count -gt 0) {
      $appeared = $true
      $rv = $null
      if ($bars.Item(0).TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) {
        if ($rv.Current.Value -ge $rv.Current.Maximum) { Write-Output ($label + " 完成"); return }
      }
    } elseif ($appeared) { Write-Output ($label + " 进度条已收起 = 完成"); return }
    Start-Sleep -Milliseconds 1000
  }
  Write-Output ($label + " 超时 " + $ms + "ms")
}

$nav = (Get-Content ($Base + "_nav.txt") -Encoding UTF8 | Select-Object -First 1).Trim()
for ($try = 1; $try -le 6; $try++) {
  Click-ByName $nav
  Start-Sleep -Seconds 2
  $tc = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::TabItem)
  $names = @()
  foreach ($e in $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $tc)) { $names += $e.Current.Name }
  if ($names -contains "画布与镶元") { break }
}
Wait-Bar "载库" 20000

# 读回界面上的档位名，确认 ini 里的 fileFormat 真被 binder 认出来了
Click-ByName "输出与高级"
$cb = Find-ByName "文件格式" ([System.Windows.Automation.ControlType]::ComboBox)
$vp = $null
if ($cb -ne $null -and $cb.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
  Write-Output ("格式下拉当前值 = " + $vp.Current.Value)
}

Click-ByName "生成马赛克"
Wait-Bar "全尺寸生成" 300000
Start-Sleep -Seconds 2
Click-ByName "保存结果"
Wait-Bar "保存" 120000
Start-Sleep -Seconds 3
# 保存完的提示框（finalAction）按掉
$all = $root.FindAll([System.Windows.Automation.TreeScope]::Children, $cond)
foreach ($w in $all) {
  if ($w.Current.NativeWindowHandle -eq $win.Current.NativeWindowHandle) { continue }
  $bc = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)
  foreach ($b in $w.FindAll([System.Windows.Automation.TreeScope]::Descendants, $bc)) {
    $p = $null
    if ($b.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke(); break }
  }
}

Write-Output "=== 输出目录 ==="
if (Test-Path -LiteralPath $outDir) {
  Get-ChildItem -LiteralPath $outDir -Recurse -File | ForEach-Object {
    Write-Output ("FILE  " + $_.Name + "  " + [math]::Round($_.Length / 1024.0, 1) + " KB")
  }
} else { Write-Output "没有生成输出目录" }
$proc.Refresh()
if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
Write-Output "done"
