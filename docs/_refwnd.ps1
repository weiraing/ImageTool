param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\_refwnd.txt"
)
# AndreaMosaic 的控件不在主窗体子链里；下拉列表是独立顶层 ComboLBox。
# 对 ComboLBox 用 LB_GETCOUNT/LB_GETTEXT 直接读出项；并通过 GW_OWNER 找到 ComboBox。
$ErrorActionPreference = "Continue"
$lines = New-Object System.Collections.Generic.List[string]
function Flush { $lines | Out-File -Encoding utf8 $Out }

try {
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W32enum {
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
  [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageStrW(IntPtr h, uint m, IntPtr w, StringBuilder l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }

  public static string Desc(IntPtr h) {
    if (!IsWindow(h)) return "(not a window)";
    var sb = new StringBuilder(1024);
    GetClassNameW(h, sb, 1024);
    string cls = sb.ToString();
    sb.Clear(); GetWindowTextW(h, sb, 1024);
    string txt = sb.ToString();
    RECT r; GetWindowRect(h, out r);
    return cls + " id=" + GetDlgCtrlID(h) + " " + (IsWindowVisible(h) ? "vis" : "hid") +
           " rect=(" + r.L + "," + r.T + "," + (r.R - r.L) + "x" + (r.B - r.T) + ")" +
           (txt.Length > 0 ? " text='" + txt + "'" : "");
  }
  public static string[] Tops(uint want) {
    var res = new List<string>();
    EnumWindows(delegate(IntPtr h, IntPtr p) {
      uint pid; GetWindowThreadProcessId(h, out pid);
      if (want == 0 || pid == want) res.Add(h.ToInt64().ToString());
      return true;
    }, IntPtr.Zero);
    return res.ToArray();
  }
  // 读列表框项（ComboLBox 是 listbox）
  public static List<string> ListItems(IntPtr h) {
    var res = new List<string>();
    int n = (int)SendMessageW(h, 0x018B, IntPtr.Zero, IntPtr.Zero); // LB_GETCOUNT
    res.Add("LB items=" + n);
    for (int i = 0; i < n; i++) {
      int len = (int)SendMessageW(h, 0x018A, (IntPtr)i, IntPtr.Zero); // LB_GETTEXTLEN
      var b = new StringBuilder(len + 2);
      SendMessageStrW(h, 0x0189, (IntPtr)i, b); // LB_GETTEXT
      res.Add("   [" + i + "] '" + b.ToString() + "'");
    }
    return res;
  }
  // 读组合框项
  public static List<string> ComboItems(IntPtr h) {
    var res = new List<string>();
    int n = (int)SendMessageW(h, 0x0146, IntPtr.Zero, IntPtr.Zero); // CB_GETCOUNT
    res.Add("CB items=" + n);
    for (int i = 0; i < n; i++) {
      int len = (int)SendMessageW(h, 0x0149, (IntPtr)i, IntPtr.Zero); // CB_GETLBTEXTLEN
      var b = new StringBuilder(len + 2);
      SendMessageStrW(h, 0x0148, (IntPtr)i, b); // CB_GETLBTEXT
      res.Add("   [" + i + "] '" + b.ToString() + "'");
    }
    int cur = (int)SendMessageW(h, 0x0147, IntPtr.Zero, IntPtr.Zero);
    res.Add("CB current=" + cur);
    return res;
  }
}
"@ -ErrorAction Stop
} catch {
  $lines.Add("ADDTYPE FAIL: " + $_.Exception.Message); Flush; exit 1
}
[void][W32enum]::SetProcessDPIAware()

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900
$exeDir = Split-Path -Parent $Exe
$proc = Start-Process -FilePath $Exe -WorkingDirectory $exeDir -PassThru
$lines.Add("pid=" + $proc.Id); Flush
Start-Sleep -Seconds 6
$all = [W32enum]::Tops(0)
$lines.Add("ALL top windows = " + $all.Count)
foreach ($t in $all) {
  $hh = [IntPtr]([int64]$t)
  $d = [W32enum]::Desc($hh)
  if ($d -match "AndreaMosaic|ComboLBox|#32770|TForm|TApplication") { $lines.Add("   * " + $d) }
}
Flush
$tops = @($all | Where-Object {
    $hh = [IntPtr]([int64]$_)
    $dd = [W32enum]::Desc($hh)
    ($dd -match "ComboLBox") -or ($dd -match "AndreaMosaic")
  })
$lines.Add("top windows = " + $tops.Count + " exited=" + $proc.HasExited); Flush
$i = 0
foreach ($t in $tops) {
  $h = [IntPtr]([int64]$t)
  $cls = ([W32enum]::Desc($h) -split ' ')[0]
  $i++
  $lines.Add("")
  $lines.Add("--- TOP[$i] hwnd=$t  " + [W32enum]::Desc($h))
  if ($cls -eq "ComboLBox") {
    foreach ($s in [W32enum]::ListItems($h)) { $lines.Add("  " + $s) }
    $owner = [W32enum]::GetWindow($h, 4)   # GW_OWNER
    $lines.Add("  owner: " + [W32enum]::Desc($owner))
    if ([W32enum]::IsWindow($owner)) {
      foreach ($s in [W32enum]::ComboItems($owner)) { $lines.Add("    " + $s) }
      $lines.Add("  owner.parent: " + [W32enum]::Desc([W32enum]::GetParent($owner)))
    }
  }
  Flush
}
$lines.Add("DONE"); Flush
