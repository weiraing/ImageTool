param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs"
)
# 逐个选中原版主窗每个下拉的每一项，然后读回它的设置文件 ——
# 这样拿到的是「预设名 → 实际参数值」的权威映射，不用猜。
$Out = Join-Path $Dir "_refsizes.txt"
$Cfg = "C:\Users\rain\AppData\Roaming\AndreaMosaic\AndreaMosaic Standard\AndreaMosaicSettings12x9.txt"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $Out }
function L($m) { $lines.Add($m); Flush }

try {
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
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr h);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool rp);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
  public static List<IntPtr> Find(IntPtr root, string cls) {
    List<IntPtr> f = new List<IntPtr>();
    EnumChildWindows(root, delegate(IntPtr h, IntPtr l) {
      StringBuilder sb = new StringBuilder(256); GetClassName(h, sb, 256);
      if (sb.ToString() == cls) f.Add(h);
      return true;
    }, IntPtr.Zero);
    return f;
  }
  public static int Count(IntPtr h) { return (int)SendMessage(h, 0x0146, IntPtr.Zero, IntPtr.Zero); }
  public static int Sel(IntPtr h)   { return (int)SendMessage(h, 0x0147, IntPtr.Zero, IntPtr.Zero); }
  public static void SetSel(IntPtr h, int i) { SendMessage(h, 0x014E, (IntPtr)i, IntPtr.Zero); }
  public static void Notify(IntPtr h) {
    int id = GetDlgCtrlID(h);
    IntPtr p = GetParent(h);
    // CBN_SELCHANGE = 1
    PostMessage(p, 0x0111, (IntPtr)((1 << 16) | (id & 0xFFFF)), h);
  }
  static Encoding Gbk = Encoding.GetEncoding(936);
  public static string Item(IntPtr h, int i) {
    IntPtr buf = Marshal.AllocHGlobal(2048);
    try {
      for (int k = 0; k < 2048; k++) Marshal.WriteByte(buf, k, 0);
      SendMessage(h, 0x0148, (IntPtr)i, buf);
      int len = 0;
      while (len < 2048 && Marshal.ReadByte(buf, len) != 0) len++;
      byte[] raw = new byte[len]; Marshal.Copy(buf, raw, 0, len);
      return Gbk.GetString(raw);
    } finally { Marshal.FreeHGlobal(buf); }
  }
}
"@ -ErrorAction Stop
} catch { L ("ADDTYPE FAIL: " + $_.Exception.Message); exit 1 }

function KeysOf($path) {
  $want = @('MosaicSizeUnit','MosaicSizeWidth','MosaicSizeHeight','ResolutionUnit','ResolutionSize',
            'TileUnit','TileSize','Pattern','MultiSize2','MultiSize4','TileDuplication',
            'DuplicateSpacing','ColorChange','TileVariants','BorderColor','BorderSizeUnit','BorderSizeWidth',
            'FileFormat','MosaicSubdirectory','MosaicFilename','WebPageSize')
  $h = @{}
  if (Test-Path $path) {
    foreach ($ln in (Get-Content -LiteralPath $path -Encoding Default)) {
      $p = $ln.Split('=', 2)
      if ($p.Count -eq 2) {
        $k = $p[0].Trim()
        if ($want -contains $k) { $h[$k] = $p[1].Trim() }
      }
    }
  }
  return $h
}

[void][W32s]::SetProcessDPIAware()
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
[void][W32s]::ShowWindow($hwnd, 9)
[void][W32s]::MoveWindow($hwnd, 0, 0, 1400, 1000, $true)
[void][W32s]::SetForegroundWindow($hwnd)
Start-Sleep -Seconds 3

$combos = [W32s]::Find($hwnd, "ComboBox")
L ("combo count = " + $combos.Count)
$ci = 0
foreach ($c in $combos) {
  $n = [W32s]::Count($c)
  if ($n -le 0) { $ci++; continue }
  $r = New-Object W32s+RECT
  [void][W32s]::GetWindowRect($c, [ref]$r)
  L ("##### combo#$ci rect=($($r.Left),$($r.Top)) n=$n")
  for ($i = 0; $i -lt $n; $i++) {
    $name = [W32s]::Item($c, $i)
    if ($name -match '^n+[n ]' -or $name -eq '-----' -or $name -match '^-+ ') { L ("  [$i] '$name'  (跳过)"); continue }
    [W32s]::SetSel($c, $i)
    [W32s]::Notify($c)
    Start-Sleep -Milliseconds 350
    $kv = KeysOf $Cfg
    $s = ""
    foreach ($k in @('MosaicSizeUnit','MosaicSizeWidth','MosaicSizeHeight','ResolutionUnit','ResolutionSize',
                     'TileUnit','TileSize','Pattern','MultiSize2','MultiSize4','TileDuplication',
                     'DuplicateSpacing','ColorChange')) {
      if ($kv.ContainsKey($k)) { $s += "$k=$($kv[$k]) " }
    }
    L ("  [$i] '$name'  => $s")
  }
  $ci++
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
L "done"
