# 关掉一个**独立顶层窗口**（模态对话框 / 文件对话框），用来在自动化里模拟用户点「取消」。
#
#   docs/_closedlg.ps1 -Title "选择手写字体"
#
# 为什么需要它：`QFileDialog::getOpenFileName` 弹的是**原生 #32770 对话框**，它会挡住后续
# 一切 UIA 操作，而 `docs/*.ps1` 都没有「关掉它」的能力 —— 以前只能 `Stop-Process` 整个进程，
# 那样就验证不了「用户取消之后界面有没有回到正确状态」（重启当然是对的）。
#
# ⚠️ 用 `WindowPattern.Close()`（等价于点标题栏 X / 取消），不要 SendKeys {ESC}：
#    焦点不一定在那个窗口上，按键会落到主窗口去。
# ⚠️ 模态框是**独立顶层窗口**，只能从 RootElement 的 Children 里找，Descendants 找不到。
param(
  [string]$Title = "",
  [int]$Wait = 0        # >0 时先等这么久（给对话框弹出来的时间）
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase

if ($Wait -gt 0) { Start-Sleep -Milliseconds $Wait }
if ($Title -eq "") { throw "need -Title" }

$root = [System.Windows.Automation.AutomationElement]::RootElement
$cond = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::NameProperty, $Title)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $cond)
if ($null -eq $win) { throw "window not found: $Title" }

$cp = $null
if (-not $win.TryGetCurrentPattern([System.Windows.Automation.WindowPattern]::Pattern, [ref]$cp)) {
  throw "no WindowPattern on: $Title"
}
$cp.Close()
Write-Output "closed: $Title"
