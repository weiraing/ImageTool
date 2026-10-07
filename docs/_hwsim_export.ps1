# 手写模拟「纸张底图预览 → 生成 → 导出」全链路验证。
#
# 背景（2026-10-07）：给 HwSimPage 加了 syncBackgroundPreview() —— 选中底图后立刻铺到预览画布，
# 同时清掉上一次的渲染结果并把「导出图片」收回禁用。要确认：
#   ① 没有结果时导出是禁用的；
#   ② 生成之后导出恢复可用；
#   ③ 生成之后**换纸**，导出重新变禁用（旧结果作废）；
#   ④ 换纸之后再生成仍能出图（渲染代次 bgGeneration_ 没把结果误丢）；
#   ⑤ 最后点导出，真能写出 PNG。
#
#   & docs\_hwsim_export.ps1 *>&1 | Out-File -Encoding utf8 docs\_hwsim_export.log
#
# ⚠️ 两个坑（都踩过）：
#   · 按钮可用性一律读 IsEnabled。别用「Invoke 抛不抛异常」判断禁用 ——
#     Qt 的 UIA Invoke 对 disabled 按钮是**静默忽略**（不报错、也不触发 clicked）。
#   · **导出必须放在最后一步**：导出成功会弹「导出完成」模态框，而 Qt 的对话框
#     **不进 UIA 树**（RootElement 的 Children 里找不到），脚本察觉不到却已被它挡住 ——
#     后续的滚轮/点击全部失效。所以「换纸」这类交互测试要排在导出之前。
#
# 前提：本文件必须 UTF-8 with BOM（跑 docs/fix-encoding.ps1）。
param(
  [int]$Wait = 6,
  [string]$OutDir = "C:\Users\rain\Documents\ImageTool\build\output",
  [string]$Ini = "C:\Users\rain\Documents\ImageTool\build\config\hwsim.ini"
)
$ErrorActionPreference = "Stop"
trap { Write-Output ("ERROR: " + $_.Exception.Message); exit 1 }
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class H32 {
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  // ⚠️ 常量名不能叫 WHEEL —— PowerShell 成员查找不区分大小写，会和下面的 Wheel() 撞名
  public const uint MOUSEEVENTF_WHEEL = 0x0800;
  // notches > 0 = 向下滚 = 下拉框选**下一项**
  public static void Wheel(int x, int y, int notches) {
    SetCursorPos(x, y);
    System.Threading.Thread.Sleep(150);
    uint delta = unchecked((uint)(notches > 0 ? -120 : 120));
    for (int i = 0; i < Math.Abs(notches); i++) {
      mouse_event(MOUSEEVENTF_WHEEL, 0, 0, delta, IntPtr.Zero);
      System.Threading.Thread.Sleep(180);
    }
  }
}
"@
[void][H32]::SetProcessDPIAware()

# 「当前选的是哪张纸」只能读参数文件 —— QComboBox 的 UIA Name 是 accessibleName（恒为「内置底图」），
# 拿不到当前项文字。
function CurrentBg() {
  $line = (Select-String -Path $Ini -Pattern '^bgPath=' -ErrorAction SilentlyContinue |
           Select-Object -First 1).Line
  if ($line) { return ($line -replace '^bgPath=', '') }
  return "(未读到)"
}

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800

$png = Join-Path $OutDir "0.png"
$beforeStamp = if (Test-Path $png) { (Get-Item $png).LastWriteTime } else { $null }
Write-Output ("0.png 原时间戳：" + $(if ($beforeStamp) { $beforeStamp } else { "(不存在)" }))

$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds $Wait
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq 0) { throw "no main window" }

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pc = New-Object System.Windows.Automation.PropertyCondition(
  [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pc)
if ($null -eq $win) { throw "window not found" }

function Find-ByName([string]$n) {
  $c = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::NameProperty, $n)
  return $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
}
function Find-Combo([string]$n) {
  $c = New-Object System.Windows.Automation.AndCondition(
    (New-Object System.Windows.Automation.PropertyCondition(
      [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
      [System.Windows.Automation.ControlType]::ComboBox)),
    (New-Object System.Windows.Automation.PropertyCondition(
      [System.Windows.Automation.AutomationElement]::NameProperty, $n)))
  return $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
}
function Click-ByName([string]$n) {
  $el = Find-ByName $n
  if ($null -eq $el) { throw "not found: $n" }
  $p = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  Start-Sleep -Seconds 2
}
function ExportEnabled() {
  $e = Find-ByName "导出图片"
  if ($null -eq $e) { throw "导出图片 not found" }
  return $e.Current.IsEnabled
}

Click-ByName "手写模拟"
Write-Output ("    启动时底图：" + (CurrentBg))
Write-Output ("① 还没生成结果：导出 enabled = " + (ExportEnabled) + "   [期望 False]")

$t = Find-ByName "文字输入框"
if ($null -eq $t) { throw "文字输入框 not found" }
$vp = $null
if ($t.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
  $vp.SetValue("测试手写模拟导出链路。")
} else { throw "no ValuePattern on 文字输入框" }
Start-Sleep -Milliseconds 800

Click-ByName "生成预览"
Start-Sleep -Seconds 5
Write-Output ("② 生成之后：导出 enabled = " + (ExportEnabled) + "   [期望 True]")

# ---- 换纸（滚轮改「内置底图」下拉）→ 旧结果作废，导出必须重新变禁用 ----
$bgBefore = CurrentBg
$combo = Find-Combo "内置底图"
if ($null -eq $combo) { throw "内置底图 combo not found" }
$rb = $combo.Current.BoundingRectangle
$cx = [int]($rb.X + $rb.Width / 2); $cy = [int]($rb.Y + $rb.Height / 2)
[void][H32]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 400
$combo.SetFocus()
Start-Sleep -Milliseconds 400
[H32]::Wheel($cx, $cy, -2)
Start-Sleep -Milliseconds 1200
$bgAfter = CurrentBg
Write-Output ("③ 换纸：" + $(if ($bgBefore -ne $bgAfter) { "已切换" } else { "**没换成功**" }))
Write-Output ("     " + (Split-Path $bgBefore -Leaf) + "  ->  " + (Split-Path $bgAfter -Leaf))
Write-Output ("     换纸后：导出 enabled = " + (ExportEnabled) + "   [期望 False —— 旧结果已作废]")

Click-ByName "生成预览"
Start-Sleep -Seconds 5
Write-Output ("④ 换纸后再生成：导出 enabled = " + (ExportEnabled) + "   [期望 True —— 代次判断没误丢结果]")

# ---- 导出放最后：成功会弹「导出完成」模态框，之后的交互全会被它挡住 ----
Click-ByName "导出图片"
Start-Sleep -Seconds 3
$afterStamp = if (Test-Path $png) { (Get-Item $png).LastWriteTime } else { $null }
Write-Output ("⑤ 点导出后 0.png 时间戳：" + $(if ($afterStamp) { $afterStamp } else { "(不存在)" }) +
              "   [期望比上面新]")

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
