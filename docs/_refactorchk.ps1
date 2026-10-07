param(
  [string]$Src = "C:\Users\rain\Documents\ImageTool\docs\superres\testdata",
  [string]$Work = "C:\Users\rain\Documents\ImageTool\docs\_refactortest"
)
# 本轮重构后的回归探针：
#   A 出厂默认态 —— 宽/高显示「—」（不再是 0）、输出方式=原路径重命名、卡片说明是具体文件名示例
#   B 宽框能吃进数字、填回 0 又变回「—」（setSpecialValueText 不能把输入搞坏）
#   C 后缀清空 → 说明立刻变危险提示；点「开始压缩」被「后缀不能为空」拦下，且**一个文件都不产生**
#   D 后缀填回 _min → 说明恢复
$ErrorActionPreference = "Stop"
$out = New-Object System.Collections.Generic.List[string]
$log = "C:\Users\rain\Documents\ImageTool\docs\_refactorchk_log.txt"
$shot = "C:\Users\rain\Documents\ImageTool\docs\_refactorchk.png"
$ini = "C:\Users\rain\Documents\ImageTool\build\config\compress.ini"
$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W32R {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SetActiveWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool f);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  public struct RECT { public int Left, Top, Right, Bottom; }
  public const uint LEFTDOWN = 0x0002, LEFTUP = 0x0004;
  public static void Click(int x, int y) {
    SetCursorPos(x, y); System.Threading.Thread.Sleep(150);
    mouse_event(LEFTDOWN, 0, 0, 0, IntPtr.Zero); System.Threading.Thread.Sleep(70);
    mouse_event(LEFTUP, 0, 0, 0, IntPtr.Zero);
  }
  public static void ForceForeground(IntPtr h) {
    IntPtr fg = GetForegroundWindow(); uint dummy = 0;
    uint fgThread = GetWindowThreadProcessId(fg, out dummy); uint me = GetCurrentThreadId();
    ShowWindow(h, 9);
    if (fgThread != me) AttachThreadInput(me, fgThread, true);
    BringWindowToTop(h); SetForegroundWindow(h); SetActiveWindow(h);
    if (fgThread != me) AttachThreadInput(me, fgThread, false);
  }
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
[void][W32R]::SetProcessDPIAware()

$script:win = $null
$script:proc = $null
$script:hwnd = [IntPtr]::Zero

function Start-App() {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 800
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $fileArgs = @(Get-ChildItem -LiteralPath $Work -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
  $script:proc = Start-Process -FilePath $exe -ArgumentList $fileArgs -PassThru
  Start-Sleep -Seconds 5
  for ($i = 0; $i -lt 40; $i++) { $script:proc.Refresh(); if ($script:proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
  $script:hwnd = $script:proc.MainWindowHandle
  [void][W32R]::ForceForeground($script:hwnd)
  Start-Sleep -Milliseconds 800
  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $script:win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children,
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $script:proc.Id)))
  if ($null -eq $script:win) { throw "window element not found" }
}
function Nav-To([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $script:win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "not found: $name" }
  $p = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  Start-Sleep -Seconds 2
}
function El([string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $script:win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { throw "not found: $name" }
  return $el
}
# ⚠️ 卡片里的「标签」和「控件」常常同名（如 Text「输出方式」+ ComboBox「输出方式」），
#    按名字 FindFirst 会先撞上标签。要拿控件必须**连控件类型一起限定**。
function El2([string]$name, [string]$ct) {
  $c1 = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $c2 = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::$ct)
  $and = New-Object System.Windows.Automation.AndCondition($c1, $c2)
  $el = $script:win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $and)
  if ($null -eq $el) { throw "not found: $name ($ct)" }
  return $el
}
# UIA ValuePattern 读值（QLineEdit / QSpinBox / QComboBox 都支持）
function Val([string]$name) {
  $el = El $name
  $vp = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) { return $vp.Current.Value }
  return "(no ValuePattern)"
}
function Val2([string]$name, [string]$ct) {
  $el = El2 $name $ct
  $vp = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) { return $vp.Current.Value }
  return "(no ValuePattern)"
}
# ⚠️ 文本框用 ValuePattern 写：Qt 的 QLineEdit 会走 setText() → textChanged 正常发出
#    （下面的断言「写完说明文字跟着变」就是在证这条链路通）。
#    别用真键盘敲**字母**：中文输入法会把 "min" 吞进拼音候选，"_min" 变成「——」（实测踩过）。
#    数字不受影响，所以数字框仍用真键盘（见 Type-Into），顺便验证输入没被 specialValueText 弄坏。
function Set-Text([string]$name, [string]$text) {
  $el = El $name
  $vp = $null
  if (-not $el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) { throw "no ValuePattern: $name" }
  $vp.SetValue($text)
  Start-Sleep -Milliseconds 800
}
# 真键盘输入：点控件中心 → Ctrl+A → 打字 → Tab 提交
function Type-Into([string]$name, [string]$text) {
  $el = El $name
  $r = $el.Current.BoundingRectangle
  [W32R]::ForceForeground($script:hwnd)
  [void][W32R]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2))
  Start-Sleep -Milliseconds 400
  [System.Windows.Forms.SendKeys]::SendWait("^a")
  Start-Sleep -Milliseconds 200
  [System.Windows.Forms.SendKeys]::SendWait("{DEL}")
  Start-Sleep -Milliseconds 200
  if ($text -ne "") { [System.Windows.Forms.SendKeys]::SendWait($text) }
  Start-Sleep -Milliseconds 200
  [System.Windows.Forms.SendKeys]::SendWait("{TAB}")
  Start-Sleep -Milliseconds 800
}
# 「输出」卡片底部那行说明：objectName=Hint 的 Text，按内容前缀认
function Hint-Text() {
  $all = $script:win.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) {
    if ($e.Current.ControlType.ProgrammaticName -ne "ControlType.Text") { continue }
    $t = $e.Current.Name
    if ($t -like "写在源图旁*" -or $t -like "后缀为空*" -or $t -like "直接写回源文件*" -or $t -like "写到上面*") { return $t }
  }
  return "(hint not found)"
}
function Files-Here() {
  if (-not [System.IO.Directory]::Exists($Work)) { return @() }
  return @(Get-ChildItem -LiteralPath $Work -File | ForEach-Object { $_.Name })
}
function Reset-Work() {
  if ([System.IO.Directory]::Exists($Work)) { [System.IO.Directory]::Delete($Work, $true) }
  [void][System.IO.Directory]::CreateDirectory($Work)
  $exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
  $src = @(Get-ChildItem -LiteralPath $Src -File | Where-Object { $exts -contains $_.Extension.ToLower() } | Select-Object -First 2)
  foreach ($f in $src) { [System.IO.File]::Copy($f.FullName, (Join-Path $Work $f.Name), $true) }
}
# 后台 runspace 点「开始压缩」：它会弹模态框，主线程阻塞在模态循环里就没人去触发它了
function Click-RunBg() {
  $rs = [runspacefactory]::CreateRunspace(); $rs.ApartmentState = "STA"; $rs.Open()
  $ps = [powershell]::Create(); $ps.Runspace = $rs
  [void]$ps.AddScript({
    param($procId)
    Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
    $root = [System.Windows.Automation.AutomationElement]::RootElement
    $pc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $procId)
    $c  = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "开始压缩")
    foreach ($w in $root.FindAll([System.Windows.Automation.TreeScope]::Children, $pc)) {
      $el = $w.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
      if ($null -ne $el) { $p = $null; if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }; return }
    }
  }).AddArgument([int]$script:proc.Id)
  $script:bgPs = $ps; $script:bgRs = $rs
  [void]$ps.BeginInvoke()
}
function Click-BtnIn([IntPtr]$dlg, [string[]]$names) {
  $re = [System.Windows.Automation.AutomationElement]::FromHandle($dlg)
  foreach ($n in $names) {
    $el = $re.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
                        (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $n)))
    if ($null -ne $el) {
      $p = $null
      if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke(); return $n }
    }
  }
  return "(no button)"
}

try {
  Reset-Work
  if ([System.IO.File]::Exists($ini)) { [System.IO.File]::Delete($ini) }
  $out.Add("工作目录: $Work（2 张源图；ini 已删 → 出厂默认）")

  Start-App
  Nav-To "批量压缩"

  # ---- A 出厂默认态（注意：命令行传了图 → 已有选中图，宽/高是**按比例派生**出来的，
  #        所以这里期望的是源图尺寸 512 而不是「—」；「没选图时显示 —」由 _dump.ps1 覆盖）----
  $w = Val "输出宽度"; $h = Val "输出高度"
  $mode = Val2 "输出方式" "ComboBox"
  $hint = Hint-Text
  $out.Add("A 出厂默认态（已选中 512×512 的图）：")
  $out.Add("    宽='$w'   高='$h'   （期望 512 / 512 —— 比例 100% 派生自当前图）")
  $out.Add("    输出方式='$mode'   （期望「原路径重命名」）")
  $out.Add("    卡片说明='$hint'   （期望「写在源图旁：a.jpg → a_min.jpg」）")
  $out.Add("    A " + $(if ($w -eq "512" -and $h -eq "512" -and $mode -eq "原路径重命名" -and $hint -like "写在源图旁*") { "通过 ✓" } else { "不通过 ✗" }))

  # ---- B 宽框能进数字、回 0 又变「—」 ----
  Type-Into "输出宽度" "512"
  $w2 = Val "输出宽度"
  Type-Into "输出宽度" "0"
  $w3 = Val "输出宽度"
  $out.Add("B 宽框输入：填 512 → '$w2'（期望 512）；再填 0 → '$w3'（期望「—」）")
  $out.Add("    B " + $(if ($w2 -eq "512" -and $w3 -eq "—") { "通过 ✓" } else { "不通过 ✗" }))

  # ---- C 空后缀：说明变危险提示 + 被拦下 ----
  Set-Text "文件名后缀" ""
  $sfx1 = Val "文件名后缀"
  $hintC = Hint-Text
  $before = (Files-Here).Count
  Click-RunBg
  Start-Sleep -Seconds 4
  $dlg = [W32R]::FindByTitle([uint32]$script:proc.Id, "后缀不能为空")
  $clicked = "(框没出现)"
  if ($dlg -ne [IntPtr]::Zero) { $clicked = Click-BtnIn $dlg @("OK", "&OK", "确定") }
  Start-Sleep -Seconds 3
  $after = Files-Here
  $out.Add("C 空后缀：")
  $out.Add("    后缀框='$sfx1'   卡片说明='$hintC'   （期望「后缀为空 → 会覆盖源文件」）")
  $out.Add("    拦截框='后缀不能为空' → 点 $clicked")
  $out.Add("    目录文件：处理前 $before 个 → 处理后 $($after.Count) 个（期望不变）")
  $out.Add("        " + ($after -join " / "))
  $okC = ($sfx1 -eq "") -and ($hintC -like "后缀为空*") -and ($dlg -ne [IntPtr]::Zero) -and ($after.Count -eq $before)
  $out.Add("    C " + $(if ($okC) { "通过 ✓" } else { "不通过 ✗" }))
  try { $script:bgPs.Stop() } catch {}
  try { $script:bgRs.Close() } catch {}

  # ---- D 后缀填回 → 说明恢复 ----
  Set-Text "文件名后缀" "_min"
  $sfx2 = Val "文件名后缀"
  $hintD = Hint-Text
  $out.Add("D 后缀填回：后缀框='$sfx2'   卡片说明='$hintD'")
  $out.Add("    D " + $(if ($sfx2 -eq "_min" -and $hintD -eq "写在源图旁：a.jpg → a_min.jpg") { "通过 ✓" } else { "不通过 ✗" }))

  # 截图
  $r = New-Object W32R+RECT
  for ($i = 0; $i -lt 20; $i++) {
    [void][W32R]::GetWindowRect($script:hwnd, [ref]$r)
    if (($r.Right - $r.Left) -gt 100) { break }
    Start-Sleep -Milliseconds 300
  }
  $rw = $r.Right - $r.Left; $rh = $r.Bottom - $r.Top
  if ($rw -gt 100) {
    $bmp = New-Object System.Drawing.Bitmap($rw, $rh)
    $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
    [void][W32R]::PrintWindow($script:hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    $out.Add("shot $shot")
  }
} catch {
  $out.Add("EXCEPTION: " + $_.Exception.Message)
  $out.Add($_.ScriptStackTrace)
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  [System.IO.File]::WriteAllLines($log, $out, (New-Object Text.UTF8Encoding $false))
}
