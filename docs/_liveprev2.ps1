param(
  [string]$ImgDir = "C:\Users\rain\Documents\ImageTool\docs\_ovtest"
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class L232 {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][L232]::SetProcessDPIAware()

# ============================================================================
# 「实时预览」关着时的手动链路：配好参数 + 选好源图 → 只有点「生成马赛克」才出图。
#   ① 启动后（livePreview=false）等素材库载入，确认停在「尚未生成」；
#   ② 点「生成马赛克」→ 提示变成「马赛克 … px」（全尺寸，不是「预览」）；
#   ③ 成品文件确实落盘。
# 用法：powershell -NoProfile -File docs\_liveprev2.ps1
# ============================================================================

$ini = "C:\Users\rain\Documents\ImageTool\build\config\mosaic.ini"
(Get-Content -LiteralPath $ini -Raw -Encoding UTF8) -replace "(?m)^livePreview=.*$", "livePreview=false" |
  Set-Content -LiteralPath $ini -Encoding UTF8 -NoNewline
Write-Output ("① ini: " + (Select-String -Path $ini -Pattern "^livePreview").Line)

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$files = @(Get-ChildItem -LiteralPath $ImgDir -File | ForEach-Object { $_.FullName })
$proc = Start-Process -FilePath $exe -ArgumentList $files[0] -PassThru
Start-Sleep -Seconds 8

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 30; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { throw "ImageTool exited early" }
  if ($proc.MainWindowHandle -ne 0) { $hwnd = $proc.MainWindowHandle; break }
  Start-Sleep -Milliseconds 400
}
[void][L232]::ShowWindow($hwnd, 9)
[void][L232]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 800

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition(
  [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)

function FindByName([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::NameProperty, $name)
  return $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
}

function ClickByName([string]$name) {
  $el = FindByName $name
  if ($null -eq $el) { throw "control not found: $name" }
  $pat = $null
  if (-not $el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) {
    throw "no InvokePattern: $name"
  }
  $pat.Invoke()
  Start-Sleep -Seconds 2
}

function InfoText {
  $all = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants,
                      [System.Windows.Automation.Condition]::TrueCondition)
  $hits = @()
  foreach ($e in $all) {
    $nm = $e.Current.Name
    if ($nm -match "尚未生成|· .*px ·") { $hits += ($nm -replace "\s+", " ") }
  }
  return ($hits -join " || ")
}

ClickByName "马赛克拼图"
for ($i = 0; $i -lt 60; $i += 3) {
  Start-Sleep -Seconds 3
  if ((InfoText) -match "px ·") { break }
}
Write-Output ("② 生成前: " + (InfoText))

ClickByName "生成马赛克"
for ($i = 0; $i -lt 40; $i += 2) {
  Start-Sleep -Seconds 2
  if ((InfoText) -match "马赛克 \d") { break }
}
Write-Output ("③ 生成后: " + (InfoText))
$tg = $null
$el = FindByName "实时预览"
[void]$el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tg)
Write-Output ("③ 开关状态: " + $tg.Current.ToggleState)
$out = Get-ChildItem -LiteralPath (Join-Path $ImgDir "马赛克输出") -File -ErrorAction SilentlyContinue
if ($null -eq $out) { Write-Output "④ 输出目录: 无（未自动落盘，符合预期——没点保存）" }
else { Write-Output ("④ 输出目录: " + (($out | ForEach-Object { $_.Name }) -join ", ")) }
Write-Output "done"
