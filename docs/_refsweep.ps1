param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Img = "C:\Users\rain\Documents\ImageTool\docs\_gridtest\0_src.png",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [string]$Patterns = "0,2,4,5,6,7,8,9,11,15,17",
  [int]$TilePx = 90
)
# 逐样式采集原版排布：CB_SETCURSEL + WM_COMMAND(CBN_SELENDOK) 改「样式」下拉，
# 读「马赛克图信息」标签，再把窗口区域截屏。不需要坐标点击下拉列表。
$ErrorActionPreference = "Continue"
$out = Join-Path $Dir "_refsweep.txt"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $out }
function L($m) { $lines.Add($m); Flush }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32s {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool rp);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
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
  public static string Cls(IntPtr h) {
    StringBuilder sb = new StringBuilder(256); GetClassName(h, sb, 256); return sb.ToString();
  }
  public static string Txt(IntPtr h) {
    StringBuilder sb = new StringBuilder(2048); GetWindowText(h, sb, 2048);
    string s = sb.ToString();
    if (s.Length > 0) return s;
    // 非 Unicode 的 VCL 控件：按 GBK 取 ANSI 文本
    int n = (int)SendMessage(h, 0x000D, (IntPtr)2048, IntPtr.Zero);   // WM_GETTEXTLENGTH
    if (n <= 0) return "";
    IntPtr buf = Marshal.AllocHGlobal(n + 2);
    try {
      SendMessageA(h, 0x000D, (IntPtr)(n + 1), buf);
      byte[] raw = new byte[n];
      Marshal.Copy(buf, raw, 0, n);
      return Gbk.GetString(raw);
    } finally { Marshal.FreeHGlobal(buf); }
  }
  [DllImport("user32.dll", CharSet=CharSet.Ansi)] static extern IntPtr SendMessageA(IntPtr h, uint m, IntPtr w, IntPtr l);
  public static int ComboCount(IntPtr h) { return (int)SendMessage(h, 0x0146, IntPtr.Zero, IntPtr.Zero); }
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
  public static int ComboSel(IntPtr h)   { return (int)SendMessage(h, 0x0147, IntPtr.Zero, IntPtr.Zero); }
  // 改选并通知父窗口（VCL 的 OnChange 走 WM_COMMAND/CBN_SELENDOK）
  public static int SelectCombo(IntPtr combo, int i) {
    SendMessage(combo, 0x014E, (IntPtr)i, IntPtr.Zero);               // CB_SETCURSEL
    IntPtr parent = GetParent(combo);
    int id = GetDlgCtrlID(combo);
    PostMessage(parent, 0x0111, (IntPtr)(1 << 16 | (ushort)id), combo); // WM_COMMAND, CBN_SELENDOK
    PostMessage(parent, 0x0111, (IntPtr)(7 << 16 | (ushort)id), combo); // CBN_SELCOK
    return ComboSel(combo);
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
[void][W32s]::SetProcessDPIAware()

function Shot($name, $r) {
  $bmp = New-Object System.Drawing.Bitmap(($r.Right - $r.Left), ($r.Bottom - $r.Top))
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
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
[void][W32s]::ShowWindow($hMain, 9)
[void][W32s]::MoveWindow($hMain, 0, 0, 1400, 1000, $true)
[void][W32s]::SetForegroundWindow($hMain)
Start-Sleep -Seconds 3

# ---- 先摸清控件树：样式下拉 + 信息面板标签 + 生成按钮 ----
$kids = [W32s]::Kids($hMain)
L ("children = " + $kids.Count)
$pattern = [IntPtr]::Zero
foreach ($k in $kids) {
  $cls = [W32s]::Cls($k)
  $t = [W32s]::Txt($k)
  $r = New-Object W32s+RECT
  [void][W32s]::GetWindowRect($k, [ref]$r)
  if ($cls -eq "ComboBox") {
    $n = [W32s]::ComboCount($k)
    if ($n -ge 30 -and $n -lt 40) {
      $first = [W32s]::ComboItem($k, 0)
      if ($first -match "横版") { $pattern = $k; L ("PATTERN combo hwnd=" + $k + " n=" + $n + " id=" + [W32s]::GetDlgCtrlID($k)) }
    }
  }
  if ($t -match "样式|合计|镶元|Create|Generate|马赛克") {
    L ("  txt  " + $cls + " id=" + [W32s]::GetDlgCtrlID($k) + " rect=(" + $r.Left + "," + $r.Top + ")-" + $r.Right + "," + $r.Bottom + " | " + ($t -replace "`r|`n", " / "))
  }
}
if ($pattern -eq [IntPtr]::Zero) { L "NO PATTERN COMBO -- abort"; exit 1 }

L ("drop=" + [W32s]::DropFile($hMain, $Img))
Start-Sleep -Seconds 6

foreach ($p in ($Patterns -split ",")) {
  $i = [int]$p
  $name = [W32s]::ComboItem($pattern, $i)
  [void][W32s]::SelectCombo($pattern, $i)
  Start-Sleep -Milliseconds 1200
  $lines.Add("=== pattern[$i] = " + $name)
  foreach ($k in $kids) {
    $t = [W32s]::Txt($k)
    if ($t -match "样式|合计|图片|像素|块") {
      $r = New-Object W32s+RECT
      [void][W32s]::GetWindowRect($k, [ref]$r)
      $lines.Add("   " + [W32s]::Cls($k) + " | " + ($t -replace "`r|`n", " // "))
    }
  }
  Flush
  $tag = "ref_p" + $i
  $rr = New-Object W32s+RECT
  [void][W32s]::GetWindowRect($hMain, [ref]$rr)
  Shot ($tag + ".png") $rr
}

L "done"
