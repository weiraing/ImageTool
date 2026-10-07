param(
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\_ref.txt",
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [switch]$MoreOptions
)
$ErrorActionPreference = "Continue"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $Out }
function Step($m) { $lines.Add("STEP " + $m); Flush }

try {
  Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
  Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32r {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
}
"@
  [void][W32r]::SetProcessDPIAware()

  Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 800
  $dir = Split-Path -Parent $Exe
  $proc = Start-Process -FilePath $Exe -WorkingDirectory $dir -PassThru
  Step ("started pid=" + $proc.Id)
  Start-Sleep -Seconds 9

  $AE = [System.Windows.Automation.AutomationElement]
  $root = $AE::RootElement
  $cond = New-Object System.Windows.Automation.PropertyCondition($AE::ProcessIdProperty, $proc.Id)

  function Dump-All($tag) {
    $lines.Add("")
    $lines.Add("################ $tag ################")
    $wins = $root.FindAll([System.Windows.Automation.TreeScope]::Children, $cond)
    $lines.Add("top windows = " + $wins.Count)
    for ($w = 0; $w -lt $wins.Count; $w++) {
      $win = $wins.Item($w)
      $lines.Add("")
      $lines.Add("=== WINDOW[" + $w + "] name='" + $win.Current.Name + "' class='" + $win.Current.ClassName + "' ===")
      try { $h = [IntPtr]$win.Current.NativeWindowHandle; [void][W32r]::ShowWindow($h, 9); [void][W32r]::SetForegroundWindow($h); Start-Sleep -Milliseconds 500 } catch { }
      # ComboBoxes + items
      $cc = New-Object System.Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [System.Windows.Automation.ControlType]::ComboBox)
      $combos = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cc)
      $lines.Add("-- combos = " + $combos.Count)
      for ($i = 0; $i -lt $combos.Count; $i++) {
        $cb = $combos.Item($i)
        $lines.Add("  COMBO[" + $i + "] name='" + $cb.Current.Name + "'")
        $ec = $null
        if ($cb.TryGetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern, [ref]$ec)) {
          try { $ec.Expand(); Start-Sleep -Milliseconds 300 } catch { }
        }
        $items = $cb.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
        for ($j = 0; $j -lt $items.Count; $j++) {
          $lines.Add("        [" + $j + "] '" + $items.Item($j).Current.Name + "'")
        }
        if ($null -ne $ec) { try { $ec.Collapse() } catch { } }
      }
      # Buttons
      $cb2 = New-Object System.Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)
      $btns = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cb2)
      $lines.Add("-- buttons = " + $btns.Count)
      for ($i = 0; $i -lt $btns.Count; $i++) {
        $lines.Add("  BTN[" + $i + "] '" + $btns.Item($i).Current.Name + "'")
      }
      Flush
    }
  }

  Dump-All "MAIN"

  if ($MoreOptions) {
    # 找 "More Options" 按钮并调用（名字从 UTF-8 文件读，避免传参乱码）
    $moName = "More Options"
    if (Test-Path "C:\Users\rain\Documents\ImageTool\docs\_mo_btn.txt") {
      $moName = (Get-Content "C:\Users\rain\Documents\ImageTool\docs\_mo_btn.txt" -Encoding UTF8 | Select-Object -First 1).Trim()
    }
    Step ("moName=" + $moName)
    $wins = $root.FindAll([System.Windows.Automation.TreeScope]::Children, $cond)
    for ($w = 0; $w -lt $wins.Count; $w++) {
      $win = $wins.Item($w)
      $nc = New-Object System.Windows.Automation.PropertyCondition($AE::NameProperty, $moName)
      $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $nc)
      if ($null -ne $el) {
        $inv = $null
        if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$inv)) { $inv.Invoke(); Step "moreoptions invoked" }
        else { Step "moreoptions no invoke" }
        break
      }
    }
    Start-Sleep -Seconds 3
    Dump-All "AFTER-MORE-OPTIONS"
  }

  Flush
} catch {
  $lines.Add("EXCEPTION: " + $_.Exception.Message)
  $lines.Add($_.ScriptStackTrace)
  Flush
}
