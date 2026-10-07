param(
  [int]$Target = 6,
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Img = "C:\Users\rain\Documents\ImageTool\docs\_gridtest\0_src.png",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [int]$Border = 6,
  [int]$Timeout = 420
)
# 让原版真的「创建马赛克图」，把成品从磁盘上收走（全分辨率、带描边，便于逐格量）。
#   样式仍用键盘 VK_UP/VK_DOWN 推进（CB_SETCURSEL 不会触发 VCL 重排）。
#   描边宽度写进 %APPDATA%\AndreaMosaic\...\AndreaMosaicSettings12x9.txt 的 [(Auto Save)] 段，
#   改完再启动，启动时才会生效。
$ErrorActionPreference = "Continue"
$set = Join-Path $env:APPDATA "AndreaMosaic\AndreaMosaic Standard\AndreaMosaicSettings12x9.txt"
$log = Join-Path $Dir "_refgen.txt"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $log }
function L($m) { $lines.Add($m); Flush }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32g {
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
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint vk, uint mapType);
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
  public static List<IntPtr> TopWindows(uint want) {
    List<IntPtr> f = new List<IntPtr>();
    EnumWindows(delegate(IntPtr h, IntPtr l) {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p == want && IsWindowVisible(h)) f.Add(h);
      return true;
    }, IntPtr.Zero);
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
  public static void Key(IntPtr h, int vk) {
    uint scan = MapVirtualKey((uint)vk, 0);
    SendMessage(h, 0x0100, (IntPtr)vk, (IntPtr)(int)(1 | ((int)scan << 16)));
    SendMessage(h, 0x0101, (IntPtr)vk, (IntPtr)(int)(1 | ((int)scan << 16) | unchecked((int)0xC0000000)));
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
[void][W32g]::SetProcessDPIAware()

function Shot($name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
  $g.Dispose()
  $bmp.Save((Join-Path $Dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
}

# ---- 1) 改设置：描边 + 输出到源图旁边 ----
if (Test-Path $set) {
  $txt = Get-Content $set -Raw -Encoding UTF8
  $txt = $txt -replace "(?m)^BorderSizeUnit = .*$", "BorderSizeUnit = pixel"
  $txt = $txt -replace "(?m)^BorderSizeWidth = .*$", ("BorderSizeWidth = " + $Border)
  $txt = $txt -replace "(?m)^BorderColor = .*$", "BorderColor = 1"
  $txt = $txt -replace "(?m)^Advanced.Options.FinalAction = .*$", "Advanced.Options.FinalAction = ask"
  [System.IO.File]::WriteAllText($set, $txt, (New-Object System.Text.UTF8Encoding($false)))
  L ("settings patched, border=" + $Border)
} else { L ("NO SETTINGS FILE " + $set) }

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900
$srcDir = Split-Path -Parent $Img
$base = [System.IO.Path]::GetFileNameWithoutExtension($Img)
$before = @(Get-ChildItem -Path $srcDir -Filter ($base + "*马赛克图*.*") -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
$stamp = Get-Date

$proc = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru
L ("pid=" + $proc.Id)
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hMain = [IntPtr]$proc.MainWindowHandle
[void][W32g]::ShowWindow($hMain, 9)
[void][W32g]::MoveWindow($hMain, 0, 0, 1400, 1000, $true)
[void][W32g]::SetForegroundWindow($hMain)
Start-Sleep -Seconds 3

$kids = [W32g]::Kids($hMain)
$pattern = [IntPtr]::Zero; $create = [IntPtr]::Zero
foreach ($k in $kids) {
  if ([W32g]::Cls($k) -eq "ComboBox") {
    $n = [W32g]::ComboCount($k)
    if ($n -ge 30 -and $n -lt 40 -and ([W32g]::ComboItem($k, 0) -match "横版")) { $pattern = $k }
  }
  if ([W32g]::Cls($k) -eq "Button" -and [W32g]::Txt($k) -eq "Create") { $create = $k }
}
L ("pattern=" + $pattern + " create=" + $create + " sel=" + [W32g]::ComboSel($pattern))

L ("drop=" + [W32g]::DropFile($hMain, $Img))
Start-Sleep -Seconds 7

for ($i = 0; $i -lt 40; $i++) { [W32g]::Key($pattern, 0x26); Start-Sleep -Milliseconds 45 }
$cur = [W32g]::ComboSel($pattern)
$guard = 0
while ($cur -lt $Target -and $guard -lt 40) {
  [W32g]::Key($pattern, 0x28); Start-Sleep -Milliseconds 130
  $cur = [W32g]::ComboSel($pattern); $guard++
}
L ("selected [" + $cur + "] " + [W32g]::ComboItem($pattern, $cur))
Start-Sleep -Milliseconds 1500
Shot ("ref_g" + $Target + "_pre.png")

# ---- 2) 点 Create ----
[void][W32g]::SendMessage($create, 0x00F5, [IntPtr]0, [IntPtr]0)   # BM_CLICK
L "BM_CLICK Create"
$t0 = Get-Date
$newFile = $null
while (((Get-Date) - $t0).TotalSeconds -lt $Timeout) {
  Start-Sleep -Milliseconds 1500
  $now = @(Get-ChildItem -Path $srcDir -Filter ($base + "*马赛克图*.*") -ErrorAction SilentlyContinue)
  foreach ($f in $now) {
    if ($before -notcontains $f.Name -and $f.LastWriteTime -gt $stamp) { $newFile = $f.FullName; break }
  }
  if ($newFile) { break }
  # 弹窗（完成/报错）也一并记下来
  $tops = [W32g]::TopWindows($proc.Id)
  foreach ($tw in $tops) {
    $r = New-Object W32g+RECT
    [void][W32g]::GetWindowRect($tw, [ref]$r)
    if ($r.Right - $r.Left -lt 1390) { L ("DIALOG " + [W32g]::Cls($tw) + " | " + [W32g]::Txt($tw)) }
  }
}
L ("newfile=" + $newFile)
Shot ("ref_g" + $Target + "_post.png")
# 把弹窗文字抄出来，顺便确认成品尺寸
foreach ($tw in [W32g]::TopWindows($proc.Id)) {
  foreach ($c in [W32g]::Kids($tw)) {
    $t = [W32g]::Txt($c)
    if ($t -ne "") { L ("  dlg-child " + [W32g]::Cls($c) + " | " + ($t -replace "`r|`n", " // ")) }
  }
}
if ($newFile) {
  # 检测到文件不等于写完：原版是「正在保存马赛克图… 26%」时文件就已存在。
  # 等尺寸连续两次不变再收，否则拿到半张图。
  $prev = -1; $same = 0
  for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Milliseconds 1500
    $len = (Get-Item $newFile).Length
    if ($len -eq $prev -and $len -gt 100000) { $same++ } else { $same = 0 }
    $prev = $len
    if ($same -ge 2) { break }
  }
  L ("stable size=" + $prev)
  $dst = Join-Path $Dir ("ref_full_" + $cur + ".jpg")
  Copy-Item $newFile $dst -Force
  L ("copied -> " + $dst)
}
Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
L "done"
