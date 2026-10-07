# 占位项「（选择预设）」的行为验证（2026-10-07）：
# 下拉选中即刻生效后，loadPreset() 由 currentIndexChanged 直接触发，
# 「选回占位项」是很常见的操作 —— 那里必须静默 return，绝不能弹 QMessageBox
# （弹框会变成「随便点一下就挨一句提示」，而且模态框会卡住自动化）。
#
# 本脚本做法：先选「横版」拿到参数快照 A，再选回占位项，再拿快照 B。
#   · 期望 1：B == A（占位项不改任何参数）
#   · 期望 2：窗口数仍为 1（没有多出模态对话框）
#
#   & docs\_presetplaceholder.ps1 *>&1 | Out-File -Encoding utf8 docs\_presetplaceholder.log
param(
  [string]$OutDir = "C:\Users\rain\Documents\ImageTool\docs",
  [int]$Wait = 6
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class P32 {
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SetActiveWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool f);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  public static void Click(int x, int y) {
    SetCursorPos(x, y);
    System.Threading.Thread.Sleep(150);
    mouse_event(0x0002, 0, 0, 0, IntPtr.Zero);
    System.Threading.Thread.Sleep(70);
    mouse_event(0x0004, 0, 0, 0, IntPtr.Zero);
  }
  public static void ForceForeground(IntPtr h) {
    IntPtr fg = GetForegroundWindow();
    uint dummy = 0;
    uint fgThread = GetWindowThreadProcessId(fg, out dummy);
    uint me = GetCurrentThreadId();
    ShowWindow(h, 9);
    if (fgThread != me) AttachThreadInput(me, fgThread, true);
    BringWindowToTop(h); SetForegroundWindow(h); SetActiveWindow(h);
    if (fgThread != me) AttachThreadInput(me, fgThread, false);
  }
}
"@
[void][P32]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$cfg = "C:\Users\rain\Documents\ImageTool\build\config\mosaic.ini"

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds $Wait
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq 0) { throw "no main window" }
[void][P32]::ForceForeground($hwnd)
Start-Sleep -Milliseconds 700

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "window not found" }

function Click-Name([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "not found: $name" }
  $p = $null; $s = $null; $x = $null; $t = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) { $s.Select() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern, [ref]$x)) { $x.Expand() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$t)) { $t.Toggle() }
  else { throw "no usable pattern for: $name" }
  Start-Sleep -Seconds 2
}

function Count-Windows() {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
  return $root.FindAll([System.Windows.Automation.TreeScope]::Children, $c).Count
}

function Pick-Preset([string]$name) {
  # 展开弹层：点右侧箭头（可编辑下拉点中间不会展开）
  [void][P32]::Click([int]($script:cb.X + $script:cb.Width - 18), [int]($script:cb.Y + $script:cb.Height / 2))
  Start-Sleep -Milliseconds 900
  $ic = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $itemEl = $script:comboEl.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
  if ($null -eq $itemEl) { $itemEl = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic) }
  if ($null -eq $itemEl) { throw ("item not found: " + $name) }
  $ib = $itemEl.Current.BoundingRectangle
  [void][P32]::Click([int]($ib.X + $ib.Width / 2), [int]($ib.Y + $ib.Height / 2))
  Start-Sleep -Milliseconds 900
  $sel = $script:comboEl.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).Current.Value
  Write-Output ("pick '" + $name + "' -> combo = '" + $sel + "'")
}

Click-Name "马赛克拼图"
Click-Name "画布与镶元"

$c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "参数预设")
$cands = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
$comboEl = $null
foreach ($e in $cands) {
  if ($e.Current.ControlType.ProgrammaticName -eq "ControlType.ComboBox") { $comboEl = $e; break }
}
if ($null -eq $comboEl) { throw "combo not found: 参数预设" }
$cb = $comboEl.Current.BoundingRectangle

Pick-Preset "横版"
Start-Sleep -Milliseconds 1800
Copy-Item $cfg (Join-Path $OutDir "_ph_A.txt") -Force
Write-Output ("A windowCount = " + (Count-Windows))

Pick-Preset "（选择预设）"
Start-Sleep -Milliseconds 1800
Copy-Item $cfg (Join-Path $OutDir "_ph_B.txt") -Force
Write-Output ("B windowCount = " + (Count-Windows))

$d = Compare-Object (Get-Content (Join-Path $OutDir "_ph_A.txt")) (Get-Content (Join-Path $OutDir "_ph_B.txt"))
if ($null -eq $d) { Write-Output "OK  A == B（占位项未改动任何参数）" }
else { Write-Output "DIFF"; $d | ForEach-Object { Write-Output ("  " + $_.SideIndicator + " " + $_.InputObject) } }

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Write-Output "done"
