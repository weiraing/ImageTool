param(
  [string]$Out   = "C:\Users\rain\Documents\ImageTool\docs\screen.png",
  [string]$Nav   = "",
  [string]$Tab   = "",
  [string]$Files = "",
  [string]$Expand = "",     # 要展开的下拉框 accessibleName，逗号分隔（会逐个展开并分别截图）
  [int]$After = 4,
  [int]$Wait  = 8
)
# 真实抓屏（CopyFromScreen）—— PrintWindow 抓不到的都用它复核：
#   · QComboBox 的弹层（是独立顶层窗口）
#   · 系统菜单 / 右键菜单 / 消息框
# 用法示例：
#   .\screencap.ps1 -Nav 马赛克拼图 -Tab 画布与镶元 -Expand "样式" -Out out.png
#   .\screencap.ps1 -Files docs\testdata -Nav 马赛克拼图 -Out out.png
$ErrorActionPreference = "Stop"
$log = [IO.Path]::ChangeExtension($Out, ".log")
if (Test-Path $log) { Remove-Item $log -Force }
function L($m) { $m | Out-File -Append -Encoding utf8 $log }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32cap {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
"@
[void][W32cap]::SetProcessDPIAware()

$exe  = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$root = [System.Windows.Automation.AutomationElement]::RootElement
$AE   = [System.Windows.Automation.AutomationElement]
$TS   = [System.Windows.Automation.TreeScope]

function Shot($path) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
  $g.Dispose()
  $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  L "saved $path"
}

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900
$argList = @()
if ($Files -ne "") { $argList += $Files }
$proc = Start-Process -FilePath $exe -ArgumentList $argList -PassThru
Start-Sleep -Seconds $Wait
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }

$pidCond = New-Object System.Windows.Automation.PropertyCondition($AE::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst($TS::Children, $pidCond)
if ($null -eq $win) { L "ERR: 找不到主窗口"; exit 1 }
[void][W32cap]::ShowWindow([IntPtr]$win.Current.NativeWindowHandle, 9)
[void][W32cap]::SetForegroundWindow([IntPtr]$win.Current.NativeWindowHandle)
Start-Sleep -Milliseconds 700

# 导航
if ($Nav -ne "") {
  $nc = New-Object System.Windows.Automation.PropertyCondition($AE::NameProperty, $Nav)
  $el = $win.FindFirst($TS::Descendants, $nc)
  if ($null -ne $el) {
    $ip = $null; $sp = $null
    if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$ip)) { $ip.Invoke() }
    elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sp)) { $sp.Select() }
    L "nav -> $Nav"
  } else { L "WARN: 找不到导航项 $Nav" }
}
Start-Sleep -Seconds $After

# 切 Tab
if ($Tab -ne "") {
  $tc = New-Object System.Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [System.Windows.Automation.ControlType]::TabItem)
  $tabs = $win.FindAll($TS::Descendants, $tc)
  for ($i = 0; $i -lt $tabs.Count; $i++) {
    if ($tabs.Item($i).Current.Name -eq $Tab) {
      $sp = $null
      if ($tabs.Item($i).TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sp)) { $sp.Select() }
      L "tab -> $Tab"
      break
    }
  }
  Start-Sleep -Milliseconds 900
}

if ($Expand -eq "") {
  Shot $Out
} else {
  # 逐个展开下拉，各截一张 <Out 去扩展名>_<序号><扩展名>
  $dir  = [IO.Path]::GetDirectoryName($Out)
  $base = [IO.Path]::GetFileNameWithoutExtension($Out)
  $ext  = [IO.Path]::GetExtension($Out)
  $cc   = New-Object System.Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [System.Windows.Automation.ControlType]::ComboBox)
  $names = $Expand -split ","
  $idx = 0
  foreach ($nm in $names) {
    $nm = $nm.Trim()
    if ($nm -eq "") { continue }
    $idx++
    $combos = $win.FindAll($TS::Descendants, $cc)
    $hit = $false
    for ($i = 0; $i -lt $combos.Count; $i++) {
      if ($combos.Item($i).Current.Name -eq $nm) {
        $exp = $null
        if ($combos.Item($i).TryGetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern, [ref]$exp)) {
          $exp.Expand(); $hit = $true
        }
      }
    }
    L "expand $nm -> $hit"
    Start-Sleep -Milliseconds 1200
    Shot ("{0}\{1}_{2}{3}" -f $dir, $base, $idx, $ext)
    [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
    Start-Sleep -Milliseconds 500
  }
}

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
L "done"
