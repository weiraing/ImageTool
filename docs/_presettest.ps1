param([string]$Out = "C:\Users\rain\Documents\ImageTool\docs\p31_preset.png")
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W32m {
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
[void][W32m]::SetProcessDPIAware()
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
function Invoke-InBackground([int]$procId, [string]$name) {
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
  $h = $ps.BeginInvoke()
  return @{ ps = $ps; rs = $rs }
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
$c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "马赛克拼图")
$el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
$pat = $null
if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) { $pat.Invoke() }
Start-Sleep -Seconds 2
# 切到「参数预设」Tab
$c2 = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "参数预设")
$tabs = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c2)
foreach ($t in $tabs) {
  if ($t.Current.ControlType -eq [System.Windows.Automation.ControlType]::TabItem) {
    $sp = $null
    if ($t.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sp)) { $sp.Select() }
    break
  }
}
Start-Sleep -Seconds 1
$job = Invoke-InBackground $proc.Id "保存预设"
Start-Sleep -Seconds 3
$dlg = [W32m]::FindByTitle([uint32]$proc.Id, "保存参数预设")
Write-Output ("dialog hwnd = " + $dlg)
if ($dlg -ne [IntPtr]::Zero) {
  $r = New-Object W32m+RECT
  [void][W32m]::GetWindowRect($dlg, [ref]$r)
  $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($w, $hh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][W32m]::PrintWindow($dlg, $hdc, 2)
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  Write-Output "saved $Out"
  $re = [System.Windows.Automation.AutomationElement]::FromHandle($dlg)
  $editCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Edit)
  $edit = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $editCond)
  if ($null -ne $edit) {
    $vp = $null
    if ($edit.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
      $vp.SetValue("测试预设A")
      Write-Output "set value ok"
    }
  } else { Write-Output "edit not found" }
  Start-Sleep -Milliseconds 500
  $okCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "OK")
  $ok = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $okCond)
  if ($null -eq $ok) { $ok = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants, (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "确定"))) }
  if ($null -ne $ok) {
    $p2 = $null
    if ($ok.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p2)) { $p2.Invoke() }
    Write-Output "clicked OK"
  } else { Write-Output "OK not found" }
} else { Write-Output "dialog not found" }
Start-Sleep -Seconds 2
try { $job.ps.Stop() } catch {}
try { $job.rs.Close() } catch {}
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
