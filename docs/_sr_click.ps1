param(
  [string]$Nav = "",
  [string[]]$Invoke = @(),
  [int]$After = 5
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$proc = Get-Process ImageTool -ErrorAction Stop | Select-Object -First 1
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq [IntPtr]::Zero) { throw "no main window" }

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "window element not found" }

$click = {
  param($name)
  $nameCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $nameCond)
  if ($null -eq $el) { throw "control not found: $name" }
  $pat = $null; $sel = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) { $pat.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sel)) { $sel.Select() }
  Write-Host "clicked: $name"
  Start-Sleep -Seconds 2
}

if ($Nav -ne "") { & $click $Nav }
foreach ($iv in $Invoke) { if ($iv -ne "") { & $click $iv } }
if ($After -gt 0) { Start-Sleep -Seconds $After }
Write-Host "done"
