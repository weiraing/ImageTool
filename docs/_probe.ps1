# 通用探针：启动应用 → 切模块/Tab → 在下拉框里选一项（真鼠标点击）→ 可选点一个按钮
#              → 再依次切到若干 Tab 各截一张图。
#
#   docs/_probe.ps1 -Nav 马赛克拼图 -Tab 画布与镶元 -Combo 参数预设 -Item probe `
#                   -Button 生成马赛克 -Shots 画布与镶元,颜色与权值
#
# ⚠️ 与 uidropdown.ps1 同源的两个坑：
#   1. UIA 的 SelectionItemPattern.Select() 不触发 Qt 的 currentIndexChanged → 必须真点鼠标；
#   2. PowerShell 5.1 读无 BOM 的 .ps1 会按 GBK 解码 → 本文件必须 UTF-8 with BOM（跑 fix-encoding.ps1）。
#
# ⚠️ Qt6 的下拉弹窗**不进 UIA 树** → -Combo/-Item（按 UIA 名字找条目再点）这条路走不通。
#    要改下拉框的当前项请用 **-WheelNav 控件名 -WheelSteps N**（正数 = 下一项）：
#      docs/_probe.ps1 -Nav 文档漂白矫正 -Files <图片目录> -Focus 处理范围 -WheelNav 处理范围 -WheelSteps 1 -Button 开始处理
param(
  [string]$Nav = "",
  [string]$Tab = "",
  [string]$Files = "",
  [string]$Combo = "",
  [string]$Item = "",
  [string]$Button = "",
  [string]$MouseNav = "",
  [string]$Focus = "",
  [string]$WheelNav = "",
  [int]$WheelSteps = 0,
  [string]$SetText = "",
  [string]$SetTarget = "文字输入框",
  [string[]]$Shots = @(),
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs",
  [string]$Prefix = "probe",
  [int]$After = 0,
  [int]$Wait = 6
)
$ErrorActionPreference = "Stop"
trap { Write-Output ("ERROR: " + $_.Exception.Message); exit 1 }
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class P32 {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  public struct RECT { public int Left, Top, Right, Bottom; }
  public const uint LEFTDOWN = 0x0002, LEFTUP = 0x0004, MOUSEEVENTF_WHEEL = 0x0800;
  public static void Click(int x, int y) {
    SetCursorPos(x, y);
    System.Threading.Thread.Sleep(150);
    mouse_event(LEFTDOWN, 0, 0, 0, IntPtr.Zero);
    System.Threading.Thread.Sleep(70);
    mouse_event(LEFTUP, 0, 0, 0, IntPtr.Zero);
  }
  // 把鼠标移到 (x,y) 后滚 |notches| 格。notches > 0 = 向下滚 = 下拉框选**下一项**
  // （QComboBox 的默认 wheelEvent 不需要焦点就会改 currentIndex）。
  // ⚠️ 常量名不能叫 WHEEL —— PowerShell 的成员查找**不区分大小写**，
  //    会和本方法 Wheel 撞名，报「[P32] 不包含名为 Wheel 的方法」（实为解析到了常量）。
  public static void Wheel(int x, int y, int notches) {
    SetCursorPos(x, y);
    System.Threading.Thread.Sleep(150);
    uint delta = unchecked((uint)(notches > 0 ? -120 : 120));
    for (int i = 0; i < System.Math.Abs(notches); i++) {
      mouse_event(MOUSEEVENTF_WHEEL, 0, 0, delta, IntPtr.Zero);
      System.Threading.Thread.Sleep(180);
    }
  }
  static uint want; static System.Collections.Generic.List<string> acc;
  static bool Cb(IntPtr h, IntPtr l) {
    uint p; GetWindowThreadProcessId(h, out p);
    if (p == want && IsWindowVisible(h)) {
      var t = new StringBuilder(256); GetWindowText(h, t, 256);
      var c = new StringBuilder(256); GetClassName(h, c, 256);
      acc.Add("   [" + c.ToString() + "] '" + t.ToString() + "'");
    }
    return true;
  }
  public static string[] ListWindows(uint pid) {
    want = pid; acc = new System.Collections.Generic.List<string>();
    EnumWindows(new EnumProc(Cb), IntPtr.Zero);
    return acc.ToArray();
  }
}
"@
[void][P32]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900
$proc = $null
# -Files 传一个目录：把里面的图片作为命令行参数交给 exe（= MainWindow::openFiles），
# 启动后左侧目录树就停在该目录并选中第一张 —— 批量/单张类操作需要先有「当前图片」。
if ($Files -ne "") {
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $fileArgs = @(Get-ChildItem -LiteralPath $Files -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  if ($fileArgs.Count -gt 0) {
    $proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  } else {
    $proc = Start-Process -FilePath $exe -PassThru
  }
} else {
  $proc = Start-Process -FilePath $exe -PassThru
}
Start-Sleep -Seconds $Wait
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq 0) { throw "no main window" }
[void][P32]::ShowWindow($hwnd, 9)
[void][P32]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 800

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "window not found" }

function Invoke-Name([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "not found: $name" }
  $p = $null; $s = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) { $s.Select() }
  Start-Sleep -Seconds 2
}

function Save-Window([string]$out) {
  $r = New-Object P32+RECT
  [void][P32]::GetWindowRect($hwnd, [ref]$r)
  $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($w, $hh)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][P32]::PrintWindow($hwnd, $hdc, 2)
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  Write-Output "saved $out  ${w}x${hh}"
}

if ($Nav -ne "") { Invoke-Name $Nav }
if ($Tab -ne "") { Invoke-Name $Tab }

# 用 UIA 的 ValuePattern 写文本 —— SendKeys 在本环境被拒（「拒绝访问」），剪贴板粘贴走不通
if ($SetText -ne "") {
  $tc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $SetTarget)
  $te = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $tc)
  if ($null -eq $te) { throw "set target not found: $SetTarget" }
  $vp = $null
  if ($te.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
    $vp.SetValue($SetText)
    Write-Output ("set text ok, " + $SetText.Length + " chars")
  } else {
    throw "no ValuePattern on $SetTarget"
  }
  Start-Sleep -Seconds 1
}

if ($MouseNav -ne "") {
  $mc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $MouseNav)
  $me = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $mc)
  if ($null -eq $me) { throw "mouse target not found: $MouseNav" }
  $mr = $me.Current.BoundingRectangle
  Write-Output ("mouse target '" + $MouseNav + "' " + [int]$mr.Width + "x" + [int]$mr.Height + " @ " + [int]$mr.X + "," + [int]$mr.Y + " cls=" + $me.Current.ClassName)
  [void][P32]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 500
  [void][P32]::Click([int]($mr.X + $mr.Width / 2), [int]($mr.Y + $mr.Height / 2))
  Start-Sleep -Seconds 2
  Save-Window ("$Dir\${Prefix}_mouse.png")
}

# 单独给某控件焦点（UIA SetFocus，不会展开下拉弹窗）。滚轮/键盘类操作常需要它。
if ($Focus -ne "") {
  $fc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $Focus)
  $fe = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $fc)
  if ($null -eq $fe) { throw "focus target not found: $Focus" }
  [void][P32]::SetForegroundWindow($hwnd)
  $fe.SetFocus()
  Start-Sleep -Milliseconds 500
  Write-Output ("focused '" + $Focus + "'")
}

# 滚轮改下拉框的当前项：Qt6 的下拉弹窗不进 UIA 树（-Combo/-Item 那条路走不通），
# 滚轮是唯一不需要「看得见弹窗」就能选中条目的办法（正数 = 下一项）。
# ⚠️ QComboBox 只在**有焦点**时才响应滚轮 → 先 UIA SetFocus（不会展开弹窗），再滚。
if ($WheelNav -ne "") {
  # ⚠️ 只按名字找会命中**同名的行标签**（QLabel 与它右边控件的 accessibleName 通常一样，
  #    标签在树里还排在前面）→ SetFocus 抛「目标元素无法接收焦点」，看起来像控件不可聚焦。
  #    先按「名字 + ComboBox」找，找不到再退回按名字找（兼容本来就传了别的控件类型的用法）。
  $wcond = New-Object System.Windows.Automation.AndCondition(
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::ComboBox)),
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $WheelNav)))
  $we = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $wcond)
  if ($null -eq $we) {
    $wc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $WheelNav)
    $we = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $wc)
  }
  if ($null -eq $we) { throw "wheel target not found: $WheelNav" }
  $wrb = $we.Current.BoundingRectangle
  Write-Output ("wheel target '" + $WheelNav + "' @ " + [int]($wrb.X + $wrb.Width / 2) + "," + [int]($wrb.Y + $wrb.Height / 2) + " steps=" + $WheelSteps)
  [void][P32]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 400
  $we.SetFocus()
  Start-Sleep -Milliseconds 400
  [P32]::Wheel([int]($wrb.X + $wrb.Width / 2), [int]($wrb.Y + $wrb.Height / 2), $WheelSteps)
  Start-Sleep -Milliseconds 800
  Save-Window ("$Dir\${Prefix}_wheel.png")
}

if ($Combo -ne "") {
  $cbCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::ComboBox)
  Write-Output "--- 窗口里所有 ComboBox ---"
  foreach ($c in $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cbCond)) {
    $rr = $c.Current.BoundingRectangle
    Write-Output ("   '" + $c.Current.Name + "'  " + [int]$rr.Width + "x" + [int]$rr.Height + " @ " + [int]$rr.X + "," + [int]$rr.Y + "  cls=" + $c.Current.ClassName)
  }
  $wr = New-Object P32+RECT
  [void][P32]::GetWindowRect($hwnd, [ref]$wr)
  Write-Output ("window rect @ " + $wr.Left + "," + $wr.Top + "  " + ($wr.Right - $wr.Left) + "x" + ($wr.Bottom - $wr.Top))
  $cc = New-Object System.Windows.Automation.AndCondition(
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::ComboBox)),
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $Combo)))
  $comboEl = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $cc)
  if ($null -eq $comboEl) { throw "combo not found: $Combo" }
  $cb = $comboEl.Current.BoundingRectangle
  Write-Output ("combo rect " + $cb.Width + "x" + $cb.Height + " @ " + $cb.X + "," + $cb.Y + "  enabled=" + $comboEl.Current.IsEnabled + " offscreen=" + $comboEl.Current.IsOffscreen)
  [void][P32]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 400
  $cx = [int]($cb.X + $cb.Width / 2); $cy = [int]($cb.Y + $cb.Height / 2)
  [void][P32]::Click($cx, $cy)
  Start-Sleep -Milliseconds 400
  [void][P32]::Click($cx, $cy)
  Start-Sleep -Milliseconds 1200
  Write-Output "--- 点击后进程内可见顶层窗口 ---"
  foreach ($line in [P32]::ListWindows([uint32]$proc.Id)) { Write-Output $line }
  Save-Window ("$Dir\${Prefix}_open.png")
  Write-Output "--- 点击后 combo 的子孙 ---"
  foreach ($d in $comboEl.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)) {
    $rr = $d.Current.BoundingRectangle
    Write-Output ("   [" + $d.Current.ControlType.ProgrammaticName + "] '" + $d.Current.Name + "' @ " + [int]$rr.X + "," + [int]$rr.Y)
  }
  if ($Item -ne "") {
    $ic = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $Item)
    $itemEl = $comboEl.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic)
    if ($null -eq $itemEl) { $itemEl = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $ic) }
    if ($null -eq $itemEl) {
      Write-Output "item not found: $Item"
      throw "item not found: $Item"
    }
    $ib = $itemEl.Current.BoundingRectangle
    Write-Output ("item rect " + $ib.Width + "x" + $ib.Height + " @ " + $ib.X + "," + $ib.Y)
    [void][P32]::Click([int]($ib.X + $ib.Width / 2), [int]($ib.Y + $ib.Height / 2))
    Start-Sleep -Seconds 2
  }
}

if ($Button -ne "") { Invoke-Name $Button }
Start-Sleep -Seconds 2
if ($After -gt 0) { Start-Sleep -Seconds $After }

$extra = [P32]::ListWindows([uint32]$proc.Id)
if ($extra.Count -gt 1) {
  Write-Output "--- 进程里还有其它顶层窗口（可能是模态提示）---"
  foreach ($line in $extra) { Write-Output $line }
}

$i = 0
foreach ($t in $Shots) {
  if ($t -ne "") { Invoke-Name $t }
  Start-Sleep -Seconds 1
  $i++
  Save-Window ("$Dir\${Prefix}_$i.png")
}
if ($i -eq 0) { Save-Window ("$Dir\${Prefix}_1.png") }

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
