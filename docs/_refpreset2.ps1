param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [int]$Dwell = 1500
)
# 用**真鼠标点击**选预设（CB_SETCURSEL + WM_COMMAND 合成的 CBN_SELCHANGE 那个版本
# 参考软件不响应：下拉显示变了、参数一个都没动）。
# 流程：点下拉框展开 → 找到可见的 ComboLBox → 按 CB_GETITEMHEIGHT 算第 k 项的 y → 点它。
# 每个预设选完都截图 + dump 全部 ComboBox/CheckBox + 抓模态框。
$Out = Join-Path $Dir "_refpreset.txt"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $Out }
function L($m) { $lines.Add([string]$m); Flush }

try {
  Add-Type -AssemblyName System.Windows.Forms, System.Drawing
  Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32q {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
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
  public static int Check(IntPtr h) { return (int)SendMessage(h, 0x00F0, IntPtr.Zero, IntPtr.Zero); }
  // ⚠️ 两个消息别搞混：0x0154 是 CB_GETITEMHEIGHT（ComboBox），
  //    0x01A1 才是 LB_GETITEMHEIGHT（ComboLBox 列表窗）。用错会拿到 16 这种假值，
  //    算出来的 y 全落在同一两项上（实测「竖版/花式/混合」全被点成上一项）。
  public static int ItemH(IntPtr h) { return (int)SendMessage(h, 0x0154, IntPtr.Zero, IntPtr.Zero); }
  public static int LbItemH(IntPtr h) { return (int)SendMessage(h, 0x01A1, IntPtr.Zero, IntPtr.Zero); }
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
  public static IntPtr FindVisibleClass(uint pid, string cls) {
    foreach (IntPtr h in TopLevel(pid)) {
      StringBuilder sb = new StringBuilder(256); GetClassName(h, sb, 256);
      if (sb.ToString() == cls && IsWindowVisible(h)) return h;
    }
    return IntPtr.Zero;
  }
}
"@ -ErrorAction Stop
  L "addtype ok"
} catch { L ("ADDTYPE FAIL: " + $_.Exception.Message); Flush; exit 1 }

[void][W32q]::SetProcessDPIAware()
Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900

$proc = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru
for ($i = 0; $i -lt 50; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { break }
  if ($proc.MainWindowHandle -ne 0) { break }
  Start-Sleep -Milliseconds 400
}
if ($proc.HasExited) { L "exited early"; Flush; exit 1 }
$hwnd = $proc.MainWindowHandle
[void][W32q]::ShowWindow($hwnd, 9)
[void][W32q]::MoveWindow($hwnd, 0, 0, 1400, 1000, $true)
[void][W32q]::SetForegroundWindow($hwnd)
Start-Sleep -Seconds 4
L ("pid=" + $proc.Id + " hwnd=" + $hwnd)

$combos = [W32q]::Kids($hwnd, "ComboBox")
$buttons = [W32q]::Kids($hwnd, "Button")
L ("combo=" + $combos.Count + " button=" + $buttons.Count)

$presetIdx = -1
for ($i = 0; $i -lt $combos.Count; $i++) {
  $n = [W32q]::Count($combos[$i])
  for ($k = 0; $k -lt $n; $k++) {
    if ([W32q]::Item($combos[$i], $k) -like "*缺省设置*") { $presetIdx = $i; break }
  }
  if ($presetIdx -ge 0) { break }
}
if ($presetIdx -lt 0) { L "preset combo NOT FOUND"; Flush; exit 1 }
$pc = $combos[$presetIdx]
$pn = [W32q]::Count($pc)
$pr = New-Object W32q+RECT
[void][W32q]::GetWindowRect($pc, [ref]$pr)
$ih = [W32q]::ItemH($pc)
L ("preset combo = #" + $presetIdx + " n=" + $pn + " itemH=" + $ih + " rect=(" + $pr.Left + "," + $pr.Top + "," + $pr.Right + "," + $pr.Bottom + ")")
for ($k = 0; $k -lt $pn; $k++) { L ("   [" + $k + "] " + [W32q]::Item($pc, $k)) }
L ""

function SnapState($tag) {
  L ("---- " + $tag)
  for ($i = 0; $i -lt $combos.Count; $i++) {
    $n = [W32q]::Count($combos[$i]); $s = [W32q]::Sel($combos[$i])
    $cur = ""
    if ($n -gt 0 -and $s -ge 0) { $cur = [W32q]::Item($combos[$i], $s) }
    L ("  C#" + $i + " n=" + $n + " sel=" + $s + " cur='" + $cur + "'")
  }
  for ($i = 0; $i -lt $buttons.Count; $i++) {
    $t = [W32q]::Text($buttons[$i])
    if ($t -ne "") { L ("  B#" + $i + " chk=" + [W32q]::Check($buttons[$i]) + " '" + $t + "'") }
  }
}

function Shot($name) {
  $r = New-Object W32q+RECT
  [void][W32q]::GetWindowRect($hwnd, [ref]$r)
  $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($w, $h)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size($w, $h)))
  $g.Dispose()
  $bmp.Save((Join-Path $Dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
}

function DrainDialogs($tag) {
  foreach ($t in [W32q]::TopLevel([uint32]$proc.Id)) {
    if ([W32q]::Cls($t) -eq "#32770" -and $t -ne $hwnd -and [W32q]::IsWindowVisible($t)) {
      L ("  !! DIALOG [" + $tag + "] title='" + [W32q]::Text($t) + "'")
      foreach ($k in [W32q]::Kids($t, "Static")) {
        $kt = [W32q]::Text($k)
        if ($kt -ne "") { L ("       text: " + $kt) }
      }
      [void][W32q]::SendMessage($t, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
      Start-Sleep -Milliseconds 700
    }
  }
}

SnapState "出厂启动态"

for ($k = 0; $k -lt $pn; $k++) {
  $name = [W32q]::Item($pc, $k)
  L ""
  L ("================ 选中 [" + $k + "] " + $name)

  # 1) 点下拉框展开
  [void][W32q]::Click([int](($pr.Left + $pr.Right) / 2), [int](($pr.Top + $pr.Bottom) / 2))
  Start-Sleep -Milliseconds 700

  # 2) 找可见的 ComboLBox（12 个下拉里可能同时有多个可见的隐藏列表窗，
  #    用「条目数 == 预设条目数」认准属于预设下拉的那一个）
  $lb = [IntPtr]::Zero
  foreach ($t in [W32q]::TopLevel([uint32]$proc.Id)) {
    if ([W32q]::Cls($t) -eq "ComboLBox" -and [W32q]::IsWindowVisible($t)) {
      if ([W32q]::LbCount($t) -eq $pn) { $lb = $t; break }
    }
  }
  if ($lb -eq [IntPtr]::Zero) {
    L "  !! ComboLBox 没出现，跳过"
    continue
  }
  $lr = New-Object W32q+RECT
  [void][W32q]::GetWindowRect($lb, [ref]$lr)
  $ihl = [W32q]::LbItemH($lb)
  if ($ihl -le 0) { $ihl = [int](($lr.Bottom - $lr.Top - 2) / $pn) }
  $ix = [int](($lr.Left + $lr.Right) / 2)
  $iy = [int]($lr.Top + 1 + $k * $ihl + $ihl / 2)
  L ("  listbox=(" + $lr.Left + "," + $lr.Top + "," + $lr.Right + "," + $lr.Bottom + ") itemH=" + $ihl + " -> click(" + $ix + "," + $iy + ")")

  # 3) 点第 k 项
  [void][W32q]::Click($ix, $iy)
  Start-Sleep -Milliseconds $Dwell
  DrainDialogs $name
  Start-Sleep -Milliseconds 500
  Shot ("_rp_" + $k + ".png")
  SnapState ("after [" + $k + "] " + $name)
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
L ""
L "done"
Flush
