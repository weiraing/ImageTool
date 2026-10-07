param(
  [string]$Files = "C:\Users\rain\Documents\ImageTool\docs\superres\testdata",
  [string]$Pick = "Lanczos"
)
$ErrorActionPreference = "Stop"
$out = New-Object System.Collections.Generic.List[string]
$log = "C:\Users\rain\Documents\ImageTool\docs\_algostate_log.txt"
$shot = "C:\Users\rain\Documents\ImageTool\docs\_algostate.png"

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W32A {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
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
    SetCursorPos(x, y);
    System.Threading.Thread.Sleep(150);
    mouse_event(LEFTDOWN, 0, 0, 0, IntPtr.Zero);
    System.Threading.Thread.Sleep(70);
    mouse_event(LEFTUP, 0, 0, 0, IntPtr.Zero);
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
  static IntPtr found; static uint want; static string title;
  static bool Cb(IntPtr h, IntPtr l) {
    uint p; GetWindowThreadProcessId(h, out p);
    if (p == want && IsWindowVisible(h)) {
      var sb = new StringBuilder(256); GetWindowText(h, sb, 256);
      if (sb.ToString() == title) { found = h; return false; }
    }
    return true;
  }
  public static IntPtr FindByTitle(uint pid, string t) {
    want = pid; title = t; found = IntPtr.Zero;
    EnumWindows(new EnumProc(Cb), IntPtr.Zero);
    return found;
  }
}
"@
[void][W32A]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$ini = "C:\Users\rain\Documents\ImageTool\build\config\compress.ini"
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
  [void][W32A]::ForceForeground($script:hwnd)
  Start-Sleep -Milliseconds 700
  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $script:proc.Id)
  $script:win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
  if ($null -eq $script:win) { throw "window element not found" }
}
function Find-Ctl([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $cands = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($cands.Count -eq 0) { throw "control not found: $name" }
  foreach ($e in $cands) { if ($e.Current.IsKeyboardFocusable) { return $e } }
  return $cands[0]
}
function Nav-To([string]$name) {
  $el = Find-Ctl $name
  $p = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  Start-Sleep -Seconds 2
}
function Get-Num([string]$name) {
  $el = Find-Ctl $name
  $rv = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) { return [int]$rv.Current.Value }
  throw "no range value on $name"
}
function Get-Range([string]$name) {
  $el = Find-Ctl $name
  $rv = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) {
    return ("[" + $rv.Current.Minimum + "~" + $rv.Current.Maximum + "] 值=" + $rv.Current.Value)
  }
  throw "no range value on $name"
}
function Get-Combo([string]$name) {
  $el = Find-Ctl $name
  $vp = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) { return $vp.Current.Value }
  return "(读不到值)"
}
# 下拉必须**鼠标点**：SelectionItemPattern.Select() 不会触发 Qt 的 currentIndexChanged
function Pick-Combo([string]$comboName, [string]$itemName) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $comboName)
  $cands = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
  $comboEl = $null
  foreach ($e in $cands) { if ($e.Current.ControlType.ProgrammaticName -eq "ControlType.ComboBox") { $comboEl = $e; break } }
  if ($null -eq $comboEl) { throw "combo not found: $comboName" }
  $cb = $comboEl.Current.BoundingRectangle
  [void][W32A]::Click([int]($cb.X + $cb.Width - 18), [int]($cb.Y + $cb.Height / 2))
  Start-Sleep -Milliseconds 900
  $ic = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $itemName)
  $itemEl = $comboEl.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
  if ($null -eq $itemEl) {
    $root = [System.Windows.Automation.AutomationElement]::RootElement
    $itemEl = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
  }
  if ($null -eq $itemEl) { throw "item not found: $itemName" }
  $ib = $itemEl.Current.BoundingRectangle
  $out.Add(("    点弹层项 '$itemName' @ " + [int]$ib.X + "," + [int]$ib.Y + " " + [int]$ib.Width + "x" + [int]$ib.Height))
  [void][W32A]::Click([int]($ib.X + $ib.Width / 2), [int]($ib.Y + $ib.Height / 2))
  Start-Sleep -Seconds 2
}
function IniText() {
  if (-not [System.IO.File]::Exists($ini)) { return "(无 ini)" }
  $t = [System.IO.File]::ReadAllText($ini) -replace "`r`n", " | "
  return ($t -replace "\s+", " ")
}
function Click-Reset() {
  $rs = [runspacefactory]::CreateRunspace(); $rs.ApartmentState = "STA"; $rs.Open()
  $ps = [powershell]::Create(); $ps.Runspace = $rs
  [void]$ps.AddScript({
    param($procId, $name)
    Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
    $root = [System.Windows.Automation.AutomationElement]::RootElement
    $pc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $procId)
    $c  = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
    foreach ($w in $root.FindAll([System.Windows.Automation.TreeScope]::Children, $pc)) {
      $el = $w.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
      if ($null -ne $el) {
        $p = $null
        if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
        return
      }
    }
  }).AddArgument([int]$script:proc.Id).AddArgument("参数重置")
  [void]$ps.BeginInvoke()
  Start-Sleep -Seconds 3
  $dlg = [W32A]::FindByTitle([uint32]$script:proc.Id, "参数重置")
  if ($dlg -eq [IntPtr]::Zero) { throw "重置确认框没出现" }
  $re = [System.Windows.Automation.AutomationElement]::FromHandle($dlg)
  $yes = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                       (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "Yes")))
  if ($null -eq $yes) {
    $yes = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                         (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "&Yes")))
  }
  if ($null -eq $yes) { throw "找不到 Yes 按钮" }
  $p2 = $null
  if ($yes.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p2)) { $p2.Invoke() }
  Start-Sleep -Seconds 2
  try { $ps.Stop() } catch {}
  try { $rs.Close() } catch {}
}

try {
  if ([System.IO.File]::Exists($ini)) { [System.IO.File]::Delete($ini) }

  # ---- A：出厂态：滑块量程 / 算法默认项 ----
  Start-App
  Nav-To "批量压缩"
  $out.Add("[A] 缩放滑块量程 " + (Get-Range "缩放比例") + "   期望 [20~200] 值=100")
  $out.Add("    缩放算法 " + (Get-Combo "缩放算法") + "   期望 自动（推荐）")
  $out.Add("    ini: " + (IniText))

  # ---- B：选 Lanczos → 读回 + ini ----
  Pick-Combo "缩放算法" $Pick
  $out.Add("[B] 选 $Pick 后 缩放算法=" + (Get-Combo "缩放算法") + "   期望 $Pick")
  Start-Sleep -Milliseconds 1200
  $out.Add("    ini: " + (IniText) + "   期望 scaleAlgo=3")

  # ---- C：重启后应恢复 ----
  Start-App
  Nav-To "批量压缩"
  Start-Sleep -Milliseconds 800
  $out.Add("[C] 重启后 缩放算法=" + (Get-Combo "缩放算法") + "   期望 $Pick")

  # ---- D：参数重置 → 回出厂 ----
  Click-Reset
  $out.Add("[D] 参数重置后 缩放算法=" + (Get-Combo "缩放算法") + "  比例=" + (Get-Num "缩放比例") + "   期望 自动（推荐） 100")
  Start-Sleep -Milliseconds 1200
  $out.Add("    ini: " + (IniText) + "   期望 scaleAlgo=0")

  $r = New-Object W32A+RECT
  [void][W32A]::GetWindowRect($script:hwnd, [ref]$r)
  $rw = $r.Right - $r.Left; $rh = $r.Bottom - $r.Top
  if ($rw -gt 100 -and $rh -gt 100) {
    $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [void][W32A]::PrintWindow($script:hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    $out.Add("shot $shot")
  }
} catch {
  $out.Add("EXCEPTION: " + $_.Exception.Message)
  $out.Add($_.ScriptStackTrace)
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  [System.IO.File]::WriteAllLines($log, $out, (New-Object Text.UTF8Encoding $false))
}
