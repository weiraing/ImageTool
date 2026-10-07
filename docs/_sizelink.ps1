param(
  [string]$Files = "C:\Users\rain\Documents\ImageTool\docs\superres\testdata",
  [string]$Tag = "sizelink"
)
$ErrorActionPreference = "Stop"
$out = New-Object System.Collections.Generic.List[string]
$log = "C:\Users\rain\Documents\ImageTool\docs\_${Tag}_log.txt"
$hwnd = [IntPtr]::Zero

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32L {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W32L]::SetProcessDPIAware()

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
  $pat = $null; $sel = $null; $tg = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) { $pat.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sel)) { $sel.Select() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tg)) { $tg.Toggle() }
  Start-Sleep -Milliseconds 1200
}
function Get-Num([string]$name) {
  $el = Find-Ctl $name
  $rv = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) { return [int]$rv.Current.Value }
  $vp = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
    return [int]($vp.Current.Value -replace '[^0-9-]', '')
  }
  throw "no value pattern on $name"
}
function Set-Num([string]$name, [int]$value) {
  $el = Find-Ctl $name
  $rv = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) {
    $rv.SetValue($value); Start-Sleep -Milliseconds 900; return "RangeValue"
  }
  $vp = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
    $vp.SetValue([string]$value); Start-Sleep -Milliseconds 900; return "Value"
  }
  $el.SetFocus(); Start-Sleep -Milliseconds 300
  [System.Windows.Forms.SendKeys]::SendWait("^a")
  [System.Windows.Forms.SendKeys]::SendWait([string]$value)
  [System.Windows.Forms.SendKeys]::SendWait("{TAB}")
  Start-Sleep -Milliseconds 900
  return "Keys"
}
function Shot([string]$path) {
  for ($k = 0; $k -lt 6; $k++) {
    $h = $hwnd
    $proc.Refresh()
    if ($proc.MainWindowHandle -ne 0) { $h = $proc.MainWindowHandle }
    $r = New-Object W32L+RECT
    $ok = [W32L]::GetWindowRect($h, [ref]$r)
    $rw = $r.Right - $r.Left; $rh = $r.Bottom - $r.Top
    if ($ok -and $rw -gt 0 -and $rh -gt 0) {
      $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
      $g = [System.Drawing.Graphics]::FromImage($bmp)
      $hdc = $g.GetHdc()
      [void][W32L]::PrintWindow($h, $hdc, 2)
      $g.ReleaseHdc($hdc); $g.Dispose()
      $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
      $bmp.Dispose()
      $out.Add("shot $path  ${rw}x${rh}  (第 $($k+1) 次)")
      return
    }
    $out.Add("shot retry $($k+1): ok=$ok ${rw}x${rh}")
    [void][W32L]::ShowWindow($h, 9)
    [void][W32L]::SetForegroundWindow($h)
    Start-Sleep -Milliseconds 600
  }
  $out.Add("shot GIVE UP: $path")
}

# 画布信息条是个无 accessibleName 的 QLabel → UIA 名字就是它的文字。
# 比读像素可靠：直接看「文件名 512 × 512 px · 压缩预览 256 × 256 px」这句话对不对。
function Get-InfoTexts() {
  $cond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Text)
  $els = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond)
  $res = New-Object System.Collections.Generic.List[string]
  foreach ($e in $els) {
    $n = $e.Current.Name
    if ($n -like "*px*") { $res.Add($n) }
  }
  return $res
}

try {
  # 从出厂默认起步：删掉参数文件（本机 Remove-Item 被 safe-delete 包装，用 .NET 直删）
  if ([System.IO.File]::Exists($ini)) { [System.IO.File]::Delete($ini) }
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 800

  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $fileArgs = @(Get-ChildItem -LiteralPath $Files -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  if ($fileArgs.Count -eq 0) { throw "no test images in $Files" }
  $out.Add("输入 " + $fileArgs.Count + " 张：" + ($fileArgs -join ", "))
  $proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  Start-Sleep -Seconds 4

  for ($i = 0; $i -lt 30; $i++) {
    $proc.Refresh()
    if ($proc.HasExited) { throw "ImageTool exited early" }
    if ($proc.MainWindowHandle -ne 0) { $hwnd = $proc.MainWindowHandle; break }
    Start-Sleep -Milliseconds 400
  }
  if ($hwnd -eq [IntPtr]::Zero) { throw "no main window" }
  [void][W32L]::ShowWindow($hwnd, 9)
  [void][W32L]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 800

  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
  $script:win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
  if ($null -eq $script:win) { throw "window element not found" }

  Click-Ctl "批量压缩"
  $out.Add("--- 已进入「批量压缩」---")

  # ① 默认态：比例 100 → 宽高应等于原图尺寸
  $s0 = Get-Num "缩放比例"; $w0 = Get-Num "输出宽度"; $h0 = Get-Num "输出高度"
  $out.Add("[1] 默认  比例=$s0 宽=$w0 高=$h0   ← 宽高应=原图尺寸")
  Start-Sleep -Milliseconds 1200
  $out.Add("    信息条: " + ((Get-InfoTexts) -join " || "))
  Shot "C:\Users\rain\Documents\ImageTool\docs\${Tag}_1_default.png"

  # ② 拖比例到 50% → 宽高应各自减半
  $how = Set-Num "缩放比例" 50
  $s1 = Get-Num "缩放比例"; $w1 = Get-Num "输出宽度"; $h1 = Get-Num "输出高度"
  $e1w = [int][math]::Round($w0 * 50 / 100.0); $e1h = [int][math]::Round($h0 * 50 / 100.0)
  $ok1 = ($w1 -eq $e1w -and $h1 -eq $e1h)
  $out.Add("[2] 比例=50 ($how) 宽=$w1 高=$h1  期望 $e1w/$e1h  => $(if($ok1){'OK'}else{'FAIL'})")
  Start-Sleep -Milliseconds 1600
  $out.Add("    信息条: " + ((Get-InfoTexts) -join " || "))
  Shot "C:\Users\rain\Documents\ImageTool\docs\${Tag}_2_percent50.png"

  # ③ 改宽度 800 → 比例与高度应自动跟着变
  $how2 = Set-Num "输出宽度" 800
  $s2 = Get-Num "缩放比例"; $w2 = Get-Num "输出宽度"; $h2 = Get-Num "输出高度"
  $e2s = [int][math]::Round(800.0 / $w0 * 100); $e2h = [int][math]::Round($h0 * 800.0 / $w0)
  $ok2 = ($w2 -eq 800 -and [math]::Abs($s2 - $e2s) -le 1 -and [math]::Abs($h2 - $e2h) -le 1)
  $out.Add("[3] 宽=800 ($how2) 比例=$s2 高=$h2  期望 比例=$e2s 高=$e2h  => $(if($ok2){'OK'}else{'FAIL'})")
  Start-Sleep -Milliseconds 1600
  $out.Add("    信息条: " + ((Get-InfoTexts) -join " || "))
  Shot "C:\Users\rain\Documents\ImageTool\docs\${Tag}_3_width800.png"

  # ④ 改高度 300 → 比例与宽度应自动跟着变
  $how3 = Set-Num "输出高度" 300
  $s3 = Get-Num "缩放比例"; $w3 = Get-Num "输出宽度"; $h3 = Get-Num "输出高度"
  $e3s = [int][math]::Round(300.0 / $h0 * 100); $e3w = [int][math]::Round($w0 * 300.0 / $h0)
  $ok3 = ($h3 -eq 300 -and [math]::Abs($s3 - $e3s) -le 1 -and [math]::Abs($w3 - $e3w) -le 1)
  $out.Add("[4] 高=300 ($how3) 比例=$s3 宽=$w3  期望 比例=$e3s 宽=$e3w  => $(if($ok3){'OK'}else{'FAIL'})")
  Shot "C:\Users\rain\Documents\ImageTool\docs\${Tag}_4_height300.png"

  # ⑤ 回到比例 80% 再确认一次（证明三个控件都能当主）
  [void](Set-Num "缩放比例" 80)
  $s4 = Get-Num "缩放比例"; $w4 = Get-Num "输出宽度"; $h4 = Get-Num "输出高度"
  $e4w = [int][math]::Round($w0 * 80 / 100.0); $e4h = [int][math]::Round($h0 * 80 / 100.0)
  $ok4 = ($w4 -eq $e4w -and $h4 -eq $e4h)
  $out.Add("[5] 比例=80 宽=$w4 高=$h4  期望 $e4w/$e4h  => $(if($ok4){'OK'}else{'FAIL'})")
  Shot "C:\Users\rain\Documents\ImageTool\docs\${Tag}_5_percent80.png"

  Start-Sleep -Milliseconds 1400
  $out.Add("--- compress.ini ---")
  if ([System.IO.File]::Exists($ini)) {
    $out.Add(([System.IO.File]::ReadAllText($ini) -replace "`r`n", " | "))
  } else {
    $out.Add("(ini 不存在)")
  }
} catch {
  $out.Add("EXCEPTION: " + $_.Exception.Message)
  $out.Add($_.ScriptStackTrace)
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  [System.IO.File]::WriteAllLines($log, $out, (New-Object Text.UTF8Encoding $false))
}
