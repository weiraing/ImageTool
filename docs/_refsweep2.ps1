param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Img = "C:\Users\rain\Documents\ImageTool\docs\_gridtest\0_src.png",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [string]$From = "0",
  [string]$To = "20"
)
# 逐样式采集原版排布。
#   关键：CB_SETCURSEL 只改显示、不会走 VCL 的 OnChange（预览不重画），
#   所以这里给「样式」下拉发真正的键盘消息（VK_UP 归零 + VK_DOWN 逐项推进）。
#   每换一个样式截一张整窗图，信息面板的文字一并留在图里。
$ErrorActionPreference = "Continue"
$out = Join-Path $Dir "_refsweep2.txt"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $out }
function L($m) { $lines.Add($m); Flush }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32k {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool rp);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("kernel32.dll")] static extern IntPtr GlobalAlloc(uint flags, UIntPtr bytes);
  [DllImport("kernel32.dll")] static extern IntPtr GlobalLock(IntPtr h);
  [DllImport("kernel32.dll")] static extern bool GlobalUnlock(IntPtr h);
  public struct RECT { public int Left, Top, Right, Bottom; }

  static Encoding Gbk = Encoding.GetEncoding(936);
  public static List<IntPtr> Kids(IntPtr root) {
    List<IntPtr> f = new List<IntPtr>();
    EnumChildWindows(root, delegate(IntPtr h, IntPtr l) { f.Add(h); return true; }, IntPtr.Zero);
    return f;
  }
  public static string Cls(IntPtr h) { StringBuilder sb = new StringBuilder(256); GetClassName(h, sb, 256); return sb.ToString(); }
  public static string Txt(IntPtr h) {
    StringBuilder sb = new StringBuilder(2048); GetWindowText(h, sb, 2048);
    if (sb.Length > 0) return sb.ToString();
    int n = (int)SendMessage(h, 0x000D, (IntPtr)2048, IntPtr.Zero);
    if (n <= 0) return "";
    IntPtr buf = Marshal.AllocHGlobal(n + 2);
    try {
      SendMessageA(h, 0x000D, (IntPtr)(n + 1), buf);
      byte[] raw = new byte[n]; Marshal.Copy(buf, raw, 0, n);
      return Gbk.GetString(raw);
    } finally { Marshal.FreeHGlobal(buf); }
  }
  [DllImport("user32.dll", CharSet=CharSet.Ansi)] static extern IntPtr SendMessageA(IntPtr h, uint m, IntPtr w, IntPtr l);
  public static int ComboCount(IntPtr h) { return (int)SendMessage(h, 0x0146, IntPtr.Zero, IntPtr.Zero); }
  public static int ComboSel(IntPtr h)   { return (int)SendMessage(h, 0x0147, IntPtr.Zero, IntPtr.Zero); }
  public static string ComboItem(IntPtr h, int i) {
    IntPtr buf = Marshal.AllocHGlobal(2048);
    try {
      for (int k = 0; k < 2048; k++) Marshal.WriteByte(buf, k, 0);
      SendMessage(h, 0x0148, (IntPtr)i, buf);
      int len = 0; while (len < 2048 && Marshal.ReadByte(buf, len) != 0) len++;
      byte[] raw = new byte[len]; Marshal.Copy(buf, raw, 0, len);
      return Gbk.GetString(raw);
    } finally { Marshal.FreeHGlobal(buf); }
  }
  // 真键盘：WM_KEYDOWN/WM_KEYUP + 扫描码，VCL 会据此触发 OnChange 并重画预览
  [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint vk, uint mapType);
  public static void Key(IntPtr h, int vk) {
    uint scan = MapVirtualKey((uint)vk, 0);
    IntPtr kd = (IntPtr)(int)(1 | ((int)scan << 16));                                   // 重复计数=1 + 扫描码
    IntPtr ku = (IntPtr)(int)(1 | ((int)scan << 16) | unchecked((int)0xC0000000));      // 之前的键已抬起 + 转换标志
    SendMessage(h, 0x0100, (IntPtr)vk, kd);                                              // WM_KEYDOWN
    SendMessage(h, 0x0101, (IntPtr)vk, ku);                                              // WM_KEYUP
  }
  public static bool DropFile(IntPtr hwnd, string file) {
    byte[] name = Encoding.Unicode.GetBytes(file + "\0\0");
    int size = 20 + name.Length;
    IntPtr h = GlobalAlloc(0x0042, (UIntPtr)size);
    if (h == IntPtr.Zero) return false;
    IntPtr p = GlobalLock(h);
    Marshal.WriteInt32(p, 0, 20); Marshal.WriteInt32(p, 4, 0); Marshal.WriteInt32(p, 8, 0);
    Marshal.WriteInt32(p, 12, 0); Marshal.WriteInt32(p, 16, 1);
    Marshal.Copy(name, 0, (IntPtr)(p.ToInt64() + 20), name.Length);
    GlobalUnlock(h);
    return PostMessage(hwnd, 0x0233, h, IntPtr.Zero);
  }
}
"@ -ErrorAction Stop
[void][W32k]::SetProcessDPIAware()

function Shot($name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
  $g.Dispose()
  $bmp.Save((Join-Path $Dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900
$proc = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru
L ("pid=" + $proc.Id)
for ($i = 0; $i -lt 40; $i++) {
  $proc.Refresh()
  if ($proc.MainWindowHandle -ne 0) { break }
  Start-Sleep -Milliseconds 400
}
$hMain = [IntPtr]$proc.MainWindowHandle
[void][W32k]::ShowWindow($hMain, 9)
[void][W32k]::MoveWindow($hMain, 0, 0, 1400, 1000, $true)
[void][W32k]::SetForegroundWindow($hMain)
Start-Sleep -Seconds 3

$kids = [W32k]::Kids($hMain)
$pattern = [IntPtr]::Zero
foreach ($k in $kids) {
  if ([W32k]::Cls($k) -ne "ComboBox") { continue }
  $n = [W32k]::ComboCount($k)
  if ($n -ge 30 -and $n -lt 40 -and ([W32k]::ComboItem($k, 0) -match "横版")) { $pattern = $k }
}
if ($pattern -eq [IntPtr]::Zero) { L "NO PATTERN COMBO"; exit 1 }
L ("pattern combo n=" + [W32k]::ComboCount($pattern) + " sel=" + [W32k]::ComboSel($pattern))

# 控件全量转储一次，确认「马赛克图信息」的数值是不是窗口文字
foreach ($k in $kids) {
  $t = [W32k]::Txt($k)
  if ($t -ne "") {
    $r = New-Object W32k+RECT
    [void][W32k]::GetWindowRect($k, [ref]$r)
    L ("CHILD " + [W32k]::Cls($k) + " id=" + [W32k]::GetDlgCtrlID($k) + " (" + $r.Left + "," + $r.Top + "-" + $r.Right + "," + $r.Bottom + ") | " + ($t -replace "`r|`n", " // "))
  }
}

L ("drop=" + [W32k]::DropFile($hMain, $Img))
Start-Sleep -Seconds 7
Shot "ref_base.png"
L ("after drop sel=" + [W32k]::ComboSel($pattern))

# 先一路 VK_UP 压到 0，再逐项 VK_DOWN
[void][W32k]::SetForegroundWindow($hMain)
Start-Sleep -Milliseconds 400
for ($i = 0; $i -lt 40; $i++) { [W32k]::Key($pattern, 0x26); Start-Sleep -Milliseconds 45 }  # VK_UP
L ("after UP clamp sel=" + [W32k]::ComboSel($pattern))

$lo = [int]$From
$hi = [int]$To
for ($target = 0; $target -le $hi; $target++) {
  $cur = [W32k]::ComboSel($pattern)
  $guard = 0
  while ($cur -lt $target -and $guard -lt 40) {
    [W32k]::Key($pattern, 0x28)      # VK_DOWN
    Start-Sleep -Milliseconds 120
    $cur = [W32k]::ComboSel($pattern)
    $guard++
  }
  Start-Sleep -Milliseconds 1500
  $name = [W32k]::ComboItem($pattern, $cur)
  if ($target -ge $lo) {
    L ("SHOT [" + $cur + "] " + $name)
    Shot ("ref_v" + $cur + ".png")
  }
}
L "done"
