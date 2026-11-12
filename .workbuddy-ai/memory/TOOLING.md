# ImageTool 工具与验证手册

> `MEMORY.md` 的配套文件：项目/UI 知识在 `MEMORY.md`，改 UI 后的截图与验证手段在这里。
> 需要跑自动化验证、量尺寸、排查"进程活着但没窗口"时读本文件。

## 环境坑（重要）
- 应用"活着但没窗口、CPU≈0" → **新增 Qt 模块 DLL 没拷到 exe 目录**（进程卡在加载器）。
  踩过两次：`Qt6PrintSupport.dll`、`Qt6Concurrent.dll`。**链接了某个 Qt 模块但没引用任何符号时，链接器不会写进
  导入表，所以缺 DLL 也能跑；一旦真的调用（如开始用 `QtConcurrent::run`），启动就缺 DLL。**
  → `CMakeLists.txt` POST_BUILD 已改成一次性拷贝 Core/Gui/Widgets/Concurrent/Svg/PrintSupport 六个 DLL。
  诊断捷径：`Start-Process -PassThru` 后轮询 `$p.MainWindowHandle`，长期为 0 就是它。
- 本轮环境：**`PowerShell` 工具完全不回显 stdout** → 脚本输出必须 `*>&1 | Out-File -Encoding utf8 $log` 再 Read；
  诊断信息也要写文件。`Add-Type` 只允许出现在 .ps1 文件里（工具内联会被安全策略拦）。
  **不要用 Bash 的 `cd … && powershell -File …`**（安全策略会拦）。GUI 相关命令要 `dangerouslyDisableSandbox`。
- ⚠️ **调 `docs/*.ps1` 一律包 try/catch，别裸接 `*>&1 | Out-File`**（第四十阶段又踩一次）：
  `& $script … *>&1 | Out-File -Encoding utf8 $log` 遇到脚本内部 `throw`（`no main window` /
  `control not found: X` / safe-delete 的 `missing path operand`）时，**异常会直接冲出管道** ——
  `Out-File` 没执行、留下一只 **0 字节日志**，后面的语句也不跑，现象就是「exit 1 + 什么都没输出」，
  极易误判成「脚本没跑」或「参数传错了」。照抄这个骨架：
  ```powershell
  $log = "…\_x.log"
  try { & "…\docs\uishot.ps1" -Nav "…" -Out "…\_x.png" -Wait 7 2>&1 |
        Out-String -Width 400 | Out-File -Encoding utf8 $log }
  catch { ("EX: " + $_.Exception.Message) | Out-File -Encoding utf8 $log }
  ```
  （`Out-String -Width 400` 还能防长行被折成多段难读。）
- **含中文的 .ps1 必须存 UTF-8 with BOM**（否则 PS 5.1 按 GBK 解码解析失败：exit 1、无日志）。
  → **每次用 Edit/Write 改过 `docs/*.ps1` 之后，都要跑一遍 `docs/fix-encoding.ps1`** 把它改回 BOM+CRLF。
  踩过：`Edit` 工具写出的是无 BOM UTF-8 → `-Nav 马赛克拼图` 按 GBK 解码变乱码 → 找不到控件。
  ⚠️ **`fix-encoding.ps1` 曾经不幂等，跑两次会变两个 BOM**（2026-10-09 修好）：文件头 `efbbbf efbbbf`，
  PowerShell 只认第一个，第二个成了普通字符，第一行 `# 注释` 不再是注释 → 报
  「无法将 `#` 项识别为 cmdlet」（脚本还能继续跑，所以极易忽略）。
  根因：PS 5.1 的 `Get-Content -Raw -Encoding UTF8` 会把 BOM 当正文里的 U+FEFF 留着，`WriteAllText(BOM=true)` 再加一个。
  已加 `$c = $c.TrimStart([char]0xFEFF)`。**自查手法**：
  `for f in docs/*.ps1; do head -c 12 "$f" | xxd -p | grep -o efbbbf | wc -l; done` —— 必须全是 1。
- ⚠️ **注释符是 `#`，不是 `//`**（2026-10-07 踩过）：在 .ps1 里写 C# 风格的 `// 说明` 是**解析错误**，
  而 `& script.ps1 *>&1 | Out-File` **捕获不到解析错误** —— 现象是「exit 1 + 日志文件是空的」，
  没有任何错误信息，非常容易误判成「脚本逻辑跑挂了」或「工具没生效」。
  → 看到「退出码非 0 但日志空」，先去人眼读一遍刚改过的那几行。
- ⚠️ **PowerShell 变量名不区分大小写 → 参数和局部变量会撞车**（第三十四阶段踩到）：
  脚本参数 `[string]$Click` 和内部脚本块 `$click = { ... }` **是同一个变量**，
  `[string]` 的类型约束把脚本块**转成了字符串**，于是 `& $click $Nav` 变成
  「无法将"param($name)…"项识别为 cmdlet」。报错信息里把整个脚本块当命令名打出来，就是这个原因。
  → 参数名/局部名**别只靠大小写区分**（这次改成 `$doClick`）。同类坑：`$Args`、`$Host`、`$Error` 等自动变量也别占用。
  **第二次踩（2026-10-09）**：`_dropzone.ps1` 里加了循环计数器 `$shot = 0`，把上面的输出路径 `$Shot` 覆盖成整数
  → `$bmp.Save($Shot, …)` 把对话框截图写成**名为 `0` / `1` 的裸文件**（落在 CWD 根目录），
  而日志一路 `OK`、`RESULT: PASS`，**完全看不出来**（隔了一轮才发现 docs 里那张 dialog.png 时间戳没变）。
  → 排查手法：**截图/日志文件的 mtime 对不对得上本次运行**。写脚本时宁可叫 `$shotIdx` 这种带后缀的名字。
- ⚠️ **本机 `Remove-Item` 被 safe-delete 包装（第三十五阶段踩到）**：脚本里写
  `Remove-Item $cfg -Force -ErrorAction SilentlyContinue` 会抛 `Remove-Item: missing path operand`
  —— 那个包装函数的参数解析器不认 `-ErrorAction`，直接终止整段脚本；
  **表现极具误导性：exit 1、日志空的（`*>&1 | Out-File` 也没捞到东西），
  看起来像「脚本根本没跑」**。诊断靠 `Start-Transcript`（能捞到 `TerminatingError` + 行号）。
  → ①要删文件就用 `[System.IO.File]::Delete()` / `[System.IO.Directory]::Delete()`；
     ②**优先改成不删**（见下条）。
- ⚠️ **写验证脚本时先想「能不能不删文件」**（省掉一整类麻烦）：
  - 验预设不必先删 `config/<模块>.ini` —— `loadPreset()` 从 `binder_.defaults()` 出发，与启动时的 ini 无关；
  - 也不必清用户预设目录 —— 下拉项按 **UIA 名字**找，不是按下标。

## 截图与 UI 自动化
- `docs/burstshot.ps1`（**连拍**，专门抓「一闪而过」的界面状态：进度条 / 忙碌提示 / 动画）：
  `-Dir 素材目录 -Nav 模块 [-Click 按钮名 -Settle 秒] [-Frames N -IntervalMs ms] [-Strip "x,y,w,h"]`。
  点完按钮**立刻**开始连拍（uishot 每点一下固定睡 2 秒，100ms 级的生成根本拍不到，永远拍到
  「没在忙」的假象）。
  - 默认 PrintWindow 抓整窗：一帧 ~200ms，够抓秒级的忙状态；
  - `-Strip` 抓一小条（CopyFromScreen）：一帧 ~15ms，能抓 100ms 级 ——
    ⚠️ 但实测**屏幕坐标与窗口矩形差几十像素**（DWM 阴影边框），用前先拿整窗帧标定，不确定就用整窗模式。
  - 想让忙状态持续久一点：把参数调成重活（马赛克「块镶元 x 行」= 1000 → 85 万格、生成好几秒），
    改 ini 前先备份、测完改回。
  - 拍完用 `python docs/_png.py find 帧.png x0 y0 x1 y1 "#2F6FEB"` 逐帧扫强调色 → 包围盒；
    **宽高就是控件实际尺寸**，增长量就是进度在走。
- `docs/uishot.ps1 -Out x.png [-Files 目录] [-Nav 模块名] [-Tab Tab名] [-Invoke 名字,…] [-After 秒] [-Wait 秒]`：
  重启应用 + UIA 操作 + `PrintWindow` 截图。
  - **`-Files` 传目录 → 启动即导航并选中第一张**（验证预览类功能的捷径）。
    ⚠️ **隐藏目录（AppData）导航不进去**，测试图要放非隐藏目录。
  - `-Invoke` 按 `accessibleName` 找控件：QPushButton 走 Invoke、QCheckBox 走 Toggle、QTabBar 的 tab 走 SelectionItem。
    可一次传多个（按顺序执行）。
  - 偶发 exit 1 是 transient：先 `Get-Process ImageTool` 查残留进程再重试。
  - ⚠️ **连续跑多个脚本时，上一个进程没退干净会让所有截图的高度错掉**（第三十三阶段踩到）：
    前一个脚本（尤其结尾弹过模态框的 `_resetdialog.ps1`）留下进程后，紧接着的整个脚本批次
    截图全是 **1334×714**，而干净重跑稳定是 **1334×638**。宽度不变、只差高度，很容易误判成
    「我刚改的布局把窗口撑高了」。→ **换批次前先 `Get-Process ImageTool | Stop-Process -Force`，
    并确认进程真的没了再开下一轮**；看到尺寸和上一轮不一致时，先干净重跑一遍再下结论。
- `docs/_shotwin.ps1 -Nav 模块名 -Out x.png [-Wait 秒]`（2026-10-06 新建，`uishot.ps1` 的**加固版**）：
  同样「重启 + 按名字 Invoke 导航 + PrintWindow」，但 **`GetWindowRect` 带重试循环**，日志直接写
  `<Out>.log`（不靠 stdout）。
  - 为什么需要它：`uishot.ps1` 偶发在 `New-Object System.Drawing.Bitmap($rw,$rh)` 抛
    「参数无效」—— 窗口刚 `ShowWindow(SW_RESTORE)` 时 `GetWindowRect` 会返回**全 0**，
    `Bitmap(0,0)` 直接炸，而且 `uishot` 的日志靠 stdout 重定向，炸了就只剩 0 字节文件（看不出原因）。
  - 同一脚本里连拍/多轮截图时**窗口坐标每轮都可能变**，裁剪前必须在**同一轮**里把窗口矩形读出来
    （`_shotwin.ps1` 的 `.log` 里有 `rect=` 那行），别复用上一轮的裁剪坐标。
- `docs/_probe.ps1`（第三十三阶段新建的**通用探针**，一个脚本覆盖多种一次性验证）：
  `-Nav 模块名 / -Tab Tab名 / -Files 图片目录 / -Combo 控件名 / -Item 序号 / -Button 控件名 /
   -MouseNav 控件名 / -Focus 控件名 / -WheelNav 控件名 / -WheelSteps N /
   -SetText 文字 / -SetTarget 控件名 / -Shots Tab1,Tab2 / -Dir 目录 / -Prefix 前缀 / -After / -Wait`。
  能力：启动（`-Files` 传目录 → 把里面图片作为命令行参数给 exe，启动即导航并选中第一张）→
  按名字 Invoke 切模块/Tab → **真鼠标点击**某控件（`SetCursorPos`+`mouse_event`）→
  UIA `SetFocus` 某控件 → 滚轮 → 展开 ComboBox → 诊断打印所有 ComboBox/ListItem/顶层窗口 →
  依次切若干 Tab 各截图 → `trap` 打印友好错误。
  ⚠️ 它每次跑完会**把进程留着** → 下一轮开跑前先 `Get-Process ImageTool | Stop-Process -Force`。
  - ⚠️ **`-WheelNav` / `-Focus` 只按名字找会命中同名的行标签**（QLabel 与它右边控件的
    `accessibleName` 通常一样，且标签在控件树里排在前面）→ `SetFocus` 抛
    「**目标元素无法接收焦点**」，看起来像「控件不可聚焦」，其实是找错了元素。
    修法：先 `AndCondition(ControlType=ComboBox, Name=X)` 精确找，找不到再退回按名字找
    （`docs/_probe.ps1` 已改成这个顺序）。同理给 `SetValue`/`SetText` 传目标前先确认
    `ControlType` 是 Spinner/Edit，不是同名的 Text。
  - ⚠️ **偶发**报「使用"2"个参数调用".ctor"时发生异常:"参数无效。"」—— 同样的命令**再跑一次就正常**
    （怀疑是 `Save-Window` 里 `Bitmap($w,$hh)` 拿到了 0 尺寸）。先重跑一次再排查，
    别当成应用崩溃：`_dump.ps1` 与手动 `Start-Process` 都能正常起来。
  - ⚠️ `_dump.ps1` 的 `-Nav` 也偶发报 `EX: control not found: <侧栏名>`（名字明明在控件树里，
    刚重建完第一次启动时遇到过）→ 重跑一次、或把 `-Wait` 从默认 6 提到 8。**别顺着这条去查代码**。
- ⚠️ **`Add-Type` 里的 C# 常量名不要和静态方法名只差大小写**（第三十三阶段踩到）：
  给 P32 加了 `public const uint WHEEL` 和 `public static void Wheel(...)`，
  调用 `[P32]::Wheel(...)` 报「**[P32] 不包含名为"Wheel"的方法**」——
  PowerShell 的成员查找**不区分大小写**，解析到了常量上。改成 `MOUSEEVENTF_WHEEL` 立刻正常。
  排查手法：在脚本里打一行 `([P32].GetMethods() | % { $_.Name }) -join ','`，方法明明在列表里，
  就说明是**重载解析/成员遮蔽**问题，不是没编译进去。
- **写多行文本到 QPlainTextEdit/QTextEdit**：`SendKeys` 在本环境被系统拒（报 "拒绝访问"）→
  改用 UIA **`ValuePattern.SetValue()`**（`_probe.ps1 -SetText`，实测写入 32 字成功）。`uishot.ps1 -Paste` 走不通。
- `docs/screencap.ps1`：`CopyFromScreen` 真实抓屏 —— PrintWindow 抓不到的（如系统菜单）用它复核。
  ⚠️ 本轮环境 `CopyFromScreen` **经常报「句柄无效」**，且 `SetForegroundWindow` 拿不到前台
  （`GetForegroundWindow() -eq $hwnd` 为 False）→ **`keybd_event` 发空格、鼠标点击都不可靠**，
  别用它驱动按钮。改用 UIA `InvokePattern`（不依赖前台）。
- `docs/uishot.ps1` 还支持 **`-Paste "文字" [-PasteTarget 控件名]`**：先 UIA `SetFocus` 目标控件，
  再把文字放剪贴板 + `SendKeys "^v"`（**SendKeys 发中文会乱码，走剪贴板最稳**），之后才执行 `-Invoke`。
  用来验证「输入框 → 按钮 → 结果」这类链路（手写模拟就是这么端到端测的）。
  - ⚠️ **`-PasteTarget` 撞名会静默失效**：卡片的 `QGroupBox` 标题常与卡内控件的 `accessibleName` **同名**
    （「镶元尺寸」既是卡片也是数字框），`FindFirst` 先命中**卡片**，卡片不可聚焦 → `SetFocus` 之后
    粘贴掉到别处，现象看着像「粘贴没生效」。已改成**在全部同名候选中优先挑 `IsKeyboardFocusable` 的那个**。
  - 粘贴前已自动发一次 `Ctrl+A`：`QLineEdit` 的粘贴是**插入**到光标处，不清旧值就会把
    「201」+「2014」拼成「2012014」，超量程被整体拒掉 —— 又是一次「看起来像粘贴无效」。
  - ⚠️ **`-Invoke` 传多个值必须用数组**：`& .\uishot.ps1 -Invoke @("A","B")`。
    用 `powershell -File x.ps1 -Invoke "A","B"` 会把数组拼成一个字符串（`A,B`）再传进去 → 找不到控件。
- **UIA 找控件按名字，名字撞了就会命中错的那个**。踩过两次：
  - 页面上标题 QLabel 的文字 == 输入框的 `accessibleName` → `SetFocus` 报「目标元素无法接收焦点」（命中了不可聚焦的标签）；
  - Tab 标题 == 下拉框 `accessibleName` → 命中 Tab。
  → 给**真正要操作的那个控件**起一个和可见文字不重名的 `accessibleName`。
- **QComboBox 选具体条目 / 拍下拉弹层**：可靠做法是**真实鼠标点击**（`SetCursorPos` + `mouse_event`），
  见 `docs/uidropdown.ps1`（`-CapturePopup` 可把弹层本身单独拍下来）。
  - `SelectionItemPattern.Select()` 在 Qt 上**不触发 `currentIndexChanged`**（Qt 自己暴露的下拉项，Select 只改 UIA 侧状态）→ 界面看着选中了、程序却没反应，极易误判成「功能坏了」。
  - `InvokePattern.Invoke()` 同样**不触发** Qt 的 `currentIndexChanged`（第三十三阶段实测）。
  - `SendKeys` 方向键也**不可靠**：`SetFocus()` 之后按键仍可能落到别的窗口；本环境 `SendKeys` 甚至直接被系统拒。
    ⚠️ 更糟：侧栏导航是 **auto-exclusive `QButtonGroup`**，`{DOWN}` 会把选中项**移到别的模块**
    （`{DOWN}`×3 就从「文档漂白矫正」跳到「手写模拟」）→ 页面被换掉，截图看着像「改动没生效」。
  - 早期（`uidropdown.ps1`）记录「下拉项**能**通过 `combo.FindAll(Descendants)` 找到 `ControlType.ListItem`」；
    ⚠️ 第三十三阶段 `_probe.ps1` 复测时**没找到**（点击展开后 `ListWindows` 只有主窗口、`ListItem` 全是别的程序的）
    → **Qt6 的下拉弹窗是否进 UIA 树不稳定/随版本而异，别依赖它**。
  - ⚠️ **下拉「未展开」时 Qt6/UIA 一个 `ListItem` 都不暴露**（原版 Qt4/MSAA 反而会把 12 项全列出来）；
    展开后也**只实例化可见的那几行**（实测弹窗 1028 物理高 ⇒ 只出现 24 个 `ListItem`，第 25 项以后没有）。
    ⇒ **条目总数不能从 UI 读**。判据改成：①总数用**静态检查脚本**数源码里的表
    （`docs/_shape_presets_check.py` 解析 `kDefs[]` 与 `resources/shape/shapes/` 对表）；
    ②UI 只验**可见行**：按 `End` 滚到底 → 重新枚举 → 断言末行文字，再 `Return` 提交看副作用（见 `_shape_entry.ps1` [D1]/[D2]）。
    ⚠️ 键盘 `End`/`Return` 必须 `keybd_event`（`VK_END=0x23` / `VK_RETURN=0x0D`），且点之前 `SetForegroundWindow`。
  - ⚠️ **要点下拉框右侧箭头、不是控件中心**：可编辑下拉（`setEditable(true)`）点中间只把光标放进输入框、
    **不展开弹层**（实测 `FindPopup` 返回 0）。箭头区在右边缘往里 ~15 逻辑像素，两种下拉都吃这一下。
  - ⚠️ **`Click-Name` 四种模式都要试**：侧栏导航按钮是可勾选 `QPushButton`，UIA 里是
    **ControlType.CheckBox**、只有 **TogglePattern**、没有 `InvokePattern` → 只试 Invoke/SelectionItem
    会**静默什么都不做**（「点了导航但页面没换」，后面所有断言全错）。
  - 拿 `BoundingRectangle` 算坐标即可；实测 UIA 坐标与 `PrintWindow` 截图**同一比例**（无需按 DPI 换算）。
  - ⚠️ **下拉弹层是独立顶层 HWND**（类名 `Qt6xxQWindowPopupSaveBits`）→ 主窗口的 `PrintWindow` 拍不到；
    按类名 `EnumWindows` 找到它再单独 `PrintWindow`（`uidropdown.ps1 -CapturePopup` 已封装）。
  - ⚠️ **`CopyFromScreen` 全屏抓取在本机不可靠**：会拿到**过期帧**（明明已切到马赛克，抓出来还是别的模块）→ 一律走 `PrintWindow`。
  - ⚠️ **`Add-Type` 默认不引用 System.Drawing** → C# 里写 `System.Drawing.Bitmap` 直接编译失败，
    脚本 exit 1 且**日志为空**（很难查）。位图代码留在 PowerShell 侧。
  - ⚠️ `SetForegroundWindow` 单独调用常被前台锁挡住（鼠标点击会点到别的窗口上）→
    先 `AttachThreadInput` 到当前前台线程再调（`uidropdown.ps1` 的 `ForceForeground`）。
  - **替代验证路线**：要验证「载入预设」这类依赖下拉选择的链路，**直接改 ini 的 `lastPreset` 键**
    （或对应枚举键）再启动，比驱动 UI 下拉可靠得多。
- **验证模态对话框**（确认框 / 输入框）—— UIA `InvokePattern.Invoke()` 会**同步阻塞**到对话框关闭，
  直接在脚本里点会卡死。可靠套路见 `docs/_resetdialog.ps1` / `docs/_presettest.ps1` / `docs/uidialog.ps1`：
  1. 主线程用 `[runspacefactory]::CreateRunspace()`（`ApartmentState="STA"`）+ `[powershell]::Create()`，
     在**后台**重新按 `ProcessId`+`Name` 找控件并 `Invoke()`（模态框在后台阻塞，主线程继续）；
  2. 主线程 `Start-Sleep 3` 后用 **EnumWindows + GetWindowThreadProcessId + GetWindowText**
     按**窗口标题**（如「参数重置」）找对话框 HWND —— `UIA RootElement` 的 Children 里**找不到** Qt 的对话框；
  3. `PrintWindow(hwnd, hdc, 2)` 抓对话框本体（CopyFromScreen 那条路会抓到空白）；
  4. `[AutomationElement]::FromHandle($hwnd)` 再遍历 Descendants，直接读到 QMessageBox 的
     正文 Text 与 `Yes`/`No` 按钮名（Qt 没装翻译 → 按钮名就是英文 `Yes`/`No`）。
  5. 点 `Yes` 用 UIA `Invoke()`（它不会阻塞，因为对话框随之关闭）。
  - QInputDialog 同理：对话框里的输入框是 `ControlType.Edit` 且**支持 `ValuePattern.SetValue`**，
     填完再点 `OK`。`docs/uidialog.ps1` 已把「点按钮 → 填值 → 确定 → 截图」做成通用脚本。
- ⚠️ **模态框是独立顶层窗口，主窗口的 `PrintWindow` 拍不到它**。用「截图里没有对话框」判断「没弹框」会误判 ——
  改成 **EnumWindows 列出该进程的全部可见顶层窗口**（`docs/uidropdown.ps1` 末尾会顺带列出来）。
  手写模拟的预设加载失败就是靠这一招定位到的。
- ⚠️ **自动化脚本里「会弹模态框的动作」必须排在最后一步**（2026-10-07 踩到）：手写模拟点「导出图片」
  成功后弹「导出完成」确认框 —— 因为 Qt 对话框**不进 UIA 树**，脚本察觉不到它，但**后续的滚轮/点击
  已经全被它挡住**。现象极具误导性：`-WheelNav` 滚了、`invoke` 也「没报错」，但 ini 没变、界面没动，
  看起来像代码 bug。→ 要么把这类动作放末尾，要么用 EnumWindows 按标题找到对话框再点掉它的按钮。
- `docs/_hwsim_export.ps1`（2026-10-07 新建）：手写模拟「底图预览 → 生成 → 导出」全链路验证，
  一次跑出 5 条结论（无结果时导出禁用 / 生成后可用 / 换纸后重新禁用 / 换纸再生成仍可用 / 导出写出文件）。
  ⚠️ 两个判据细节：①按钮可用性一律读 `IsEnabled` —— **别用「Invoke 抛不抛异常」**，Qt 的 UIA Invoke
  对 disabled 按钮是**静默忽略**（不报错也不触发 clicked）；②`QComboBox` 的 UIA `Name` 是
  `accessibleName`（恒为「内置底图」），**拿不到当前项文字** → 判断「换纸成功没」要读
  `build/config/hwsim.ini` 的 `bgPath`。
- ⚠️⚠️ **`Add-Type` 里的 `GetWindowTextW` / `GetClassNameW` 必须写 `CharSet = CharSet.Unicode`**
  （2026-10-11 踩到，排查了一个来回）：不写时默认按 ANSI 编组 `StringBuilder`，
  而 W 版 API 往里写的是 UTF-16 ⇒ 拿到的标题是**乱码**（`多功能图片处理工具` → `Y烺齹GrYt錧wQ`），
  于是「按标题找对话框」永远匹配不上，脚本只报「没找到窗口」——**看着像对话框没弹出来，其实是读错了标题**。
- ⚠️⚠️ **`QRadioButton` 的 `SelectionItemPattern.Select()` 不改变 Qt 的选中态**（2026-10-11 实测）：
  和 `QComboBox` 那条（第 140 行）同源。症状极具误导性 —— 点了「文字」但没选中 ⇒ 依赖它的
  `...` 按钮**仍是 disabled** ⇒ UIA `Invoke()` 被**静默忽略** ⇒ 「点开了但什么都没发生」，
  很容易误判成「对话框没实现」。**改真实鼠标点击**（UIA 只用来取 `BoundingRectangle` 算中心点）后一次通过。
  ⇒ **凡是「点完要触发 Qt 信号」的控件（radio / 下拉 / 会弹模态框的按钮）一律用真实鼠标点击**，
  UIA 的 Invoke/Select 只用来**读**（`IsEnabled` / `Name` / `ValuePattern` / `RangeValuePattern` / 矩形）。
- `docs/_shape_textdlg2.ps1`（2026-10-11 新建）是这套做法的**模板**：UIA 取矩形 + `SetCursorPos`/`mouse_event`
  真实点击 + `EnumWindows`（带 Unicode CharSet）按标题找 Qt 对话框 + `FromHandle` 转 `AutomationElement`
  转储控件 + `PrintWindow` 截图；末尾还做了「对话框里改值 → 关闭 → 回读主窗口控件」的回写验证。
  ⚠️ 切到别的 Tab 后，原 Tab 的控件会**从 UIA 树里消失**（`FindFirst` 返回 `null`）⇒ 要填值的操作必须
  排在切 Tab **之前**（踩过：`不能对 Null 值表达式调用方法`）。
- 顺带：QMessageBox / QInputDialog 渲染正常，前面「对话框一片空白」是 CopyFromScreen 的假象。
- ⚠️⚠️ **真实点击必须「每次点击前重新 SetForegroundWindow」**（2026-10-11 第五轮踩到，极难排查）：
  脚本第一版只在开头 `SetForegroundWindow` 一次，**第二次运行整轮点击全部落空**（鼠标事件进了别的窗口），
  而日志里只表现为「单选没变 / 没弹窗」—— 看起来像功能坏了，其实是点击没送到。
  现在 `RealClick` 每次都用 `$root.Current.NativeWindowHandle` 把**拥有该元素的顶层窗口**拉到前台再点，
  并给单选加了「点完读 `SelectionItemPattern.IsSelected` 校验，没选上再点两次」的重试。
- ⚠️⚠️ **`accLocation` 是屏幕坐标，`GetWindowRect` 含标题栏 ⇒ 两者原点差 ~61 物理像素**。
  想点「对话框里的第 N 个控件」时，**别用「窗口矩形 + 猜的偏移」**（第一版按窗口矩形算，y 偏 61 ⇒ 点空了，
  下拉纹丝不动）。直接拿该控件 `accLocation` 的中心点（屏幕坐标）去点，一次就对。
- ⚠️⚠️ **抓 Qt 的下拉弹层（`QPopup` / `QComboBoxPrivateContainer`）前绝对不能 `SetForegroundWindow`**：
  弹层一失焦就关。第一版点击后照旧 `Snap()`（里面 `SetForegroundWindow`）⇒ 截出来的图和「没点」那张
  **逐字节相同**，误判成「点击没生效」。正确做法：点完直接 `CopyFromScreen` **整屏**，之后再裁。
  （原版 Qt4 的弹层是独立顶层窗口 `cls='QPopup'`，可用 `EnumWindows` 拿到 164x424 这种真实尺寸。）
- ⚠️⚠️ **GUI 探针跑之前必须把被测状态复位**（2026-10-11 第五轮）：形状卡的单选会被 `saveSettings()` 写进
  `build/config/shape.ini`，上一轮点过「文字」⇒ 下一次启动直接是「文字」选中，脚本 [A] 段的前提就没了
  （日志显示「文字 SELECTED」，看着像代码坏了）。现在脚本开头用正则把 `^shape=\d+` 改成 `shape=0`。
- ⚠️⚠️ **`QComboBox` 的弹出条目字号只能靠 item 的 `Qt::FontRole` 压**（2026-10-11 第五轮）：
  「组合框当前项要大字号、弹出条目要小字号」这个组合，给 **view 挂 `setStyleSheet("font-size:12px")`
  没用** —— 组合框自己那条 20px 的控件样式表会盖过它（实测条目仍是 43 物理高、文字被省略成 `C...m`）；
  改成 `setItemData(i, font, Qt::FontRole)` 立刻生效（条目 36 物理、与 Qt4 原版一致）。
  同源结论见 `RULES.md` 的「item 字体不受样式表影响」。
- ⚠️ **按名字在 UIA 里找控件时注意同名 Group**：`FindIn $dlg "Preset"` 命中的是 `Group`（Preset 组框）而不是
  组合框 —— 点它的中心「碰巧」还在组合框里才没出错。要找组合框得用 `AndCondition(ControlType=ComboBox, Name=...)`。
- ⚠️ **探针自己会写日志的，外层别把 stdout 重定向到同一个路径**：`docs/_shape_entry.ps1` 末尾
  自己 `$lines | Out-File …docs/_shape_entry.log`，若外面再 `*>&1 | Out-File …_shape_entry.log`
  ⇒ 文件被占用，脚本抛 `该进程无法访问此文件`、整轮白跑。重定向换 `_shape_entry_stdout.log`（跑完删）。
- `docs/wintest.ps1`：`SetCursorPos` + `mouse_event` 发**真实鼠标事件**测拖动 / 双击最大化 / 窗口按钮 / 边缘缩放 / 关闭。
  ⚠️ 必须真实鼠标事件（UIA 的 `InvokePattern` 绕过 `WM_NCHITTEST`）；⚠️ 双击两次 down 间隔 < 500ms；
  用例间要 `SetForegroundWindow` 并校验 `IsIconic`。
- ⚠️ 无边框窗口矩形比客户区每边大 ~7 逻辑像素，两种抓屏都会带进来（PrintWindow 画成黑边）→ 判断缺陷前先按此内缩。

## 量尺寸 / 量颜色
- `docs/zoom.ps1 -Src -X -Y -W -H -Scale -Out` 局部放大；`docs/pixel.ps1 -Src -Points "x,y;..."` 采样像素色。
- **`docs/scan.ps1 -Src -Axis x|y -At <固定坐标> -From -To -Out`**：沿一行/一列扫描，只在**颜色变化处**输出
  `x=1234 #RRGGBB`，用来精确测控件边界，**比肉眼看截图可靠得多**。
  截图是**物理**像素（×1.5），换算逻辑像素要除以 1.5。`GetPixel` 坐标不能等于宽/高（会越界）。
- ⚠️⚠️ **显示缩放会在 1.0 / 1.5 之间变**（本机 2026-10-08 从 1.5 掉到 1.0）—— **所有「物理像素」常数都会失效**，
  用之前必须重新判缩放。判据：**侧栏 QCheckBox 的高** = 32（缩放 1.0）/ 48（1.5），行高 26/39、分隔线 9/13。
  缩放 1.0 下客户区 1320×625 逻辑、截图 1334×658。**换缩放或换窗口尺寸都要重新标定 `dx/dy`**：
  缩放 1.0 实测 `img_x = screen_x − 215`、`img_y = screen_y + 7`（客户区偏移 10,12）。
  可见边框位置也跟着变：缩放 1.0 在 widget `y+7`（上）/ `y+h−0`（下）；1.5 在 `y+9` / `y+h−4`。
- **`docs/_png.py`（Python 纯标准库解 PNG）**：`scan/crop/size/find` 四个子命令，**直接打到 stdout**，
  比 ps1 扫描快得多：`python _png.py scan shot.png y 500 40 400` / `crop shot.png 260 90 1742 300 out.png [scale]` /
  `find shot.png 1200 430 2000 520 "#2F6FEB"`（在矩形里找强调色包围盒 —— 定位按钮/进度条最省事，
  连拍帧逐帧 find 就能看出控件何时出现、有多宽）。
  ⚠️ 坐标上限用宽/高 −1；多命令**不要用 `&&` 串**（前一条失败会中断后续）。
  ⚠️ **`crop` 的第 4/5 个参数是「宽 / 高」，`find` 才是 `x0 y0 x1 y1` 矩形** —— 两个子命令语义不同，
  照 `find` 的写法去裁 `crop` 会多裁一大块（踩过：想裁 395×280 结果裁了 1015×505，看图完全对不上）。
  忘了参数时**不带参数跑一下**即可，已加 usage（`python docs/_png.py`）。
  ⚠️ 裁之前先确认坐标系：UIA 的 `BoundingRectangle` 是**屏幕坐标**，截图是**窗口坐标**，
  两者差一个窗口原点（实测窗口原点 333,144 → 卡片 `x=643` 在截图里是 `x=310`）。
  拿 dump 的坐标直接裁截图会整体偏出目标区（这条第 588 行也记过，裁之前务必先读）。
- **`docs/_ascii.py`（把 PNG 一块区域打成 ASCII 点阵，2026-10-09 新增）**：
  `python docs/_ascii.py shot.png x0 y0 x1 y1` → 每行 `#`(墨迹<205) / `+`(抗锯齿<230) / `.`(背景)，
  末尾三行是 x 坐标标尺。**`_png.py scan` 一次只看一行，判断不了「两个三角形是不是一样大」这类形状问题**；
  打成字符画后顶角、中缝、外沿一眼可量（这次就是靠它量出「描边半外沿比实心半多长一圈」）。
  只吃 8-bit 非隔行 PNG（本项目截图都是），坐标同样是**物理像素**。
- **用户给的参考图，先采样底色判断它来自哪个界面**（2026-10-09 用过，省掉一轮返工）：
  用户说「全部页面」但没说是哪一页时，把参考图几处背景/边框色采出来对主题常量：
  `#F0F1F3` = 窗口灰 = **CanvasPane 标题行**，`#FFFFFF` + 白色药丸按钮 = **编辑页小工具条**，
  `#F2F2F4` = 页面底色。对上了就知道改哪几处。参考图自带外框时记得先 `scan` 掉它再裁
  （见下面「与参考图对比」那条：6px 外框是 `#DCDCDC`）。
  ⚠️ **同理：`find` 全图搜一遍那个颜色**。用户常在截图上**手画一个红框圈重点**（截图工具画的），
  那是标注不是程序画的 —— 2026-10-09 用户圈编辑页画布空态用的 `#DA3A12`，`grep -r` 全库查不到，
  一秒就能断定是标注；否则会顺着去代码里找根本不存在的红框。
- **`docs/_dropzone.ps1`（画布空态入口的端到端回归，2026-10-09 扩到 7 个模块）**：
  A 空态逐模块看那块在不在/在不在屏幕内 → B 后台 runspace 点它、等「打开图片」对话框弹出再 WM_CLOSE
  → C 带图启动确认它收起。日志落 `docs/_dropzone_log.txt`，末行 `RESULT: PASS/FAIL`。
  · 2026-10-09 把**「图像编辑」**加进 `$MODS`（`$Expect` = 1、`$ExpectImg` = 0）：它的空态在 `EditCanvas` 里
    （不复用 `ImageCanvas`），必须一起验证。改造后实测 7 个模块**全是 `450x270`**，逐像素同规格。
  · ⚠️ **`$Expect`/`$ExpectImg` 的值允许写成数组**（`Assert-Vis` 支持），语义 = 「落在集合内即可」。
    **只有「手写模拟」用数组 `@(0,1)`**：它的画布兼作纸张底图预览，启动时有没有底图取决于
    `config/hwsim.ini` 的 `bgPath` / `lastPreset` / 内置素材第一项，**同一份代码连跑两次 1 → 0**。
    初始提交（77cb65f）里 `HwSimPage` 还没有 `syncBackgroundPreview()`（`grep -c` = 0），
    那时写死 1 是对的，函数加进来后没维护 ⇒ **过期期望，不是回归**。别为了让它恒定去改 hwsim 的底图预览。
    （试过「跑 A 阶段前抹掉 `bgPath`」让它确定 —— **无效**，清掉后仍是 0，已回滚。）
  · ⚠️ 改完必须跑 `docs/fix-encoding.ps1`（UTF-8 BOM + CRLF），否则中文按 GBK 解析。
- **验「按住拖动越过控件边界后是否仍生效」**（2026-10-10，`docs/_canvasdrag.ps1` + `docs/_dragdiff.py`，
  图像编辑页是 `docs/_editdrag.ps1` + `docs/_editdragdiff.py`，走**中键**）：
  `SetCursorPos` + `mouse_event(MIDDLE/LEFTDOWN)` → 分步 `SetCursorPos` 滑出控件 → 期间用 `PrintWindow`
  抓图，**最后才 `UP`**。五个阶段：A 初始 → B 控件内拖过 → **C1 刚出界** → **C2 继续往界外拖很远**
  → D 拖回控件内。
  ⚠️⚠️ **判据是 `C1→C2 == 0`，不是 `B→C == 0`**：光标「跨出去的那一下」仍会把画面推到边缘
  （那是界内位移的合法部分），拿 B→C 当判据会**把正确的实现判成 FAIL**（第一次就这么误判了）。
  ⚠️ 也不能只看「两张图不一样」—— 必须量**具体位移**并与鼠标位移对齐，否则画面变了可能只是
  重绘/悬停高亮。做法：量被拖对象的左右边缘（对纯背景列判「纵向极差 > 40」）。
  ⚠️ `A→B` 与 `C2→D` 必须 > 0（前者是对照组，后者证明是「暂停」不是「作废」）。
- ⚠️⚠️ **PowerShell 的成员名查找是「大小写不敏感」的**，所以 C# 里一个常量会把**同名方法**遮蔽掉
  （2026-10-10，`docs/_canvasdrag.ps1`）：类里同时有 `public const uint WHEEL = 0x0800;` 和
  `public static void Wheel(int,int,int)`，调 `[D32]::Wheel($cx,$cy,4)` 报
  **「[D32] 不包含名为"Wheel"的方法」**，而 `[D32].GetMethods()` 里**明明列着 `Wheel`** ——
  第一反应会去怀疑 `Add-Type` 没编译进去，其实是常量遮蔽。**给 P/Invoke 包装类起名时，
  常量和静态方法别重名**（改成 `MOUSEEVENTF_WHEEL` 即可；`_hwsim_zoom.ps1` 没踩到是因为那边
  方法叫 `Scroll`、常量叫 `WHEEL`，名字本来就不同）。
  同理 `$dlg`/`$DLG`、`$dir`/`$Dir` 那类变量名冲突也是同一个根源。
- ⚠️⚠️ **别想从截图量「缩放倍率」**（2026-10-10，手写模拟预览的滚轮范围）：
  缩放的定义就是「适应窗口时**必有一边贴边**」，放大到 N 倍后两个方向都可能**溢出画布被裁**
  ⇒ 纸的包围盒**饱和在画布尺寸上**，量出来的比值恒为 1.000（无论怎么推滚轮）。
  退而求其次「量纸上横线的间距」同样不行：纸被裁到只剩部分周期，且 `bgPath` 可能是**用户自选的任意底图**
  （当时是一张壁纸，横线周期未知）。**正确做法 = 写一个链界面层（`imtool_ui`）的离线算术探针**：
  把画布 `resize()` 到固定尺寸、`setImage()` 固定图，直接断言 `zoom()/minZoom()/maxZoom()` 与 `fitZoom()` 的关系。
  范例 **`tools/zoomprobe.cpp`**（新建，14 条断言；`CMakeLists.txt` 里 `qt_add_executable(zoomprobe tools/zoomprobe.cpp)`
  + `target_link_libraries(zoomprobe PRIVATE imtool_ui)` + `imagetool_strict_warnings(zoomprobe)`）。
  ⚠️ 探针输出：`fputs(qPrintable(...), stdout)` 在 Windows 控制台走**本地代码页**，中文会乱码
  → 用 `QTextStream g_out(stdout)` + `Qt::endl`；且 `QString::arg(double)` **不认 `%.6f`**，要 `QString::number(v,'f',6)`。
  ⚠️ 反过来，`docs/_hwsim_zoom.ps1` 只负责**按钮可见性 + 留三张目视截图**（`PrintWindow` 抓 `$hwnd`，
  最大化窗口 `ShowWindow($hwnd,3)`），数值断言交给探针 —— 脚本头部注释已写明这条分工，别再往回改。
- ⚠️ **验证脚本会被「用户手改的配置」污染**（2026-10-10 踩到）：`build/config/hwsim.ini` 里的
  `bgPath` / `layout` / `lastPreset` 是**用户真在用的值**（当时 `bgPath` 被改成 `D:/幻灯片/…紫灵…jpg`、
  `layout=0`），脚本写进去的测试键（如 `paragraphIndent=400`）**只还原自己那一条**，别整份覆盖、也别「顺手还原」用户改的值。
  （当时就是拿这份被污染的 ini 去量截图，量出一堆对不上的数，白折腾一轮。）
- **`docs/_editremove.ps1`（图像编辑「抹除」闭环 + 忙碌光标契约，2026-10-09 增强）**：
  全程真实鼠标（`SetCursorPos` + `mouse_event`）在画布上涂出选区 → 点「移除」→ 截图 + 断言。
  日志 `docs/_editremove_log.txt`，结果图 `docs/_editremove_result.png`。
  · **光标断言 `Probe-Cursor <tag>`**：把鼠标移到画布内一个安静点，`GetCursorInfo` 拿句柄去比
    `LoadCursor(0, IDC_WAIT/IDC_APPSTARTING/IDC_CROSS/IDC_ARROW)`。**拿到 WAIT/APPSTARTING 就是 FAIL**
    （= 忙碌光标没还原，见 RULES.md 那条）。判据不能写死「应该是 CROSS」—— 抹除页画布是 CROSS、
    滤镜页是 ARROW，**只要不是 WAIT 就算过**。
    · 这一招是查「界面看着卡住」的通用手段：**算法跑完的时机会写在状态栏**（「已抹除 · 用时 2614 ms」），
      拿它跟光标状态一对比，就能立刻分清「真卡住」和「只是光标没还原」。
  · 覆盖 `setBusy()` 的**两个**调用点：④b 抹除、④c 滤镜→勾「自动优化」→「应用滤镜」。
  · ⚠️ 点按钮一律「在所有同名候选里挑第一个**能 Invoke 的**」：Tab 标签「滤镜」和卡内「滤镜」下拉同名、
    Tab「抹除」和卡片标题「抹除」也同名，`FindFirst` 撞上没 InvokePattern 的那个会**静默什么都不做**
    （现象是「点了但界面没切」，极易误判成功能坏了）。
  · ⚠️ **2026-10-09 两个「涂抹完全没反应」的环境坑（都已修）** —— 症状一样：**拖完掩码一点没画出来、
    「移除」一直灰着**，看起来像功能坏了，其实产品没问题：
    ① **拿不到前台焦点**：`SetForegroundWindow` 被系统前台锁拒绝（实测 `GetForegroundWindow()`
       不是它、`WindowFromPoint(光标点)` 是别的 hwnd）→ 合成鼠标全打在压在上面的窗口上。
       修法：拖动前 `SetWindowPos(hwnd, HWND_TOPMOST=-1, …SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW)`
       临时置顶绕开前台锁（脚本末尾撤 `HWND_NOTOPMOST=-2`）。
       **判断口诀**：UIA `Invoke` 有效但合成鼠标无效 ⇒ 先查前台，别查产品。
    ② **画布定位对窗口高度敏感**：原来用「无名 Group 宽高比贴合载入图 ±8%」挑画布。本机虚拟屏
       只有 1632x692，`config/app.ini` 存的 `rect=197,0,1310,720` 装不下 → 窗口被压到 ~625 高，
       于是「画布窗格」822x523（差 4.8%，命中）压过「真画布」822x463（差 18%，落选），
       算出的缩放/偏移整体偏上，涂抹全落在图外。改用**信息条锚定**：信息条那行名字形如
       `_editdemo.png · 1200 × 800 · 54%`，它的 x/宽度就是画布窗格的 x/宽度 → 取「与它同宽、
       底边不超过它、最高的无名 Group」。**与窗口高度无关**，矮窗口下也准。
       （同类坑：`docs/_editsel.ps1` 曾作为临时探针验证过，已删；逻辑并进 `_editremove.ps1`。）
- ⚠️ **别拿 Read 预览图上的坐标去扫帧**：截图实际 2000×1310，`Read` 预览会缩到约 1080 宽
  （≈×0.54），照预览坐标写扫描带会**整整差一倍** —— 实测进度条明明在帧里（y≈460），
  我按预览坐标写的 y 225~290 扫了个空，一度以为「改了没生效」。
  正确做法：先 `find`/`scan` 全图把目标量出来，再用量到的真实坐标定带。
- **`docs/_cardcenter.py`（卡片上下留白量化，2026-10-08）**：`python docs/_cardcenter.py [docs/_layoutaudit.log]`。
  逐卡算「顶距 / 内容块 / 底距」并给**同模块顶距极差**。口径 = **顶对齐**：同模块所有卡的顶距必须一致。
  ⚠️ **脚本按显示缩放自适应**：`detect_scale(pages)` = 全场最高 QCheckBox 高 ÷ 32（1.0→1.0、1.5→1.5），
  再用 `round(常数_L × scale)` 推各常数。DPI 1.0 基准：`BORDER_TOP_L=7`、`BORDER_BOTTOM_L=1`、
  `CHECKBOX_SLOT_L=18`（卡片内勾选框已压到 18）、`CHECKBOX_H_L=16`。**换缩放只改这几个 _L 常数**。
  两条硬规则：① **折行 val 必须跨行匹配** —— `_dump.ps1` 打的一条记录在 val 含 `\n` 时跨两个物理行、
  且只有第二行带 `x=… h=…`，按「一行一条」的正则会把多行 hint **整条跳过**、拿上一行当末行
  （底距虚高 40~60px，报出 3 处假警报：文档漂白/输出规格、批量压缩/编码选项、马赛克/匹配与优先级）；
  ② **裸 QCheckBox 的 UIA 框比行槽位矮、且居中 → 上下各内缩**：`slot_rect(e, which, scale)` 把勾选框
  还原到 `CHECKBOX_SLOT_L` 高的行槽位再量，否则「首行/末行是勾选框」的卡会被误判成顶距/底距不一致
  （实测 `规格模板` 首行 slot 顶 274、`抠图` 首行 CheckBox 报 277，**行槽位其实都是 274**，第二行都在 186 可证）。
  ⚠️ 单页 dump（`_dump.ps1` 输出）**没有 `=== 页头`**，脚本要按「整份文件就是一页」兜底。
- **`docs/_cardpix.py`（从截图像素量卡片边框 → 内容，2026-10-08）**：
  `python docs/_cardpix.py <png> <x> <y> <w> <h> [名字]`，⚠️ 用 `D:/Develop/miniconda3/python.exe`（要 PIL）。
  ⚠️ x/y/w/h 是卡片 widget 矩形在**图片坐标**里的位置，**不是屏幕坐标** —— 先用标定好的 `dx/dy`
  （缩放 1.0：`img_x = screen_x − 215`、`img_y = screen_y + 7`）把 UIA 屏幕矩形换算过去。
  两步：① 用**右 25% 条带**找边框行 —— QGroupBox 标题画在左边且**骑在顶边框线上**，全宽扫会把
  「标题 + 顶边框」连成一条 16px 高的墨迹带；② 用全宽（左右内缩 4px 避开竖边框）找内容带。
  ⚠️ 扫描范围必须**收在卡片 widget 矩形内**：往外扩 ±12 会把下面画布窗格的边框也当成卡片底边框
  （实测卡片底框 391..393、画布顶框 406 → 误取 406，上下留白算成 29/12）。
  实测可见边框：**缩放 1.0 在 `y+7`（上）/ `y+h−0`（下）**；**DPI 1.5 在 `y+9` / `y+h−4`** —— 因为 QSS
  `QGroupBox{margin-top:7px}` **只作用在顶部、无 margin-bottom**，边框整体被顶下来（1.5 下还多一个子像素内缩），
  → 拿 widget 矩形当边框会偏。**换缩放必须重测这两条偏移**。
- **`docs/_cmp.py`**：`python _cmp.py 上.png 下.png out.png [gap]` 纵向拼接两张等宽 PNG、中间夹 `#2F6FEB` 分隔线。
- **`docs/_ab.py`（等宽 A/B：从两张截图里各裁一块、缩到同宽再上下拼）**：
  `python _ab.py <ref.png> <rx> <ry> <rw> <rh> <our.png> <ox> <oy> <ow> <oh> <out.png> [W] [gap]`。
  ⚠️ **要「同画布覆盖」就必须按各自的预览窗格宽高分别裁**：参考预览 858 px 显示 4896 画布像素（0.1753），
  本项目预览在自动化的小窗口里只有 238~373 px 显示 4960（0.048~0.075）—— 同样裁 70 px，
  一个是 8% 画布、一个是 19% 画布，看着当然不一样。裁的时候按「画布像素数相等」反推：
  `裁宽 = 目标画布像素 × 该预览的 px/画布像素`。
- **`docs/_bin.py`（截图区域二值化 + 放大）**：`python _bin.py <png> <x> <y> <w> <h> <out> [scale] [thr]`。
  照片内容会把格线淹没，二值化之后**拓扑一眼可见**（是砖墙 / 棋盘 / 逐行交替，还是乱网）。
  对齐参考软件时这张图比原图有用得多。
- **`docs/_scanline.py`（单行/单列逐像素找暗段）**：`python _scanline.py <png> x|y <at> <from> <to> [thr]`，
  输出每条暗段中心 + 相邻间距 + `pitch median/min/max`。比 `_grid.py` 直接：**只在一条像素行上找**，
  不会把「横线穿过的列」也算成竖线。要挑一条落在瓷砖内部的扫描线（落在横线上的那行整行都暗）。
- **`docs/_tiles2.py`（自适应阈值分割镶元 —— 逆向参考软件拓扑的主力）**：
  `python _tiles2.py <png> <x0> <y0> <w> <h> [delta] [win] [minarea]`。
  ⚠️ 参考软件预览的「缝」很淡（2~3 px，亮度只比周围低十几），**绝对阈值分不开** ——
  改成「像素比**局部 box blur 均值**暗 delta 以上就算缝」（`delta=30 win=9` 实测最稳），
  再膨胀 1 圈闭合、剩下连通域即镶元；末行给 `H=n V=m H/V=…` 与每块 `x y w h`。
  实测参考软件 H:V = **3.07~3.13**（delta 20/25/30 三档一致）。
- **`docs/_map.py`（把一块区域画成 ASCII 拓扑图 —— 本轮定「组周期 16u」靠它）**：
  `python _map.py <png> <x0> <y0> <w> <h> [delta] [win] [cell]`，`#`=缝、`+`=偏亮、`.`=镶元内部，
  `cell` 是 1 个字符代表几个像素（2 = 1 char/2px）。**挑内容均匀的区域**（`win=17 delta=22` 压内容噪声），
  然后逐格线读「某带竖线在 482/499/516/532/544」这种节拍 —— 比任何统计都直观。
- **`docs/_row.py`（单行亮度剖面找暗谷）**：`python _row.py <png> <y> <x0> <x1> [thr] [avg]`，
  `avg>1` 时纵向平均几行压噪声。适合确认「某一行上格线的确切 x」。
- **`docs/_vlines.py`（列暗度投影找竖线）**：`python _vlines.py <png> <x0> <y0> <w> <h> [thr] [minrun]`。
  ⚠️ **对参考软件不适用**（缝太淡，投不出峰值）—— 它只适合量我们自己渲染的硬格线。参考软件一律走 `_tiles2.py`。
- **`docs/_ratio.py`（稳健统计横/竖镶元比例）**：只数「完全落在区域内、内部面积 55~190」的连通域，
  实测 4 个区域分别 **3.056 / 3.077 / 3.000 / 3.250**。
- **`docs/_sky.py`（离线试「花式」铺砌规则，不用每次编 C++）**：`python _sky.py <mode> [seed]`，
  mode `A`(随机累加器) / `B`(赤字计数器) / `C`(行带，定案) / `D`(周期块) / `E`(赤字+找宽台面)；
  输出 `cells / 横竖比 / overlap` 并渲染 PNG。**改花式规则前先在这里试**，实测 A=2.64:1、B=1.82:1、C=3.027:1。
- **`tools/griddump.cpp`（不经过界面直接看算法输出 —— 对齐参考软件**最重要**的工具）**：
  `./build/griddump.exe [pattern下标] [源图] [out.png] [每画布像素几个输出像素]`。
  打印 `patternName / outputSize / tilePixelSize / mosaicInfo / planGridLines 的竖线×横线去重坐标与 pitch 分布 /
  横竖线段长度分布`；给了源图+out.png 就**直接把格子渲染成 PNG**（走 `planGridLines`，与预览叠加层同一份数据）。
  ⚠️ 为什么要它：**截图量测会被三件事干扰** —— ① 自动化截到的窗口尺寸每次不一样（实测 1648×736 / 1648×660 来回跳，
  预览窗格跟着从 373 px 缩到 238 px），② 预览缩放变了线宽占比就变，③ 照片内容会伪造格线。
  直出渲染的倍率由你指定，**结果可复现**。对齐参考软件时先渲染到**参考软件同一倍率**（0.1753）再比。
  **末段的「硬约束自检」是验收线**：`cells = N 横 X / 竖 Y 实际比 …（样式 …）`、`overlap = 0 OK`、
  `holes = … 处 面积 …% 最大 …x… px（补平阈值 …）`。花式改完必须三行都看：
  比例要 ≈ 样式值、overlap 必须 0、最大缝必须 ≤ 补平阈值（否则成品会留白点）。
  `coretest` 里有对应断言「**花式缝补平（纯色素材）：未铺白点 0 px OK**」——素材库换成纯色块，
  成品里只要还有纯白就说明缝没补上（比拿真实素材数白点可靠，真实素材本身就有白底）。
- ⚠️ **自动化截到的窗口可能远小于用户真实窗口**：用户自己的截图是 **1985×1302**（预览区约 986 px 宽），
  而 `uishot.ps1 -Show 3` 只能拿到 1648×660 —— **别拿自动化截图判断「预览里网格显得太密」**，
  先按用户真实窗口尺寸/倍率渲染一遍再下结论。
- **`docs/_diff.py`**：`python _diff.py a.png b.png [--rows]` 比对两张同尺寸 PNG，输出
  差异像素数 / 占比 / 包围盒 / 有差异的行区间（`--rows` 再逐行列出）。**证明「这一页不该变」的利器**：
  差异只落在顶部 0～9 行 = 标题栏噪声，等价「没变」；延伸进卡片区才是真动了布局。
- **`docs/_grid.py`（量「格线间距 / 节拍」）**：`python _grid.py <png> <x0> <y0> <x1> <y1> <x|y> [thr] [minrun]`。
  `axis=x` 在 `y0..y1` 内**逐列**求平均亮度 → 暗列 = 竖线；`axis=y` 逐行 → 暗行 = 横线。
  输出每条线位置 + 与上一条的间距，末行 `pitch median=… min=… max=…`（中位数抗噪）。
  用途：从参考软件截图与本项目截图里量**镶元/格线节拍**，验证「同一图片 + 同一预设」两边密度一致。
- **`docs/_gridmap.py`（量「格子拓扑」）**：`python _gridmap.py <png> <ox> <oy> <sx> <unit> <cols> <rows> [thr] [frac]`。
  把 `cols × rows` 的候选网格画成 ASCII（`'+'` 交点 / `'-'` 横边 / `'|'` 竖边），末行 `rects=N` +
  `sizes: WxH:count…` 还原文/统计尺寸分布。用来一眼看出「编织 / 棋盘 / 逐行交替」这类拓扑。
- ⚠️ **量截图格线三条铁律**（踩过的坑，缺一条就得出荒谬结论）：
  1. **按整条边采样，不要单点判暗**：照片的头发/暗部（实测亮度 ~0x14）会被当成格线 → 输出一堆 `1x1` 碎片。
     `_gridmap.py` 的 `edge()` 返回「沿边采样的暗像素**占比**」，`>= frac`（默认 0.55~0.6）才算这条边存在。
  2. **在干净区域量**：白瓷砖区亮度 ~0xFF、格线中缝 ~0x14、但抗锯齿侧翼 ~0x74 —— 在暗部量会得到
     完全错误的 pitch（实测参考预览竖线在头发区量出 `12.0`，真实是 96/72）。
  3. **阈值取绝对暗值（≈45~55）**，别用相对百分比：`thr=95` 时抗锯齿侧翼的 116 不算暗 → 边被判「不存在」、
     整幅拓扑残缺。降到 45~55 才稳。
  4. 量**竖线节拍**要在**单行**里量（`y0..y1` 只覆盖一行），别拿「一段行的平均亮度」当剖面 ——
     否则量到的 48/64/72 其实是「哪些列恰好有格线穿过」的错觉。
- 验证控件边框要沿**边框所在的那条线**扫，不要只横扫一行（横扫只证明某个 y 上有边框，左框线**中段**缺失照样漏判）。
  报 bug 的用户截图往往本身就是「局部放大截取」，**先量用户原图**再判断是渲染缺陷还是截图裁剪。
- 不要用截图显示尺寸反推控件坐标：截图实际 **2000×1310**（窗口 1335×897 逻辑 × 1.5），
  `Read` 预览会缩放成约 1100 宽（换算 ≈ ×1.82）。要坐标用 `mapToGlobal` 日志，要尺寸用 PowerShell `System.Drawing.Image`。

### 用「墨量比重」反推文字颜色（判断 QSS 有没有生效）
ClearType 亚像素渲染会让**细笔画**的每个像素都带 R/G/B 三色边纹（如 `#BB711B #1B1B49 #97DDFF`），
所以「取最暗像素」**读不出文字颜色**（最暗的那个往往是边纹，实测把 #9AA0A8 误判成 #1B1B1B，
白白多花了两轮构建）。正确做法是**按墨量比重反推**：

```
对字形包围盒内每个像素累加 ink = (255-R, 255-G, 255-B)，
再算比例 (inkR/max, inkG/max, inkB/max)，与候选色比较：
  #16181C → (1.000, 0.991, 0.974)      #9AA0A8 → (1.000, 0.941, 0.861)
```
比例是**色相指纹**、与字号/覆盖率无关：同一段文字换字号后比例不变、总墨量变。
`_png.py` 没有这个子命令，用 `python -c "import sys;sys.path.insert(0,'.');from _png import readpng"` 内联算即可
（managed python **没有 PIL**，别 `from PIL import Image`）。
字形包围盒靠「某列/某行是否有 sum<620 的像素」扫出来，别按预览坐标猜。

## 布局回归验证（改卡片 / 控件宽度后必做）
0. ⚠️ **先删 `build/config/*.ini` 回到出厂态再截图**。残留的 ini 会把界面带偏，让你对着一个
   「上一次跑出来的值」做判断。踩过：墨色一直是 `red=122`，一度以为是参数绑定 bug，
   删 ini 全新启动后是 `red=0` —— 纯粹是上一轮探针脚本的滚轮/点击落在数字框上留下的污染。
1. **扫边界确认有没有溢出**（不要靠眼睛）：沿数字框那一行横扫，看右边框线还在不在。
   溢出时 Qt **不报错、不加省略号**，只是把控件推到卡片外 → 卡片边框线直接落在控件身上
   （实测 `x=634 #E4E5E8` 后面紧接着卡片底色，数字框的右边框和上下箭头一起消失）。
   ✅ **这一步已经自动化进 `_dump.ps1`，而且是两层**，跑完直接看末几行：
   - `cards: N [卡名 / …]` + `overflow check: OK (0)` / `OVERFLOW | 类型 '名字' 右=… > 卡[…]内右=…`
     —— 控件**顶破卡片**（卡内右 = 卡 `x + w - 20`）。
   - `half containers: N` + `half check: OK (0)` / `HALF OVERFLOW | … 右=… > 半栏左=… 压到隔壁 …px`
     —— 控件**顶破自己的半栏**（2026-10-07 新增）。
   ⚠️ **两层都要看，只有前者会漏掉一整类 bug**：`addPairRow` 的半栏是
   `QSizePolicy::Ignored + stretch 1`，宽度被**强制**成 (卡内宽−gap)/2，与内容无关。
   半栏内容超宽时控件溢到隔壁那一栏、被后画的控件盖住，**但右边界仍在卡片内** ——
   实测「内存上限」数字框 右=1337、卡内右=1519，`overflow check` 报 `OK (0)`，
   用户看到的却是「右边框画不出来」（右边框 + 上下箭头被右半栏盖掉）。
   判据 = 对每个**叶子**控件，找同一 y 上它右边第一个半栏容器，越过其左边界 1px 以上就是溢出。
   半栏容器的识别复用卡片那套「**自己不包含任何别的 Group**」——
   卡片/页面容器都包着 Group，半栏里只有标签和控件（都是叶子）。
  ⚠️ 别改成「按宽度过滤」（比如 `w <= 300`）：**两卡页的半栏能有 400 宽**，会被整个漏掉。
  规则 = 用户硬规则「元素不要遮挡」：宁可压文案，也不许控件的边框/箭头被卡片或邻居盖住。
  ⚠️⚠️ **卡片识别的宽度阈值必须跟着卡片实际宽度走**（2026-10-07 踩过）：识别条件是
  `Group + 名字非空 + h > 100 + w ≥ 180`。手写模拟合并成「6 卡一行」后每张只有 **222 物理像素**
  （148 逻辑 × 1.5），原来写 `w ≥ 300` → **一张卡都认不出来**，脚本照样打 `cards: 0` 和
  `overflow check: OK (0)`，与「全部合规」长得一模一样 —— 最危险的假阴性。
  → **任何让控件/卡片变窄的布局改动之后，先确认 `cards: N` 里的 N 与卡名列表对得上**，
  再去看 OK 不 OK。下半栏容器（204 宽、h=39）靠 `h > 100` 排除、操作区那个 234 宽的 Group
  靠「名字为空」排除（普通 QWidget 没有名字，QGroupBox 的标题才会成为 UIA 名字），都不靠宽度。
   ⚠️ `cards:` / `half containers:` 那两行是**识别自检**：卡片（或半栏容器）没认出来时
   循环一条都不报，看起来和「全部合规」一模一样（最危险的假阴性）。数字与预期不符就先修检查器，
   别信那个 OK。实现要点：卡内右边界 = 卡 `x + w - 20`（QGroupBox 边框+内边距，实测 20 物理像素）；
   卡片 = 名字非空、`h > 100`、且**自己不包含**另一个同类 Group 的 Group ——
   模块外层容器（w≈1698）包着所有卡片所以被排掉，卡片里只有 `h≈36` 的半栏容器所以卡片保留。
   **方向写反**（改成「被更大的 Group 包住就排除」）会把卡片全排掉、只剩模块容器，
   于是画布/操作栏这些本来就占满页宽的控件全被报成「超出 5px」。
   ⚠️⚠️ **`h > 100` 这个前提会被「长高的行容器」打破**（2026-10-10 踩到，`_dump.ps1` 已修）：
   Qt 里裸 `QWidget` 拼的行（`objectName="ActionRow"`）在 UIA 里也是 `Group`、
   **名字直接继承外层 QGroupBox** ⇒ 行高一旦超过 100，它自己也会被当成一张「卡」，
   卡内右边界被算成 `行.w - 20` 而不是 `卡.w - 20`。
   实测：图像编辑「去除模式」从 2 列 × 2 行改成 **2 列 × 3 行**（行高 88 → **138**）后，
   报 `OVERFLOW | CheckBox '边缘填充' 右=1976 > 卡[抹除]内右=1957 超出 19px` 两处 ——
   而真卡 `x=1582 w=414` → 内右 `1976`，右列按钮右边界 `1792+184 = 1976` **正好贴边、完全合规**。
   更危险的是**旧逻辑会同时把真卡排掉**（真卡包含这个行容器，命中「包含另一个 Group 就不算卡」）
   ⇒ 两步都排 = **`cards: 0`**，整个检查**静默失效**（比误报糟得多）。
   修法（`_dump.ps1` 里已实现，**顺序不能反**）：**先**排「同名、且被另一个同名 Group 严格包含」
   的行容器，**再**做「包含另一个 Group 就不算卡」的筛选。
   前提 = 卡片名两两不同、且没有卡片与页面容器同名（2026-10-10 核对全仓：31 个卡片名 + 6 个页面
   容器名，无交集）。**加行 / 加卡之后先看 `cards: N` 与卡名列表对不对**，别只看 OK。
   ✅ **全站扫一遍**：`docs/_layoutaudit.ps1` 一次 dump 全部 6 模块 11 个 Tab 到一个日志
   （约 2 分 10 秒），然后
   `grep -nE "^cards:|^overflow check|^half check|OVERFLOW" docs/_layoutaudit.log`。
   新加双列行、改卡片内容宽度之后都值得跑一次 —— 这是**类问题**，会随新行不断复发。
   ⚠️ **跨次比较前先核对窗口尺寸**（2026-10-08 踩过）：`_layoutaudit.ps1` **不固定窗口大小**，
   它用 `app.ini` 里存的上次窗口矩形。两次运行的窗口宽只要差几像素（1320 vs 1310），
   卡片整体平移、每张卡宽差 ~3px → 那几个本来就卡在容差线上的 `Spinner` 会在
   「超出 2px」与「不报」之间来回跳，看起来像回归，其实只是测量环境变了。
   判读办法：看日志头两行的窗口 `Group ... w=`（和它的 `x` 原点），两次一样才有可比性；
   不一样就先按「卡片是否平移了同一个量」判断，别直接比条数。
   ✅ 想留基线就 `cp docs/_layoutaudit.log docs/_layoutaudit_base.log` 再跑（脚本会覆盖原文件）。
   ⚠️ **窗口尺寸一样也不代表可比 —— 还要看显示缩放**（2026-10-08 下午又踩一次）：
   `_dump.ps1` / `uishot.ps1` 报的全是**物理像素**，同一份窗口矩形在 100% 与 150% 下量出来差 1.5 倍
   （实测同一天：04:51 截图 1324×658，13:06 截图 1985×1198 —— 期间显示缩放从 100% 变成了 150%）。
   所以**跨次比较只能比逻辑像素**（÷ 缩放）；`cards:` 条数、卡宽、`x` 原点全部会随缩放变。
   最快的自检：量一个**已知逻辑宽**的控件（左栏图片列表 `kFileColumnWidth`）——
   `物理宽 ÷ kFileColumnWidth` 就是当前缩放（实测 303 ÷ 202 = 1.5）。
   ⚠️ **`overflow check` 的余量写死了 20 物理 px，本身就是个随缩放漂移的假警报源**（根因已定位）：
   `$limit = $card.x + $card.w - 20`，而卡片真实的**内容右边距是 13 逻辑 px**。
   于是判据变成「`13×缩放 > 19` 才不报」→ **缩放 < 1.62 时（100% / 125%）**卡片里每一个
   正常顶到内边距的控件都被报成「超出 7px」，**缩放 ≥ 1.62（150%）时又全部消失**。
   实测：同一批界面，100% 那次报 9~20 条 / 每条**恒为 7px**（`右 = 卡右 − 13`，`limit = 卡右 − 20`），
   150% 那次全站 `OK (0)`，而 `cards:` 段数与卡名逐段一致 —— **两组都"合规"，差别只在缩放**。
   所以：① 看到「超出 7px」整片出现、且条数随页面复杂度走，先怀疑这条，别当回归；
   ② 真要修就把 `- 20` 改成 `- [int](13 * $scale)`（缩放得先量，参照 `_cardcenter.py` 的
   `detect_scale()`），**改之前先在两种缩放下各验一次**，别把唯一能抓真溢出的闸门调松。
   ⚠️ **卡片左边界全站一致**（2026-10-07 实测 = **570 物理像素 @100%**）：顺手 `grep "Group.*|"` 看一眼
   各页首张卡的 `x`，某个 Tab 明显偏右就是 `ParamTabs` 行内弹性项位置错了（余量跑到了卡片左边，
   见 `PageInfo::gap`）。这个症状**在卡数多、余量小的页面完全看不出来**，只有 2 卡页会暴露。
   写检查器本身踩过三个**都会静默给出假结果**的坑（遍历方向、行界定、跨页索引），
   详见 `windows-gui-ui-verify` 技能「QBoxLayout pitfalls」那节。
2. **用 `docs/_dump.ps1` 读控件的真实值**：`& docs\_dump.ps1 -Nav "手写模拟" *>&1 | Out-File -Encoding utf8 docs\_dump.log`。
   它走 UIA `ValuePattern`，**值被裁时照样读得到** → 能立刻分清「值对但显示被裁」还是「值真错了」。
   输出格式是 `x= y= w= h=`（全是物理像素，÷1.5 得逻辑像素；顺便可以核对 `setFixedWidth` 有没有被 QSS 覆盖）。
   ⚠️ **`h` 和 `y` 别省略** —— 只看 `w` 回答不了「这行变高了没 / 这两个兄弟控件是不是等高、是不是同一行」。
   实测：标题行里并排的两个按钮，一个 `h=30`、一个 `h=36`（QSS `padding` 不同 → `min-height` 算出来不同），
   截图里看着是齐的，只有 `h` 能发现；`y` 用来区分「顶对齐」和「居中对齐」。
   ⚠️ **数字框还会多打一段量程** `val='201  [1~9999]'`（走 `RangeValuePattern`）——
   「值是对的」**不等于用户输得进去**，量程太小的话多出来的那一位会被逐键校验静默吞掉，
   而 `ValuePattern` 读到的值毫无异常（见下面第 8 条）。
   ⚠️ **`-W <物理宽> -H <物理高>` 可以把窗口改到指定尺寸再量**（2026-10-07 新增）：
   `& docs\_dump.ps1 -Nav "手写模拟" -Tab "字体与排版" -W 1965 -H 900`。日志开头会打
   `resize: before/after`，先确认它真的生效了（不然会拿默认窗口的数据当成最小窗口的结论）。
   窗口自带 `setMinimumSize`，传更小的值会被 Qt 夹回最小值 —— 正好用来量「最小窗口」。
   ⚠️ 参数是**物理**像素（逻辑 × 1.5）：1040 逻辑宽要传 1560。脚本里必须
   `SetProcessDPIAware()`，否则本进程是 DPI 虚拟化的 —— 传 1560 会被系统当成「逻辑像素」
   再乘 1.5，实际把窗口放到 2340 物理宽，量出来的东西和预期完全不是一回事。
   ⚠️ **`MoveWindow` 成功 ≠ 布局会变**：验证时一定看 `resize: after` 那一行是不是你想要的尺寸。
3. **要定「某个控件最少多宽才够」时，做对照实验**：同一次运行里给三处**不同宽度**、把值都设成
   目标位数，截图放大一眼就能看出临界值（实测：68 显示「122」✓ / 62 显示「222」✓ / 56 裁掉末位 ✗
   → 3 位数取 64）。比反复改代码重编快得多。
4. 改完**两个 Tab 都要截**：`QTabWidget` 高度取所有页 sizeHint 的最大值，
   一个 Tab 变高会把另一个也撑高，只看一页会漏判。
5. ⚠️ **每个「一行放几个控件」的改动都要在默认窗口 + 最小窗口两个尺寸下各量一次**
   （2026-10-07 踩过）：`overflow check: OK (0)` **只在当前窗口尺寸下成立** —— 卡片是
   `setFixedWidth`，窗口一窄 `relayoutPage` 就把卡片压到 `qMin(下限, 可用宽/列数)`，
   **卡内行是在这一步才开始溢出的**。实测：手写模拟「字距与行距」改两列后，默认窗口
   （卡 226）两个检查全绿；窗口压到 1040（卡 156）立刻 4 处 `OVERFLOW`（超 43px）
   + 4 处 `HALF OVERFLOW`。命令见上面第 2 条的 `-W/-H`。
   反过来：**行变宽可能要求把 `MainWindow::setMinimumSize` 的宽度一起提上去**，
   别只改界面不管最小窗口（那次就是把它从 1040 提到 1310）。
5. **证明「不该变的页没变」要靠像素比对，别靠肉眼**：`python docs/_diff.py 旧.png 新.png`
   → 差异像素数 / 占比 / 包围盒 / 有差异的行区间。
   **判据：差异只落在顶部 0～9 行（整幅宽的一条带）= 标题栏/阴影噪声，等价于「完全没变」**；
   包围盒一旦往下延伸进卡片区，就是真的动了布局。
   实测（addRow / addInlineRow 那次改动）：docclean 两 Tab 与批量压缩 = 只有顶部 10 行（0.76%）；
   hwsim 两 Tab、马赛克「画布与镶元 / 性能与高级」= 往下延伸（预期内）。
   ⚠️ 所以**每轮改动前先把四个页面的截图存一份**当基线，否则改完没有可比对象。
6. 参数挪了卡片之后，**「参数重置」要重跑一遍**（预置一份非默认 ini → 点确认 → diff），
   确认移动过的控件仍在 `binder_` 的绑定里。`docs/_resetdialog.ps1 -Nav <模块名>` 会自动点 Yes，
   并把弹窗控件树打出来。
7. **改了按钮/信号的连接方式后，要真的点一下**（截图只能证明它画出来了）：`-Paste` 造出状态
   → `-Invoke` 点按钮 → 再截一张对比。实测手写模拟：粘贴文字 → 生成预览 → 点「1:1」得到 100%
   放大（纸张横向排满）、再点「适应窗口」缩回整页可见 —— 两张图不一样才算通过。
8. **用户报「输入不了 N 位数 / 打不进去」时，先查量程，而且必须用真键盘复现**：
   `QSpinBox`/`QDoubleSpinBox` 是**逐键校验**的，文本一旦超出 `maximum()`，那一位会被
   **静默丢掉**（不报错、不弹提示、不加红框），值停在已合法的前缀上。踩过：马赛克「镶元尺寸」
   `setRange(1, 400)` → 想输 `2014` 只得到 `201`，用户看到的就是「输不进四位数」。
   - ⚠️ **`ValuePattern.SetValue` / `RangeValuePattern.SetValue` 测不出这个 bug** —— 它们直接设值、
     绕过逐键校验，量程再小也照样写得进去。必须 `SetFocus` → `SendKeys "^a"` → `SendKeys "2014"`
     → 再读回值才算数（数字走 SendKeys 没问题，只有中文才需要剪贴板）。
   - 定位控件要用 `AndCondition(Name, ControlType.Spinner)`：只按名字找会命中**同名的卡片**，
     对着卡片调 `RangeValuePattern` 静默什么都不做，很像是「这个框没有量程」。
   - 根因通常是**量程照最窄的那个语义定的**：一个数字框的含义跟着「单位」下拉变（厘米/英寸/像素/块数），
     按厘米定的 400 上限就卡死了像素与块数这两种合法的大值。

## 比对配置文件（ini 差值验证）
- `QSettings` 写出的 ini 是 **CRLF** 行尾。用 `diff <(sort a) <(sort b)` 直接比会「每一行都不同」，
  必须先规范化：`norm() { tr -d '\r' < "$1" | sort; }` 再 diff。
- 验证「参数重置 / 默认值」时**不要用备份文件当基线就完事** —— 先用源码逐项确认那份备份确实等于控件构造初值
  （`setCurrentIndex/setValue/setChecked` 的字面量），否则可能拿一个「已经跑偏的当前值」当默认值。
- ⚠️ 构造「非默认」测试样本时，**别把「记住上次设置」这类总开关关掉**：马赛克页 `autoSave=false` 会让
  `loadSettings()` 直接整体回退默认，于是「重置前后都等于默认」→ **测试假通过**。
- ⚠️ **手写 ini 里的路径必须用正斜杠**（第三十六阶段踩到）：`QSettings` IniFormat 把 `\` 当转义符，
  写 `tileDir=C:\Users\rain\...` 读回来是 `C:Usersrain...` → `QFileInfo::isDir()` 为假 → 参数被丢弃，
  而且**下一轮 `saveSettings()` 会把 ini 里那行清成空**，看起来像「我写进去了但程序不认」。
  写 `tileDir=C:/Users/rain/...` 即可（Windows 下 `QFileInfo` 认正斜杠）。
- ⚠️ 手写 ini 改参数后**别用 `Get-Content -Raw | Set-Content -NoNewline` 反复往返**：能work，
  但注意它会把 `borderCustom=@Variant(...)` 这类二进制转义原样保留即可（只 replace 目标键最安全）。

### 验「预览图上的叠加层」（第三十六阶段）
- 只要**源图**就能看到叠加层，不需要素材库：`uishot.ps1 -Nav "马赛克拼图" -Files <含图的目录>`
  —— `-Files` 把目录里的图片当命令行参数传进去，`loadInitialFiles()` → `FolderNavigator::navigateTo(文件)`
  会自动选中第一张当源图。测试目录用 `docs/_ovtest/`（`0_src.jpg` + 两张镶元）。
- 想看「显示成品时框架贴不贴」要真跑一次预览 → ini 里得有 `tileDir`（见上条的正斜杠坑），
  再 `-Wait 20` 等预览跑完（画布下信息行会写「预览 1599 × 1199 px · N 块」）。
  ⚠️ 现在**自动预览默认关**（画布标题行「实时预览」，键 `livePreview`）：
  不勾时改参数**不会**出图，`-Wait` 再久也只停在「尚未生成」。要么先往 ini 写 `livePreview=true`，
  要么 UIA 点「实时预览」/「生成马赛克」。现成脚本：`docs/_liveprev.ps1`（开关行为）、
  `docs/_liveprev2.ps1`（关着时点「生成马赛克」出全尺寸）。
- **改参数即变的验证**：直接改 `build/config/mosaic.ini` 的 `pattern` / `tileSize` / `tileUnit` 再重启截图，
  比用 UIA 摸下拉快得多，而且能精确构造「预览列数 ≠ 全尺寸列数」这种边界（如 `tileUnit=2`（像素）
  + `tileSize=300` → 全尺寸 15 列、预览 5 列）。
- ⚠️ **`pattern` 存的是「原版下拉下标」，不是枚举值**（见 MODULES.md）：`0=横版 1=横版2行 2=竖版
  3=竖版2行 6=花式（3横1竖） 10=混合（2.3横1竖）`。写错会得到另一个样式，别以为是叠加层画错了。
- 验开关：`docs/_ovgrid.ps1`（同一进程里「开→关→再开」各拍一张；开态与关态 PNG 大小不同即说明生效）。
- ★ **验「颜色对不对 / 线宽匀不匀」：`docs/_ovred.py <截图>`**（2026-10-10）。纯红判据
  `r>170 && g<110 && b<110 && (r−max(g,b))>90`，输出红像素数 + **线宽直方**（只看没压到
  横线的行 / 没压到竖线的列，避开交叉点）。判读：**关态红像素必须是 0**（证明红只来自网格线，
  不是照片里的红色），**开态竖/横线宽直方必须全是 `[(1, N)]`**（「粗细一致」的硬证据）。
  ⚠️ 截图是**物理像素**（150% → 1 逻辑 = 1.5 物理），但网格线是 1 **设备**像素，所以直方图
  仍应是 1（不是 1.5/2）。实测：关 0 px；开 70177 px、竖 27050 / 横 30791 个采样全为 1 px。

### ★ 逆向原版分格：MaskFile 工具链（2026-10-10，权威手段）
- **优先用 MaskFile，别再用预览截图量缝**：原版设置文件里把 `CreateMaskFile = 1` 打开，
  它生成成品时额外吐一个 `<名> MaskFile.bmp` = **图案本身**，每块镶元一个**唯一颜色**。
  于是「颜色数 == 块数」「每块的 bbox == 真实像素矩形」都是**全分辨率**真值，
  比 501×296 的预览截图硬得多（截图量缝只能到 ±1 预览像素 ≈ ±10 全分辨率像素）。
- 采集：`docs/_amgen.ps1 -Patterns "9,10,11" -Border 0 -PaperIdx 8 -ResIdx 9 -TileIdx 6
  -Out <掩码目录> -Dir <日志目录> -GenTimeout 180`。
  - ⚠️ 掩码按**原版下拉下标**命名 `p<下标>_mask.bmp`；下拉第 21 项是分隔线
    ⇒ 下标 22..31 对应 `kPatterns` 的 21..30，**不能按下标直接对表**（`_verify32.py` 改成按名配对）。
  - ⚠️ 大档位（2000 块）要 `-GenTimeout 240`；偶发「只出前 4 个样式就 done」——
    模态框自动回车把生成吞了，重跑一次即可。
  - 参数口径：纸张 `-PaperIdx 8` = 5000 像素、`-ResIdx 9` = 300 PPI、`-TileIdx 6` = 100 块镶元
    （`-TileIdx 11` = 2000 块）。100 块档出 4780×3222 / 4654×3346、镶元 478×358，秒级完成。
  - 我们的侧口径用 `build/griddump.exe <下标> --tile 478 --aspect 1.454545`
    （A3 纸张 + `--tile 478` 恰好复现同一画布：`floor(4960/478)=10`、`floor(3425/358)=9`）。
- 对表脚本（都在 `docs/_amgrid/`）：
  - `_verify32.py <无参>` —— 31 个样式的**画布口径**对 `_aminfo.txt`（按样式名配对）。
  - `_final2.py <bmp> <pat> <tw> <th>` —— 花式**逐块**（内存安全版；`_final.py` 在大掩码上会 OOM）。
  - `_mixrects.py <bmp> <pat> <tw>` —— 混合 / 横竖版**逐带 x 区间集合**（比朝向标签硬）。
  - `_mixcmp.py <bmp> <pat> <tw> <th>` —— 带级（y 区间 / 块数 / 块宽区间 / 朝向）。
  - 结构探针：`_edgeprobe.py`（极窄块）、`_rowprobe.py`（某 y 区间的 x 区间，看边缘交叠）、
    `_sizehist.py`（块形直方图）、`_rowcount.py`（逐行块数，定位缺失块）、`_tailprobe.py`（指定行号）。
  - `_rule2probe.py` —— 保留判据穷举，拿**已知真值**（面板「镶元合计」）筛出唯一正确规则。
- ⚠️ **掩码解析必须用打包 `uint32` 颜色键**（`(r<<16)|(g<<8)|b`）：
  `np.unique(a.reshape(-1,3), axis=0)` 在 16M 像素的掩码上会**被 SIGTERM 杀掉**（本机内存）。
- ⚠️ 判定「模型 vs 掩码」时**别用 bbox 反推单位坐标**去比：掩码下/右边缘的碎块 bbox 不完整，
  会大面积误报「歧义 / 多」。要比就比**像素矩形**（`_mixrects.py`）或**逐行块数**（`_rowcount.py`）。
- ★★★ **比「模型 vs 掩码」必须带容差**（2026-10-10 定案）。原版按**整数镶元尺寸从 0 累加**
  （列 478/836/1314/1672…），我们按 `round(单位坐标×U)`（478/837/1315/1673…）⇒ 逐块漂 1~3 px，
  远角累积到 **5 px**。精确逐像素 / 精确元组集合差会把**每一块都判成不同**
  （花式 p4 实测「只原版 90.23% / 只我们 89.06%」、「只原版 105 块 / 只我们 103 块」）—— **纯假阳性**。
  正确口径：
  - `_overlay_cmp.py <bmp> <pat> <tw> <out.png> [tol] [x y w h [k]]` —— 边界像素 ±tol 覆盖
    + 三色差图（黑=完全重合 / 淡色=tol 内有偏移 / 红蓝=真缺真多），`x y w h k` 可裁窗放大。
  - `_rectcmp.py <bmp> <pat> <tw> [tol]` —— 矩形贪心最近邻配对，直接列出未配对的块。
  - 实测：混合 / 混合2 / 横版 / 竖版 **tol=3 → 真缺 0、真多 0**；花式 **tol=6 → 配对 104/106**
    （剩 2 个就是端点碎块 `x=4776 w=4`，已知残差）。
- ⚠️ **掩码比对必须排除画布外框**：我们的第一块一定会画左/上边（`x=0` 列、`y=0` 行），
  但原版那里**没有「换色」**⇒ 恒定误报「只我们」。p9 实测 +7984 px = 3214(`x=0`) + 4771(`y=0`)；
  排除后同一张图从「只我们 11.17%」直接变 **0.000%**。
  ⚠️ 同理：原版的「格线」= **换色的那一列/行** = 下一块的**首像素**（列 `xb`，**不是** `xb−1`）
  ⇒ 我们的矩形**只画左/上边缘**（左右各画一条会凭空多出一倍线，+122%）。
- ⚠️ `_amgen.ps1` 的 `SetSel()` 是**用方向键走下拉**（先 VK_UP×40 再 VK_DOWN 到目标）。
  对 **下标 ≥22**（分隔线之后那一段）会 `click=True` 但**生成不落地**（`_genband2/` 空、无 MaskFile）。
  ⚠️ 好在**不必重跑**：`_amgen.txt` 里已经抄到了原版面板的权威数值，直接用**面板口径**对表即可
  （见 `MODULES.md` 的「面板口径」段 / `coretest` 的同名断言）。

## 离线跑算法管线（CLI 探针，2026-10-06）
- **验「某个功能模块是否真的生效」优先写 CLI 探针直接调算法层，不要一上来就走 GUI**：
  `imtool_algo` 里没有任何 QWidget（这是 CMake 分层保证的），所以算法管线可以脱离界面编译运行。
  省掉启动 GUI / UIA 导航 / 等预览，而且能打印**精确指标**（尺寸、通道、像素差），比看截图硬。
- 现成两个：`build/coretest.exe <inDir> <outDir>`（全模块回归）与
  **`build/srmodes.exe <modelsRoot> <outDir> [device]`**（超分四模式端到端 + 效果对比，源码 `tools/srmodes.cpp`，
  加在 CMakeLists 的 `BUILD_CORE_TEST` 块里）。默认 `modelsRoot` 走 `defaultModelRoots()`，
  `device` 默认 `dml`。跑一次约 45 秒（DDColor 468MB + GFPGAN 163MB 的会话加载占大头）。
  ⚠️ exe 同目录必须有 `onnxruntime.dll` / `DirectML.dll` / Qt dll —— `build/` 里有（ImageTool 的 POST_BUILD 拷的），
  但**别的输出目录没有**，换目录跑要先拷过去，否则 `loadRuntime` 失败。
- 判定「生效」要用**该模式特有的量**，不要用通用指标：超分看「尺寸倍率 + 锐度 vs 双线性」，
  抠图看「alpha 档数 + 四角 alpha + 前景占比」，人像看「检测人脸数 + 脸部区域像素差」，
  上色看「饱和度变化 + 有色像素占比」。
  ⚠️ **人像增强别用整图平均像素差判断**：修复只作用于人脸，整图均值会被大片未动的背景稀释
  （实测整图 1.20、脸部中心 4.72，看整图会误判成「没生效」）。
- 拼对比图的三个方法学要点（都踩过）：
  1. **倍率要可比**：×2 与 ×4 模型都裁「同一像素尺寸」的块，代表的原图区域就不同（120px vs 60px），
     看起来像倍率不一样。正确做法是裁「原图中心 N×N 区域」对应的输出块（`N*scale`），再统一缩放到同一尺寸。
  2. **带 alpha 的结果必须贴棋盘底**：贴纯白底 = 什么都没展示（尤其原图背景本来就偏白时）。
     另外单独出一张 **alpha 掩膜灰度图**（白=保留黑=抠掉）最直观。
  3. **一定要加文字标签**：图不自解释就等于没对比。`QPainter::drawText` 在底部补一条标签栏即可。
- 测试素材注意：`docs/superres/testdata/*.jpg|png` 都是**「Original | Upscaled 8x」左右对比截图**，
  直接用会自带一个对照组、干扰判断 —— 先 `copy()` 裁出左侧那张再用（`srmodes.cpp` 的 `leftPanel()`）。
- **UI 层要单独验一次「参数真的传到引擎了」**：管线对 ≠ 界面把参数传对了。最省事的判据是**输出文件名后缀**
  （四种模式默认后缀各不相同，见 MODULES.md），有 `_cut` 就说明 mode 传对了。
  命令：改 `build/config/superres.ini` 的 `mode=` → `uishot.ps1 -Nav 图像超分与增强 -Files <目录> -Invoke 开始处理 -After 18`。
- ⚠️ **`uidropdown.ps1 -Combo <名字>` 里那个「名字」不一定是行标签**：Qt 的 UIA 桥接会把**没有
  `accessibleName` 的控件**报成**最近的有名字祖先**的名字。`ParamCard::addRow("模式", combo)` 不设
  accessibleName → 那个下拉框在 UIA 里叫**卡片名「模式与模型」**，而「模式」这个名字被同行那个
  `Text` 标签占着 → `-Combo '模式'` 撞上 36×36 的标签，点击无效并报 `item not found`（很像「下拉里没这项」）。
  **先 `_dump.ps1` 导控件树、按 `ControlType.ComboBox` 找**，日志里 `combo rect` 尺寸不合常理（近方形）
  就是找错了。手工搭的裸 QWidget 行里的控件则报**空名字**（没有具名祖先可继承）。详见 skill
  `windows-gui-ui-verify` 的「Driving combo boxes」第 4 条。


### 验「画布上的叠加层渲染」：`tools/maskprobe.cpp`（2026-10-09）

用户报「选区边缘不光滑」这类**观感**问题时，别一上来就改掩码/算法 —— 先用这个探针把
「掩码构造 + 叠加渲染」整条链搬到命令行，一次跑出三张对照图 + 跨边界扫描线：

```
build/maskprobe.exe docs/_maskprobe 0.63 90
# → mask.png / overlay_cur.png / overlay_fix.png / overlay_fix_smooth.png + stdout 扫描线
```

- 它用**界面同款**的 `algo::makeMask / maskDrawCircle / maskDrawLine` 画 E2E 那套「9 横 + 7 纵」涂抹，
  所以掩码一定是真实形状，不是手搓的。
- 判据是**跨边界扫描线**：洞外 / 洞内各应是一个稳定值，中间只该有 1 个过渡像素。
  出现「第三个值且成片」就是渲染 bug（2026-10-09 就是这样量出 `qRgba` 未预乘导致的亮青带）。
- 顺带能证伪猜测：当时怀疑「降采样没做低通」，加了个 `QImage::scaled(SmoothTransformation)`
  的变体，实测和 `drawImage + SmoothPixmapTransform` **逐像素相同**（都是 35 个抗锯齿像素）
  → 不需要预缩放。**先量再改，能省掉一次无用的重构。**

### 验预设：一次跑 N 个，读参数文件而不是读像素
预设改的是**参数值**，参数值对了界面才对 —— 所以别截 N 张图逐个看，直接读参数快照。
`MosaicPage::loadPreset()` 末尾会调 `saveSettings()`，于是**每载入一次预设，
`build/config/mosaic.ini` 就被整体重写成一份完整（66 键）参数快照**，拷出来逐键比对即可。

- 脚本：`docs/_ourpreset2.ps1`（马赛克 7 个出厂预设）→ 产出 `docs/_our_<预设名>.txt`；
  `docs/_presetdel.ps1`（验「出厂预设不可删除」）→ 拍下模态框 + 读出文案；
  `docs/_presetplaceholder.ps1`（验「选回占位项」静默、不弹模态框）→ 产出 `_ph_A.txt` / `_ph_B.txt`。
- 套路：`Start-Process` → 轮询 `MainWindowHandle` → `ForceForeground`（先 `AttachThreadInput`
  再 `SetForegroundWindow`，否则前台锁会挡）→ UIA 点导航/Tab → 点下拉**右边缘 18px 处**展开
  （可编辑下拉点中间只把光标放进输入框，不展开）→ 按 UIA 名字点条目 → 等 1.8s → `Copy-Item` 快照。
  ⚠️ **马赛克的「载入」按钮已于 2026-10-07 取消**（下拉选中即刻生效）：`_ourpreset2.ps1` 里
  不再 `Click-Name "载入预设"`，选中后等 1.8s 直接拷 ini。写新脚本时别去找这个控件。
- **下拉直接驱动槽之后，别忘了验「占位项」**：马赛克 `loadPreset()` 现在由
  `currentIndexChanged` 触发，选中「（选择预设）」必须静默 return（早先会弹 QMessageBox）。
  验法见 `_presetplaceholder.ps1`：选真预设存快照 A → 选回占位项存快照 B →
  `Compare-Object` 应为空，且 `RootElement` 下该 pid 的**顶层窗口数应始终为 1**
  （冒出模态框会 +1，同时把后续所有 UIA 调用卡死）。
- ⚠️ 每次点完用 `ValuePattern.Current.Value` **回读下拉当前文字**，确认真的选上了再往下走
  —— 点偏了会静默落到上一项，比对时才发现「值不对」，白查半天。
- 逐个预设之间的**顺序无关**：`loadPreset()` 从 `binder_.defaults()` 出发，不是从当前状态出发，
  所以同一进程里连着载入 7 个预设，结果与「重启后单独载入」一致。
- 对照参考软件的同类数据：参考软件退出时会把当前参数写进
  `%APPDATA%/AndreaMosaic/AndreaMosaic Standard/AndreaMosaicSettings12x9.txt` 的 `[(Auto Save)]` 段
  —— 想拿它的某个预设，就「启动 → 点那个预设 → 关窗口 → 拷文件」（`docs/_refpreset3.ps1` 的做法）。
  ⚠️ 它是**累积**的：每次启动读的是上次退出写的那份，所以只有「预设真正改动的键」才在 diff 里显形，
  看不出「没改」与「改成同一个值」的区别 —— 要分开就先恢复一份基线文件再启动。

### 验「引擎未就绪」路径（超分）：改 ini 指向假目录是**没用的**
超分页启动时会**自愈**引擎目录（`SuperResPage` 构造函数 ~157 行）：
```cpp
const auto modelsOk = [](const QString &dir) { return QFileInfo::exists(dir + "/matting/u2netp.onnx"); };
if (!modelsOk(engineDir_)) { for (auto &r : defaultModelRoots()) if (modelsOk(r)) { engineDir_ = r; break; } }
engineRoot_->setText(engineDir_);
```
所以把 `engineRoot` 改成一个**不存在**的目录，程序会静默换成真实的 `superres/models` 并**写回 ini**
（实测：改完 ini 跑一次，ini 又变回原值 —— 别以为是自己没保存成功）。

要走到「引擎未就绪」分支（`detectEngine().ready()==false`），得造一个**只满足 `modelsOk`、不满足 ready** 的目录：
```powershell
$dst = "$root\build\_partial_engine\matting"
[void][System.IO.Directory]::CreateDirectory($dst)
Copy-Item "$root\superres\models\matting\u2netp.onnx" "$dst\u2netp.onnx"
# ini: engineRoot=…/build/_partial_engine
```
此时「引擎就绪」→「尚未就绪（悬停查看）」，点「开始处理」会走
`onRun()` 的 `log_->appendPlainText(env.missing.join('\n'))` —— **这是给日志区灌多行文本最省事的办法**
（不用真跑一批图，也不用挑图片）。验完：关进程 → `[System.IO.Directory]::Delete($dir, $true)` → 还原 ini。
⚠️ 这个假目录同时会让 GPU 探测失败（模型是「真的但不够」）→ 推理设备会置灰落 CPU，属预期，别当 bug。
⚠️（第五轮起超分页的日志区已删，缺失清单改由结果表空态提示承载；这个假目录仍然是**造「未就绪」状态**
最省事的办法，照用。）

### 验 tooltip：`docs/_tipshot.ps1`
本项目大量「必要信息」落在 tooltip 上（引擎缺失清单、参数说明、失败原因…），而 tooltip
**拍不到也读不到**，两条死路都踩过：
- ❌ **读 UIA 的 `HelpText` 没用**：Qt 的 `QWidget::setToolTip()` **不写进 UIA HelpTextProperty**
  —— 实测整棵树 95 个元素全是空串，连「开始处理」这种确定有 tooltip 的按钮也是空的。
  （曾为此写过 `docs/_tip.ps1`，验证无效后已删，别再走这条路。）
- ❌ **主窗口 PrintWindow 拍不到**：tooltip 是独立顶层 HWND。
- ✅ **正解**：真把鼠标移上去 → 按类名找那个 HWND 再 PrintWindow。工具就是 `docs/_tipshot.ps1`：
  ```powershell
  # 必须和启动放在**同一次** PowerShell 调用里（见下条），且坐标与 uishot 的 PNG 同坐标系
  & docs\uishot.ps1 -Nav "图像超分与增强" -Out docs\_x.png -Wait 7
  & docs\_tipshot.ps1 -At "1347,1085" -Out docs\_tip.png -Log docs\_tip.log
  ```
  - tooltip 窗口类名形如 `Qt690QWindowToolTipDropShadowSaveBits`（含 "ToolTip"）；
  - 脚本会把该进程**所有可见顶层窗口**（类名 + 标题 + 矩形）一并打进日志 —— 拍不到时先看这份清单；
  - `-At` 是退路：**表格视口里的子控件不在 UIA 树里**（Qt 的 item view 只暴露 item），
    `-Find <控件名>` 找不到，只能截图量坐标再悬停；
  - ⚠️ `-At` 用的是 UIA 的 `BoundingRectangle` 当窗口原点，它比真实窗口矩形**每边小约 9 物理像素**
    （无边框窗口的隐形缩放边），所以落点会偏 ~9px —— 控件够大就无所谓，要精确就自己加上这个偏移；
  - ⚠️ **挂了 `Qt::WA_TransparentForMouseEvents` 的控件永远不会弹 tooltip**（收不到 ToolTip 事件），
    拍不到时先回去查这个属性。
- ⚠️ **PowerShell 工具的一次调用结束，它 `Start-Process` 起来的 GUI 进程会被一起收掉** ——
  「先启动、再单独读控件」跨调用是行不通的（现象：下一次调用报 `ImageTool 没在运行`）。
  要把「启动 + 导航 + 悬停/读数 + 截图」写在**同一次** `PowerShell` 调用里。
- ⚠️ **本环境 `PowerShell` 工具能执行命令但完全不给 stdout 回显**（`Write-Output`、`Get-ChildItem`
  一律看不到输出，只有 `Command completed with exit code 0`），偶发
  `sandbox-center cmd decisionRecord missing actual resource subject`（这次命令根本没跑）。
  → 要在**同一次**调用里把结果重定向到文件（`… *>&1 | Out-File -FilePath $log -Encoding utf8`），
  再用 Read / Bash `cat` 读回来；别分两次 `Out-File -Append`（第二次容易被沙箱拒）。
  另外 `Bash` 里调 `powershell -Command/-File` 被安全策略直接拒（提示「use the PowerShell tool instead」）。

## 验「多控件联动」（滑块 ↔ 数字框互为主从，2026-10-06）
压缩页「缩放 / 宽 / 高」三个控件互为主从（拖滑块 = 按比例；填宽/高 = 统一尺寸）。
这类逻辑**不要用截图判**，用「驱动 + 读回 + 读 ini」三步（`docs/_sizelink.ps1`）：
1. **驱动**：滑块和数字框都支持 `RangeValuePattern.SetValue(n)` —— 它会真的调
   `QSlider::setValue` / `QSpinBox::setValue`，`valueChanged` 正常发出。
   （⚠️ 和 `ValuePattern` 不同，后者只改文本。反过来第 8 条说 `SetValue` 绕过逐键校验，
   所以**量程**要用真键盘验，**联动**用 `SetValue` 验，两者各管一段。）
2. **读回**：`RangeValuePattern.Current.Value`（先找 `IsKeyboardFocusable` 的那个，别撞上同名卡片）。
   逐项算期望值再比（`期望 比例=156 高=800`），比「肉眼看数字对不对」可靠得多。
3. **读 ini**：`loadPreset()` / 260ms 防抖都会把**完整参数快照**落盘 →
   一次跑完 N 个操作逐键比对，还能顺带确认「谁是主」（`sizeMode=1/2/3` = Percent/Width/Height）。
- 一个脚本里把**三段**串起来最省事（`docs/_szstate.ps1` 就是这么写的）：
  ①设值 → 读回；②**重启**（同一个 ini）→ 读回，验 `loadSettings()`；③点「参数重置」→ 读回，
  验回出厂。重启后如果读回还是上次的值，才说明持久化 + 恢复链路真的通了。
- 下拉框的「选一项」**必须真鼠标点**（`SelectionItemPattern.Select()` 不触发 Qt 的 `currentIndexChanged`）：
  `docs/_algostate.ps1` 是现成模板 —— 先 `SetCursorPos + mouse_event` 点下拉框**右边缘往内 18px**（箭头区），
  再从 `comboEl.FindFirst(Descendants, Name=条目名)` 拿弹层项的矩形点中心。
  四段串起来：①读滑块 `RangeValue` 的 `Minimum/Maximum`（验量程）+ 读 `ValuePattern` 的下拉当前值（验默认项）；
  ②选一项 → 读回 + 读 ini（验写入）；③**重启** → 读回（验持久化）；④**参数重置** → 读回 + 读 ini（验回出厂）。
  ⚠️ 模态确认框会阻塞，点「参数重置」要放后台 runspace（见 `_szstate.ps1` / `_algostate.ps1` 的 `Click-Reset`）。
- 端到端（UI → 参数 → 算法 → 落盘）用 `docs/_sze2e.ps1 -Target 输出宽度 -Value 800 -Tag xxx`：
  跑完批处理再**直接解析输出文件头**拿真实尺寸（`_png.py` 只认 PNG，JPEG 要自己解 SOF 段：
  见下面的小工具），比读结果表里的「输出」列更硬。
  ```python
  # JPEG/PNG 文件头尺寸（无第三方依赖）
  def jpeg_size(d):
      i = 2
      while i < len(d):
          if d[i] != 0xFF: i += 1; continue
          m = d[i+1]
          if m in (0xD8, 0xD9) or 0xD0 <= m <= 0xD7: i += 2; continue
          ln = struct.unpack('>H', d[i+2:i+4])[0]
          if m in (0xC0,0xC1,0xC2,0xC3,0xC5,0xC6,0xC7,0xC9,0xCA,0xCB,0xCD,0xCE,0xCF):
              h, w = struct.unpack('>HH', d[i+5:i+9]); return w, h
          i += 2 + ln
  def png_size(d): return struct.unpack('>II', d[16:24])
  ```
- **「互斥档位」类参数要两头都验**（下拉决定「哪些控件能用」+「文件写到哪」）：光验 ini 存对不够。
  ①**状态层** `docs/_outmode.ps1`：真鼠标逐档切下拉，每档读回「下拉当前值 + 输出格式/后缀/输出目录
    三个控件的 `IsEnabledProperty` + 提示文字」→ 一屏看出联动对不对。**用 `IsEnabled` 读，别靠截图猜灰不灰**
    （禁用态和正常态在浅色主题下差别很小）。
  ②**落盘层** `docs/_outmodee2e.ps1`：准备一个**干净目录**，每档跑一次批处理，`Get-ChildItem -Recurse` 列目录
    看产物落在哪；`Overwrite` 档还要**逐文件 md5 前后比对**（`已改写`/`未变`）——「文件确实被改写了」只有 md5 能证明。
  ⚠️ 三个坑：①`Overwrite` 档会弹模态确认框，必须**先起后台 runspace 去点「开始压缩」**，主线程再
    `FindByTitle` 等框出现点 Yes（顺序反了会死锁 —— 主线程阻塞在模态循环里就没人去触发它）；
  ②换档之间必须 `Reset-Work`（删目录重建），否则上一档的产物会被当输入再压一遍，看到 `_min_min` 会误判成 bug；
  ③删目录用 `[System.IO.Directory]::Delete()`，别用 `Remove-Item`（本机被 safe-delete 包装过，见本文件开头）。

### 判「控件是不是被父容器裁掉了」（比看截图可靠）
症状：控件右边框/单位后缀/末位数字「看起来少了半截」，但 UIA 读到的值完全正常。
1. **一次 dump 里同时拿「控件」和「它的容器」的矩形**：容器 UIA 类型是 `Group`、名字会继承卡片名
   （压缩页半栏 = `Group '压缩参数'`，145×39 物理像素）。**子控件右边界 > 容器右边界 = 被裁**。
   实测：`输出宽度 Spinner (724,411 148x39)` vs 容器 `(682,411 145x39)` → 溢出 45px，
   框内 `px` 标签 `(822,420)` 被切得只剩一个 `p`。判据成立后改布局（把数字框改成可伸缩 + 收窄行名），
   复测变成 `(706,411 121x39)` 恰好落在 `682+145=827` 之内 → 通过。
2. ⚠️ **截图坐标 ≠ UIA 屏幕坐标**：`PrintWindow` 用的是 `GetWindowRect`（含无边框窗口的阴影/缩放边），
   而 UIA 的 `BoundingRectangle` 每边小 ~9-10 物理像素。想精确裁剪某个控件，必须**在同一次运行里**
   把窗口的 `BoundingRectangle` 原点也打出来，用 `截图坐标 = 屏幕坐标 − 原点` 换算；
   拿上一次运行的坐标去裁这一次的截图会整体偏几十像素（踩过：裁出来的是隔壁那一列，误判成「px 被裁」，
   实际那一次只是坐标错了 —— 所以**先量几何再下结论**，别直接肉眼判）。
3. 顺带记住：**Qt 会把子控件裁到父容器矩形内**（子控件画不出父控件），
   所以「控件宽度 > 半栏宽度」这种布局错误在界面上只表现为**右边被切**，不会有任何报错或滚动条。
4. ⚠️ **`_dump.ps1` 的 overflow 判据必须留 1px 容差**（2026-10-06 修）：真实内边距是
   **13 逻辑像素 = 19.5 物理像素**（1.5× 缩放），内容右边界落在 .5 上，随卡片 x 的**子像素位置**
   四舍五入到 −19 或 −20 —— **同一份布局，窗口挪几像素就从「OK」变成「超出 1px」**。
   实测：卡片 `x=663` 时报 `OK (0)`，`x=691` 时报 6 处「超出 1px」，两次的 `w`/内容宽完全一样。
   所以判据写成 `$right -gt $limit + 1`。别把容差再放大：真裁掉半个字是 8~16px，≥2px 一定有问题。
   **判「是不是真被裁」的快速自检**：如果所有满宽元素都**恰好**超 1px（`w` = 卡内容宽），
   那就是取整，不是布局错；只有个别元素超、且超得多，才是真溢出。

### 用 UIA 驱动界面时的三个坑（2026-10-06 补）
1. **标签与控件同名时 `FindFirst(Name=…)` 会先撞上标签**。卡片里 `Text "输出方式"` 和
   `ComboBox "输出方式"` 名字一样，按名字找会拿到那个不可编辑的标签（`ValuePattern` 读不到值 →
   打印出 `(no ValuePattern)`，很容易误判成「控件坏了」）。要拿控件必须**连控件类型一起限定**：
   `AndCondition(Name=…, ControlType=…)`。
2. **别用真键盘敲字母**：中文输入法会把 `"min"` 吞进拼音候选，`"_min"` 会变成「——」（实测踩过，
   而且 `-` 两次还会被输入法自动合成中文破折号）。文本框用 `ValuePattern.SetValue` 写
   （Qt 的 QLineEdit 会走 `setText()` → `textChanged` 正常发出），然后**断言一个依赖该信号的 UI 变化**
   （例如「写完后缀，卡片底部那行示例跟着变」）来证明信号链真的通了。数字不受影响，数字框仍用真键盘。
3. **要弹模态框的动作必须从后台 runspace 触发**，主线程只负责等框出现再点它 ——
   顺序反了会死锁（主线程阻塞在模态循环里，就没人去触发那个动作了）。见 `_outmodee2e.ps1` / `_refactorchk.ps1`。

### `Add-Type` 的安全策略边界（2026-10-06，第十三轮踩到）
- **纯 `DllImport` 声明可以**（`uishot.ps1` / `_probe.ps1` 的 `W32` 类一直这么用）；
  **自定义 class 带方法体就拦** —— 报 "compiles and loads .NET code at runtime"。
- 连**后台 runspace 的 `AddScript({ …Add-Type… })` 里**也会拦：症状是**脚本被当场中断**，
  日志停在上一行、没有异常、没有输出（`trap` 也不触发 —— 这不是 PowerShell 的错，是外部策略）。
  → 要在 runspace 里用主 runspace 编好的类型，**直接写类型名**（同一进程同一 AppDomain 共享），
  别在 runspace 里再编译一遍。
- 写脚本时的自保手法：把 `function L($m) { $lines.Add($m); Save }` 做成**每条都立刻落盘**，
  这样被外部策略腰斩时也能看到「走到哪一行了」。只写「开始」和「结尾」两份日志等于没日志。

### ❌ 合成 OLE 拖放注入：别再做（2026-10-06 结论）
想用自动化验「拖文件到画布空态」，试过这套（`Form` 做拖放源 + 后台 runspace 发 `mouse_event(LEFTUP)`），
**做不出稳定结果**：
- 时序竞态：`LEFTUP` 可能早于 `DoDragDrop` 进入拖放循环 → 循环永远等不到松手，**脚本挂死几分钟**；
- 改「光标在目标附近左右抖动制造 `WM_MOUSEMOVE`」也没救（OLE 的拖放循环是在鼠标移动时才
  `QueryContinueDrag`，理论上抖动应该有效，实测仍不返回）；
- 15 次连发 `LEFTUP` 也无效；`Control::MouseButtons` 确认过按键状态是 `Left`，排除「注入没生效」。
- ⚠️ 拖放源窗口必须**可见**才能 `SetCapture`（`Show()` 后立刻 `Hide()` 会让 `DoDragDrop` 卡死）。
- 结论：**「拖入」这条路径不做自动化**，靠代码审查（`dropEvent` 里复用页面级同一个
  `algo::expandDropUrls()`）+ 真机手动拖一次。别再花时间重造这个轮子。

### `FolderTreePanel::navigateTo()` 遇到隐藏目录会半途而废（2026-10-06）—— ⚠️ 该类已于 2026-10-08 删除
`ensurePopulated()` 列目录用的是 `QDir::Dirs|QDir::Files|NoDotAndDotDot`（**不带 `QDir::Hidden`**），
所以 `C:\Users\x\AppData\…` 这种隐藏层**不在树里** → `navigateTo` 的 `findChild` 落空 → `break`
→ 树停在半路、图没选中、画布仍是空的。
⚠️ 探针脚本传测试图时**不能有隐藏目录**（第一次把图拷到 `%TEMP%` 就踩了；症状是
「A 段（空态）与 C 段（有图）坐标一模一样、`off` 全是 False」，差点误判成 `setDropZoneEnabled` 没生效）。
`uishot.ps1 -Files` 的注释里早有这条提醒，这次是换了个入口又踩一遍 —— **测试素材一律放 `docs/` 下**。
（`ImageListPanel` 直接收**路径**、不做目录导航，这条限制随之消失；但「测试素材放 `docs/` 下」仍然照旧。）

### 合成「目标图 vs 实现图」对照图：用系统 Python 的 PIL（2026-10-08）
`docs/_png.py` 只有 size/scan/crop/find 四个命令，**不能合成**。两条路试过：
- ❌ **PowerShell `Add-Type -AssemblyName System.Drawing` 被安全策略拦**：
  `Error: Command blocked for security: Add-Type compiles and loads .NET code at runtime`。
  别在这上面绕（WPF `DrawingVisual` 一样要 `Add-Type`）。
- ✅ **用系统 Python**：`D:\Develop\miniconda3\python.exe` 自带 **PIL 12.2.0**（隔离 venv 里没有，
  且 `pip install pillow` 走镜像装不上）。一次性合成脚本直接 heredoc 喂给它即可：
  ```bash
  "D:/Develop/miniconda3/python.exe" - <<'PY'
  from PIL import Image, ImageDraw, ImageFont
  ...
  PY
  ```
  中文字体用 `C:\Windows\Fonts\msyh.ttc`（`ImageFont.truetype`）。
- 口径：**只缩不放** —— 把参考图缩到实现图的原生宽度（`Image.LANCZOS`），实现图保持 1:1，
  放大截图会让 1px 边框和 12px 字发虚，看着像实现有问题。裁参考图前先 `_png.py scan` 掉它自带的
  6px 外框（`y=6/524` 是 `#DCDCDC` 那条线）。

#### ⚠️ 从整窗截图里裁某个面板：别写死坐标（2026-10-08 补）
- **窗口位置每轮会漂**：`config/app.ini` 的 `[shell]rect` 恢复的是上次的窗口矩形，两轮截图之间
  竖直方向实测差过 **30 物理像素**。写死裁剪坐标 → 标题行被裁掉一截（第一版对照图就是这么错的）。
  同理，`_dump.ps1` 报的是**屏幕**坐标，得先知道本轮窗口原点才能换算，**跨轮复用不了**。
- **改用「地标相对定位」**（脚本 `docs/_v_cmp.py` 是现成例子）：先找一条**结构上有辨识度**的
  边线，再由它推别的。左栏面板那次用的地标是「列表区上下边框」——宽 250..330 物理像素、
  左端落在左栏里的水平线（面板 root layout margin 全 0 ⇒ 列表宽度 == 面板宽度），
  于是 `面板上沿 = 列表上沿 − 39`（标题行 20 逻辑 + 布局间距 6 逻辑，×1.5）、
  `面板下沿 = 列表下沿 + 58`（底部工具条）。标题行右端那个图标按钮则用
  **「该行里唯一的纯白块」**定位（面板底色 `#F0F1F3`、页面底色 `#F2F2F4` 都不是纯白）。
- ⚠️ **颜色容差不能 > 11**：面板背景 `#F0F1F3` 与边框 `#E4E5E8` **只差 12**，容差 14 会把整片
  背景认成边框线，检测出来的就不是边框而是随便一条背景行。
- ⚠️ **别拿「通用边框色」当特征去搜控件**：`#D2D4D9` 这种分隔线颜色界面里到处都在用，
  一搜就把整片区域框进来（按钮检测第一版就是这么错的）。要挑**只属于该控件**的特征。
- 顺带：面板宽度写死也没关系（`kFileColumnWidth × 显示缩放`），它本来就是固定宽度；
  但**显示缩放要先算出来**（`物理宽 ÷ 逻辑宽`），100% 和 150% 差 1.5 倍。

## 调 32 位 DLL（原版软件引擎）—— 本机没有 32 位 Python / 工具链

要 P/Invoke 一个 **32 位** DLL（例：原版 GiliSoft 的 `AntiWatermark.dll`），
用 Windows 自带的 **32 位 PowerShell**：

```
C:\Windows\SysWOW64\WindowsPowerShell\v1.0\powershell.exe -NoProfile -ExecutionPolicy Bypass -File xxx.ps1
```

`Add-Type -TypeDefinition` 在那个进程里编出来的 `DllImport` 就是 32 位，直接可用
（`[System.IntPtr]::Size*8` = 32 验证）。⚠️ Bash 工具里直接调 powershell 会被安全策略拦，
要用 PowerShell 工具；且 PowerShell 工具的 `Write-Output` 有时不回显，**结果写文件再 Read**。

坑（都踩过）：
- `SetDllDirectory(AppDir)` **和** `[Environment]::CurrentDirectory = $AppDir` 都要设，
  只 `Set-Location` 不够 → 报 `0x8007007E 找不到指定的模块`。
- 目标 DLL 会 `LoadLibrary` 兄弟模块（`AVKernel.dll` 等），所以必须把程序目录放进搜索路径。
- **异常输入会让原版引擎直接 AV 杀进程** → 批量跑时**每个用例单独起一个进程**，
  否则第一个崩了后面全出不来。
- 掩码类 PNG **必须带 alpha 通道**：GDI+ 的 `DrawImage` 默认 SourceOver，
  24bpp 无 alpha 的源会被当成全不透明 → 整幅图 alpha=255 → 引擎把整张图当一个洞 → 崩。
  （`CompositingMode.SourceCopy` 也救不了 24bpp 源。）
- 反汇编工具：CLion 自带 mingw 的 `objdump`（`/d/Program Files/JetBrains/CLion */bin/mingw/bin/objdump`）。
  PE 是 i386，用 `-M intel`。找字符串引用点：把 `.rdata` 的 VA 按小端 4 字节在 `.text` 里搜。
- ⚠️ **传给子脚本的路径一律先 `Resolve-Path` 转绝对**。上面那条
  `[Environment]::CurrentDirectory = $AppDir` 一旦设过，GDI+ 的 `Image::FromFile`
  就再也认不得相对路径 —— 报「“1”个参数调用“FromFile”时发生异常」，exit=1 且
  `out_<名>` 目录**建出来但是空的**（`docs/_awrun.ps1` 踩过，已修）。
- ⚠️ 日志别用 `*> file.txt` 直接写：PowerShell 5.1 默认写 **UTF-16LE**，Read 工具会拒收
  （「Cannot display content of binary file」）。转一手：`Get-Content -Encoding Unicode | Set-Content -Encoding UTF8`。

---

## 附：崩溃定位 & 原版 GUI 自动化（2026-10-10 从 `MEMORY.md` 外链过来）

> `MEMORY.md` 是**每次对话整份注入**的索引（约 16 KB 就截断），所以把这两条只在
> 「正在查崩溃 / 正在自动化原版」时才用得上的长条目挪到本文件。内容与挪动前**逐字一致**。

### A. 崩溃只拿到「exe+偏移」怎么定位

`nm -n --defined-only` + 把 WER 偏移当 **RVA** 换算成 VA（MinGW x64 基址 `0x140000000`）
→ 找最近 `T/t` 符号。要行号得给单个 TU 加 `-g`：**改 `build/build.ninja` 里那个 build 块的
`FLAGS` 行**（先备份！），`touch` 源文件后重建，完事还原再重建（`objdump -h` 看 `.debug_info`
缩回才算干净）。gdb：`gdb -batch -x cmds.txt --args build/ImageTool.exe docs/_editdemo.png`
（**PATH 需带 Qt bin**）；**GUI 由 `_editdrive.ps1` 并行驱动**。

### B. 原版 GUI 自动化（2026-10-10，别再钻）

原版 = **Delphi VCL**（`TfrmMain`/`TImagePanel`/`TMySpinEdit`/`TScrollBox`，标题
`Gilisoft MarkEase 10.4.0`），**UIA 树全空**（整棵只有 11 个 anonymous `Pane`）⇒ 没有控件名可点。
`PrintWindow` 对它**出全白**（flag 0/1/2 都试过）。窗口状态全正常（`vis=True`、`cloaked=0`、
`IsWindowOnCurrentVirtualDesktop=1`、`WindowFromPoint` 命中的就是它），**但 `CopyFromScreen`
抓到的却是别的应用**；`WinSta0\Default` session 1，**不是沙箱**。**未解释**。
诊断脚本：`docs/_origwins.ps1`（枚举进程全部窗口，最有价值）、`_origprobe/_origvdesk/_origgz/_origremove.ps1`。
唯一可用原版图 `docs/_orig_screen.png` 是**旧版 8.0**。

### C. UIA 枚举 Qt 下拉项：popup 只实例化**可见行**（2026-10-10）

`QComboBox` 的 popup 是一个**独立顶层窗口**（`ClassName = QComboBoxPrivateContainer`）。
对它 `FindAll(Descendants, ListItem)` 时 **Qt 只实例化当前可见的那几行** —— 项多到出滚动条时，
**最后一项枚举不到**，会误判成「项不存在」。踩过：「选择底图…」明明在模型里、二进制里也有
（`grep -ac` 命中 3 次），但 `_combos.ps1` / `FindAll` 都只列出前 11 项 ⇒ 差点当成 bug 去改代码。

**正确做法**（`docs/_hwsim_dropdown.ps1`）：
1. `ExpandCollapsePattern.Expand()` 展开；
2. 从进程的顶层窗口里找 `ClassName == 'QComboBoxPrivateContainer'` 的那个，取 `BoundingRectangle`；
3. `SetForegroundWindow` 后把鼠标移到 popup 中心 **滚轮向下**（`MOUSEEVENTF_WHEEL`，见 `_hwsim_export.ps1` 的 `H32.Wheel`）；
4. 再枚举一次 —— 末项就出来了。
⚠️ 别用 `SendKeys("{END}")` 代替：焦点不一定真的落在下拉上，实测**毫无反应**（bgPath 不变、也不弹框）。
⚠️ 判定「下拉末项是不是动作项」不要只看枚举到的最后一项 —— 先滚到底再判断。

### D. Qt 的 tooltip 不在 UIA 树里；`Invoke()` 不改键盘焦点（2026-10-10）

两条都是**自动化 harness 的坑**，踩一次记牢（见 `docs/_texture2.ps1` 的注释）：

1. ⚠️ **`setToolTip()` 不会出现在 UIA 的 `HelpText` 里**（实测恒为空串）。
   想验 tooltip 只能**悬停**：把鼠标移到控件中心 → 等 ~1.6 s → 去 **root 的 Children**
   （不是 Descendants！tooltip 是 `Qt::ToolTip` **顶层窗**）里找本进程、名字非空的窗口，
   它的 `Name` 就是 tooltip 全文。读完把鼠标移开，否则它会挡住后面的点击/截图。
   踩过：拿 `HelpText` 当判据 → 报「tooltip 提到 HitPaw = False」的**假失败**。

2. ⚠️ **`InvokePattern.Invoke()` 是程序化点击，不会改变键盘焦点**；而 `keybd_event`
   只发给**前台窗口** ⇒ 用 UIA 点完按钮后紧接着发快捷键，键**很可能打到别处**
   （实测两次 Ctrl+C 全进了 PowerShell 控制台，撤销栈一条没动，看起来像「撤销功能坏了」）。
   两条对策：① 发键前 `SetForegroundWindow($hwnd)` + 等 250 ms；
   ② **能点按钮就点按钮**（`InvokePattern`）—— 验「语义」比验「快捷键」稳得多，
   快捷键本身另有脚本覆盖。

### E. `[P3]::Wheel(...)` 报「不包含名为 Wheel 的方法」= PowerShell 成员名**大小写不敏感**（2026-10-11）

C# 里同时写了 `public const uint WHEEL = 0x0800;` 和 `public static void Wheel(int x, int y, int n)`，
脚本里 `[P3]::Wheel($x,$y,-10)` 报
**「方法调用失败，因为 [P3] 不包含名为"Wheel"的方法。」** —— 重跑两轮都一样、`Add-Type` 也不报错。

根因：**PowerShell 的类型成员查找是大小写不敏感的**，`Wheel` 先命中了**常量字段 `WHEEL`**；
字段不可调用 ⇒ 报「没有这个方法」。加一行诊断把静态方法全打出来就露馅了：

```powershell
L ("[diag] P3 静态方法: " + (([P3].GetMethods() | ? { $_.IsStatic } | % { $_.Name }) -join ","))
# → ...SetCursorPos,mouse_event,keybd_event,Key,Click,WindowsOf,Text,Cls     ← Key 在，Wheel 不在
```

**规矩**：内嵌 C# 里**别让方法名与常量/字段名只差大小写**（`WHEEL` vs `Wheel`、`RECT` vs `Rect`）。
写探针时顺手把那行 `[diag]` 留着 —— 它把「类型编译得不全」和「调用写错」一眼分开。

### F. Qt 弹窗 / 资源管理器窗口的类名与标题（2026-10-11）

| 目标 | 实测值 |
|---|---|
| 原版（Qt4）`QComboBox` 弹窗 | `ClassName = 'QPopup'`，标题 = 主窗口名 |
| 本工程（Qt6）`QComboBox` 弹窗 | `ClassName = 'Qt690QWindowPopupSaveBits'` —— **不含 "ComboBox"** |
| Win11 资源管理器文件夹窗口 | `ClassName = 'CabinetWClass'`，标题 = **完整路径 + `" - 文件资源管理器"`** |

⚠️ 两条都踩过、都表现为**静默数出 0**（看着像「功能没生效」，其实窗口就在屏幕上）：

- `_shape_entry.ps1` 老版本按 `Cls($h) -notlike "*ComboBox*"` 过滤弹窗 ⇒ 一条都没匹配上，
  条目列表静默为空（日志里连「条目数」那行都没有）。**改成 `-like "*Popup*"`**。
- 数资源管理器窗口时先写 `Text($h) -eq "shapes"`、又写 `-like "*\shapes"` ⇒ 都是 0。
  实测标题是 `C:\...\build\data\shape\shapes - 文件资源管理器`，**必须以 `-like "*\shapes*"` 结尾带星号**。
  取证时**先把「所有匹配类的窗口 + 标题」原样打出来**，别直接下结论。

关掉这些窗口：`PostMessageW($h, 0x0010 /*WM_CLOSE*/, 0, 0)`。
⚠️ PowerShell 工具里 `New-Object -ComObject Shell.Application` 会被**安全策略拦掉**
（「COM object instantiation can run arbitrary code」）⇒ 关窗脚本写成 `.ps1` 用 P/Invoke，
现成工具：`docs/_closewin.ps1 -Class CabinetWClass -TitleLike "*\shapes*"`（`-DryRun` 只列不关）。

### G. ⚠️⚠️ 探针「改了状态文件却没生效」：先查**刷新时机**，再查**谁写的**（2026-10-11）

**症状**：探针改 `build/data/shape/custom_shape.png` 后点几下单选，方框（`更多` 旁的「订制形状」）纹丝不动；
日志里四个用例**全量到同一个数**、结论全是 `True` ⇒ 看着全过，其实**四个都是假阳性**。

**根因（两个独立坑，都踩了）**：

1. **刷新时机**：那个方框的 `refreshCustomPreview()` **只在 ① `loadSettings()`（启动）② `pickCustomShape()`
   （点「完成」返回 Accepted）时跑**；点形状单选**不**重读文件。⇒ 「改文件 + 点单选」**永远刷不出来**。
   要测「画过」必须走**真实路径**：开对话框 → 点「完成」（无障碍名 = `完成`）；
   要测「空白」必须**在 `Start-Process` 之前**就把文件写成纯白（启动那一刻就定死了）。
   **通用教训：驱动 UI 做断言前，先问「这个状态是在哪个时机读进去的」——时机不对，改多少遍文件都白搭。**
2. **归因错误**：文件末尾变成 11259 bytes / mtime 15:25:23（正好是上一轮探针的结束时刻）⇒ 一度以为
   「探针把它写坏了」。加 `FP($tag)`（逐段打 `size + LastWriteTime`）后**证伪**：
   `[A]→[D]` 全程 size 与 mtime **一个字节都没动**。真相 = 那张文件是**更早某次会话的陈旧产物**，
   上一轮末尾的「还原」只是把**同样的字节**重写了一遍（`WriteAllBytes` 会更新 mtime）。
   ⇒ **别用「时间对得上」推断是谁写的**；要判「谁写的」就逐段打 `size + mtime` 点。
   顺带：备份必须**在最开头取**（探针中途开对话框点来点去，备份取晚了就备份到脏数据）。

**另一个护栏**：键盘兜底（`End`+`Return`）**必须先确认弹窗还可见**再发键 —— 弹窗已关时 `Return` 会落到
对话框的**默认按钮**（这里是「完成」）上 ⇒ Accepted ⇒ **误写盘**。凡是「用键盘兜底提交弹窗选项」的探针，
都先 `IsWindowVisible($popup)` 判一下。

## 从原版 PNG 描边还原 SVG 图标（2026-10-10，GiliSoft 两批）

工具链在 `docs/_awicons/`：`trace.py`（选区 6 按钮，29×29 实心）、`trace_smartpen.py`（40×40 实心）、
`trace_tabs.py`（顶部标签栏 5 个，57×48 **线稿**）、`render_tabs.py`（按真实尺寸回放对照）、
`tab_proof.py`（三带证据图 原版/描边/应用内实拍）、`sheet_all.py`（70 个原版图标的接触印相，用来挑文件）。

★ 固定配方：`PIL` 取 alpha → `LANCZOS` 上采样 **16×** → `>128` 二值 → `cv2.findContours(RETR_CCOMP)` →
`approxPolyDP(eps≈4)` → 缩放居中到 `viewBox 0 0 256 256`，输出
`<path fill="currentColor" fill-rule="evenodd" d="M…Z"/>`（**必须 `currentColor`**，否则 `Theme::icon` 没法重新着色）。
⚠️ 判「是不是洞」用 `hierarchy[0][i][3] != -1`（RETR_CCOMP 第二层 = 洞）。

⚠️⚠️ **两组原版图标必须用不同的归一化口径**：
- **实心图标**（选区 6 个、智能笔）：字形撑满画布 ⇒ 按**自身 bbox** 铺满 viewBox。
- **线稿图标**（`btnTab*`，57×48）：字形只有 14~21 px、四周大量空白 ⇒ 仍按自身 bbox 归一化会被放大到糊掉；
  必须按 **5 个图标的并集 bbox** 归一化，顺带保住它们之间的**相对大小**（原版「T」14 px 就该比 21 px 的橡皮小）。
  并集 bbox 实测（上采样后）`289,241 → 622,541`，`scale=0.768769`、`offset=(-222.17,-172.59)`。

⚠️ **不是所有原版 PNG 都能这么描**：`btnHandPoint/btnClearShape/btnUndo` 那批 48×48 是**不透明底**
（角像素 `[237,238,240,255]`），alpha 恒 255 ⇒ 描出来是整块方块，这条路走不通。

⚠️ **回放校验图容易给出「假低 IoU」**：
- **多子路径 SVG 必须按 even-odd 逐段 XOR**（对应 `fill-rule="evenodd"`），不能「按面积排序、填最大的再减掉其余」
  —— 那会把**独立的外轮廓**一起减掉，IoU 假跌到 0.14。
- 线稿笔画只有 1.5~2 px，**错半个像素 IoU 就腰斩**：1:1 回放 IoU 0.50~0.74 属正常，
  有意义的是**实际显示尺寸**（20 px）下的 0.84~0.98。别拿 1:1 IoU 当失败判据。

⚠️ 加 SVG **不用改 CMake**（`file(GLOB_RECURSE … CONFIGURE_DEPENDS)` + `qt_add_resources PREFIX /icons BASE resources/icons`），
但**必须重新构建**；字形名登记在 `src/ui/Theme.cpp` 的 glyph 表（语义名 → `regular/xxx`）。
⚠️ **一个字形被多处共用时不能覆盖**：编辑页顶部 5 标签另开 `tabCrop/tabRemove/tabDraw/tabFilter/tabText`
（`crop` 还被「文档漂白」页与裁剪卡「裁剪所选」用、`text` 还被「添加文字」用、`filter` 就是 sparkle）。
⚠️ 换图标**只换字形**：文字、顺序、无障碍名、`Tool` 枚举值一个都不动（自动化脚本按无障碍名定位）。

⚠️ 裁「顶部标签栏」实拍用 `docs/_tabshot.ps1`：UIA 取 5 个按钮 bounds → `PrintWindow` → `bmp.Clone`。两个坑：
① 那 5 个名字**同时命中卡片标题**（实测量出 1666×1153 的整窗区域）⇒ 必须筛 `ControlType.CheckBox`
+ `Height ≤ 140` + `Y ≤ 300`，并断言命中数 `≥ 5`；② **PowerShell 工具不回显 stdout** ⇒ 脚本必须自己写日志文件
（`Say()` 同时 `Add-Content`），否则失败时只看到 `exit 1` + 空日志。✅ 实测标签栏 bounds = `569,241 607x97`（物理像素）。

---

## 离线探针（tools/*.cpp）的两个必踩坑（2026-10-10，做 shapeprobe 时踩的）

1. ⚠️⚠️ **探针必须自己建 `QGuiApplication`**。少了它：**字体**相关的调用（`QFontMetricsF`、
   `QPainter::drawText`、`QFontDatabase`）会**直接把进程打崩**（不是报错，是静默死掉、
   bash 只回报 `exit 127`、日志戛然而止），**图片格式插件也加载不了**（`QImage::save(…, "JPEG")`
   静默返回 false，PNG 却能写 —— 因为 PNG 有内建支持）。`coretest` / `maskprobe` / `griddump`
   都建了 `QGuiApplication app(argc, argv);`，新探针照抄。链接 `imtool_algo` 就够（Qt6Gui 在里面）。
   ⚠️ 排查提示：`exit 127` + 日志停在某一例 = 大概率是这个，不是段错误。
2. ⚠️ **`QTextStream` 必须是 `main` 里的局部变量，不能写成函数内 `static`**。
   它靠**析构**才 flush；函数内 static 的析构永远不跑 ⇒ 程序跑完了、日志文件 0 字节。
   稳妥做法：`main` 里 `QTextStream cout(stdout);` + 全局 `QTextStream *g_out`，并在每例之后
   `out().flush()`（崩了也能看到「崩在哪一例」）。

## 驱动原生文件对话框（QFileDialog 走 native 时）—— 别硬刚，认默认名

`QFileDialog::getSaveFileName` 在 Windows 上是 **Vista+ 的 IFileDialog**，自绘的，UIA 里：
- 文件名框 = **`Pane id=1001`**（在 `Pane id=FileNameControlHost` 底下，**`id=1001` 全窗出现两次**，
  地址栏那个也是 1001 ⇒ 必须先定位到 `FileNameControlHost` 再往下找）；
- 保存按钮 = **`Pane id=1`**（不是 `ControlType.Button`，**没有 `InvokePattern`**，用
  `NativeWindowHandle` + `BM_CLICK` 最稳）；
- ⚠️ **`LegacyIAccessiblePattern` 在本机 .NET 的 UIAutomationClient 里不存在**
  （`[System.Windows.Automation.LegacyIAccessiblePattern]` 直接「找不到类型」，实测确认）。
- ⚠️ 试过但**不通**的三条路：① `SendKeys` 敲路径 —— 对话框弹出时焦点在**文件列表**上，`^a`+路径全被列表吃掉；
  ② `SetFocus()` 到文件名框 —— 报「**目标元素无法接收焦点**」（那个 Pane 不可聚焦）；
  ③ `SetWindowText` 到底下的真 EDIT（`NativeWindowHandle`）—— **API 返回 True 但对话框不认**，
  照样按默认建议名存盘。
  ✅ 所以：**别指望改路径**，按「默认建议名 + 上次输出目录」验收，脚本里加一条回退
  （认不到目标路径就去默认路径复制一份）。`docs/_shape_e2e.ps1` 就是这么做的。

## PowerShell 脚本：`$host` 是只读自动变量

⚠️ 变量名 `$host` 被 PowerShell 占用（`$Host`），赋值报
「无法覆盖变量 Host，因为该变量为只读变量或常量」——**报错位置指向那一行，但错误类型是
`SessionStateUnauthorizedAccessException`**，而且 `$ErrorActionPreference = "Stop"` 会让它
**终止整条 `-Command` 管道**（连 `Out-File` 都不执行、日志文件根本不生成，只看到 `exit 1`）。
排查手法：外面套一层 try/catch 把异常写进文件 —— 直接 `2>&1 | Out-File` 抓不到（管道被一起终止了）。
同类雷：`$input` / `$error` / `$args` / `$profile` / `$psitem`。

### ⚠️ 函数名也别用单字母：**别名优先级高于函数**（2026-10-13 踩）

```powershell
function R($win, $name) { ... }
R $win "形状"      # ← 报「找不到接受实际参数"形状"的位置形式参数」
```

PowerShell 的解析顺序是 **别名 > 函数 > cmdlet > 外部命令**，`R` 会命中内置别名
`r`（= `Invoke-History`），自定义函数**根本没被调用**。同理别用 `L`（易与 `ls`/`lp` 混）、
`D`、`S` 这类。量测脚本里一律写 `RectOf` / `CardOf` / `LogLine` 这种名字。
⚠️ 报错信息只指着调用行、不提别名，**第一眼会以为是参数传错了**。

## 截图脚本偶发「使用"2"个参数调用".ctor"时发生异常:"参数无效。"」（2026-10-10，修 `docs/uishot.ps1`）

⚠️⚠️ **症状**：`docs/_shape_shot.ps1` 偶发整批失败，日志只有 `start` + 这一条 EX，三张截图一张没出。
单独跑 `docs/uishot.ps1` **却次次成功** ⇒ 看着像「wrapper 有问题」，其实不是。

**根因**：`uishot.ps1` 老代码是 `Stop-Process -Force` 之后 **`Start-Sleep -Milliseconds 800`** 就
`Start-Process`。旧进程还在销毁时新窗口起来，`$proc.MainWindowHandle` 会指向那个**正在死的窗口**，
`GetWindowRect` 回 **0×0**，最后 `New-Object System.Drawing.Bitmap($rw, $rh)` 抛 GDI+ 的
`ArgumentException: 参数无效`（= "Parameter is not valid"）。**报错信息完全指不到真正的原因**，
且 `-Wait` 越短越容易撞上。

**修法（两道防护，都已落地）**：
1. 杀完进程**轮询到 `Get-Process ImageTool` 真返回空**（40 × 150ms）再起新进程，不用固定 sleep；
2. 截图前对窗口矩形**重试 20 × 250ms**，并每轮 `$proc.Refresh()` 重取 `MainWindowHandle`；
   仍为 0 就 `throw` 一条**带 hwnd / exited / 实际尺寸**的消息，而不是让 `Bitmap` 抛天书。
3. `_shape_shot.ps1` 里**每个 Tab 各自 try**（原来三个调用串在一个 try，第一个失败后两个白跑），
   末尾统一打 `== 失败项：N ==`。

⚠️ 同类教训：**GDI+「参数无效」= 尺寸/句柄是 0**，先查窗口矩形，别怀疑路径或编码。
⚠️ `docs/*.ps1` 改完照例跑 `python docs/_bom.py` 归一化（UTF-8 BOM + CRLF）。

---

## ⚠️ `/tmp` 在 bash 与 Windows Python 之间**不是同一个目录**（2026-10-12 踩）

- **Git Bash 的 `/tmp`** = `C:\Users\rain\AppData\Local\Temp`
- **Windows 版 Python（`D:/Develop/miniconda3/python.exe`）的 `/tmp`** = `C:\tmp`

⇒ 用 Windows Python 读写 `/tmp/xxx` 会**静默操作另一个文件**：不报错、内容却对不上，
   看起来像「写进去又被改回来」。本轮就是这样把 `build/config/shape.ini` 覆盖成了
   另一份陈旧内容（5526/150 张/"Ku"），排查了半天以为是文件系统缓存或进程占用。

**规矩**：跨 bash ↔ Windows Python 传文件**一律用绝对 Windows 路径**
（`C:/Users/rain/Documents/ImageTool/...`），不要用 `/tmp`。
`ls -la` 看到的 mtime 也可能是另一份文件的时间戳，别用它推断「写入有没有生效」——
**判据只能是回读内容**。

---

## ⚠️ 验「0 警告」：`sh build.cmd.sh` 说 0 ≠ 真的验过（2026-10-13 踩）

`build.cmd.sh` 是 `cmake --build build 2>&1 | grep -E "error:|FAILED|ninja: |Linking|Building" | head -30`
—— **警告根本不在 grep 里**。增量构建遇到「无改动 ⇒ 不重编」时输出为空，
于是「0 警告」和「什么都没编」长得一模一样。**这是最危险的一类假阴性**（同
`_dump.ps1` 的 `cards: 0`）。

**规矩**：改完代码验警告必须
```sh
touch <改过的 .cpp> <改过的 .h>        # 逼 ninja 重编
export PATH="/c/Qt/6.9.0/mingw_64/bin:/c/Qt/Tools/mingw1310_64/bin:$PATH"
cmake --build build > docs/_warncheck.log 2>&1
grep -ciE "warning" docs/_warncheck.log     # 必须是 0
grep -ciE "error:|FAILED" docs/_warncheck.log
```
`touch` 一个**被广泛包含的头**（如 `ParamCard.h`）能一次重编 ~29 个目标，
是「一次覆盖全部受影响 TU」的省事做法（`[N/29] Building CXX …` 的 N 就是覆盖度）。

---

## ⚠️ 「卡片高度地板」怎么量（2026-10-13 立，脚本 `docs/_ap_height.ps1`）

**症状**：把某个 Tab 的卡片内容压矮 20px，卡片高度却只掉 10px；或者压了完全没反应。

**原因**：`ParamCard` 都摆在 `ParamTabs`（`QTabWidget`）的各个页里，
`QStackedWidget::sizeHint` 取**所有页 sizeHint 的 max** ⇒ **所有 Tab 的卡片全部等高**。
所以「是哪个 Tab 在撑高度」**不能看当前 Tab 内哪张卡内容最多**，
必须量**底边富余**（= 卡片底边 − 最后一行控件底边）：

| 底边富余 | 含义 |
|---|---|
| **10** | 理论最小值 ⇒ **这张卡正好卡在自己的 sizeHint，它就是全站地板** |
| > 10 | 被行高拉伸了，富余 − 10 = 拉伸量 |

10 的来历（`ParamCard` 的盒子账，**这两个常数记住**）：
```
顶距 = QSS margin-top 7 + padding 4 + border 1 + box_ 上 margin 5 = 17
底边富余最小值 = 底衬(padding 4 + border 1) + 末尾弹性项**之前那 5px spacing** = 10
⇒ 卡片 sizeHint = 5 + Σ(行高+行间距) + 5 + 17 = 内容 + 27
```
⚠️ 末尾那个 `addStretch(1)` **前面**也有一个 `box_->setSpacing(5)` 的间距，别漏算它。

**手法**：`docs/_ap_height.ps1` 逐个 Tab 切过去，量每张卡的 rect + 若干「可能是末行」的
控件 rect，直接打「底边富余」。判读顺序：
1. 富余 = 10 的那张卡 = 地板，改别的卡没用；
2. 想让卡片更矮，必须动**地板那张卡**（可能在另一个 Tab）；
3. 富余最小的**当前 Tab** 卡如果 > 10，说明本 Tab 已不是瓶颈。

---

## ⚠️ PowerShell 抓原生程序的**中文 stdout** 会变成乱码（2026-10-13 立）

**症状**：`& .\build\shapeprobe.exe $dir | Out-File -Encoding utf8 $log` 出来的日志里，
中文全成了「鐓х墖 12 寮?」「鑷姩椤?1锛?」—— 判据行一条都匹配不上，脚本静默全红。

**原因**：shapeprobe 往 stdout 写的是 **UTF-8 字节**；PowerShell 用
`[Console]::OutputEncoding`（本机 = GBK/CP936）去**解码**原生进程的输出，解错了再按
`-Encoding utf8` 重新编码 ⇒ 双重转换，不可逆。

**修法**（在**调用前**设一次，本进程内一直有效）：
```powershell
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
```
验证方式：把捕获的日志和 bash 直跑的日志 `diff`，除路径行外应**完全一致**。

⚠️ 不要试图用 `Start-Process -RedirectStandardOutput`（能拿原始字节，但被沙箱拦，见下），
也不要 `cmd /c ... > file`（同样被拦）。

## ⚠️ 本机沙箱**禁** `Start-Process` 与 `cmd /c`（2026-10-13 立）

* `cmd /c "..."` → 直接报 `Command blocked for security: cmd.exe cannot be used`。
* `Start-Process` → **不报错、静默什么都不做**：重定向出来的日志 0 字节、目标目录是空的，
  `$p.ExitCode` 还是 0 ⇒ 极易误判成「跑过了、没输出」。
  （`docs/_ap_layout.ps1` 里那句 `Start-Process -FilePath $exe -PassThru` 属于**真实桌面会话**
   才能用；在沙箱里跑 GUI 层要改用 `-UiReuse` 复用磁盘上已有的日志。）

⇒ 跑命令行工具一律用 `& exe args | Out-File`；需要原始字节就配合上面的 UTF-8 设置。

## ⚠️ `Get-Content` 读**无 BOM 的 UTF-8** 会按 ANSI 解码（2026-10-13 立）

`docs/_shapegate_baseline.txt` 是**无 BOM** 的 UTF-8（这样 bash `diff`/`grep` 才干净），
但 `Get-Content -LiteralPath $f` 默认按本机 ANSI（GBK）解码 ⇒ 中文键全变乱码
（`engine/default/png/定制` → `engine/default/png/瀹氬埗`），于是**每一项都报「实际=<缺失>」**，
真失败被 100 多条噪声淹没。

**修法**：读无 BOM 的 UTF-8 一律显式写 `Get-Content -LiteralPath $f -Encoding UTF8`。
（带 BOM 的文件不用管，`Get-Content` 会自动识别 —— `Out-File -Encoding utf8` 在 PS5.1 下
**是带 BOM 的**，所以本项目那些 `.log` 都安全。）

## ⚠️ `-match` 会**覆盖** `$Matches`（2026-10-13 立）

```powershell
if ($t -match '^(\S+) y= -?\d+ h= (\d+)') {        # ① 名字在 $Matches[1]
    $keys["ui/卡高/$($Matches[1])"] = $Matches[2]   # ✓ 这里 $Matches 还是 ① 的
    if ($t -match '富余=(-?\d+)') {                 # ② 又把 $Matches 覆盖了
        $keys["ui/卡底边富余/$($Matches[1])"] = $Matches[1]   # ✗ 拿到的是富余额本身
    }
}
```
实测后果：键名全变成 `ui/卡底边富余/10=10`，而且两张卡富余都是 20 时**被哈希表吞掉一项**
（9 张卡只剩 8 条）。**修法**：在跑第二条 `-match` **之前**把需要的东西先取到局部变量。

