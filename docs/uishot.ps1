param(
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\shot.png",
  [string]$Nav = "",
  [string]$Files = "",
  [string[]]$Invoke = @(),
  [string]$Tab = "",
  [string]$Paste = "",      # 先聚焦名为 $PasteTarget 的控件，再把这段文字粘贴进去
  [string]$PasteTarget = "文字输入框",
  [int]$After = 0,
  [int]$Wait = 4,
  [int]$Show = 9            # 9=SW_RESTORE(默认) 3=SW_MAXIMIZE 6=SW_MINIMIZE
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32 {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W32]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
$proc = $null
if ($true) {
  $fileArgs = @()
  if ($Files -ne "") {
    $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
    $fileArgs = @(Get-ChildItem -LiteralPath $Files -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  }
  if ($fileArgs.Count -gt 0) {
    $proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  } else {
    $proc = Start-Process -FilePath $exe -PassThru
  }
  Start-Sleep -Seconds $Wait
}

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 30; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { throw "ImageTool exited early" }
  if ($proc.MainWindowHandle -ne 0) {
    $hwnd = $proc.MainWindowHandle
    break
  }
  Start-Sleep -Milliseconds 400
}
if ($hwnd -eq [IntPtr]::Zero) { throw "no main window" }

[void][W32]::ShowWindow($hwnd, $Show)
[void][W32]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 700

if ($Nav -ne "" -or $Invoke.Count -gt 0 -or $Tab -ne "" -or $Paste -ne "") {
  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
  $win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
  if ($null -eq $win) { throw "window element not found" }

  # 点一个控件（按 UIA 名称找，按可用模式依次尝试）
  $click = {
    param($name)
    $nameCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
    $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $nameCond)
    if ($null -eq $el) { throw "control not found: $name" }
    $pat = $null; $tg = $null; $sel = $null; $exp = $null
    if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pat)) {
      $pat.Invoke()
    } elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sel)) {
      $sel.Select()
    } elseif ($el.TryGetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern, [ref]$exp)) {
      $exp.Expand()
    } elseif ($el.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$tg)) {
      $tg.Toggle()
    }
    Start-Sleep -Seconds 2
  }

  # ① 先切到目标模块 / Tab
  if ($Nav -ne "") { & $click $Nav }
  if ($Tab -ne "") { & $click $Tab }

  # ② 粘贴文字：聚焦目标控件 → 剪贴板 + Ctrl+V
  #    （SendKeys 直接发中文会乱码，走剪贴板最稳）
  if ($Paste -ne "") {
    $pcond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $PasteTarget)
    $cands = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $pcond)
    if ($cands.Count -eq 0) { throw "paste target not found: $PasteTarget" }
    # ⚠️ 卡片（Group）常与卡内控件**同名** —— 「镶元尺寸」既是卡片的可访问名，也是
    #    里面那个数字框的可访问名；FindFirst 会先撞上卡片，卡片不可聚焦，
    #    SetFocus + Ctrl+V 就掉到别处，看起来像「粘贴没生效」。
    #    优先挑可键盘聚焦的那个（控件），实在没有才退回第一个。
    $pel = $null
    foreach ($c in $cands) { if ($c.Current.IsKeyboardFocusable) { $pel = $c; break } }
    if ($null -eq $pel) { $pel = $cands[0] }
    $pel.SetFocus()
    Start-Sleep -Milliseconds 500
    # 先全选：QLineEdit 粘贴是**插入**到光标处，旧值不清掉会拼成「2012014」，
    # 超出量程被整体拒掉 —— 用户看到的现象就成了「粘贴无效」。
    [System.Windows.Forms.SendKeys]::SendWait("^a")
    Start-Sleep -Milliseconds 200
    Set-Clipboard -Value $Paste
    Start-Sleep -Milliseconds 300
    [System.Windows.Forms.SendKeys]::SendWait("^v")
    Start-Sleep -Milliseconds 700
  }

  # ③ 再点动作按钮
  foreach ($iv in $Invoke) { if ($iv -ne "") { & $click $iv } }
}

if ($After -gt 0) { Start-Sleep -Seconds $After }

$r = New-Object W32+RECT
[void][W32]::GetWindowRect($hwnd, [ref]$r)
$rw = $r.Right - $r.Left
$rh = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap($rw, $rh)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[void][W32]::PrintWindow($hwnd, $hdc, 2)
$g.ReleaseHdc($hdc)
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output "saved $Out  ${rw}x${rh}"
