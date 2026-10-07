param(
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\_combos.txt",
  [string]$Files = "",
  [string]$Nav = "",
  [int]$TabCount = 0
)
$ErrorActionPreference = "Continue"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $Out }
function Step($m) { $lines.Add("STEP " + $m); Flush }

try {
  Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
  Step "addtype1"
  Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32d {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
}
"@
  Step "addtype2"
  [void][W32d]::SetProcessDPIAware()
  Step "dpiaware"

  $exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Step "killed"
  Start-Sleep -Milliseconds 900

  $fa = @()
  if ($Files -ne "") {
    $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
    $fa = @(Get-ChildItem -LiteralPath $Files -File -ErrorAction SilentlyContinue | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  }
  Step ("files=" + $fa.Count)
  if ($fa.Count -gt 0) { $proc = Start-Process -FilePath $exe -ArgumentList $fa -PassThru }
  else { $proc = Start-Process -FilePath $exe -PassThru }
  Step ("started pid=" + $proc.Id)
  Start-Sleep -Seconds 7

  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $cond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
  $win = $null
  for ($i = 0; $i -lt 30; $i++) {
    $win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $cond)
    if ($null -ne $win) { break }
    Start-Sleep -Milliseconds 400
  }
  if ($null -eq $win) { Step "NO WINDOW"; Flush; exit }
  Step "window ok"
  $h = [IntPtr]$win.Current.NativeWindowHandle
  [void][W32d]::ShowWindow($h, 9)
  [void][W32d]::SetForegroundWindow($h)
  Start-Sleep -Milliseconds 700

  function Select-TabIndex($idx) {
    $ct = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::TabItem)
    $tis = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $ct)
    if ($idx -ge $tis.Count) { return $false }
    $sel = $null
    if ($tis.Item($idx).TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sel)) { $sel.Select(); return $true }
    return $false
  }

  $cc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::ComboBox)
  function Dump-Combos($tag) {
    $lines.Add("")
    $lines.Add("##### $tag #####")
    $combos = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cc)
    $lines.Add("combo count = " + $combos.Count)
    for ($i = 0; $i -lt $combos.Count; $i++) {
      $cb = $combos.Item($i)
      $lines.Add("--- [" + $i + "] name='" + $cb.Current.Name + "' ---")
      $ec = $null
      if ($cb.TryGetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern, [ref]$ec)) {
        try { $ec.Expand(); Start-Sleep -Milliseconds 260 } catch { }
      }
      $items = $cb.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
      for ($j = 0; $j -lt $items.Count; $j++) {
        $lines.Add("      [" + $j + "] '" + $items.Item($j).Current.Name + "'")
      }
      if ($null -ne $ec) { try { $ec.Collapse() } catch { } }
    }
  }

  # 先导航到第三个模块（马赛克拼图）—— 按导航按钮的序号定位，避免传中文
  $cb2 = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)
  $btns = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cb2)
  Step ("buttons=" + $btns.Count)
  # 导航项不在 Button 类型里 —— 直接按名字在整棵树上找（名字从 UTF-8 文件读，避免传参乱码）
  $navName = ""
  if (Test-Path "C:\Users\rain\Documents\ImageTool\docs\_nav.txt") {
    $navName = (Get-Content "C:\Users\rain\Documents\ImageTool\docs\_nav.txt" -Encoding UTF8 | Select-Object -First 1).Trim()
  }
  Step ("navName len=" + $navName.Length)
  if ($navName -ne "") {
    $nc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $navName)
    $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $nc)
    if ($null -ne $el) {
      $sel = $null; $inv = $null; $tg = $null
      if ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sel)) { $sel.Select(); Step "nav sel" }
      elseif ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$inv)) { $inv.Invoke(); Step "nav inv" }
      elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tg)) { $tg.Toggle(); Step "nav tog" }
      else { Step "nav no pattern" }
    } else { Step "nav not found" }
  }
  Start-Sleep -Seconds 4

  $ct = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::TabItem)
  $tis = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $ct)
  Step ("tabitems=" + $tis.Count)
  if ($TabCount -le 0) { $TabCount = $tis.Count }
  for ($k = 0; $k -lt $TabCount; $k++) {
    [void](Select-TabIndex $k)
    Start-Sleep -Milliseconds 900
    $nm = ""
    if ($k -lt $tis.Count) { $nm = $tis.Item($k).Current.Name }
    Dump-Combos ("TAB" + $k + " " + $nm)
    Flush
  }

  $lines.Add("")
  $lines.Add("=== CHECKBOXES ===")
  $cck = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::CheckBox)
  $cks = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cck)
  for ($j = 0; $j -lt $cks.Count; $j++) { $lines.Add("  '" + $cks.Item($j).Current.Name + "'") }
  Flush
} catch {
  $lines.Add("EXCEPTION: " + $_.Exception.Message)
  $lines.Add($_.ScriptStackTrace)
  Flush
}
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
