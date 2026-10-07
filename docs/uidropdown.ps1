# 用 UIA 在某个下拉框里选中一项，然后截图。
#
#   docs/uidropdown.ps1 -Nav 手写模拟 -Tab 字体与纸张 -Combo 预设列表 -Item "楷书 红作文纸（出厂）"
#   docs/uidropdown.ps1 -Nav 马赛克拼图 -Combo 分辨率 -CapturePopup     # 只把下拉弹层本身拍下来
#
# ⚠️ 四个坑（都踩过）：
#   1. UIA 的 SelectionItemPattern.Select() **不会**触发 Qt 的 currentIndexChanged
#      （Qt 自己暴露的下拉项，Select 只改 UIA 侧状态）→ 必须用「鼠标点击」真正操作控件。
#   2. SendKeys 走不通：SetFocus() 之后按键仍可能落到别的窗口，方向键换项也不可靠。
#      **更危险的是**：侧栏导航按钮是一个 auto-exclusive 的 QButtonGroup，方向键会把
#      选中项一路移到别的模块（{DOWN}×3 就从「文档漂白矫正」跳到「手写模拟」），
#      所以「用键盘遍历下拉档位」这条路在带侧栏的应用里根本不能用。
#      因此这里改成 SetCursorPos + mouse_event 点两下：先点下拉框展开，再点目标项。
#   3. 侧栏导航按钮是**可勾选的 QPushButton**，在 UIA 里是 ControlType.CheckBox，
#      只有 TogglePattern、**没有 InvokePattern** —— 只试 Invoke/SelectionItem 会静默
#      什么都不做（表现为「点了导航但页面没换」）。Click-Name 必须把四种模式都试一遍。
#   4. 下拉弹层是**独立的顶层 HWND**（类名形如 Qt6xxQWindowPopupSaveBits），
#      主窗口的 PrintWindow 拍不到它；屏幕抓取(CopyFromScreen)在本机还会拿到**过期帧**。
#      → 要拍弹层就用 -CapturePopup，按类名找那个 HWND 再单独 PrintWindow。
#
# 前提：PowerShell 5.1 读无 BOM 的 .ps1 会按 GBK 解码，中文参数会变乱码 —— 本文件必须存成 UTF-8 with BOM。
param(
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\shot.png",
  [string]$Nav = "手写模拟",
  [string]$Tab = "字体与纸张",
  [string]$Combo = "预设列表",
  [string]$Item = "",
  [int]$Steps = 0,              # >0 时改为「连点 N 次下拉框右侧」不方便，留作备用；默认按名字点
  [switch]$CapturePopup,        # 打开下拉后，把弹层那个 HWND 单独 PrintWindow 出来
  [string]$PopupOut = "",       # 默认 = $Out 同目录的 <名字>_popup.png
  [int]$Wait = 5
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class U32 {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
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
  public struct RECT { public int Left, Top, Right, Bottom; }
  public const uint LEFTDOWN = 0x0002, LEFTUP = 0x0004;
  public static void Click(int x, int y) {
    SetCursorPos(x, y);
    System.Threading.Thread.Sleep(150);
    mouse_event(LEFTDOWN, 0, 0, 0, IntPtr.Zero);
    System.Threading.Thread.Sleep(70);
    mouse_event(LEFTUP, 0, 0, 0, IntPtr.Zero);
  }
  // 单独 SetForegroundWindow 常被前台锁挡住（鼠标点击就会点到别的窗口上）；
  // 先 AttachThreadInput 到当前前台线程再调就稳了。
  public static void ForceForeground(IntPtr h) {
    IntPtr fg = GetForegroundWindow();
    uint dummy = 0;
    uint fgThread = GetWindowThreadProcessId(fg, out dummy);
    uint me = GetCurrentThreadId();
    ShowWindow(h, 9);
    if (fgThread != me) AttachThreadInput(me, fgThread, true);
    BringWindowToTop(h);
    SetForegroundWindow(h);
    SetActiveWindow(h);
    if (fgThread != me) AttachThreadInput(me, fgThread, false);
  }
  static uint want; static List<string> acc;
  static bool Cb(IntPtr h, IntPtr l) {
    uint p; GetWindowThreadProcessId(h, out p);
    if (p == want && IsWindowVisible(h)) {
      var t = new StringBuilder(256); GetWindowText(h, t, 256);
      var c = new StringBuilder(256); GetClassName(h, c, 256);
      RECT r; GetWindowRect(h, out r);
      acc.Add("   [" + c.ToString() + "] '" + t.ToString() + "'  " + r.Left + "," + r.Top + "," + r.Right + "," + r.Bottom);
    }
    return true;
  }
  public static string[] ListWindows(uint pid) {
    want = pid; acc = new List<string>();
    EnumWindows(new EnumProc(Cb), IntPtr.Zero);
    return acc.ToArray();
  }
  // 下拉弹层：类名里带 "Popup"（Qt6 形如 Qt690QWindowPopupSaveBits）
  public static IntPtr FindPopup(uint pid) {
    want = pid; acc = new List<string>();
    popup = IntPtr.Zero;
    EnumWindows(new EnumProc(CbPopup), IntPtr.Zero);
    return popup;
  }
  static IntPtr popup;
  static bool CbPopup(IntPtr h, IntPtr l) {
    uint p; GetWindowThreadProcessId(h, out p);
    if (p == want && IsWindowVisible(h)) {
      var c = new StringBuilder(256); GetClassName(h, c, 256);
      if (c.ToString().IndexOf("Popup", StringComparison.Ordinal) >= 0) { popup = h; return false; }
    }
    return true;
  }
}
"@
[void][U32]::SetProcessDPIAware()

function Snap([IntPtr]$h, [string]$path) {
  $r = New-Object U32+RECT
  [void][U32]::GetWindowRect($h, [ref]$r)
  $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
  if ($w -le 0 -or $hh -le 0) { Write-Output "empty rect, skip $path"; return }
  $bmp = New-Object System.Drawing.Bitmap($w, $hh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][U32]::PrintWindow($h, $hdc, 2)
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  Write-Output "saved $path  ${w}x${hh}"
}

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds $Wait
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq 0) { throw "no main window" }
[void][U32]::ForceForeground($hwnd)
Start-Sleep -Milliseconds 700

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "window not found" }

# ⚠️ 四种模式都要试：可勾选按钮（侧栏导航）只有 TogglePattern，没有 InvokePattern。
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

if ($Nav -ne "") { Click-Name $Nav }
if ($Tab -ne "") { Click-Name $Tab }

# 同名元素可能既有卡片(Group)又有控件 —— 优先挑真正的 ComboBox
$c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $Combo)
$cands = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
$comboEl = $null
foreach ($e in $cands) {
  if ($e.Current.ControlType.ProgrammaticName -eq "ControlType.ComboBox") { $comboEl = $e; break }
}
if ($null -eq $comboEl) { $comboEl = $cands | Select-Object -First 1 }
if ($null -eq $comboEl) { throw "combo not found: $Combo" }
$cb = $comboEl.Current.BoundingRectangle
Write-Output ("combo rect " + $cb.Width + "x" + $cb.Height + " @ " + $cb.X + "," + $cb.Y)
# ⚠️ 点**右侧箭头**、不是控件中心：可编辑下拉框（QComboBox setEditable(true)）点中间只会
#    把光标放进输入框、**不会**展开弹层（实测点中心 → 弹层压根没出现，FindPopup 返回 0）。
#    箭头区在右边缘往里 ~15 逻辑像素内，两种下拉框都吃这一下。
[void][U32]::Click([int]($cb.X + $cb.Width - 18), [int]($cb.Y + $cb.Height / 2))
Start-Sleep -Milliseconds 900

if ($Item -ne "") {
  $ic = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $Item)
  $itemEl = $comboEl.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
  if ($null -eq $itemEl) { $itemEl = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic) }
  if ($null -eq $itemEl) { throw "item not found: $Item" }
  $ib = $itemEl.Current.BoundingRectangle
  Write-Output ("item rect " + $ib.Width + "x" + $ib.Height + " @ " + $ib.X + "," + $ib.Y)
  [void][U32]::Click([int]($ib.X + $ib.Width / 2), [int]($ib.Y + $ib.Height / 2))
  Start-Sleep -Seconds 2
}

# 有模态框就报出来（模态框/下拉弹层都是独立 HWND，主窗口的 PrintWindow 拍不到）
$extra = [U32]::ListWindows([uint32]$proc.Id)
if ($extra.Count -gt 1) {
  Write-Output "--- 进程里还有其它顶层窗口（可能是模态提示 / 下拉弹层）---"
  foreach ($line in $extra) { Write-Output $line }
}

if ($CapturePopup) {
  if ($PopupOut -eq "") { $PopupOut = [IO.Path]::Combine([IO.Path]::GetDirectoryName($Out), [IO.Path]::GetFileNameWithoutExtension($Out) + "_popup.png") }
  $ph = [U32]::FindPopup([uint32]$proc.Id)
  Write-Output ("popup hwnd = " + $ph)
  if ($ph -ne [IntPtr]::Zero) { Snap $ph $PopupOut }
  else { Write-Output "no popup window found (下拉没打开？)" }
} else {
  Snap $hwnd $Out
}
