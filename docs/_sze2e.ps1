param(
  [string]$Files = "C:\Users\rain\Documents\ImageTool\docs\superres\testdata",
  [string]$Target = "缩放比例",
  [int]$Value = 50,
  [string]$Tag = "e2e"
)
$ErrorActionPreference = "Stop"
$out = New-Object System.Collections.Generic.List[string]
$log = "C:\Users\rain\Documents\ImageTool\docs\_sze2e_log.txt"
$shot = "C:\Users\rain\Documents\ImageTool\docs\sizelink_$Tag.png"
$hwnd = [IntPtr]::Zero

Add-Type -AssemblyName System.Drawing, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32E {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W32E]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$ini = "C:\Users\rain\Documents\ImageTool\build\config\compress.ini"
$script:win = $null

function Find-Ctl([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $cands = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($cands.Count -eq 0) { throw "control not found: $name" }
  foreach ($e in $cands) { if ($e.Current.IsKeyboardFocusable) { return $e } }
  return $cands[0]
}
function Click-Ctl([string]$name) {
  $el = Find-Ctl $name
  $pat = $null; $sel = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) { $pat.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sel)) { $sel.Select() }
  Start-Sleep -Milliseconds 1200
}
function Set-Num([string]$name, [int]$value) {
  $el = Find-Ctl $name
  $rv = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) { $rv.SetValue($value); Start-Sleep -Milliseconds 900; return }
  throw "cannot set $name"
}
function Get-Num([string]$name) {
  $el = Find-Ctl $name
  $rv = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) { return [int]$rv.Current.Value }
  throw "no range value on $name"
}

try {
  if ([System.IO.File]::Exists($ini)) { [System.IO.File]::Delete($ini) }
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 800
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $fileArgs = @(Get-ChildItem -LiteralPath $Files -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  $proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  Start-Sleep -Seconds 5
  for ($i = 0; $i -lt 30; $i++) {
    $proc.Refresh()
    if ($proc.MainWindowHandle -ne 0) { $hwnd = $proc.MainWindowHandle; break }
    Start-Sleep -Milliseconds 400
  }
  [void][W32E]::ShowWindow($hwnd, 9)
  [void][W32E]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 700

  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
  $script:win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
  if ($null -eq $script:win) { throw "window element not found" }

  Click-Ctl "批量压缩"
  Set-Num $Target $Value
  $out.Add("设置 $Target=$Value → 比例=" + (Get-Num "缩放比例") + "  宽=" + (Get-Num "输出宽度") + "  高=" + (Get-Num "输出高度"))

  Click-Ctl "开始压缩"
  Start-Sleep -Seconds 10

  # 汇总行（「总计 …」）连结果表内容一起读出来
  $all = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) {
    $n = $e.Current.Name
    if ([string]::IsNullOrEmpty($n)) { continue }
    if ($n -like "*总计*" -or $n -like "*成功*" -or $n -like "*失败*") { $out.Add("汇总: " + $n) }
  }

  $r2 = New-Object W32E+RECT
  [void][W32E]::GetWindowRect($hwnd, [ref]$r2)
  $rw = $r2.Right - $r2.Left; $rh = $r2.Bottom - $r2.Top
  $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][W32E]::PrintWindow($hwnd, $hdc, 2)
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  $out.Add("shot $shot  ${rw}x${rh}")
  $out.Add("输出目录: " + $Files + "\压缩输出")
} catch {
  $out.Add("EXCEPTION: " + $_.Exception.Message)
  $out.Add($_.ScriptStackTrace)
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  [System.IO.File]::WriteAllLines($log, $out, (New-Object Text.UTF8Encoding $false))
}
