param([string]$Nav = "批量压缩", [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\p31_dlg_pw.png")
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W32k {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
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
[void][W32k]::SetProcessDPIAware()
function Find-ByName([int]$procId, [string]$name) {
  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $pc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $procId)
  $c  = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  foreach ($w in $root.FindAll([System.Windows.Automation.TreeScope]::Children, $pc)) {
    $el = $w.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
    if ($null -ne $el) { return $el }
  }
  return $null
}
$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds 5
for ($i=0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
$c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $Nav)
$el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
$pat = $null
if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) { $pat.Invoke() }
Start-Sleep -Seconds 2
# 后台 runspace 里点「参数重置」：模态框会阻塞调用，所以放后台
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
}).AddArgument([int]$proc.Id).AddArgument("参数重置")
$h = $ps.BeginInvoke()
Start-Sleep -Seconds 3
$dlg = [W32k]::FindByTitle([uint32]$proc.Id, "参数重置")
Write-Output ("dialog hwnd = " + $dlg)
if ($dlg -ne [IntPtr]::Zero) {
  $r = New-Object W32k+RECT
  [void][W32k]::GetWindowRect($dlg, [ref]$r)
  $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
  Write-Output "rect ${w}x${hh}"
  $bmp = New-Object System.Drawing.Bitmap($w, $hh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][W32k]::PrintWindow($dlg, $hdc, 2)
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  Write-Output "saved $Out"
  $re = [System.Windows.Automation.AutomationElement]::FromHandle($dlg)
  foreach ($d in $re.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)) {
    if ($d.Current.Name -ne "") { Write-Output ("   [" + $d.Current.ControlType.ProgrammaticName + "] '" + $d.Current.Name + "'") }
  }
  $yes = Find-ByName $proc.Id "Yes"
  if ($null -eq $yes) { $yes = Find-ByName $proc.Id "&Yes" }
  if ($null -ne $yes) {
    $p2 = $null
    if ($yes.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p2)) { $p2.Invoke() }
    Write-Output "clicked Yes"
  }
} else { Write-Output "dialog not found" }
Start-Sleep -Seconds 1
try { $ps.Stop() } catch {}
try { $rs.Close() } catch {}
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
