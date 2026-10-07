param(
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs"
)
# 画布空态入口「点击或拖入图片」（CanvasDropZone）的回归验证。
#
#   A 空态：六个模块逐一进去，看这块在不在、在不在屏幕内（压缩/马赛克/手写/超分 各 1 个；
#          文档漂白 / 证件照 只有「输入侧」画布有 —— 结果画布已 setDropZoneEnabled(false)）
#   B 点击：从后台 runspace 点它（模态对话框会阻塞调用）→ 主线程等「打开图片」窗口出现
#          → 截图 → WM_CLOSE 关掉 → 确认窗口已消失
#   C 有图：带两个图片参数启动 → 画布有图 → 这块必须不可见
#
# ⚠️ 本文件必须是 UTF-8 with BOM + CRLF（改完跑 docs/fix-encoding.ps1），否则中文按 GBK 解析。
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W32dz {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public struct RECT { public int Left, Top, Right, Bottom; }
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
[void][W32dz]::SetProcessDPIAware()

$Exe = "C:\Users\rain\Documents\ImageTool\build\ImageTool.exe"
$Log = Join-Path $Dir "_dropzone_log.txt"
$Shot = Join-Path $Dir "_dropzone_dialog.png"
$lines = New-Object System.Collections.Generic.List[string]
function L($m) { $lines.Add([string]$m) }

$ZONE = "点击或拖入图片"
$MODS = @("证件照制作", "文档漂白矫正", "批量压缩", "马赛克拼图", "手写模拟", "图像超分与增强")
# 期望可见数：只有「输入侧」画布给入口
$Expect = @{ "证件照制作" = 1; "文档漂白矫正" = 1; "批量压缩" = 1; "马赛克拼图" = 1; "手写模拟" = 1; "图像超分与增强" = 1 }

function Start-App([string[]]$files) {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 900
  if ($files.Count -gt 0) { $p = Start-Process -FilePath $Exe -ArgumentList $files -PassThru }
  else { $p = Start-Process -FilePath $Exe -PassThru }
  Start-Sleep -Seconds 5
  for ($i = 0; $i -lt 40; $i++) {
    $p.Refresh()
    if ($p.MainWindowHandle -ne 0) { break }
    Start-Sleep -Milliseconds 400
  }
  if ($p.MainWindowHandle -eq 0) { throw "no main window" }
  return $p
}

function Win-Of($proc) {
  $root = [System.Windows.Automation.AutomationElement]::RootElement
  $pc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
  $w = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pc)
  if ($null -eq $w) { throw "window element not found" }
  return $w
}

function Click-ByName($win, $name) {
  # ⚠️ 卡片(Group) 与卡内控件常同名 → 用 AndCondition 锁 ControlType 也不够（这里全是按钮），
  #    所以优先挑能 Invoke 的那个。
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
  $cands = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
  foreach ($el in $cands) {
    $p = $null
    if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) {
      $p.Invoke()
      Start-Sleep -Seconds 2
      return
    }
  }
  throw "clickable control not found: $name"
}

function Zones($win) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $ZONE)
  return $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)
}

function Report-Zones($tag, $win, $mod) {
  $z = Zones $win
  $vis = 0
  $info = @()
  foreach ($e in $z) {
    $r = $e.Current.BoundingRectangle
    $off = $e.Current.IsOffscreen
    if (-not $off) { $vis++ }
    $info += ("{0}x{1}@{2},{3} off={4}" -f [int]$r.Width, [int]$r.Height, [int]$r.X, [int]$r.Y, $off)
  }
  L ("$tag $mod : 控件 $($z.Count) 个 / 可见 $vis  ->  " + ($info -join "  |  "))
  return $vis
}

$ok = $true

# ---------- A / B：空态 ----------
$proc = Start-App @()
try {
  $win = Win-Of $proc
  foreach ($m in $MODS) {
    Click-ByName $win $m
    $vis = Report-Zones "A" $win $m
    if ($vis -ne $Expect[$m]) { L ("   !! 期望可见 $($Expect[$m]) 个，实际 $vis 个"); $ok = $false }
  }

  # B：回到批量压缩，从后台 runspace 点那块
  Click-ByName $win "批量压缩"
  $rs = [runspacefactory]::CreateRunspace(); $rs.ApartmentState = "STA"; $rs.Open()
  $ps = [powershell]::Create(); $ps.Runspace = $rs
  [void]$ps.AddScript({
      param($procId, $name)
      Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
      $root = [System.Windows.Automation.AutomationElement]::RootElement
      $pc = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, $procId)
      $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, $name)
      foreach ($w in $root.FindAll([System.Windows.Automation.TreeScope]::Children, $pc)) {
        $el = $w.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
        if ($null -ne $el) {
          $p = $null
          if ($el.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke() }
          return
        }
      }
    }).AddArgument([int]$proc.Id).AddArgument($ZONE)
  $h = $ps.BeginInvoke()
  Start-Sleep -Seconds 4

  $dlg = [W32dz]::FindByTitle([uint32]$proc.Id, "打开图片")
  if ($dlg -eq [IntPtr]::Zero) {
    L "B 点击空态 -> 没等到「打开图片」对话框  !! 失败"
    $ok = $false
  } else {
    $r = New-Object W32dz+RECT
    [void][W32dz]::GetWindowRect($dlg, [ref]$r)
    $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
    L ("B 点击空态 -> 「打开图片」对话框 ${w}x${hh} 已弹出  OK")
    $bmp = New-Object System.Drawing.Bitmap($w, $hh)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [void][W32dz]::PrintWindow($dlg, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    [void][W32dz]::PostMessage($dlg, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)   # WM_CLOSE
    Start-Sleep -Seconds 2
    $gone = [W32dz]::FindByTitle([uint32]$proc.Id, "打开图片")
    if ($gone -eq [IntPtr]::Zero) { L "B 关掉对话框 -> 已消失  OK" }
    else { L "B 关掉对话框 -> 还在  !! 失败"; $ok = $false }
  }
  Start-Sleep -Seconds 1
  try { $ps.Stop() } catch {}
  try { $rs.Close() } catch {}
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
}

# ---------- C：有图 ----------
# ⚠️ 传进来的文件路径里**不能有隐藏目录**（如 C:\Users\x\AppData\...）：
#    FolderTreePanel::ensurePopulated 用 `QDir::Dirs|QDir::Files|NoDotAndDotDot` 列目录，
#    不带 QDir::Hidden —— 隐藏层不在树里，navigateTo 走到那一层 findChild 落空就 break，
#    结果是「树停在半路、图没选中、画布仍是空的」（第一次写这个脚本就踩了，日志里表现为
#    坐标与 A 段一模一样、off=False 全亮）。所以用 docs/ 下两个非隐藏的 jpg。
$f1 = Join-Path $Dir "ref_full_4.jpg"
$f2 = Join-Path $Dir "ref_full_5.jpg"
if (-not (Test-Path $f1) -or -not (Test-Path $f2)) { throw "测试源图不存在: $f1 / $f2" }
# 手写模拟例外：它的画布装的是**渲染产物**，光有底图还没有产物 → 空态入口仍应在（这是对的）
$ExpectImg = @{ "证件照制作" = 0; "文档漂白矫正" = 0; "批量压缩" = 0; "马赛克拼图" = 0;
                "手写模拟" = 1; "图像超分与增强" = 0 }
$proc2 = Start-App @($f1, $f2)
try {
  $win2 = Win-Of $proc2
  foreach ($m in $MODS) {
    Click-ByName $win2 $m
    Start-Sleep -Seconds 3   # 马赛克/超分要等一次预览算完
    $vis = Report-Zones "C" $win2 $m
    if ($vis -ne $ExpectImg[$m]) { L ("   !! 期望可见 $($ExpectImg[$m]) 个，实际 $vis 个"); $ok = $false }
  }
} finally {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
}

L ("RESULT: " + $(if ($ok) { "PASS" } else { "FAIL" }))
[System.IO.File]::WriteAllLines($Log, $lines, (New-Object Text.UTF8Encoding $false))
