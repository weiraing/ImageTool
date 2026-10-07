# 点一个会弹出模态框的按钮，往模态框的输入框里填值，再点确定，最后截图。
#
#   docs/uidialog.ps1 -Nav 手写模拟 -Tab 参数预设 -Button 另存为预设 -DialogTitle 另存为预设 -Field 我的预设
#
# 关键点：模态框会阻塞调用线程，所以「点按钮」必须放在**后台 runspace**（STA）里执行，
# 主线程才能继续去找对话框、填值、点确定。
#
# 前提：本文件必须存成 UTF-8 with BOM（PS 5.1 否则按 GBK 解码中文参数）。
param(
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\shot.png",
  [string]$Nav = "",
  [string]$Tab = "",
  [string]$Button = "",
  [string]$DialogTitle = "",
  [string]$Field = "",
  [string]$OkButton = "OK",
  [int]$Wait = 5
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class D32 {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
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
[void][D32]::SetProcessDPIAware()

# 在后台 STA runspace 里按 UIA 名字点一个控件（模态框会阻塞，必须后台）
function Start-BackgroundClick([int]$procId, [string]$name) {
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
  }).AddArgument([int]$procId).AddArgument($name)
  [void]$ps.BeginInvoke()
  return @{ ps = $ps; rs = $rs }
}

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds $Wait
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq 0) { throw "no main window" }
[void][D32]::ShowWindow($hwnd, 9)
[void][D32]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 700

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "window not found" }

function Click-Name([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "not found: $name" }
  $p = $null; $s = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) { $s.Select() }
  Start-Sleep -Seconds 2
}

if ($Nav -ne "") { Click-Name $Nav }
if ($Tab -ne "") { Click-Name $Tab }

$bg = Start-BackgroundClick $proc.Id $Button
Start-Sleep -Seconds 2

$dlg = [D32]::FindByTitle([uint32]$proc.Id, $DialogTitle)
Write-Output ("dialog hwnd = " + $dlg)
if ($dlg -eq [IntPtr]::Zero) { throw "dialog not found: $DialogTitle" }
$re = [System.Windows.Automation.AutomationElement]::FromHandle($dlg)
foreach ($d in $re.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)) {
  if ($d.Current.Name -ne "") { Write-Output ("   [" + $d.Current.ControlType.ProgrammaticName + "] '" + $d.Current.Name + "'") }
}

if ($Field -ne "") {
  $ec = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Edit)
  $edit = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ec)
  if ($null -eq $edit) { throw "edit not found in dialog" }
  $vp = $null
  if ($edit.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
    $vp.SetValue($Field)
    Write-Output "typed: $Field"
  } else { Write-Output "ValuePattern not supported on edit" }
  Start-Sleep -Milliseconds 500
}

$okCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $OkButton)
$ok = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $okCond)
if ($null -eq $ok) { throw "OK button not found: $OkButton" }
$op = $null
if ($ok.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$op)) { $op.Invoke() }
Write-Output "clicked $OkButton"
Start-Sleep -Seconds 2

$r = New-Object D32+RECT
[void][D32]::GetWindowRect($hwnd, [ref]$r)
$w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap($w, $hh)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[void][D32]::PrintWindow($hwnd, $hdc, 2)
$g.ReleaseHdc($hdc); $g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
Write-Output "saved $Out  ${w}x${hh}"
try { $bg.ps.Stop(); $bg.rs.Close() } catch {}
