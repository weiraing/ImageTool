param(
  [string]$Src = "C:\Users\rain\Documents\ImageTool\docs\superres\testdata",
  [string]$Work = "C:\Users\rain\Documents\ImageTool\docs\_outtest"
)
# 三档输出方式**真的把文件写到哪儿**：准备一个干净目录，每档跑一次批处理，再列目录看结果。
$ErrorActionPreference = "Stop"
$out = New-Object System.Collections.Generic.List[string]
$log = "C:\Users\rain\Documents\ImageTool\docs\_outmodee2e_log.txt"
$ini = "C:\Users\rain\Documents\ImageTool\build\config\compress.ini"
$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$shot = "C:\Users\rain\Documents\ImageTool\docs\_outmodee2e.png"

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W32Q {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  public struct RECT { public int Left, Top, Right, Bottom; }
  static IntPtr found; static uint want; static string title;
  static bool Cb(IntPtr h, IntPtr l) {
    uint p; GetWindowThreadProcessId(h, out p);
    if (p == want && IsWindowVisible(h)) {
      var sb = new StringBuilder(256); GetWindowText(h, sb, 256);
      if (sb.ToString() == title) { found = h; return false; }
    }
    return true;
  }
  public static IntPtr FindByTitle(uint pid, string t) {
    want = pid; title = t; found = IntPtr.Zero;
    EnumWindows(new EnumProc(Cb), IntPtr.Zero);
    return found;
  }
}
"@
[void][W32Q]::SetProcessDPIAware()

$script:win = $null
$script:proc = $null
$script:hwnd = [IntPtr]::Zero

function Start-App() {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 800
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $fileArgs = @(Get-ChildItem -LiteralPath $Work -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  $script:proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  Start-Sleep -Seconds 5
  for ($i = 0; $i -lt 40; $i++) { $script:proc.Refresh(); if ($script:proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
  $script:hwnd = $script:proc.MainWindowHandle
  [void][W32Q]::ShowWindow($script:hwnd, 9); [void][W32Q]::SetForegroundWindow($script:hwnd)
  Start-Sleep -Milliseconds 800
  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $script:win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children,
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $script:proc.Id)))
  if ($null -eq $script:win) { throw "window element not found" }
}
function Click-Name([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $script:win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "not found: $name" }
  $p = $null; $t = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$t)) { $t.Toggle() }
  Start-Sleep -Seconds 2
}
function Set-IniMode([int]$mode) {
  $txt = [System.IO.File]::ReadAllText($ini)
  $txt = [regex]::Replace($txt, "outputMode=\d+", "outputMode=$mode")
  [System.IO.File]::WriteAllText($ini, $txt, (New-Object Text.UTF8Encoding $false))
}
function Confirm-Yes([string]$title) {
  $rs = [runspacefactory]::CreateRunspace(); $rs.ApartmentState = "STA"; $rs.Open()
  $ps = [powershell]::Create(); $ps.Runspace = $rs
  [void]$ps.AddScript({
    param($procId, $name)
    Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
    $root = [System.Windows.Automation.AutomationElement]::RootElement
    $pc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $procId)
    $c  = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
    foreach ($w in $root.FindAll([System.Windows.Automation.TreeScope]::Children, $pc)) {
      $el = $w.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
      if ($null -ne $el) { $p = $null; if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }; return }
    }
  }).AddArgument([int]$script:proc.Id).AddArgument($title)
  [void]$ps.BeginInvoke()
  Start-Sleep -Seconds 3
  $dlg = [W32Q]::FindByTitle([uint32]$script:proc.Id, $title)
  if ($dlg -eq [IntPtr]::Zero) { throw "确认框没出现: $title" }
  $re = [System.Windows.Automation.AutomationElement]::FromHandle($dlg)
  $yes = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                       (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "Yes")))
  if ($null -eq $yes) {
    $yes = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                         (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "&Yes")))
  }
  if ($null -eq $yes) { throw "找不到 Yes 按钮" }
  $p2 = $null
  if ($yes.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p2)) { $p2.Invoke() }
  Start-Sleep -Seconds 2
  try { $ps.Stop() } catch {}
  try { $rs.Close() } catch {}
}
function Listing([string]$label) {
  $out.Add("  $label")
  foreach ($f in (Get-ChildItem -LiteralPath $Work -Recurse -File | Sort-Object FullName)) {
    $rel = $f.FullName.Substring($Work.Length + 1)
    $out.Add(("    {0,-34} {1,9} B  {2}" -f $rel, $f.Length, $f.LastWriteTime.ToString("HH:mm:ss")))
  }
}
function Reset-Work() {
  if ([System.IO.Directory]::Exists($Work)) { [System.IO.Directory]::Delete($Work, $true) }
  [void][System.IO.Directory]::CreateDirectory($Work)
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $src = @(Get-ChildItem -LiteralPath $Src -File | Where-Object { $exts -contains $_.Extension.ToLower() } | Select-Object -First 3)
  foreach ($f in $src) { [System.IO.File]::Copy($f.FullName, (Join-Path $Work $f.Name), $true) }
}
function Hashes() {
  $md5 = [System.Security.Cryptography.MD5]::Create()
  $h = @{}
  foreach ($f in (Get-ChildItem -LiteralPath $Work -Recurse -File)) {
    $h[$f.FullName.Substring($Work.Length + 1)] = [BitConverter]::ToString($md5.ComputeHash([System.IO.File]::ReadAllBytes($f.FullName))).Replace("-", "").Substring(0, 10)
  }
  return $h
}

try {
  if ([System.IO.File]::Exists($ini)) { [System.IO.File]::Delete($ini) }
  Reset-Work
  $out.Add("工作目录: $Work（3 张源图）")

  # ---- 先启动一次把 ini 写出来（此时是出厂默认 = 原路径重命名）----
  Start-App
  Click-Name "批量压缩"
  Set-IniMode 1

  # ---- ① 原路径重命名 ----
  Start-App
  Click-Name "批量压缩"
  Click-Name "开始压缩"
  Start-Sleep -Seconds 12
  Listing "① 原路径重命名（ini outputMode=1）"
  $h1 = Hashes

  # ---- ①b 再跑一次，验证「已带后缀的产物会被跳过」不会滚成 _min_min ----
  Click-Name "开始压缩"
  Start-Sleep -Seconds 12
  Listing "①b 原路径重命名再跑一次（应无 _min_min）"

  # ---- ② 指定路径 ----
  Set-IniMode 2
  Start-App
  Click-Name "批量压缩"
  Click-Name "开始压缩"
  Start-Sleep -Seconds 12
  Listing "② 指定路径（ini outputMode=2，应落在 压缩输出/）"

  # ---- ③ 覆盖原图片 ----
  Reset-Work
  Set-IniMode 0
  Start-App
  Click-Name "批量压缩"
  $before = Hashes
  # 「开始压缩」会弹确认框 → 后台 runspace 点 Yes
  $rs = [runspacefactory]::CreateRunspace(); $rs.ApartmentState = "STA"; $rs.Open()
  $ps = [powershell]::Create(); $ps.Runspace = $rs
  [void]$ps.AddScript({
    param($procId)
    Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
    $root = [System.Windows.Automation.AutomationElement]::RootElement
    $pc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $procId)
    $c  = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "开始压缩")
    foreach ($w in $root.FindAll([System.Windows.Automation.TreeScope]::Children, $pc)) {
      $el = $w.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
      if ($null -ne $el) { $p = $null; if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }; return }
    }
  }).AddArgument([int]$script:proc.Id)
  [void]$ps.BeginInvoke()
  Start-Sleep -Seconds 4
  $dlg = [W32Q]::FindByTitle([uint32]$script:proc.Id, "确认覆盖源文件")
  if ($dlg -eq [IntPtr]::Zero) { throw "覆盖确认框没出现" }
  $re = [System.Windows.Automation.AutomationElement]::FromHandle($dlg)
  $yes = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                       (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "Yes")))
  if ($null -eq $yes) {
    $yes = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                         (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "&Yes")))
  }
  if ($null -eq $yes) { throw "找不到 Yes 按钮" }
  $p2 = $null
  if ($yes.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p2)) { $p2.Invoke() }
  Start-Sleep -Seconds 14
  try { $ps.Stop() } catch {}
  try { $rs.Close() } catch {}
  Listing "③ 覆盖原图片（ini outputMode=0，源文件应被改写、不新增 _min）"
  $after = Hashes
  $out.Add("  覆盖前后逐文件比对：")
  foreach ($k in ($after.Keys | Sort-Object)) {
    $b = if ($before.ContainsKey($k)) { $before[$k] } else { "(新文件)" }
    $out.Add(("    {0,-34} {1} -> {2}  {3}" -f $k, $b, $after[$k], $(if ($b -eq $after[$k]) { "未变" } else { "已改写" })))
  }

  $r = New-Object W32Q+RECT
  for ($i = 0; $i -lt 20; $i++) {
    [void][W32Q]::GetWindowRect($script:hwnd, [ref]$r)
    if (($r.Right - $r.Left) -gt 100) { break }
    Start-Sleep -Milliseconds 300
  }
  $rw = $r.Right - $r.Left; $rh = $r.Bottom - $r.Top
  if ($rw -gt 100) {
    $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
    $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
    [void][W32Q]::PrintWindow($script:hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    $out.Add("shot $shot")
  }
} catch {
  $out.Add("EXCEPTION: " + $_.Exception.Message)
  $out.Add($_.ScriptStackTrace)
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  [System.IO.File]::WriteAllLines($log, $out, (New-Object Text.UTF8Encoding $false))
}
