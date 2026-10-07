param(
  [string]$Exe = "C:\Users\rain\AppData\Local\Temp\amos_ref\AndreaMosaic.exe",
  [string]$Img = "C:\Users\rain\Documents\ImageTool\docs\_refsrc.jpg",
  [string]$Dir = "C:\Users\rain\Documents\ImageTool\docs"
)
# 用 UIA 操作 Win32 文件对话框（标准对话框 UIA 支持良好）：
#  1) 启动 AndreaMosaic 并把主窗移到 (0,0) 1400x1000
#  2) 点「马赛克源图 +」按钮（坐标已由截图校准）
#  3) UIA 找到「打开」对话框，给文件名 Edit 设值，Invoke「打开」按钮
#  4) 截屏；再点右上角扳手（更多选项），截屏
$ErrorActionPreference = "Continue"
$log = Join-Path $Dir "_refuia.log"
if (Test-Path $log) { Remove-Item $log -Force }
function L($m) { $m | Out-File -Append -Encoding utf8 $log }

try {
  Add-Type -AssemblyName System.Windows.Forms, System.Drawing
  Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
  Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W32x {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool repaint);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
}
"@ -ErrorAction Stop
} catch { L ("ADDTYPE FAIL: " + $_.Exception.Message); exit 1 }
[void][W32x]::SetProcessDPIAware()

function Shot($name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
  $g.Dispose()
  $bmp.Save((Join-Path $Dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose(); L "shot $name"
}
function ClickAt($x, $y) {
  [void][W32x]::SetCursorPos($x, $y); Start-Sleep -Milliseconds 130
  [W32x]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 60
  [W32x]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
}

Get-Process AndreaMosaic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 900
$exeDir = Split-Path -Parent $Exe
$proc = Start-Process -FilePath $Exe -WorkingDirectory $exeDir -PassThru
L ("pid=" + $proc.Id)
Start-Sleep -Seconds 9
for ($i = 0; $i -lt 40; $i++) { $proc.Refresh(); if ($proc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 400 }
$hMain = [IntPtr]$proc.MainWindowHandle
L ("main hwnd=" + $hMain)
[void][W32x]::MoveWindow($hMain, 0, 0, 1400, 1000, $true)
Start-Sleep -Milliseconds 800
[void][W32x]::ShowWindow($hMain, 9)
[void][W32x]::SetForegroundWindow($hMain)
Start-Sleep -Milliseconds 600

# 1) 点「马赛克源图 +」
ClickAt 38 99
Start-Sleep -Seconds 3
Shot "ref_uia1.png"

$AE = [System.Windows.Automation.AutomationElement]
$TS = [System.Windows.Automation.TreeScope]
$root = $AE::RootElement

# 2) 找文件对话框：任意属于本进程的顶层窗口，含一个 Edit
$pidCond = New-Object System.Windows.Automation.PropertyCondition($AE::ProcessIdProperty, $proc.Id)
$wins = $root.FindAll($TS::Children, $pidCond)
$dlg = $null
for ($i = 0; $i -lt $wins.Count; $i++) {
  $w = $wins.Item($i)
  if ($w.Current.NativeWindowHandle -eq $hMain.ToInt64()) { continue }
  $ec = New-Object System.Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [System.Windows.Automation.ControlType]::Edit)
  if ($w.FindAll($TS::Descendants, $ec).Count -gt 0) { $dlg = $w; break }
}
if ($null -eq $dlg) { L "NO FILE DIALOG"; Shot "ref_uia_noDlg.png"; exit 1 }
L ("dlg='" + $dlg.Current.Name + "' class=" + $dlg.Current.ClassName)

# 3) 给「文件名」Edit 设值
$edits = $dlg.FindAll($TS::Descendants, (New-Object System.Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [System.Windows.Automation.ControlType]::Edit)))
L ("edits=" + $edits.Count)
$target = $null
for ($i = 0; $i -lt $edits.Count; $i++) {
  $nm = $edits.Item($i).Current.Name
  L ("  edit[$i] name='" + $nm + "'")
  if ($nm -match "文件名|File name|Name") { $target = $edits.Item($i) }
}
if ($null -eq $target -and $edits.Count -gt 0) { $target = $edits.Item(0) }
if ($null -ne $target) {
  $vp = $null
  if ($target.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
    $vp.SetValue($Img); L ("setvalue -> " + $Img)
  } else { L "no ValuePattern" }
}
Start-Sleep -Milliseconds 700

# 4) 点「打开」按钮
$btns = $dlg.FindAll($TS::Descendants, (New-Object System.Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)))
$opened = $false
for ($i = 0; $i -lt $btns.Count; $i++) {
  $nm = $btns.Item($i).Current.Name
  L ("  btn[$i] '" + $nm + "'")
  if ($nm -match "^打开|^Open") {
    $inv = $null
    if ($btns.Item($i).TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$inv)) { $inv.Invoke(); $opened = $true; break }
  }
}
L ("open invoked=" + $opened)
Start-Sleep -Seconds 7
Shot "ref_uia2.png"

# 5) 点扳手（更多选项）并截屏
ClickAt 1180 69
Start-Sleep -Seconds 3
Shot "ref_uia3.png"
L "done"
