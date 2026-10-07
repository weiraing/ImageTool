# 验证「删除预设」对出厂预设的拦截：选中一个出厂预设 → 点删除 → 应弹出信息框
# （标题「删除参数预设」），而不是删文件。
#
#   & docs\_presetdel.ps1 *>&1 | Out-File -Encoding utf8 docs\_presetdel.log
param(
  [string]$OutDir = "C:\Users\rain\Documents\ImageTool\docs",
  [int]$Wait = 6
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class D32 {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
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
  static uint want; static List<string> acc;
  static bool Cb(IntPtr h, IntPtr l) {
    uint p; GetWindowThreadProcessId(h, out p);
    if (p == want && IsWindowVisible(h)) {
      var t = new StringBuilder(256); GetWindowText(h, t, 256);
      var c = new StringBuilder(256); GetClassName(h, c, 256);
      acc.Add("   [" + c.ToString() + "] '" + t.ToString() + "'");
    }
    return true;
  }
  public static string[] ListWindows(uint pid) {
    want = pid; acc = new List<string>();
    EnumWindows(new EnumProc(Cb), IntPtr.Zero);
    return acc.ToArray();
  }
  static IntPtr modal;
  static bool CbModal(IntPtr h, IntPtr l) {
    uint p; GetWindowThreadProcessId(h, out p);
    if (p == want && IsWindowVisible(h)) {
      var c = new StringBuilder(256); GetClassName(h, c, 256);
      if (c.ToString().StartsWith("Qt") && c.ToString().IndexOf("QWindowPopup") < 0) { modal = h; return false; }
    }
    return true;
  }
  public static IntPtr FindModal(uint pid) {
    want = pid; modal = IntPtr.Zero;
    EnumWindows(new EnumProc(CbModal), IntPtr.Zero);
    return modal;
  }
}
"@
[void][D32]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds $Wait
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq 0) { throw "no main window" }
[void][D32]::ForceForeground($hwnd)
Start-Sleep -Milliseconds 700

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)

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

$c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "参数预设")
$cands = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
$comboEl = $null
foreach ($e in $cands) {
  if ($e.Current.ControlType.ProgrammaticName -eq "ControlType.ComboBox") { $comboEl = $e; break }
}
if ($null -eq $comboEl) { throw "combo not found" }
$cb = $comboEl.Current.BoundingRectangle

# 选中出厂预设「横版」
[void][D32]::Click([int]($cb.X + $cb.Width - 18), [int]($cb.Y + $cb.Height / 2))
Start-Sleep -Milliseconds 900
$ic = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "横版")
$itemEl = $comboEl.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
if ($null -eq $itemEl) { throw "item 横版 not found" }
$ib = $itemEl.Current.BoundingRectangle
[void][D32]::Click([int]($ib.X + $ib.Width / 2), [int]($ib.Y + $ib.Height / 2))
Start-Sleep -Milliseconds 800
Write-Output ("combo now = '" + $comboEl.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).Current.Value + "'")

Click-Name "删除预设"
Start-Sleep -Milliseconds 1200

Write-Output "--- 进程里的顶层窗口 ---"
foreach ($line in [D32]::ListWindows([uint32]$proc.Id)) { Write-Output $line }

# 找到那个模态信息框，把文案读出来，再拍一张
$modal = [D32]::FindModal([uint32]$proc.Id)
Write-Output ("modal hwnd = " + $modal)
if ($modal -ne [IntPtr]::Zero) {
  $r = New-Object D32+RECT
  [void][D32]::GetWindowRect($modal, [ref]$r)
  $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($w, $hh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][D32]::PrintWindow($modal, $hdc, 2)
  $g.ReleaseHdc($hdc); $g.Dispose()
  $p2 = Join-Path $OutDir "preset_del_refuse.png"
  $bmp.Save($p2, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  Write-Output ("saved " + $p2 + "  ${w}x${hh}")
  # 读对话框里的文字
  $mEl = [System.Windows.Automation.AutomationElement]::FromHandle($modal)
  if ($null -ne $mEl) {
    $texts = $mEl.FindAll([System.Windows.Automation.TreeScope]::Descendants,
                          (New-Object System.Windows.Automation.PropertyCondition(
                             [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
                             [System.Windows.Automation.ControlType]::Text)))
    foreach ($t in $texts) { Write-Output ("  TEXT: " + $t.Current.Name) }
    # 点掉「确定」
    $okCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "确定")
    $ok = $mEl.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $okCond)
    if ($null -ne $ok) {
      $pi = $null
      if ($ok.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pi)) { $pi.Invoke() }
      Write-Output "clicked 确定"
    }
  }
} else {
  Write-Output "!! 没有弹窗 —— 出厂预设被直接删掉了？"
}

Start-Sleep -Seconds 1
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Write-Output "done"
