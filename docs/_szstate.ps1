param(
  [string]$Files = "C:\Users\rain\Documents\ImageTool\docs\superres\testdata"
)
$ErrorActionPreference = "Stop"
$out = New-Object System.Collections.Generic.List[string]
$log = "C:\Users\rain\Documents\ImageTool\docs\_szstate_log.txt"

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W32S {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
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
[void][W32S]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$ini = "C:\Users\rain\Documents\ImageTool\build\config\compress.ini"
$script:win = $null
$script:proc = $null

function Start-App() {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 800
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $fileArgs = @(Get-ChildItem -LiteralPath $Files -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  $script:proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  Start-Sleep -Seconds 5
  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $script:proc.Id)
  $script:win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
  if ($null -eq $script:win) { throw "window element not found" }
}
function Find-Ctl([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $cands = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($cands.Count -eq 0) { throw "control not found: $name" }
  foreach ($e in $cands) { if ($e.Current.IsKeyboardFocusable) { return $e } }
  return $cands[0]
}
function Nav-To([string]$name) {
  $el = Find-Ctl $name
  $p = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  Start-Sleep -Seconds 2
}
function Get-Num([string]$name) {
  $el = Find-Ctl $name
  $rv = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) { return [int]$rv.Current.Value }
  throw "no range value on $name"
}
function Set-Num([string]$name, [int]$value) {
  $el = Find-Ctl $name
  $rv = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern, [ref]$rv)) { $rv.SetValue($value); Start-Sleep -Milliseconds 900; return }
  throw "cannot set $name"
}
function State() {
  return ("比例=" + (Get-Num "缩放比例") + " 宽=" + (Get-Num "输出宽度") + " 高=" + (Get-Num "输出高度"))
}
function IniText() {
  if (-not [System.IO.File]::Exists($ini)) { return "(无 ini)" }
  return ([System.IO.File]::ReadAllText($ini) -replace "`r`n", " | ")
}
# 点「参数重置」：模态框会阻塞，必须放后台 runspace
function Click-Reset() {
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
      if ($null -ne $el) {
        $p = $null
        if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
        return
      }
    }
  }).AddArgument([int]$script:proc.Id).AddArgument("参数重置")
  [void]$ps.BeginInvoke()
  Start-Sleep -Seconds 3
  $dlg = [W32S]::FindByTitle([uint32]$script:proc.Id, "参数重置")
  if ($dlg -eq [IntPtr]::Zero) { throw "重置确认框没出现" }
  $re = [System.Windows.Automation.AutomationElement]::FromHandle($dlg)
  $yesCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "Yes")
  $yes = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $yesCond)
  if ($null -eq $yes) {
    $yesCond2 = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "&Yes")
    $yes = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $yesCond2)
  }
  if ($null -eq $yes) { throw "找不到 Yes 按钮" }
  $p2 = $null
  if ($yes.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p2)) { $p2.Invoke() }
  Start-Sleep -Seconds 2
  try { $ps.Stop() } catch {}
  try { $rs.Close() } catch {}
}

try {
  if ([System.IO.File]::Exists($ini)) { [System.IO.File]::Delete($ini) }

  # ---- A：设「统一宽度 800」 ----
  Start-App
  Nav-To "批量压缩"
  Set-Num "输出宽度" 800
  $out.Add("[A] 设宽=800        " + (State) + "   期望 比例=156 宽=800 高=800")
  Start-Sleep -Milliseconds 1000
  $out.Add("    ini: " + (IniText))

  # ---- B：重启后应恢复（loadSettings + updateSizeFieldsFromMode）----
  Start-App
  Nav-To "批量压缩"
  Start-Sleep -Milliseconds 800
  $out.Add("[B] 重启后          " + (State) + "   期望 比例=156 宽=800 高=800")

  # ---- C：参数重置 → 回出厂（比例 100 / 宽高 = 原图尺寸）----
  Click-Reset
  $out.Add("[C] 参数重置后      " + (State) + "   期望 比例=100 宽=512 高=512")
  Start-Sleep -Milliseconds 1200
  $out.Add("    ini: " + (IniText))
} catch {
  $out.Add("EXCEPTION: " + $_.Exception.Message)
  $out.Add($_.ScriptStackTrace)
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  [System.IO.File]::WriteAllLines($log, $out, (New-Object Text.UTF8Encoding $false))
}
