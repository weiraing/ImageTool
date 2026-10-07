param(
  [string]$Base = "C:\Users\rain\Documents\ImageTool\docs\"
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class OW32 {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][OW32]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800

$src = "C:\Users\rain\Documents\ImageTool\docs\_ovtest"
$files = @(Get-ChildItem -LiteralPath $src -File | ForEach-Object { $_.FullName })
$proc = Start-Process -FilePath $exe -ArgumentList $files -PassThru
Start-Sleep -Seconds 7

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 30; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { throw "ImageTool exited early" }
  if ($proc.MainWindowHandle -ne 0) { $hwnd = $proc.MainWindowHandle; break }
  Start-Sleep -Milliseconds 400
}
if ($hwnd -eq [IntPtr]::Zero) { throw "no main window" }
[void][OW32]::ShowWindow($hwnd, 9)
[void][OW32]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 800

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition(
  [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "window element not found" }

function ClickByName([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "control not found: $name" }
  $pat = $null; $tg = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) {
    $pat.Invoke()
  } elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tg)) {
    $tg.Toggle()
  } else { throw "no invokable pattern: $name" }
  Start-Sleep -Seconds 2
}

function Shot([string]$file) {
  $r = New-Object OW32+RECT
  [void][OW32]::GetWindowRect($hwnd, [ref]$r)
  $rw = $r.Right - $r.Left
  $rh = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][OW32]::PrintWindow($hwnd, $hdc, 2)
  $g.ReleaseHdc($hdc)
  $g.Dispose()
  $bmp.Save($Base + $file, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  Write-Output ("saved " + $file + " " + $rw + "x" + $rh)
}

ClickByName "马赛克拼图"
Shot "ov_on1.png"

ClickByName "网格"        # 关
Shot "ov_off.png"

ClickByName "网格"        # 再开
Shot "ov_on2.png"

Write-Output "done"
