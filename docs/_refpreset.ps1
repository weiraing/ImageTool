param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [int]$Dwell = 1600
)
# 抓「载入/保存设置」下拉里 9 个预设各自把界面改成了什么。
# 做法：CB_SETCURSEL 选中 → 给父窗发 WM_COMMAND(CBN_SELCHANGE) 让 VCL 真的响应 →
#       等界面刷完 → 把主窗的**全部 ComboBox + 全部 CheckBox** 状态打出来。
# 预设里若弹模态框（"Please load a Tile Images List..."），把标题记下来并关掉再继续。
#
# ⚠️ Delphi VCL 的条目文字是 ANSI(GBK)，必须按 936 解，否则整片乱码。
# ⚠️ 控件不在主窗子链里也能 EnumChildWindows 到 —— 主窗 class 是 #32770。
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
public class W32p {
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
  // 选中下拉项并让 VCL 收到 CBN_SELCHANGE（只发 CB_SETCURSEL 是不响应的）
  public static void Pick(IntPtr combo, int idx) {
    SendMessage(combo, 0x014E, (IntPtr)idx, IntPtr.Zero);
    int id = GetDlgCtrlID(combo);
    IntPtr parent = GetParentWin(combo);
    long wp = ((long)1 << 16) | (long)(id & 0xffff);   // CBN_SELCHANGE = 1
    SendMessage(parent, 0x0111, (IntPtr)wp, combo);
  }
  [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr h);
  public static IntPtr GetParentWin(IntPtr h) { return GetParent(h); }
}
"@ -ErrorAction Stop
  L "addtype ok"
} catch { L ("ADDTYPE FAIL: " + $_.Exception.Message); Flush; exit 1 }

[void][W32p]::SetProcessDPIAware()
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
[void][W32p]::ShowWindow($hwnd, 9)
[void][W32p]::MoveWindow($hwnd, 0, 0, 1400, 1000, $true)
[void][W32p]::SetForegroundWindow($hwnd)
Start-Sleep -Seconds 3
L ("pid=" + $proc.Id + " hwnd=" + $hwnd)

$combos = [W32p]::Kids($hwnd, "ComboBox")
$buttons = [W32p]::Kids($hwnd, "Button")
L ("combo=" + $combos.Count + " button=" + $buttons.Count)

# 找「载入/保存设置」那个下拉：条目里含「缺省设置」
$presetIdx = -1
for ($i = 0; $i -lt $combos.Count; $i++) {
  $n = [W32p]::Count($combos[$i])
  for ($k = 0; $k -lt $n; $k++) {
    if ([W32p]::Item($combos[$i], $k) -like "*缺省设置*") { $presetIdx = $i; break }
  }
  if ($presetIdx -ge 0) { break }
}
if ($presetIdx -lt 0) { L "preset combo NOT FOUND"; Flush; exit 1 }
$pc = $combos[$presetIdx]
$pn = [W32p]::Count($pc)
L ("preset combo = #" + $presetIdx + " n=" + $pn)
for ($k = 0; $k -lt $pn; $k++) { L ("   [" + $k + "] " + [W32p]::Item($pc, $k)) }
L ""

function SnapState($tag) {
  L ("---- " + $tag)
  for ($i = 0; $i -lt $combos.Count; $i++) {
    $n = [W32p]::Count($combos[$i]); $s = [W32p]::Sel($combos[$i])
    $cur = ""
    if ($n -gt 0 -and $s -ge 0) { $cur = [W32p]::Item($combos[$i], $s) }
    L ("  C#" + $i + " n=" + $n + " sel=" + $s + " cur='" + $cur + "'")
  }
  for ($i = 0; $i -lt $buttons.Count; $i++) {
    $t = [W32p]::Text($buttons[$i])
    $c = [W32p]::Check($buttons[$i])
    if ($t -ne "") { L ("  B#" + $i + " chk=" + $c + " '" + $t + "'") }
  }
}

# 记录并关掉模态框
function DrainDialogs($tag) {
  foreach ($t in [W32p]::TopLevel([uint32]$proc.Id)) {
    $cls = [W32p]::Cls($t)
    if ($cls -eq "#32770" -and $t -ne $hwnd -and [W32p]::IsWindowVisible($t)) {
      $ttl = [W32p]::Text($t)
      $r = New-Object W32p+RECT
      [void][W32p]::GetWindowRect($t, [ref]$r)
      L ("  !! DIALOG [" + $tag + "] title='" + $ttl + "' rect=(" + $r.Left + "," + $r.Top + ")")
      $kids = [W32p]::Kids($t, "Static")
      foreach ($k in $kids) {
        $kt = [W32p]::Text($k)
        if ($kt -ne "") { L ("       text: " + $kt) }
      }
      [void][W32p]::SendMessage($t, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)   # WM_CLOSE
      Start-Sleep -Milliseconds 600
    }
  }
}

SnapState "出厂启动态"

for ($k = 0; $k -lt $pn; $k++) {
  $name = [W32p]::Item($pc, $k)
  L ""
  L ("================ 选中 [" + $k + "] " + $name)
  [W32p]::Pick($pc, $k)
  Start-Sleep -Milliseconds $Dwell
  DrainDialogs $name
  Start-Sleep -Milliseconds 400
  SnapState ("after [" + $k + "] " + $name)
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
L ""
L "done"
Flush
