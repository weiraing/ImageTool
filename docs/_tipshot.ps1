# 悬停到某个控件上，把它弹出的 tooltip **拍下来**（并顺带列出该进程所有可见顶层窗口）。
#
#   docs/_tipshot.ps1 -Find "引擎未就绪" -Out docs\_tip.png
#
# 为什么需要它：
#   · `_tip.ps1` 读 UIA 的 HelpText 在本项目**读不到东西** —— 实测 Qt 的 setToolTip()
#     并不写进 UIA HelpText（连「开始处理」这种确定有 tooltip 的按钮也是空的）；
#   · tooltip 是**独立顶层 HWND**（类名形如 Qt6xxQToolTip），主窗口的 PrintWindow 拍不到；
#   · 所以只能「真的把鼠标移上去 + 按类名找那个 HWND 再 PrintWindow」。
#
# ⚠️ 前置：应用要正在运行且已切到目标模块（本脚本不启动、不导航）。
# ⚠️ 挂在**鼠标穿透**控件（WA_TransparentForMouseEvents）上的 tooltip 永远不弹 ——
#    那种情况下本脚本会拍不到，先回去把那个属性去掉。
# ⚠️ 含中文的 .ps1 必须 UTF-8 with BOM + CRLF（跑 docs/fix-encoding.ps1）。
param(
  [string]$Find = "",
  # 退路：UIA 里找不到控件时按**窗口图片坐标**直接悬停（与 uishot.ps1 输出的 PNG 同一坐标系，
  # 原点 = 窗口左上角）。表格视口里的子控件（如结果表空态提示）就是这样——Qt 不把它挂进 UIA 树，
  # 只能用截图量出坐标再悬停。
  [string]$At = "",
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\_tip.png",
  [string]$Log = "",
  [int]$Hold = 1600          # 悬停后等多久（Qt tooltip 有 ~700ms 延迟）
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class T32 {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SetActiveWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool f);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  public struct RECT { public int Left, Top, Right, Bottom; }

  public static void ForceForeground(IntPtr h) {
    IntPtr fg = GetForegroundWindow();
    uint dummy = 0;
    uint fgThread = GetWindowThreadProcessId(fg, out dummy);
    uint me = GetCurrentThreadId();
    ShowWindow(h, 9);
    if (fgThread != me) AttachThreadInput(me, fgThread, true);
    BringWindowToTop(h); SetForegroundWindow(h); SetActiveWindow(h);
    if (fgThread != me) AttachThreadInput(me, fgThread, false);
  }

  static uint want; static List<string> acc; static IntPtr hit; static string needle;
  static bool Cb(IntPtr h, IntPtr l) {
    uint p; GetWindowThreadProcessId(h, out p);
    if (p == want && IsWindowVisible(h)) {
      var c = new StringBuilder(256); GetClassName(h, c, 256);
      var t = new StringBuilder(256); GetWindowText(h, t, 256);
      RECT r; GetWindowRect(h, out r);
      acc.Add("   [" + c.ToString() + "] '" + t.ToString() + "'  " + r.Left + "," + r.Top + "," + r.Right + "," + r.Bottom);
      if (needle != null && hit == IntPtr.Zero &&
          c.ToString().IndexOf(needle, StringComparison.OrdinalIgnoreCase) >= 0) hit = h;
    }
    return true;
  }
  // needle = 类名子串（如 "ToolTip"）；返回命中的 HWND，同时把窗口清单写进 outList
  public static IntPtr Scan(uint pid, string cls, out string[] outList) {
    want = pid; needle = cls; hit = IntPtr.Zero; acc = new List<string>();
    EnumWindows(new EnumProc(Cb), IntPtr.Zero);
    outList = acc.ToArray();
    return hit;
  }
}
"@
[void][T32]::SetProcessDPIAware()

$proc = Get-Process ImageTool -ErrorAction SilentlyContinue | Select-Object -First 1
if ($null -eq $proc) { throw "ImageTool 没在运行 —— 先跑 uishot.ps1 把它启动并导航好" }

$root = [System.Windows.Automation.AutomationElement]::RootElement
$pidCond = New-Object System.Windows.Automation.PropertyCondition(
  [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $proc.Id)
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $pidCond)
if ($null -eq $win) { throw "没找到主窗口" }

$all = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants,
                    [System.Windows.Automation.Condition]::TrueCondition)
$target = $null
foreach ($el in $all) {
  $n = $el.Current.Name
  if ($n -eq $null) { $n = "" }
  # ⚠️ 必须要求 $Find 非空 —— 空串会匹配到第一个元素（就是窗口本身），
  #    于是 -At 这条退路永远走不到。
  if ($Find -ne "" -and $n -like "*$Find*") { $target = $el; break }
}
$notes = New-Object System.Collections.Generic.List[string]
$cx = -1; $cy = -1
if ($null -ne $target) {
  $r = $target.Current.BoundingRectangle
  $notes.Add("target name='$($target.Current.Name)' rect=$r")
  $cx = [int]($r.Left + $r.Width / 2)
  $cy = [int]($r.Top + $r.Height / 2)
} elseif ($At -ne "") {
  $parts = $At -split ","
  $wr = $win.Current.BoundingRectangle
  $cx = [int]$wr.Left + [int]$parts[0]
  $cy = [int]$wr.Top + [int]$parts[1]
  $notes.Add("UIA 里没找到名字含 '$Find' 的控件 → 按 -At 直接悬停")
  $notes.Add("window rect=$wr  →  hover at $cx,$cy")
} else {
  $notes.Add("UIA 里没找到名字含 '$Find' 的控件，也没给 -At —— 无处可悬停")
}

if ($cx -ge 0) {
  [void][T32]::ForceForeground($win.Current.NativeWindowHandle)
  Start-Sleep -Milliseconds 400
  # 先落到别处再移进来：Qt 只在「进入控件」时起 tooltip 计时器，光标原地不动不会弹
  [void][T32]::SetCursorPos($cx + 60, $cy + 60)
  Start-Sleep -Milliseconds 250
  [void][T32]::SetCursorPos($cx, $cy)
  Start-Sleep -Milliseconds $Hold
}

$list = $null
$tipH = [T32]::Scan([uint32]$proc.Id, "ToolTip", [ref]$list)
$notes.Add("--- 该进程可见顶层窗口 ---")
foreach ($l in $list) { $notes.Add($l) }

if ($tipH -ne [IntPtr]::Zero) {
  $r = New-Object T32+RECT
  [void][T32]::GetWindowRect($tipH, [ref]$r)
  $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap($w, $h)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][T32]::PrintWindow($tipH, $hdc, 2)
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  $notes.Add("saved tooltip $Out ${w}x${h}")
} else {
  $notes.Add("没找到类名含 'ToolTip' 的可见窗口（tooltip 没弹出来？）")
}
$text = ($notes -join "`r`n")
if ($Log -ne "") { $text | Out-File -Encoding utf8 $Log }
Write-Output $text
