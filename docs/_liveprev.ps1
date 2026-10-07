param(
  [string]$ImgDir = "C:\Users\rain\Documents\ImageTool\docs\_ovtest"
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class LP32 {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][LP32]::SetProcessDPIAware()

# ============================================================================
# 「实时预览」开关的行为验证：
#   ① 默认关 —— 选好源图 + 素材库载入完成后，不应自动跑生成（进程 CPU 不再冲高，
#      画布下方提示停在「尚未生成」）；
#   ② 勾上 —— 立刻补算一次缩略预览，提示变成「预览 … px … 块」；
#   ③ 状态落进 config/mosaic.ini（livePreview）。
# 用法：powershell -NoProfile -File docs\_liveprev.ps1 *>&1 | Out-File -Encoding utf8 docs\_liveprev.log
# ============================================================================

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800

$files = @(Get-ChildItem -LiteralPath $ImgDir -File | ForEach-Object { $_.FullName })
if ($files.Count -eq 0) { throw "no image in $ImgDir" }
$proc = Start-Process -FilePath $exe -ArgumentList $files -PassThru
Start-Sleep -Seconds 7

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 30; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { throw "ImageTool exited early" }
  if ($proc.MainWindowHandle -ne 0) { $hwnd = $proc.MainWindowHandle; break }
  Start-Sleep -Milliseconds 400
}
if ($hwnd -eq [IntPtr]::Zero) { throw "no main window" }
[void][LP32]::ShowWindow($hwnd, 9)
[void][LP32]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 800

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition(
  [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "window element not found" }

function FindByName([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::NameProperty, $name)
  return $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
}

function ClickByName([string]$name) {
  $el = FindByName $name
  if ($null -eq $el) { throw "control not found: $name" }
  $pat = $null; $tg = $null; $sel = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) {
    $pat.Invoke()
  } elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tg)) {
    $tg.Toggle()
  } elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sel)) {
    $sel.Select()
  } else { throw "no usable pattern: $name" }
  Start-Sleep -Seconds 2
}

function FindByPattern([string]$pattern) {
  $all = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants,
                      [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) {
    if ($e.Current.Name -match "^${pattern}$") { return $e }
  }
  return $null
}

# 开关本体是「实时预览」；老脚本按 InvokePattern 优先，勾选态按钮（TogglePattern）
# 单独走一条路，顺便把当前 ToggleState 打出来。
function LiveEl { return (FindByPattern "实时预览") }

function LiveState {
  $el = LiveEl
  if ($null -eq $el) { return "MISSING" }
  $ct = $el.Current.ControlType.ProgrammaticName
  $tg = $null
  if (-not $el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tg)) {
    return "$ct (no toggle pattern)"
  }
  return "$ct toggle=$($tg.Current.ToggleState)"
}

function ClickLive {
  $el = LiveEl
  if ($null -eq $el) { throw "control not found: 实时预览" }
  $tg = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tg)) {
    $tg.Toggle()
  } else {
    $pat = $null
    if (-not $el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) {
      throw "实时预览 没有可用的 pattern"
    }
    $pat.Invoke()
  }
  Start-Sleep -Seconds 2
}

# 画布下方那一行提示（CanvasInfoBar 的信息标签）+ 右下角「马赛克图信息」
function InfoText {
  $all = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants,
                      [System.Windows.Automation.Condition]::TrueCondition)
  $hits = @()
  foreach ($e in $all) {
    $nm = $e.Current.Name
    if ($nm -match "尚未生成|点「生成马赛克」|·.*块.*·|源图|横/方|未载入") {
      $hits += ($nm -replace "\s+", " ")
    }
  }
  return ($hits -join " || ")
}

function WaitLib([int]$Seconds) {
  for ($i = 0; $i -lt $Seconds; $i += 3) {
    Start-Sleep -Seconds 3
    $t = InfoText
    if ($t -match "横/方") { Write-Output "  素材库已载入（等了 $i 秒）"; return $t }
    if ($t -match "跳过") { Write-Output "  素材库有跳过项（等了 $i 秒）"; return $t }
  }
  Write-Output "  ⚠️ 等待超时，素材库可能没载入"
  return (InfoText)
}

function CpuDelta([int]$Seconds) {
  $proc.Refresh(); $a = $proc.CPU
  Start-Sleep -Seconds $Seconds
  $proc.Refresh(); $b = $proc.CPU
  return [math]::Round($b - $a, 2)
}

function Shot([string]$file) {
  $r = New-Object LP32+RECT
  [void][LP32]::GetWindowRect($hwnd, [ref]$r)
  $rw = $r.Right - $r.Left; $rh = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][LP32]::PrintWindow($hwnd, $hdc, 2)
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save("C:\Users\rain\Documents\ImageTool\docs\$file", [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  Write-Output "  saved $file ${rw}x${rh}"
}

ClickByName "马赛克拼图"
Write-Output ("① 开关状态: " + (LiveState))
# 源图可能没被自动选中：按文件名再点一次目录树里的条目
$t = InfoText
Write-Output ("② 初始提示: " + $t)
if ($t -notmatch "源图 \d") {
  ClickByName ([System.IO.Path]::GetFileName($files[0]))
  Write-Output ("② 选图后提示: " + (InfoText))
}

[void](WaitLib 240)
Start-Sleep -Seconds 4
$dOff = CpuDelta 25
Write-Output ("③ 关着时 25 秒 CPU 增量(秒): " + $dOff)
Write-Output ("③ 关着时提示: " + (InfoText))
Shot "live_off.png"

ClickLive
Write-Output ("④ 点完开关: " + (LiveState))
$dOn = CpuDelta 25
Write-Output ("④ 开着时 25 秒 CPU 增量(秒): " + $dOn)
Write-Output ("④ 开着时提示: " + (InfoText))
Shot "live_on.png"

Write-Output ("⑤ ini: " + ((Select-String -Path "C:\Users\rain\Documents\ImageTool\build\config\mosaic.ini" -Pattern "^livePreview").Line))
Write-Output "done"
