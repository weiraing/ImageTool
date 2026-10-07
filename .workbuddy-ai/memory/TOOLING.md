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
- ⚠️ **注释符是 `#`，不是 `//`**（2026-10-07 踩过）：在 .ps1 里写 C# 风格的 `// 说明` 是**解析错误**，
  而 `& script.ps1 *>&1 | Out-File` **捕获不到解析错误** —— 现象是「exit 1 + 日志文件是空的」，
  没有任何错误信息，非常容易误判成「脚本逻辑跑挂了」或「工具没生效」。
  → 看到「退出码非 0 但日志空」，先去人眼读一遍刚改过的那几行。
- ⚠️ **PowerShell 变量名不区分大小写 → 参数和局部变量会撞车**（第三十四阶段踩到）：
  脚本参数 `[string]$Click` 和内部脚本块 `$click = { ... }` **是同一个变量**，
  `[string]` 的类型约束把脚本块**转成了字符串**，于是 `& $click $Nav` 变成
  「无法将"param($name)…"项识别为 cmdlet」。报错信息里把整个脚本块当命令名打出来，就是这个原因。
  → 参数名/局部名**别只靠大小写区分**（这次改成 `$doClick`）。同类坑：`$Args`、`$Host`、`$Error` 等自动变量也别占用。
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
- 顺带：QMessageBox / QInputDialog 渲染正常，前面「对话框一片空白」是 CopyFromScreen 的假象。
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
   ✅ **全站扫一遍**：`docs/_layoutaudit.ps1` 一次 dump 全部 6 模块 11 个 Tab 到一个日志
   （约 2 分 10 秒），然后
   `grep -nE "^cards:|^overflow check|^half check|OVERFLOW" docs/_layoutaudit.log`。
   新加双列行、改卡片内容宽度之后都值得跑一次 —— 这是**类问题**，会随新行不断复发。
   ⚠️ **卡片左边界全站一致**（2026-10-07 实测 = **570 物理像素**）：顺手 `grep "Group.*|"` 看一眼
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

### `FolderTreePanel::navigateTo()` 遇到隐藏目录会半途而废（2026-10-06）
`ensurePopulated()` 列目录用的是 `QDir::Dirs|QDir::Files|NoDotAndDotDot`（**不带 `QDir::Hidden`**），
所以 `C:\Users\x\AppData\…` 这种隐藏层**不在树里** → `navigateTo` 的 `findChild` 落空 → `break`
→ 树停在半路、图没选中、画布仍是空的。
⚠️ 探针脚本传测试图时**不能有隐藏目录**（第一次把图拷到 `%TEMP%` 就踩了；症状是
「A 段（空态）与 C 段（有图）坐标一模一样、`off` 全是 False」，差点误判成 `setDropZoneEnabled` 没生效）。
`uishot.ps1 -Files` 的注释里早有这条提醒，这次是换了个入口又踩一遍 —— **测试素材一律放 `docs/` 下**。
