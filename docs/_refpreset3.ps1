param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [string]$Settings = "C:\Users\rain\AppData\Roaming\AndreaMosaic\AndreaMosaic Standard\AndreaMosaicSettings12x9.txt",
  [int]$Dwell = 1500
)
# 逐个预设：启动 → 展开下拉 → 点第 k 项 → 截图 → **关掉程序**（退出时它会把当前参数
# 写进 AndreaMosaicSettings12x9.txt 的 [(Auto Save)] 段）→ 把那份文件另存一份。
# 这样每个预设拿到的是一整套**原版自己的键名与取值**，比逐控件读 UI 完整得多。
#
# ⚠️ 下拉项高 = (列表窗高 - 2) / 条目数。LB_GETITEMHEIGHT 对 ComboLBox 会返回 16 这种假值，
#    照它算 y 会把「竖版/花式/混合」全点成上一项（踩过）。点完必须回读 C#10 的 sel 校验。
$log = Join-Path $Dir "_refpreset3.txt"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $log }
function L($m) { $lines.Add([string]$m); Flush }

try {
  Add-Type -AssemblyName System.Windows.Forms, System.Drawing
  Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32r {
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
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  public struct RECT { public int Left, Top, Right, Bottom; }

  public static List<IntPtr> Kids(IntPtr root, string cls) {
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
  public static string Cls(IntPtr h) {
    StringBuilder sb = new StringBuilder(256); GetClassName(h, sb, 256); return sb.ToString();
  }
  public static int Count(IntPtr h) { return (int)SendMessage(h, 0x0146, IntPtr.Zero, IntPtr.Zero); }
  public static int Sel(IntPtr h)   { return (int)SendMessage(h, 0x0147, IntPtr.Zero, IntPtr.Zero); }
  public static int LbCount(IntPtr h) { return (int)SendMessage(h, 0x018B, IntPtr.Zero, IntPtr.Zero); }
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
  public static void Click(int x, int y) {
    SetCursorPos(x, y);
    System.Threading.Thread.Sleep(120);
    mouse_event(0x0002, 0, 0, 0, IntPtr.Zero);
    System.Threading.Thread.Sleep(60);
    mouse_event(0x0004, 0, 0, 0, IntPtr.Zero);
  }
}
"@ -ErrorAction Stop
  L "addtype ok"
} catch { L ("ADDTYPE FAIL: " + $_.Exception.Message); Flush; exit 1 }

[void][W32r]::SetProcessDPIAware()

function Wait-Exit($proc, $ms) {
  for ($i = 0; $i -lt ($ms / 200); $i++) {
    $proc.Refresh()
    if ($proc.HasExited) { return $true }
    Start-Sleep -Milliseconds 200
  }
  return $false
}

$presetNames = @()
for ($k = 0; $k -lt 9; $k++) {
  Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 900
  $proc = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru
  for ($i = 0; $i -lt 50; $i++) {
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ($proc.MainWindowHandle -ne 0) { break }
    Start-Sleep -Milliseconds 400
  }
  if ($proc.HasExited) { L "exited early at k=$k"; break }
  $hwnd = $proc.MainWindowHandle
  [void][W32r]::ShowWindow($hwnd, 9)
  [void][W32r]::MoveWindow($hwnd, 0, 0, 1400, 1000, $true)
  [void][W32r]::SetForegroundWindow($hwnd)
  Start-Sleep -Seconds 4

  $combos = [W32r]::Kids($hwnd, "ComboBox")
  $presetIdx = -1
  for ($i = 0; $i -lt $combos.Count; $i++) {
    $n = [W32r]::Count($combos[$i])
    for ($j = 0; $j -lt $n; $j++) {
      if ([W32r]::Item($combos[$i], $j) -like "*缺省设置*") { $presetIdx = $i; break }
    }
    if ($presetIdx -ge 0) { break }
  }
  if ($presetIdx -lt 0) { L "preset combo NOT FOUND"; break }
  $pc = $combos[$presetIdx]
  $pn = [W32r]::Count($pc)
  if ($presetNames.Count -eq 0) {
    for ($j = 0; $j -lt $pn; $j++) { $presetNames += [W32r]::Item($pc, $j) }
    L ("presets: " + ($presetNames -join ' | '))
  }
  $pr = New-Object W32r+RECT
  [void][W32r]::GetWindowRect($pc, [ref]$pr)

  # 展开下拉
  [void][W32r]::Click([int](($pr.Left + $pr.Right) / 2), [int](($pr.Top + $pr.Bottom) / 2))
  Start-Sleep -Milliseconds 800

  $lb = [IntPtr]::Zero
  foreach ($t in [W32r]::TopLevel([uint32]$proc.Id)) {
    if ([W32r]::Cls($t) -eq "ComboLBox" -and [W32r]::IsWindowVisible($t) -and [W32r]::LbCount($t) -eq $pn) { $lb = $t; break }
  }
  if ($lb -eq [IntPtr]::Zero) { L ("k=$k 列表窗没出现"); continue }
  $lr = New-Object W32r+RECT
  [void][W32r]::GetWindowRect($lb, [ref]$lr)
  $ih = [int](($lr.Bottom - $lr.Top - 2) / $pn)     # ⚠️ 不要用 LB_GETITEMHEIGHT，它会返回假值
  $ix = [int](($lr.Left + $lr.Right) / 2)
  $iy = [int]($lr.Top + 1 + $k * $ih + $ih / 2)
  [void][W32r]::Click($ix, $iy)
  Start-Sleep -Milliseconds $Dwell

  $sel = [W32r]::Sel($pc)
  $selName = if ($sel -ge 0) { [W32r]::Item($pc, $sel) } else { "?" }
  L ("k=$k click y=$iy itemH=$ih -> C#10 sel=$sel '" + $selName + "'")

  # 截图存档
  $r = New-Object W32r+RECT
  [void][W32r]::GetWindowRect($hwnd, [ref]$r)
  $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($w, $hh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size($w, $hh)))
  $g.Dispose()
  $bmp.Save((Join-Path $Dir ("_rp3_" + $k + ".png")), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()

  # 关掉程序 → 它把当前参数写进设置文件
  [void][W32r]::SendMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
  if (-not (Wait-Exit $proc 8000)) {
    L ("  k=$k 没退出，强杀（设置可能没落盘）")
    Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
  }
  Start-Sleep -Milliseconds 700
  if (Test-Path $Settings) {
    Copy-Item $Settings (Join-Path $Dir ("_refset_" + $k + ".txt")) -Force
    L ("  saved _refset_" + $k + ".txt")
  } else {
    L "  !! 设置文件不存在"
  }
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
L "done"
Flush
