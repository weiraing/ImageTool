param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [int]$ComboIndex = 1,
  [int]$From = 0,
  [int]$To = 28,
  [string]$Tag = "s2"
)
# 原版只在「退出时」写设置文件 —— 所以每改一项都要：改 -> 关窗 -> 读文件 -> 重启。
$Out = Join-Path $Dir ("_refsizes2_" + $Tag + ".txt")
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
public class W32t {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr h);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool rp);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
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
  public static void SetSel(IntPtr h, int i) { SendMessage(h, 0x014E, (IntPtr)i, IntPtr.Zero); }
  public static void Notify(IntPtr h) {
    int id = GetDlgCtrlID(h); IntPtr p = GetParent(h);
    PostMessage(p, 0x0111, (IntPtr)((1 << 16) | (id & 0xFFFF)), h);
  }
  static Encoding Gbk = Encoding.GetEncoding(936);
  public static string Item(IntPtr h, int i) {
    IntPtr buf = Marshal.AllocHGlobal(2048);
    try {
      for (int k = 0; k < 2048; k++) Marshal.WriteByte(buf, k, 0);
      SendMessage(h, 0x0148, (IntPtr)i, buf);
      int len = 0; while (len < 2048 && Marshal.ReadByte(buf, len) != 0) len++;
      byte[] raw = new byte[len]; Marshal.Copy(buf, raw, 0, len);
      return Gbk.GetString(raw);
    } finally { Marshal.FreeHGlobal(buf); }
  }
}
"@ -ErrorAction Stop
} catch { L ("ADDTYPE FAIL: " + $_.Exception.Message); exit 1 }

function ReadCfg {
  $h = @{}
  if (Test-Path $Cfg) {
    foreach ($ln in (Get-Content -LiteralPath $Cfg -Encoding Default)) {
      $p = $ln.Split('=', 2)
      if ($p.Count -eq 2) { $h[$p[0].Trim()] = $p[1].Trim() }
    }
  }
  return $h
}

[void][W32t]::SetProcessDPIAware()

# 先把出厂设置备份出来，跑完还原
$bak = Join-Path $Dir "_refcfg_bak.txt"
if (Test-Path $Cfg) { Copy-Item -LiteralPath $Cfg -Destination $bak -Force }

function Launch {
  Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 700
  $p = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru
  for ($i = 0; $i -lt 40; $i++) {
    $p.Refresh(); if ($p.HasExited) { break }
    if ($p.MainWindowHandle -ne 0) { break }
    Start-Sleep -Milliseconds 400
  }
  if ($p.HasExited) { return $null }
  [void][W32t]::ShowWindow($p.MainWindowHandle, 9)
  [void][W32t]::MoveWindow($p.MainWindowHandle, 0, 0, 1400, 1000, $true)
  Start-Sleep -Seconds 2
  return $p
}

for ($i = $From; $i -le $To; $i++) {
  $p = Launch
  if ($null -eq $p) { L "[$i] launch failed"; continue }
  $hwnd = $p.MainWindowHandle
  $combos = [W32t]::Find($hwnd, "ComboBox")
  if ($ComboIndex -ge $combos.Count) { L "[$i] no combo#$ComboIndex"; $p.Kill(); continue }
  $c = $combos[$ComboIndex]
  $n = [W32t]::Count($c)
  if ($i -ge $n) { L "[$i] out of range (n=$n)"; $p.Kill(); continue }
  $name = [W32t]::Item($c, $i)
  [W32t]::SetSel($c, $i)
  [W32t]::Notify($c)
  Start-Sleep -Milliseconds 700
  # 优雅关闭让它写设置
  [void][W32t]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)   # WM_CLOSE
  for ($k = 0; $k -lt 20; $k++) { $p.Refresh(); if ($p.HasExited) { break }; Start-Sleep -Milliseconds 300 }
  $p.Refresh()
  if (-not $p.HasExited) { $p.Kill(); L "  (强制结束)"; Start-Sleep -Milliseconds 600 }
  $kv = ReadCfg
  $s = ""
  foreach ($key in @('MosaicSizeUnit','MosaicSizeWidth','MosaicSizeHeight','ResolutionUnit','ResolutionSize',
                     'TileUnit','TileSize','Pattern','MultiSize2','MultiSize4','TileDuplication',
                     'DuplicateSpacing','ColorChange','TileVariants')) {
    if ($kv.ContainsKey($key)) { $s += "$key=$($kv[$key]) " }
  }
  L ("[$i] '$name'  => $s")
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
if (Test-Path $bak) { Copy-Item -LiteralPath $bak -Destination $Cfg -Force }
L "done (设置已还原)"
