# 出厂预设的功能验证：把 7 个出厂预设逐个「选中」（2026-10-07 起下拉选中即刻生效，没有「载入」按钮了），
# 每载入一次就把 build/config/mosaic.ini 另存一份（loadPreset 末尾会调 saveSettings，
# 所以那份 ini 就是**载入后的完整参数快照**）。
#
# 为什么不用截图判断：预设改的是参数值，参数值对了界面才对；直接读 ini 比读像素可靠得多，
# 而且能一次覆盖 7 个预设（一张截图只能看一个）。
#
# ⚠️ 本脚本**不删任何文件**：
#   · 不需要先删 config/mosaic.ini —— loadPreset() 从 binder_.defaults() 出发，
#     与启动时的 ini 无关；而且每次载入后 ini 会被整体重写。
#   · 不需要清 data/mosaic/presets/user —— 下拉项是按 **UIA 名字**找的，不是按下标。
#   （另外这台机器上 Remove-Item 被 safe-delete 包装，裸调用会直接抛错。）
#
#   & docs\_ourpreset2.ps1 *>&1 | Out-File -Encoding utf8 docs\_ourpreset2.log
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

Click-Name "马赛克拼图"
Click-Name "画布与镶元"   # 「参数预设」下拉自 2026-10-07 起在 Tab1（原在「输出与高级」）

# 找「参数预设」下拉框（同名元素里挑真正的 ComboBox）
$c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "参数预设")
$cands = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
$comboEl = $null
foreach ($e in $cands) {
  if ($e.Current.ControlType.ProgrammaticName -eq "ControlType.ComboBox") { $comboEl = $e; break }
}
if ($null -eq $comboEl) { throw "combo not found: 参数预设" }
$cb = $comboEl.Current.BoundingRectangle
Write-Output ("combo rect " + $cb.Width + "x" + $cb.Height + " @ " + $cb.X + "," + $cb.Y)

$presets = @("缺省设置", "横版", "竖版", "花式", "混合", "使用全部图片")
foreach ($p in $presets) {
  # 展开弹层：点右侧箭头（可编辑下拉点中间不会展开）
  [void][P32]::Click([int]($cb.X + $cb.Width - 18), [int]($cb.Y + $cb.Height / 2))
  Start-Sleep -Milliseconds 900
  $ic = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $p)
  $itemEl = $comboEl.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
  if ($null -eq $itemEl) { $itemEl = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic) }
  if ($null -eq $itemEl) { Write-Output ("MISS  item not found: " + $p); continue }
  $ib = $itemEl.Current.BoundingRectangle
  [void][P32]::Click([int]($ib.X + $ib.Width / 2), [int]($ib.Y + $ib.Height / 2))
  Start-Sleep -Milliseconds 800
  $sel = $comboEl.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).Current.Value
  Write-Output ("[" + $p + "] combo now = '" + $sel + "'")

  # 2026-10-07 起「载入」按钮已取消：下拉选中即刻生效，这里不再点按钮
  Start-Sleep -Milliseconds 1800
  $dst = Join-Path $OutDir ("_our_" + $p + ".txt")
  Copy-Item $cfg $dst -Force
  Write-Output ("  saved " + $dst)
}

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Write-Output "done"
