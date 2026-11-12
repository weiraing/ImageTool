# ImageTool 记忆索引（精简 2026-11-12）

> 细则全文：`memory/HARDRULES.md` `RULES.md` `MODULES.md` `TOOLING.md`；逆向 `docs/_rev/HANDOVER.md`；名词 `GLOSSARY.md`；证件照 `docs/_rev/idphoto/CUT{1..37}.md` + `GAP.md`。每刀实测数据/踩坑见 `memory/<日期>.md`。改规则先改 RULES.md 再同步一句到这里。
> 门禁三件套 = `docs/_<x>gate.py` + `_<x>gate_baseline.txt` + `tools/<x>gate.cpp`；验收 = `coretest.exe` **exit 0 + 0 ✗**（勿数 ✓）+ 电池（glob `build/*.exe`）。

## 每刀必守
- 注释默认不写；只在「不写会改错」时写一行 `//` 为什么（≤80 字，函数内 ≤1 行）；禁复述/编号/装饰线/变更记录/死代码。详见 RULES.md。
- Qt6.10.2/MinGW GCC13 C++17（`D:/Develop/Qt/6.10.2/mingw_64`）；真全量重编 **0 error 0 warning**，`cmake --build build -j 4`（默认并行会让 moc.exe 崩）；`sh build.cmd.sh` 忽略 argv、`--clean-first` 假全量；include 从 `src` 根写全路径；重编前查 GUI 占 `build/`；`QFile::open()` nodiscard 要接返回值。
- 门禁每个 gate 单独编译页面 TU ⇒ 改页面必须全量重编；ninja 卡死 `taskkill /PID <ninja> /T /F`；python 秒级写源后 `os.utime(src, mtime+1.1)` 强推。冻「接线后可观测值」/显示类冻「渲染像素」；环境等同真机（套主题、字体）；渲染断言扫整块别取单点；变异打在真正生效点并「还原→重编→回绿」，还原用内存快照 SNAP。
- 未跟踪文件（`src/features/{shape,edit,docclean}/`、新 TU、`tools/`、`docs/_*.txt`）改前手动备份；删文件用 python `os.remove`，每批 ≤10、批后双验、删前留清单；死 include 判据 = 删后能否编译。
- 换行不统一：`RubberDialog.cpp`/`detailgate.cpp`/`shouldergate.cpp`/`IdPhotoPage.*` CRLF；`StainDialog*`/`SkinRegionDialog*`/`BackEditDialog*`/`DocCleanPage*`/`ParamBinder*`/`AppConfig*`/`zoomprobe.cpp`/`framecutgate.cpp` LF ⇒ 字节脚本分别拼 `b'\r\n'`/`b'\n'`；bytes 字面量禁中文。
- GCC13/Qt6：`std::array<T,N> x={{…}}`；`-Wdangling-reference` 对 `const T&` 误报按值承接；禁命名 `slots/signals/emit`；`.cpp` 内 Q_OBJECT 要 `#include "<文件名>.moc"`；抽出 TU 的 `tr()` 换 `QCoreApplication::translate`；纯算法落 `<模块>/` 非 `ui/`；无 Q_OBJECT 禁 `findChild<T>`；`QLabel::pixmap()` 按值；`QMouseEvent` 补 globalPos。

## 文案 / 样式 / 布局
- 文案清单 `resources/strings/imtool_<语言>.ts` + `tools/strings.py sync`；用户可见用 `tr()`，代码读回用 `QStringLiteral`。⚠️ 当前 `.ts`/`strings.py` 物理缺失，Cut 96–98 新增 `tr()` 未 sync，工具恢复后补。
- 固定尺寸/字号/底色不走 `setFixedSize/setFont/QPalette`（被全局 QSS 吃掉）⇒ objectName 的 min/max 四条 + **控件级** `setStyleSheet`；门禁验像素：`ensurePolished()`→品红打底→`render()`→取样（品红 `R>230&&B>230&&G<120`）。裸 `new QWidget` 必带父对象 + objectName；模式切换「出口」控件永不禁用。
- 白底容器插裸 `QWidget` 中间层会变灰 ⇒ 给 objectName+QSS 钉底色或 `WA_TranslucentBackground`；结构断言抓不到，必须取像素。QSS `min/max-height` 量内容区，外框另加 padding+border；行高 = 行内最高项，定高三件齐；双属性选择器要把 `:hover :pressed :disabled` 都写一遍。
- 自适应宽容器别把 `setFixedWidth` 泄进 `minimumSizeHint`（ParamTabs 与 QScrollArea 死锁）；参数区不许再套 QScrollArea；量宽用 1310×900 窗口、沿父链找。滑杆行用 `ParamCard::addSlider/addSliderPair/addSliderWith`（名称+滑杆+数值标签，可直接 `binder_.bind(key, slider)`）。
- 同父 autoExclusive 单选不能靠 `setChecked(false)` ⇒ 选组里另一个；不同父补 `QButtonGroup`；半透明刷重叠 ⇒ 单路径填充 + `OddEvenFill`。
- ⭐ 现代取色器（Cut 96/97）：新对话框全用控件级 QSS + 顶层 `setFixedSize`；自绘 QWidget 子类必须有 Q_OBJECT。**全站唯一入口**：`src/` 内 `QColorDialog`/`IMTOOL_LEGACY_COLOR_DIALOG` 残留 0，`ColorPickerDialog::getColor` 恰好 15 处，`colorpickergate` wiring 扫 240 文件冻住。
- 隐藏页 `mapTo(&dialog)` 不可靠 ⇒ 跨页对齐切页后相对各自 TabSheet 量；**所有几何断言必须 `show()+processEvents()+layout()->activate()`**。固定窗口用顶层 `setFixedSize(W,H)`；`QDialogButtonBox` 在 Windows 把 AcceptRole 排左边 ⇒ 手动 `QHBoxLayout` 排「取消左/确定右」。
- 删参数要删整条链路（UI 行 / 落盘 / `binder_.bind` / 头文件成员 / 默认名读回，漏 bind 键 ⇒ paramgate 基线变）；两参数并排必须真落进同一个 `QHBoxLayout`。`findChildren<QLineEdit*>` 会数进内嵌框 ⇒ 只数 `accessibleName()` 非空的业务框；切页签有 500ms 防抖 + 异步重渲 ⇒ `--shot` 前泵 ≥1s。
- 形状拼图（Cut 99）：下左图片列表 / 下右预览，侧栏 mosaic → shape → hwsim；`setFilePanel()` 固定宽 270 + `makeSplitter()` 改写定宽栏 ⇒ 旧 `[shell] workspace="826,270"` 无需迁移。

## 状态 / 落盘
- 只写 exe 同级 `config/<模块>.ini`、`data/`、`cache/`；预设 = `presets/system`(只读)+`presets/user`；`build/config/app.ini` 的 `module=` 是用户真实状态，截图实验前备份 `tmp/_app.ini.bak` 跑完立刻还原。
- `ParamBinder`：build→`captureDefaults()`→`loadSettings()`；`bind()` 只登记不保存 ⇒ 必接 `touchParams()`（300ms 防抖 + 离散动作立即 + `closeEvent` flush）；`bindParams()` 必须在 `wireSignals()` 之前；`apply()` 把 `paths_` 回写 `pathMembers_`。改「出厂默认」未必看得到（改动即存整张键表进 ini）⇒ 带版本号迁移或删那行（留备份并告知）。
- ⭐⭐ 门禁必须自设 `IMTOOL_CONFIG_DIR` 重定向 config/（探针构造真页面会洗掉用户 ini）；冻出厂值开头借走、结尾原样还原。重定向时 `AppConfig::settings()` 返回 `<redirect>/<module>.ini`（**无 config/ 子目录**），探针 `iniPath()` 同口径。落盘门禁验「改一次→重启还在」要在沙箱内 `qunsetenv("IMTOOL_NO_SAVE")`；键带组如 `hwsim/inkJitter`，用 `allKeys()` 找。
- 编辑器工具设置落 `config/idphoto.ini` `[General]`；ctor 读回必须在初始 `setRadius()` 同步之前；缺键用 `cfg.contains(key)`；程序化 setter 不落盘。
- 缩放：编辑页上限 3×；手写页 `setFitRelativeZoom(1.0,3.0)`；证件照预览 `setFitToCoverZoomRange()`；其余画布 [0.02,40]；形状出厂自动项 = 照片尺寸 ⇒ 空列表 ~747px 是语义非 bug。

## 交互 / 参数有效性
- Qt6 `QComboBox` 只在 `hasFocus()` 时滚轮换项 ⇒ 页面一律装无条件 `QEvent::Wheel` 守卫，消费并转发给最近 `QAbstractScrollArea` 的 **`viewport()`**；下拉弹层滚轮仍可用，数字框聚焦别一起禁。
- 「厚度/线宽」参数要验到 `QPen::setWidthF`；修法局部 `QPen ring(pen)` + 画完立刻 `p.setPen(pen)`，保留 `R -= w/2`；门禁扫整列 `alpha>128` 连续着墨带宽。
- 「参数没效果」按「参数 × 基线」矩阵查：算法层有效 ≠ 页面有效；整段逻辑可能被开关/空文本门控。新增参数易漏 `valueChanged` 接线 ⇒ 真页面逐控件验 `paramSettled`。中心图案锚点 = 圆心；门禁别用「两图 alpha 差异」判文字压同色图案。
- 按钮置灰（Cut 93/94）：基类 `addAction` 收全集 `actionButtons_` + `requireImagesFor`/`requireReadyFor`，`refreshActionState()` 统一算 `条件 && !batchRunning`；`setBatchRunning(false)` 末尾必须补刷新；别在页面 `setBusy()` 里另写 `setEnabled`。hwsim「生成预览」按 `text_->toPlainText().trimmed()` 非空置亮。恒可用：参数重置 / 打开输出目录 / 证件照系统设置 / 编辑模式出口。`actiongate` 111 case；模板里 `page.findChildren<T>()` 要写 `page.template findChildren<T>()`。
- ⭐ 证件照渐变背景（Cut 95）：`gradientActive_` 才是「当前是否渐变」；`setGradient(to,horizontal,active)` 第三参必须来自页面 `bgKind_`；确定后连 `bgColor_ = dlg.gradientFrom()` 一起写；端点像素取纯渐变图别取合成图。

## 门禁 / 沙箱 / 逆向
- 唯一写用户真实 config 的门禁 = `editgate`；`inkwiregate` 真写盘但落 `QTemporaryDir` 沙箱；别把 `textFont` 出厂值冻进基线；gate stdout 是 CRLF ⇒ 二进制比较，新段追加末尾时旧行是**子序列不是前缀**；快照别用文本模式写（`\r\r\n`），比对前先归一。
- 导航顺序门禁：`IMTOOL_PAGE_SOURCES` 排除了 `MainWindow.cpp` ⇒ 验侧栏顺序必须用 `IMTOOL_APP_SOURCES` 并挂 `/icons` + `/theme` qrc。`skingate`/`framecutgate` 不套 `Theme::apply`、不链 style.qss ⇒ 颜色断言不可用，用几何顺序 + findChildren；新对话框每控件都要补 DFM objectName。
- 沙箱：PowerShell 工具静默失效、bash 禁调 `powershell`；`Add-Type` 被拦 ⇒ Win32 P/Invoke 走 Python ctypes；一条 bash >2min 被 SIGTERM ⇒ `run_in_background` + `TaskOutput`；`grep`/`tasklist` 撞 3s hook ⇒ 用 Grep/Read；GUI 用 `QT_QPA_PLATFORM=offscreen` + `QT_PLUGIN_PATH` + **`QT_QPA_FONTDIR`**。
- 跑 `build/ImageTool.exe` 必须有 Qt 插件；POST_BUILD 拷 plugins/data 只在真链接触发 ⇒ 跑门禁前手动 `shutil.copy2/copytree`；`windeployqt` 不可用；`ImageTool.exe <图片路径>` 直接进所有页面；`--shot` 目标目录须先建；截图链 `tmp/_post_click.py`+`_bmp2png.py`+`_zoom.py`；交付前用最终 exe 重出离屏图。
- 逆向直驱 `D:\Develop\ghidra_12.1.4_PUBLIC\support\analyzeHeadless.bat`（`JAVA_HOME=D:\Develop\jdk-21.0.10`），postScript 写 `.java`；Delphi `TColor`=`0x00BBGGRR`；VMT=ptrVA+44，方法表 `u32(vmt-52)`，字段表 `u32(vmt-56)`；判原版有无此功能看调用方。照抄图标：PNG→二值→8x 双线性→Moore 追踪→DP 抽稀→viewBox 256（`tmp/_trace.py`），逆变换算 IoU 闭环。

## 作废结论（勿再引用）
- 唯一真未覆盖门禁 = compress 的 WebP 解码（Qt 无插件 ⇒ 预览恒 null）；模块记忆**切换即落盘**；Cut 75 概览整图贴合、Cut 73 框撑满左列、Cut 62 左原图/右操作、Cut 61/69/54、78/80 双视图、81/82 进度条、83 三步式均作废。
- 文档漂白最终态（Cut 81–86）：单图工作区 + 标题行 4 常驻工具 + 撤销重做只留快捷键 + 结果实时恒显 + 操作区两行 + 矫正卡只剩「裁切方式」+ `cropMode` 按 quad 分流。「自动检测」「平滑 σ」已删；Cut 96 的「只替换 BackSetDialog 两个入口 / `IMTOOL_LEGACY_COLOR_DIALOG=1` 回退 / 其余调用点不动」作废。

## 台账（细节见 `memory/<日期>.md`）
- Cut 1–77：形状 P3 / 马赛克 M / 手写 H / 证件照 1–15 ✅；Cut 78–87 文档漂白 9 刀 + 注释清理 288 文件；Cut 88–92 电子印章（滚轮守卫/紧凑化/`setWidthF`/锚点回圆心/死参数矩阵，新增 6 个 sealgate）。
- Cut 93–97（11-11）：按钮置灰 `actiongate` 111 case、条件门控、证件照渐变四环（backsetgate 189 行）、现代取色器全站唯一入口（colorpickergate 118 case / 133 行）。各刀真全量 0/0、电池一致、paramgate 13765 字节、GEOM 218 行 0 ✗。
- Cut 98（11-11，hwsim 笔迹深浅随机变化）：站点 `inkJitter/inkVar` 复刻为「逐笔画哈希 alpha + 非预乘 ARGB32 source-over 混合」，`inkJitter=0` 恒等旧落墨路径，出厂 0 而站点 13，18 行预设格式不动；新增 `inkjittergate`（16 case）/`inkwiregate`（10 case）；paramgate 13765→**13805 字节**；全量 1201 步 0/0/0；电池 67 exe；三档着墨像素恒 17562、灰阶 1/13/63。
- Cut 99（11-12，形状工作区左右互换 + 侧栏顺序）：新增 `layoutgate`（14 case）；全量 1241 步 0/0/0；电池 **68 exe**；paramgate 13805 字节；GEOM 218 行 0 ✗；`zoomprobe` 标题名 `图片列表`→`预览` 是预期变化（bad 仍 0）。
- Cut 100（11-12，hwsim 笔迹深浅改滑杆）：`QSpinBox` → `ParamCard::addSlider`（水平滑杆 + `0%…100%` 数值标签），契约名 `笔迹深浅随机变化`/`笔迹深浅数值`、`inkJitter` 键/出厂 0/预设格式/落盘全不动；`inkwiregate` 10→17 case（形态 + 接线 + 落盘 + 重启）。全量 1294 步 0/0/0、电池 68 exe、paramgate 13805 一致、GEOM 218 行 0 ✗（仅 hwsim tab1 高度 165→162 属预期）。新增 `tr("笔迹深浅数值")` 待 strings.py 恢复后 sync。

## 当前状态
- 电池 `tmp/_wheelbattery.py` = **68 exe**；既知/环境非 0 = `inpaintdump`/`samprobe`/`seamprobe`/`shapeprobe`/`srmodes`/`thumb`，RED 仅 `shapeprobe` 长期 1 项。`docs/_paramgate_baseline.txt` = **13805 字节**（595 CRLF 行，TOTAL `78138a3e…`）。`backsetgate` 189 行（运行器/基线仍缺 ⇒ 用 `tmp/_backset_before.txt` 快照做子序列回归）。
- 覆盖缺口：「改一次→重启还在」= `editgate` C 段 + `inkwiregate`；其余六个子页与「另存为」只能人工验。**GAP**：43 ✅ / 4 🟡 / 0 ❌ / 5 ⛔（🟡 = G11 规格切换入口 / G15 自动裁切算法 / G37 冲印纸增删 / G49 文件保存设置）；待拍板 3 项：肤色目标色 176,136,120 / 预览「1:1」去留 / erasehash 基线重冻。
- ⚠️ 电池 `layoutgate` C 段 2 项红是 Cut 100 接手前既有状态：`MainWindow::buildSidebar()` 现为 `…形状 > 超分 > 手写…`，门禁仍冻 Cut 99 的 `…形状 > 手写 > 超分…`（Cut 99 电池日志 15:22 时 rc=0）；与 hwsim 改动无关，待拍板：对调两行恢复旧序 / 重冻期望表。形状页 GEOM 第 42 行 `over=368` 同为既有打印值差异，不触发 ✗。
- **未 commit**：各阶段新 TU + 探针 + 运行器 + 基线 + 页面改动；Cut 99 的 `tools/layoutgate.cpp`、`CMakeLists.txt`、`ShapePage.*`、`MainWindow.cpp` 同批。
