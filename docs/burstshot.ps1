param(
  [string]$Dir = "D:\幻灯片\IP创作",
  [string]$Prefix = "C:\Users\rain\Documents\ImageTool\docs\_burst",
  [int]$Frames = 26,
  [int]$IntervalMs = 260,
  [string]$Nav = "马赛克拼图",
  [string]$Click = "",        # 稳定后要点的按钮名（点完立刻连拍）
  [int]$Settle = 5,           # 点它之前的等待秒数（等载库 / 等预览就绪）
  [string]$Strip = ""         # "x,y,w,h"（窗口内坐标，物理像素）→ 改用屏幕快照抓这条窄带
)
# ============================================================================
# burstshot.ps1 —— 连拍抓「一闪而过」的界面状态（进度条 / 忙碌提示 / 动画）。
#
# 为什么需要它：uishot.ps1 每点一个控件后会固定 Start-Sleep 2 —— 对「生成马赛克」这类
# 100~200ms 的动作，等它截图时进度条早就藏起来了，截出来永远是「没在忙」的假象。
# 这里点完**立刻**开始连拍，帧间隔可以压到 0。
#
# 用法（PowerShell 工具不回显 stdout，记得重定向）：
#   & docs\burstshot.ps1 -Dir "D:\素材" -Nav "马赛克拼图" -Settle 6 `
#       -Click "生成马赛克" -Frames 26 -IntervalMs 120 *>&1 | Out-File -Encoding utf8 docs\_b.log
#
#   · 默认走 PrintWindow 抓整窗：一帧 ~200ms，够抓「秒级」的忙状态。
#   · -Strip "x,y,w,h" 改抓**一小条**（CopyFromScreen）：一帧 ~15ms，100ms 级的动作也抓得到。
#     ⚠️ 实测屏幕坐标与窗口矩形**对不上**（差几十像素，DWM 阴影边框所致）——
#        用 -Strip 前先拿整窗帧标定偏移，不确定就老实用整窗模式。
#   · -Click 留空 = 只导航不点，纯连拍（适合抓启动期的载库）。
#   · 想让它持续得久一点，可以把参数调成「重活」：例如马赛克把「单位」改成
#     「块镶元 x 行」、数值填 1000 → 网格被 4px 地板撑到 85 万格，生成要好几秒。
#     （测完记得把 ini 改回来；改之前先备份。）
#
# 拍完怎么找目标：`python _png.py find 帧.png x0 y0 x1 y1 "#2F6FEB"`（强调色）逐帧扫，
# 输出包围盒；宽高就是控件的实际尺寸（物理像素 ÷1.5 = 逻辑像素）。
# ⚠️ 帧里的 y 是**真实像素**坐标，别拿 Read 预览图上的坐标直接用 —— 2000×1310 的截图
#    预览会缩到约 1080 宽（≈×0.54），照预览坐标去扫会整整差一倍（踩过：明明拍到了却说没有）。
# ============================================================================
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32P {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W32P]::SetProcessDPIAware()

$exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800

$exts = @('.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp')
$args_ = @(Get-ChildItem -LiteralPath $Dir -File | Where-Object { $exts -contains $_.Extension.ToLower() } | ForEach-Object { $_.FullName })
Write-Output ("launch args: " + $args_.Count)
if ($args_.Count -gt 0) { $proc = Start-Process -FilePath $exe -ArgumentList $args_ -PassThru }
else { $proc = Start-Process -FilePath $exe -PassThru }

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 100; $i++) {
  $proc.Refresh()
  if ($proc.HasExited) { throw "ImageTool exited early" }
  if ($proc.MainWindowHandle -ne 0) { $hwnd = $proc.MainWindowHandle; break }
  Start-Sleep -Milliseconds 100
}
if ($hwnd -eq [IntPtr]::Zero) { throw "no main window" }
[void][W32P]::ShowWindow($hwnd, 9)
[void][W32P]::SetForegroundWindow($hwnd)

# 切到目标模块（不等 2 秒）
$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
$doClick = {
  param($name)
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $el = $win.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
  if ($null -eq $el) { Write-Output "control not found: $name"; return }
  $p = $null; $s = $null
  if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
  elseif ($el.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) { $s.Select() }
}
if ($null -ne $win -and $Nav -ne "") { & $doClick $Nav }

if ($Click -ne "") {
  Start-Sleep -Seconds $Settle
  [void][W32P]::SetForegroundWindow($hwnd)
  & $doClick $Click          # 点完立刻连拍，中间不 sleep
}

$r = New-Object W32P+RECT
[void][W32P]::GetWindowRect($hwnd, [ref]$r)
Write-Output ("window: {0}x{1} at ({2},{3})" -f ($r.Right - $r.Left), ($r.Bottom - $r.Top), $r.Left, $r.Top)

$sw = $sh = 0
$sx = $sy = 0
if ($Strip -ne "") {
  $p = $Strip.Split(',')
  $sx = $r.Left + [int]$p[0]
  $sy = $r.Top + [int]$p[1]
  $sw = [int]$p[2]
  $sh = [int]$p[3]
  Write-Output ("strip: screen ({0},{1}) {2}x{3}" -f $sx, $sy, $sw, $sh)
}

for ($f = 0; $f -lt $Frames; $f++) {
  if ($Strip -ne "") {
    # 窄带快照：CopyFromScreen 一帧 ~15ms，够抓 100ms 级的生成
    $bmp = New-Object System.Drawing.Bitmap($sw, $sh)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    try {
      $g.CopyFromScreen($sx, $sy, 0, 0, (New-Object System.Drawing.Size($sw, $sh)))
    } catch {
      Write-Output ("CopyFromScreen failed: " + $_.Exception.Message)
      $g.Dispose(); $bmp.Dispose()
      break
    }
    $g.Dispose()
  } else {
    $r2 = New-Object W32P+RECT
    [void][W32P]::GetWindowRect($hwnd, [ref]$r2)
    $w = $r2.Right - $r2.Left
    $h = $r2.Bottom - $r2.Top
    if ($w -le 0 -or $h -le 0) { continue }
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [void][W32P]::PrintWindow($hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc)
    $g.Dispose()
  }
  $bmp.Save(("{0}_{1:d2}.png" -f $Prefix, $f), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  if ($IntervalMs -gt 0) { Start-Sleep -Milliseconds $IntervalMs }
}
Write-Output ("saved {0} frames -> {1}_00.png ..." -f $Frames, $Prefix)
Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force

