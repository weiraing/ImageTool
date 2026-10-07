param(
  [string]$Targets = "9",
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Img = "C:\Users\rain\Documents\ImageTool\docs\_gridtest\0_src.png",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [int]$BoxX = 440,
  [int]$BoxY = 170,
  [int]$BoxW = 620,
  [int]$BoxH = 560
)
# 只量「布局框架」的排布，不点 Create（镶元列表是空的，点 Create 会卡在弹窗上）。
# 原版窗口左侧那块实时预览框画的就是最终排布，裁出来逐格量即可，一趟几十秒。
#   用法: powershell -File _refprev.ps1 -Targets 9,12,15
# 一次启动连着切多个样式（VK_UP×40 归零再 VK_DOWN 到目标），省掉每回重开的 30 秒。
$ErrorActionPreference = "Continue"
$log = Join-Path $Dir "_refprev.txt"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $log }
function L($m) { $lines.Add($m); Flush; Write-Host $m }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32p {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool rp);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint vk, uint mapType);
  [DllImport("kernel32.dll")] static extern IntPtr GlobalAlloc(uint flags, UIntPtr bytes);
  [DllImport("kernel32.dll")] static extern IntPtr GlobalLock(IntPtr h);
  [DllImport("kernel32.dll")] static extern bool GlobalUnlock(IntPtr h);
  static Encoding Gbk = Encoding.GetEncoding(936);
  public static List<IntPtr> Kids(IntPtr root) {
    List<IntPtr> f = new List<IntPtr>();
    EnumChildWindows(root, delegate(IntPtr h, IntPtr l) { f.Add(h); return true; }, IntPtr.Zero);
    return f;
  }
  public static string Cls(IntPtr h) { StringBuilder sb = new StringBuilder(256); GetClassName(h, sb, 256); return sb.ToString(); }
  [DllImport("user32.dll", CharSet=CharSet.Ansi)] static extern IntPtr SendMessageA(IntPtr h, uint m, IntPtr w, IntPtr l);
  public static string Txt(IntPtr h) {
    int n = (int)SendMessage(h, 0x000D, (IntPtr)2048, IntPtr.Zero);
    if (n <= 0) return "";
    IntPtr buf = Marshal.AllocHGlobal(n + 2);
    try {
      SendMessageA(h, 0x000D, (IntPtr)(n + 1), buf);
      byte[] raw = new byte[n]; Marshal.Copy(buf, raw, 0, n);
      return Gbk.GetString(raw);
    } finally { Marshal.FreeHGlobal(buf); }
  }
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
[void][W32p]::SetProcessDPIAware()

function ShotCrop($name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $full = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
  $g = [System.Drawing.Graphics]::FromImage($full)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $full.Size)
  $g.Dispose()
  $box = New-Object System.Drawing.Rectangle $BoxX, $BoxY, $BoxW, $BoxH
  $out = New-Object System.Drawing.Bitmap $BoxW, $BoxH
  $g2 = [System.Drawing.Graphics]::FromImage($out)
  $g2.DrawImage($full, (New-Object System.Drawing.Rectangle(0, 0, $BoxW, $BoxH)), $box, [System.Drawing.GraphicsUnit]::Pixel)
  $g2.Dispose(); $full.Dispose()
  $out.Save((Join-Path $Dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $out.Dispose()
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900
$proc = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru
L ("pid=" + $proc.Id)
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hMain = [IntPtr]$proc.MainWindowHandle
[void][W32p]::ShowWindow($hMain, 9)
[void][W32p]::MoveWindow($hMain, 0, 0, 1400, 1000, $true)
[void][W32p]::SetForegroundWindow($hMain)
Start-Sleep -Seconds 3

$pattern = [IntPtr]::Zero
foreach ($k in [W32p]::Kids($hMain)) {
  if ([W32p]::Cls($k) -eq "ComboBox") {
    $n = [W32p]::ComboCount($k)
    if ($n -ge 30 -and $n -lt 40 -and ([W32p]::ComboItem($k, 0) -match "横版")) { $pattern = $k; break }
  }
}
if ($pattern -eq [IntPtr]::Zero) { L "找不到样式下拉框，退出"; Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force; exit 1 }
L ("pattern combo=" + $pattern + " items=" + [W32p]::ComboCount($pattern) + " sel=" + [W32p]::ComboSel($pattern))

L ("drop=" + [W32p]::DropFile($hMain, $Img))
Start-Sleep -Seconds 8

foreach ($t in ($Targets -split ",")) {
  $Target = [int]$t
  for ($i = 0; $i -lt 40; $i++) { [W32p]::Key($pattern, 0x26); Start-Sleep -Milliseconds 35 }   # VK_UP 归零
  $cur = [W32p]::ComboSel($pattern)
  $guard = 0
  while ($cur -lt $Target -and $guard -lt 40) {
    [W32p]::Key($pattern, 0x28); Start-Sleep -Milliseconds 120                                  # VK_DOWN 推进
    $cur = [W32p]::ComboSel($pattern); $guard++
  }
  L ("selected [" + $cur + "] " + [W32p]::ComboItem($pattern, $cur))
  Start-Sleep -Milliseconds 2600
  ShotCrop ("prev_" + $Target + ".png")
  L ("shot prev_" + $Target + ".png")
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
L "done"
