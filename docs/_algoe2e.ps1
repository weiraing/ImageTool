param(
  [string]$Files = "C:\Users\rain\Documents\ImageTool\docs\superres\testdata",
  [int]$Algo = 1,          # 0 自动 / 1 面积平均 / 2 双三次 / 3 Lanczos / 4 最近邻
  [int]$Percent = 50,
  [string]$Tag = "algo1"
)
# 把 scaleAlgo 直接写进 ini（点下拉有鼠标坐标的不确定性），只验「参数 → 批量产物」这条链路。
$ErrorActionPreference = "Stop"
$out = New-Object System.Collections.Generic.List[string]
$log = "C:\Users\rain\Documents\ImageTool\docs\_algoe2e_log.txt"
$ini = "C:\Users\rain\Documents\ImageTool\build\config\compress.ini"
$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$outDir = Join-Path $Files "压缩输出"

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32F {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W32F]::SetProcessDPIAware()

try {
  if ([System.IO.Directory]::Exists($outDir)) { [System.IO.Directory]::Delete($outDir, $true) }
  if ([System.IO.File]::Exists($ini)) { [System.IO.File]::Delete($ini) }

  # 先跑一次让软件写出 ini，再改 scaleAlgo / scalePercent，然后重启跑批
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 800
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $fileArgs = @(Get-ChildItem -LiteralPath $Files -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  $proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  Start-Sleep -Seconds 5
  for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
  $hwnd = $proc.MainWindowHandle
  [void][W32F]::ShowWindow($hwnd, 9); [void][W32F]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 900

  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
  $win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
  if ($null -eq $win) { throw "window element not found" }

  $click = {
    param($name)
    $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
    $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
    if ($null -eq $el) { throw "not found: $name" }
    $p = $null; $t = $null
    if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
    elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$t)) { $t.Toggle() }
    Start-Sleep -Seconds 2
  }
  & $click "批量压缩"

  # 用 UIA 写 ini 会绕开界面 → 直接改文件后重启，等价于「用户设好参数再开软件」
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 900
  $txt = [System.IO.File]::ReadAllText($ini)
  $txt = [regex]::Replace($txt, "scaleAlgo=\d+", "scaleAlgo=$Algo")
  $txt = [regex]::Replace($txt, "scalePercent=\d+", "scalePercent=$Percent")
  $txt = [regex]::Replace($txt, "sizeMode=\d+", "sizeMode=1")
  [System.IO.File]::WriteAllText($ini, $txt, (New-Object Text.UTF8Encoding $false))
  $out.Add("ini 改写后: " + ($txt -replace "`r`n", " | "))

  $proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  Start-Sleep -Seconds 5
  for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
  $hwnd = $proc.MainWindowHandle
  [void][W32F]::ShowWindow($hwnd, 9); [void][W32F]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 900
  $win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children,
                         (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)))
  if ($null -eq $win) { throw "window element not found (2nd)" }
  & $click "批量压缩"

  # 读回界面上的算法下拉，确认 ini 真的生效了
  $cc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "缩放算法")
  $cands = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cc)
  foreach ($e in $cands) {
    if ($e.Current.ControlType.ProgrammaticName -eq "ControlType.ComboBox") {
      $vp = $null
      if ($e.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) { $out.Add("界面 缩放算法 = " + $vp.Current.Value) }
      break
    }
  }

  & $click "开始压缩"
  Start-Sleep -Seconds 14

  $all = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) {
    $n = $e.Current.Name
    if (-not [string]::IsNullOrEmpty($n) -and ($n -like "*总计*" -or $n -like "*成功*" -or $n -like "*失败*")) { $out.Add("汇总: " + $n) }
  }

  if (-not [System.IO.Directory]::Exists($outDir)) { throw "输出目录不存在: $outDir" }
  $md5 = [System.Security.Cryptography.MD5]::Create()
  foreach ($f in (Get-ChildItem -LiteralPath $outDir -File | Sort-Object Name)) {
    $h = [BitConverter]::ToString($md5.ComputeHash([System.IO.File]::ReadAllBytes($f.FullName))).Replace("-", "").Substring(0, 12)
    $out.Add(("  {0,-28} {1,9} B  md5={2}" -f $f.Name, $f.Length, $h))
  }
  $r = New-Object W32F+RECT
  [void][W32F]::GetWindowRect($hwnd, [ref]$r)
  $rw = $r.Right - $r.Left; $rh = $r.Bottom - $r.Top
  if ($rw -gt 100 -and $rh -gt 100) {
    $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
    $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
    [void][W32F]::PrintWindow($hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    $bmp.Save("C:\Users\rain\Documents\ImageTool\docs\_algoe2e_$Tag.png", [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
  }
} catch {
  $out.Add("EXCEPTION: " + $_.Exception.Message)
  $out.Add($_.ScriptStackTrace)
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  [System.IO.File]::WriteAllLines($log, $out, (New-Object Text.UTF8Encoding $false))
}
