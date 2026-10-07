param(
  [string]$Files = "C:\Users\rain\Documents\ImageTool\docs\superres\testdata"
)
# 输出方式三档：默认项、以及切档后「输出格式 / 文件名后缀 / 输出目录 / 跳过已存在」的可用性 + 卡片说明文案。
$ErrorActionPreference = "Stop"
$out = New-Object System.Collections.Generic.List[string]
$log = "C:\Users\rain\Documents\ImageTool\docs\_outmode_log.txt"
$shot = "C:\Users\rain\Documents\ImageTool\docs\_outmode.png"
$ini = "C:\Users\rain\Documents\ImageTool\build\config\compress.ini"
$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32O {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SetActiveWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool f);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  public struct RECT { public int Left, Top, Right, Bottom; }
  public const uint LEFTDOWN = 0x0002, LEFTUP = 0x0004;
  public static void Click(int x, int y) {
    SetCursorPos(x, y); System.Threading.Thread.Sleep(150);
    mouse_event(LEFTDOWN, 0, 0, 0, IntPtr.Zero); System.Threading.Thread.Sleep(70);
    mouse_event(LEFTUP, 0, 0, 0, IntPtr.Zero);
  }
  public static void ForceForeground(IntPtr h) {
    IntPtr fg = GetForegroundWindow(); uint dummy = 0;
    uint fgThread = GetWindowThreadProcessId(fg, out dummy); uint me = GetCurrentThreadId();
    ShowWindow(h, 9);
    if (fgThread != me) AttachThreadInput(me, fgThread, true);
    BringWindowToTop(h); SetForegroundWindow(h); SetActiveWindow(h);
    if (fgThread != me) AttachThreadInput(me, fgThread, false);
  }
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
}
"@
[void][W32O]::SetProcessDPIAware()

$script:win = $null
$script:proc = $null
$script:hwnd = [IntPtr]::Zero

function Start-App() {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 800
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $fileArgs = @(Get-ChildItem -LiteralPath $Files -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  $script:proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  Start-Sleep -Seconds 5
  for ($i = 0; $i -lt 40; $i++) { $script:proc.Refresh(); if ($script:proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
  $script:hwnd = $script:proc.MainWindowHandle
  [void][W32O]::ForceForeground($script:hwnd)
  Start-Sleep -Milliseconds 800
  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $script:win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children,
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $script:proc.Id)))
  if ($null -eq $script:win) { throw "window element not found" }
}
function Nav-To([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $script:win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "not found: $name" }
  $p = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  Start-Sleep -Seconds 2
}
function Ctl([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $cands = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($cands.Count -eq 0) { throw "control not found: $name" }
  foreach ($e in $cands) { if ($e.Current.IsKeyboardFocusable) { return $e } }
  return $cands[0]
}
function Combo-Value([string]$name) {
  $el = Ctl $name
  $vp = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) { return $vp.Current.Value }
  return "(读不到值)"
}
function Enabled-State([string]$name) {
  $el = Ctl $name
  if ($el.Current.IsEnabled) { return "可用" } else { return "禁用" }
}
# 三档的状态快照
# ⚠️ 2026-10-06 起「包含子目录 / 跳过已存在」两个开关已删除 → 不再探测；
#    输出方式这一档只剩「格式 / 后缀 / 输出目录」三个联动项。
function Snap-State() {
  return ("方式=" + (Combo-Value "输出方式") +
          " | 格式=" + (Enabled-State "输出格式") +
          " 后缀=" + (Enabled-State "文件名后缀") +
          " 目录=" + (Enabled-State "输出目录"))
}
# 卡片底部那行说明（找 #Hint 那个 Text 控件）
function Hint-Texts() {
  $res = @()
  $all = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) {
    if ($e.Current.ControlType.ProgrammaticName -ne "ControlType.Text") { continue }
    $n = $e.Current.Name
    if ($n -like "*源图旁*" -or $n -like "*写回源文件*" -or $n -like "*上面选的目录*") { $res += $n }
  }
  if ($res.Count -eq 0) { return "(未找到)" }
  return ($res -join " / ")
}
# 下拉必须真鼠标点（SelectionItemPattern.Select() 不触发 Qt 的 currentIndexChanged）
function Pick-Combo([string]$comboName, [string]$itemName) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $comboName)
  $cands = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
  $comboEl = $null
  foreach ($e in $cands) { if ($e.Current.ControlType.ProgrammaticName -eq "ControlType.ComboBox") { $comboEl = $e; break } }
  if ($null -eq $comboEl) { throw "combo not found: $comboName" }
  $cb = $comboEl.Current.BoundingRectangle
  [void][W32O]::Click([int]($cb.X + $cb.Width - 18), [int]($cb.Y + $cb.Height / 2))
  Start-Sleep -Milliseconds 900
  $ic = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $itemName)
  $itemEl = $comboEl.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
  if ($null -eq $itemEl) {
    $root = [System.Windows.Automation.AutomationElement]::RootElement
    $itemEl = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
  }
  if ($null -eq $itemEl) { throw "item not found: $itemName" }
  $ib = $itemEl.Current.BoundingRectangle
  [void][W32O]::Click([int]($ib.X + $ib.Width / 2), [int]($ib.Y + $ib.Height / 2))
  Start-Sleep -Seconds 2
}
function IniText() {
  if (-not [System.IO.File]::Exists($ini)) { return "(无 ini)" }
  return (([System.IO.File]::ReadAllText($ini) -replace "`r`n", " | ") -replace "\s+", " ")
}

try {
  if ([System.IO.File]::Exists($ini)) { [System.IO.File]::Delete($ini) }
  Start-App
  Nav-To "批量压缩"
  $out.Add("[A] 出厂态        " + (Snap-State) + "   期望 原路径重命名 | 格式=可用 后缀=可用 目录=禁用")
  $out.Add("    说明行: " + (Hint-Texts))
  $out.Add("    ini: " + (IniText))

  Pick-Combo "输出方式" "覆盖原图片"
  $out.Add("[B] 覆盖原图片     " + (Snap-State) + "   期望 覆盖原图片 | 格式=禁用 后缀=禁用 目录=禁用")
  $out.Add("    说明行: " + (Hint-Texts))
  Start-Sleep -Milliseconds 1000
  $out.Add("    ini: " + (IniText) + "   期望 outputMode=0")

  Pick-Combo "输出方式" "指定路径"
  $out.Add("[C] 指定路径       " + (Snap-State) + "   期望 指定路径 | 格式=可用 后缀=可用 目录=可用")
  $out.Add("    说明行: " + (Hint-Texts))
  Start-Sleep -Milliseconds 1000
  $out.Add("    ini: " + (IniText) + "   期望 outputMode=2")

  Start-App
  Nav-To "批量压缩"
  Start-Sleep -Milliseconds 800
  $out.Add("[D] 重启后         " + (Snap-State) + "   期望 指定路径（持久化）")

  $r = New-Object W32O+RECT
  for ($i = 0; $i -lt 20; $i++) {
    [void][W32O]::GetWindowRect($script:hwnd, [ref]$r)
    if (($r.Right - $r.Left) -gt 100) { break }
    Start-Sleep -Milliseconds 300
  }
  $rw = $r.Right - $r.Left; $rh = $r.Bottom - $r.Top
  if ($rw -gt 100) {
    $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
    $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
    [void][W32O]::PrintWindow($script:hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    $out.Add("shot $shot  ${rw}x${rh}")
  } else { $out.Add("shot skipped: bad rect ${rw}x${rh}") }
} catch {
  $out.Add("EXCEPTION: " + $_.Exception.Message)
  $out.Add($_.ScriptStackTrace)
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  [System.IO.File]::WriteAllLines($log, $out, (New-Object Text.UTF8Encoding $false))
}
