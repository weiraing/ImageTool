param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\_refcombo.txt"
)
# 直接读 AndreaMosaic（Delphi VCL）里每个 ComboBox 的条目：
#   EnumChildWindows 找 class=ComboBox → CB_GETCOUNT / CB_GETLBTEXT。
# 比「点开下拉再截图」确定得多，也不需要标定坐标。
$ErrorActionPreference = "Continue"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $Out }
function L($m) { $lines.Add($m); Flush }

try {
  Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32c {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool rp);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }

  public static List<IntPtr> Find(IntPtr root, string cls) {
    List<IntPtr> found = new List<IntPtr>();
    EnumChildWindows(root, delegate(IntPtr h, IntPtr l) {
      StringBuilder sb = new StringBuilder(256);
      GetClassName(h, sb, 256);
      if (sb.ToString() == cls) found.Add(h);
      return true;
    }, IntPtr.Zero);
    return found;
  }
  public static string Text(IntPtr h) {
    // GetWindowText 已由系统按 Unicode 编码，直接用
    StringBuilder sb = new StringBuilder(1024);
    GetWindowText(h, sb, 1024);
    return sb.ToString();
  }
  public static string ComboText(IntPtr h) { return ComboItem(h, ComboSel(h)); }
  public static int ComboCount(IntPtr h) { return (int)SendMessage(h, 0x0146, IntPtr.Zero, IntPtr.Zero); }
  public static int ComboSel(IntPtr h)   { return (int)SendMessage(h, 0x0147, IntPtr.Zero, IntPtr.Zero); }
  // Delphi VCL 把条目存成 ANSI(GBK)；用 PtrToStringUni 读会整片乱码，必须按 936 解。
  static System.Text.Encoding Gbk = System.Text.Encoding.GetEncoding(936);
  public static string ComboItem(IntPtr h, int i) {
    IntPtr buf = Marshal.AllocHGlobal(2048);
    try {
      for (int k = 0; k < 2048; k++) Marshal.WriteByte(buf, k, 0);
      SendMessage(h, 0x0148, (IntPtr)i, buf);   // CB_GETLBTEXT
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

[void][W32c]::SetProcessDPIAware()
Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900

$proc = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru
L ("pid=" + $proc.Id)
for ($i = 0; $i -lt 40; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { L "exited early"; break }
  if ($proc.MainWindowHandle -ne 0) { break }
  Start-Sleep -Milliseconds 400
}
if ($proc.HasExited) { Flush; exit 1 }
$hwnd = $proc.MainWindowHandle
L ("hwnd=" + $hwnd)
[void][W32c]::ShowWindow($hwnd, 9)
[void][W32c]::MoveWindow($hwnd, 0, 0, 1400, 1000, $true)
[void][W32c]::SetForegroundWindow($hwnd)
Start-Sleep -Seconds 3

$combos = [W32c]::Find($hwnd, "ComboBox")
L ("combo count = " + $combos.Count)
$idx = 0
foreach ($c in $combos) {
  $r = New-Object W32c+RECT
  [void][W32c]::GetWindowRect($c, [ref]$r)
  $n = [W32c]::ComboCount($c)
  $s = [W32c]::ComboSel($c)
  $cur = ""
  if ($n -gt 0 -and $s -ge 0) { $cur = [W32c]::ComboItem($c, $s) }
  L ("--- combo#$idx  rect=($($r.Left),$($r.Top))-$($r.Right),$($r.Bottom)  n=$n sel=$s cur='$cur'")
  for ($i = 0; $i -lt $n; $i++) {
    L ("      [" + $i + "] " + [W32c]::ComboItem($c, $i))
  }
  $idx++
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
L "done"
