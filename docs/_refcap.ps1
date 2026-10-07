param(
  [string]$Exe    = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Script = "C:\Users\rain\Documents\ImageTool\docs\_ref_cmds.txt",
  [string]$Dir    = "C:\Users\rain\Documents\ImageTool\docs",
  [string]$AppArgs = "",
  [switch]$NoLaunch,
  [int]$Wait      = 9
)
# 用「命令文件」驱动：对无 UIA 的 Delphi 程序做坐标点击 + 真实抓屏。
# 命令文件每行一条（# 开头为注释）：
#   shot <name.png>            抓整个虚拟屏到 <Dir>\<name.png>
#   click <x> <y>              左键单击（屏幕物理坐标）
#   dclick <x> <y>             双击
#   key <TEXT>                 发送按键，如 {ESC} / {ENTER} / {DOWN}
#   move <x> <y>               移动鼠标
#   wait <ms>                  等待
#   rect <x> <y> <w> <h>       把主窗口移到该位置并调整大小
#   active                     把主窗口置前
$ErrorActionPreference = "Stop"
$log = Join-Path $Dir "_refcap.log"
if (Test-Path $log) { Remove-Item $log -Force }
function L($m) { $m | Out-File -Append -Encoding utf8 $log }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32rc {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool repaint);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
"@
[void][W32rc]::SetProcessDPIAware()

if (-not $NoLaunch) {
  Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 900
}
$exeDir = Split-Path -Parent $Exe
if ($NoLaunch) {
  $p0 = Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($null -eq $p0) { L "no running AndreaMosaic"; exit 1 }
  $proc = $p0
  Start-Sleep -Milliseconds 300
} elseif ($AppArgs -ne "") {
  $proc = Start-Process -FilePath $Exe -ArgumentList $AppArgs -WorkingDirectory $exeDir -PassThru
} else {
  $proc = Start-Process -FilePath $Exe -WorkingDirectory $exeDir -PassThru
}
L ("pid=" + $proc.Id)
Start-Sleep -Seconds $Wait
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hMain = [IntPtr]$proc.MainWindowHandle
L ("main hwnd=" + $hMain)

function Shot($name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
  $g.Dispose()
  $p = Join-Path $Dir $name
  $bmp.Save($p, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  L "shot $p"
}
function ClickAt($x, $y) {
  [void][W32rc]::SetCursorPos($x, $y)
  Start-Sleep -Milliseconds 120
  [W32rc]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)   # LEFTDOWN
  Start-Sleep -Milliseconds 60
  [W32rc]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)   # LEFTUP
}

$cmds = Get-Content -Encoding UTF8 $Script
foreach ($line in $cmds) {
  $t = $line.Trim()
  if ($t -eq "" -or $t.StartsWith("#")) { continue }
  $a = $t -split '\s+'
  switch ($a[0]) {
    "shot"   { Shot $a[1] }
    "wait"   { Start-Sleep -Milliseconds ([int]$a[1]) }
    "rect"   { [void][W32rc]::MoveWindow($hMain, [int]$a[1], [int]$a[2], [int]$a[3], [int]$a[4], $true); Start-Sleep -Milliseconds 500 }
    "active" { [void][W32rc]::ShowWindow($hMain, 9); [void][W32rc]::SetForegroundWindow($hMain); Start-Sleep -Milliseconds 500 }
    "move"   { [void][W32rc]::SetCursorPos([int]$a[1], [int]$a[2]) }
    "click"  { ClickAt ([int]$a[1]) ([int]$a[2]); Start-Sleep -Milliseconds 600 }
    "dclick" { ClickAt ([int]$a[1]) ([int]$a[2]); Start-Sleep -Milliseconds 80; ClickAt ([int]$a[1]) ([int]$a[2]); Start-Sleep -Milliseconds 600 }
    "key"    { [System.Windows.Forms.SendKeys]::SendWait($a[1]); Start-Sleep -Milliseconds 400 }
    default  { L ("unknown: " + $t) }
  }
  L ("ok: " + $t)
}
L "done"
