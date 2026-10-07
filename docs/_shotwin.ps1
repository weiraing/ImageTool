param(
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\_shot.png",
  [string]$Nav = "",
  [int]$Wait = 6
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32b {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W32b]::SetProcessDPIAware()

$log = New-Object System.Collections.ArrayList
function L($m) { [void]$log.Add($m) }

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds $Wait

try {
  $hwnd = [IntPtr]::Zero
  for ($i = 0; $i -lt 40; $i++) {
    $proc.Refresh()
    if ($proc.HasExited) { throw "ImageTool exited early" }
    if ($proc.MainWindowHandle -ne 0) { $hwnd = $proc.MainWindowHandle; break }
    Start-Sleep -Milliseconds 400
  }
  if ($hwnd -eq [IntPtr]::Zero) { throw "no main window" }
  L ("hwnd=$hwnd visible=$([W32b]::IsWindowVisible($hwnd)) iconic=$([W32b]::IsIconic($hwnd))")

  [void][W32b]::ShowWindow($hwnd, 9)      # SW_RESTORE
  [void][W32b]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 900

  if ($Nav -ne "") {
    $root = [System.Windows.Automation.AutomationElement]::RootElement
    $pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
    $win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
    if ($null -eq $win) { throw "window element not found" }
    $nameCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $Nav)
    $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $nameCond)
    if ($null -eq $el) { throw "control not found: $Nav" }
    $p = $null
    if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
    Start-Sleep -Seconds 2
  }

  # GetWindowRect 有时在窗口刚恢复时返回全 0 → 重试几次
  $r = New-Object W32b+RECT
  $rw = 0; $rh = 0
  for ($i = 0; $i -lt 20; $i++) {
    [void][W32b]::GetWindowRect($hwnd, [ref]$r)
    $rw = $r.Right - $r.Left
    $rh = $r.Bottom - $r.Top
    if ($rw -gt 100 -and $rh -gt 100) { break }
    Start-Sleep -Milliseconds 300
  }
  L ("rect=$($r.Left),$($r.Top) ${rw}x${rh}")
  if ($rw -le 100 -or $rh -le 100) { throw "bad window rect ${rw}x${rh}" }

  $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  $ok = [W32b]::PrintWindow($hwnd, $hdc, 2)
  $g.ReleaseHdc($hdc)
  $g.Dispose()
  L ("printwindow=$ok")
  $bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  L "saved $Out"
} catch {
  L ("ERR " + $_.Exception.Message)
} finally {
  [System.IO.File]::WriteAllLines($Out + ".log", [string[]]$log)
}
