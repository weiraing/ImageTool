param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs"
)
# 主窗 + 点扳手打开的「更多选项」窗，两个窗的 ComboBox 全 dump 出来。
# Delphi VCL 的条目是 ANSI(GBK)，必须按 936 解，否则整片乱码。
$Out = Join-Path $Dir "_refcombo2.txt"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $Out }
function L($m) { $lines.Add($m); Flush }

try {
  Add-Type -AssemblyName System.Windows.Forms, System.Drawing
  Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32o {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool rp);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  public struct RECT { public int Left, Top, Right, Bottom; }

  public static List<IntPtr> FindClass(IntPtr root, string cls) {
    List<IntPtr> found = new List<IntPtr>();
    EnumChildWindows(root, delegate(IntPtr h, IntPtr l) {
      StringBuilder sb = new StringBuilder(256);
      GetClassName(h, sb, 256);
      if (sb.ToString() == cls) found.Add(h);
      return true;
    }, IntPtr.Zero);
    return found;
  }
  public static List<IntPtr> TopLevel(uint pid) {
    List<IntPtr> found = new List<IntPtr>();
    EnumWindows(delegate(IntPtr h, IntPtr l) {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p == pid) found.Add(h);
      return true;
    }, IntPtr.Zero);
    return found;
  }
  public static string Text(IntPtr h) {
    StringBuilder sb = new StringBuilder(512); GetWindowText(h, sb, 512); return sb.ToString();
  }
  public static int Count(IntPtr h) { return (int)SendMessage(h, 0x0146, IntPtr.Zero, IntPtr.Zero); }
  public static int Sel(IntPtr h)   { return (int)SendMessage(h, 0x0147, IntPtr.Zero, IntPtr.Zero); }
  static Encoding Gbk = Encoding.GetEncoding(936);
  public static string Item(IntPtr h, int i) {
    IntPtr buf = Marshal.AllocHGlobal(2048);
    try {
      for (int k = 0; k < 2048; k++) Marshal.WriteByte(buf, k, 0);
      SendMessage(h, 0x0148, (IntPtr)i, buf);
      int len = 0;
      while (len < 2048 && Marshal.ReadByte(buf, len) != 0) len++;
      byte[] raw = new byte[len];
      Marshal.Copy(buf, raw, 0, len);
      return Gbk.GetString(raw);
    } finally { Marshal.FreeHGlobal(buf); }
  }
}
"@ -ErrorAction Stop
  L "addtype ok"
} catch { L ("ADDTYPE FAIL: " + $_.Exception.Message); exit 1 }

[void][W32o]::SetProcessDPIAware()
Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900

$proc = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru
for ($i = 0; $i -lt 40; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { break }
  if ($proc.MainWindowHandle -ne 0) { break }
  Start-Sleep -Milliseconds 400
}
if ($proc.HasExited) { L "exited early"; Flush; exit 1 }
$hwnd = $proc.MainWindowHandle
[void][W32o]::ShowWindow($hwnd, 9)
[void][W32o]::MoveWindow($hwnd, 0, 0, 1400, 1000, $true)
[void][W32o]::SetForegroundWindow($hwnd)
Start-Sleep -Seconds 3

function Shot($name) {
  $r = New-Object W32o+RECT
  [void][W32o]::GetWindowRect($hwnd, [ref]$r)
  $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($w, $h)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size($w, $h)))
  $g.Dispose()
  $bmp.Save((Join-Path $Dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose(); L "shot $name ($w x $h)"
}
Shot "_rc_main.png"

# 点右上角扳手（更多选项）：窗口外框在 (0,0)，扳手中心实测 (1290,93)
[void][W32o]::SetCursorPos(1290, 93); Start-Sleep -Milliseconds 200
[W32o]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 80
[W32o]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Seconds 3
Shot "_rc_opt.png"

$tops = [W32o]::TopLevel([uint32]$proc.Id)
L ("top-level windows = " + $tops.Count)
$wi = 0
foreach ($t in $tops) {
  $cls = New-Object System.Text.StringBuilder 256
  [void][W32o]::GetClassName($t, $cls, 256)
  $ttl = [W32o]::Text($t)
  $combos = [W32o]::FindClass($t, "ComboBox")
  L ("=== window#$wi class=$($cls.ToString()) title='$ttl' combos=" + $combos.Count)
  if ($combos.Count -gt 0) {
    $ci = 0
    foreach ($c in $combos) {
      $n = [W32o]::Count($c); $s = [W32o]::Sel($c)
      $cur = ""
      if ($n -gt 0 -and $s -ge 0) { $cur = [W32o]::Item($c, $s) }
      $r = New-Object W32o+RECT
      [void][W32o]::GetWindowRect($c, [ref]$r)
      L ("  --- c#$ci rect=($($r.Left),$($r.Top)) n=$n sel=$s cur='$cur'")
      for ($i = 0; $i -lt $n; $i++) { L ("        [$i] " + [W32o]::Item($c, $i)) }
      $ci++
    }
  }
  $wi++
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
L "done"
