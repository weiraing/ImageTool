param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Img = "C:\Users\rain\Documents\ImageTool\docs\_refsrc.jpg",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [string]$Probe = "",
  [switch]$Hover,
  [switch]$OptWrench,
  [string]$Neutral = "",
  [string]$Tag = "p"
)
# 用 WM_DROPFILES 把源图「拖」进 AndreaMosaic 主窗口（绕开它自绘的文件对话框）。
# 之后点右上角扳手（创建马赛克图 / 更多选项）并截屏。
$ErrorActionPreference = "Continue"
$log = Join-Path $Dir "_refdrop.log"
function L($m) { $m | Out-File -Append -Encoding utf8 $log }

try {
  Add-Type -AssemblyName System.Windows.Forms, System.Drawing
  Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W32drop {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool repaint);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("kernel32.dll")] static extern IntPtr GlobalAlloc(uint flags, UIntPtr bytes);
  [DllImport("kernel32.dll")] static extern IntPtr GlobalLock(IntPtr h);
  [DllImport("kernel32.dll")] static extern bool GlobalUnlock(IntPtr h);

  public static bool DropFile(IntPtr hwnd, string file) {
    byte[] name = Encoding.Unicode.GetBytes(file + "\0\0");
    int size = 20 + name.Length;
    IntPtr h = GlobalAlloc(0x0042, (UIntPtr)size);   // GHND
    if (h == IntPtr.Zero) return false;
    IntPtr p = GlobalLock(h);
    Marshal.WriteInt32(p, 0, 20);
    Marshal.WriteInt32(p, 4, 0);
    Marshal.WriteInt32(p, 8, 0);
    Marshal.WriteInt32(p, 12, 0);
    Marshal.WriteInt32(p, 16, 1);                    // fWide = TRUE
    Marshal.Copy(name, 0, (IntPtr)(p.ToInt64() + 20), name.Length);
    GlobalUnlock(h);
    return PostMessage(hwnd, 0x0233, h, IntPtr.Zero); // WM_DROPFILES
  }
}
"@ -ErrorAction Stop
} catch { L ("ADDTYPE FAIL: " + $_.Exception.Message); exit 1 }
[void][W32drop]::SetProcessDPIAware()

function Shot($name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
  $g.Dispose()
  $bmp.Save((Join-Path $Dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose(); L "shot $name"
}
function ClickAt($x, $y) {
  [void][W32drop]::SetCursorPos($x, $y); Start-Sleep -Milliseconds 130
  [W32drop]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 60
  [W32drop]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900
$exeDir = Split-Path -Parent $Exe
$proc = Start-Process -FilePath $Exe -WorkingDirectory $exeDir -PassThru
L ("pid=" + $proc.Id)
Start-Sleep -Seconds 9
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hMain = [IntPtr]$proc.MainWindowHandle
L ("main hwnd=" + $hMain)
[void][W32drop]::MoveWindow($hMain, 0, 0, 1400, 1000, $true)
Start-Sleep -Milliseconds 900
[void][W32drop]::ShowWindow($hMain, 9)
[void][W32drop]::SetForegroundWindow($hMain)
Start-Sleep -Milliseconds 700

L ("drop=" + [W32drop]::DropFile($hMain, $Img))
Start-Sleep -Seconds 5
Shot "ref_drop.png"
if ($OptWrench) {
  L "click wrench"
  ClickAt 1276 77
  Start-Sleep -Seconds 3
  Shot "ref_optwin.png"
}
if ($Probe -ne "") {
  $i = 0
  foreach ($pt in ($Probe -split ";")) {
    $pt = $pt.Trim()
    if ($pt -eq "") { continue }
    $i++
    $xy = $pt -split ","
    if ($Hover) {
      L ("hover " + $xy[0] + "," + $xy[1])
      [void][W32drop]::SetCursorPos(700, 400)   # 先移开，清掉旧 tooltip
      Start-Sleep -Milliseconds 1600
      [void][W32drop]::SetCursorPos([int]$xy[0], [int]$xy[1])
      Start-Sleep -Milliseconds 2400
    } else {
      L ("probe " + $xy[0] + "," + $xy[1])
      ClickAt ([int]$xy[0]) ([int]$xy[1])
      Start-Sleep -Milliseconds 1400
    }
    Shot ("ref_" + $Tag + $i + ".png")
    if ($Neutral -ne "") {
      $nv = $Neutral -split ","
      ClickAt ([int]$nv[0]) ([int]$nv[1])
      Start-Sleep -Milliseconds 700
    }
  }
}
L "done"
