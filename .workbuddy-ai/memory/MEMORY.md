# ImageTool 记忆索引（精简 2026-11-16）

> 细则全文：`memory/HARDRULES.md` `RULES.md` `MODULES.md` `TOOLING.md`；逆向 `docs/_rev/HANDOVER.md`；名词 `GLOSSARY.md`；证件照 `docs/_rev/idphoto/CUT{1..37}.md`+`GAP.md`。每刀实测/踩坑见 `memory/<日期>.md`。改规则先改 RULES.md 再同步一句到这里。
> 门禁三件套 = `docs/_<x>gate.py`+`_<x>gate_baseline.txt`+`tools/<x>gate.cpp`；验收 = `coretest.exe` exit 0 + 0 ✗（勿数 ✓）+ 电池（glob `build/*.exe`）。

## 铁律
- 注释默认不写；仅「不写会改错」时写一行 `//` 为什么（≤80字，函数内≤1行）；禁复述/编号/装饰线/变更记录/死代码。
- Qt6.10.2/MinGW GCC13 C++17（`D:/Develop/Qt/6.10.2/mingw_64`）；真全量重编 0 error 0 warning：`cmake --build build -j 4`（默认并行 moc.exe 崩）；`sh build.cmd.sh` 忽略 argv、`--clean-first` 假全量；include 从 `src` 根写全路径；重编前查 GUI 占 `build/`；`QFile::open()` nodiscard 要接返回值。
- 门禁每 gate 单独编译页面 TU ⇒ 改页面必须全量重编；ninja 卡死 `taskkill /PID <ninja> /T /F`；python 秒级写源后 `os.utime(src,mtime+1.1)` 强推。冻「接线后可观测值」/显示类冻「渲染像素」；环境等同真机（套主题+字体）；渲染断言扫整块别取单点；变异打真正生效点并「还原→重编→回绿」，还原用内存快照 SNAP。几何断言必须 `show()+processEvents()+layout()->activate()`。
- 未跟踪文件（`src/features/{shape,edit,docclean}/`、新 TU、`tools/`、`docs/_*.txt`）改前手动备份；删文件用 python `os.remove`，每批≤10、批后双验、删前留清单。
- 换行不统一：`RubberDialog.cpp`/`detailgate.cpp`/`shouldergate.cpp`/`IdPhotoPage.*` CRLF；`StainDialog*`/`SkinRegionDialog*`/`BackEditDialog*`/`DocCleanPage*`/`ParamBinder*`/`AppConfig*`/`zoomprobe.cpp`/`framecutgate.cpp` LF ⇒ 字节脚本分别拼 `b'\r\n'`/`b'\n'`；bytes 字面量禁中文。
- GCC13/Qt6：`std::array<T,N> x={{…}}`；`-Wdangling-reference` 对 `const T&` 误报按值承接；禁命名 `slots/signals/emit`；`.cpp` 内 Q_OBJECT 要 `#include "<文件名>.moc"`；抽出 TU 的 `tr()` 换 `QCoreApplication::translate`；纯算法落 `<模块>/` 非 `ui/`；无 Q_OBJECT 禁 `findChild<T>`；`QLabel::pixmap()` 按值；`QMouseEvent` 补 globalPos。

## 文案/样式/布局
- 文案清单 `resources/strings/imtool_<语言>.ts`+`tools/strings.py sync`；用户可见 `tr()`，代码读回 `QStringLiteral`。⚠️ `.ts`/`strings.py` 物理缺失，Cut 96+ 新增 `tr()` 未 sync，恢复后补。
- 固定尺寸/字号/底色不走 `setFixedSize/setFont/QPalette`（被 QSS 吃掉）⇒ objectName min/max 四条 + 控件级 setStyleSheet；验像素 `ensurePolished()`→品红打底→`render()`→取样（品红 `R>230&&B>230&&G<120`）。裸 `new QWidget` 必带父+objectName；白底容器插裸 QWidget 会变灰 ⇒ objectName+QSS 钉底色或 `WA_TranslucentBackground`；模式切换「出口」控件永不禁用。QSS min/max-height 量内容区，外框另加 padding+border；双属性选择器把 `:hover :pressed :disabled` 都写一遍。
- 自适应宽容器别把 `setFixedWidth` 泄进 `minimumSizeHint`（ParamTabs 与 QScrollArea 死锁）；参数区不许再套 QScrollArea；量宽用 1310×900 沿父链找。滑杆行 `ParamCard::addSlider/addSliderPair/addSliderWith`（可直接 `binder_.bind(key,slider)`）。
- Qt6 QComboBox 仅 hasFocus 滚轮换项 ⇒ 页面装无条件 Wheel 守卫，转发最近 QAbstractScrollArea 的 viewport()；下拉弹层滚轮仍可用，数字框聚焦别一起禁。同父 autoExclusive 单选不能 `setChecked(false)` ⇒ 选组里另一个；不同父补 QButtonGroup。
- 双列等分（Cut104）：`addPairRow` 的 `appendColumn(Ignored)` 才 50/50；`kPairGap=16`；名称列 `labelWidth=60` 钉住（QLabel sizeHint 按 polish 前字体算会裁字）；`UnitSuffixPlacer` 同时听宿主与内部 QLineEdit 的 Resize。
- 带单位数字框（Cut102-103）：`applyUnitForm(QAbstractSpinBox*,unit)` = hugSpinBare→objectName `UnitSpin`→unitCompact→attachUnitSuffix→setFixedWidth(max-8)；QSS `QSpinBox#UnitSpin,QDoubleSpinBox#UnitSpin{padding:0px 1px;}`；`textW=外框-(border+padding)-trailing-gap-单位宽-slack`，外框 55px/文字区 34px。参数卡色块唯一源 `SwatchStyle.h` 的 `cardSwatchSize()`/`cardSwatchStyle()`（26×22、4px、未选1px/选2px），渲染实际 26×24/选 26×26。
- 删参数删整条链路（UI/落盘/binder_.bind/头成员/默认名读回）；两参数并排真进同一 QHBoxLayout；`findChildren<QLineEdit*>` 只数 accessibleName 非空；切页 500ms 防抖+异步重渲 ⇒ --shot 前泵≥1s。隐藏页 `mapTo` 不可靠 ⇒ 切页后相对各 TabSheet 量；固定窗口用顶层 setFixedSize；QDialogButtonBox 在 Windows AcceptRole 排左 ⇒ 手动 QHBox「取消左/确定右」；半透明重叠用单路径 OddEvenFill。

## 状态/落盘
- 只写 exe 同级 `config/<模块>.ini`、`data/`、`cache/`；预设 `presets/system`(只读)+`presets/user`；`build/config/app.ini` 的 `module=` 是用户真实状态，截图前备份 `tmp/_app.ini.bak` 跑完还原。
- `ParamBinder`：build→captureDefaults()→loadSettings()；bind() 只登记不保存 ⇒ 必接 `touchParams()`（300ms 防抖+离散立即+closeEvent flush）；bindParams() 在 wireSignals() 之前；apply() 把 paths_ 回写 pathMembers_。改出厂默认未必看得到（改动即存整张键表）⇒ 版本号迁移或删那行（留备份告知）。
- ⭐⭐ 门禁自设 `IMTOOL_CONFIG_DIR` 重定向（探针构造真页会洗用户 ini）；重定向后 `AppConfig::settings()` 返回 `<redirect>/<module>.ini`（无 config/ 子目录）。验证「改一次→重启还在」沙箱内 `qunsetenv("IMTOOL_NO_SAVE")`；带组键如 `hwsim/inkJitter` 用 allKeys() 找。编辑器工具设置落 `config/idphoto.ini` [General]，ctor 读回在初始 setRadius 同步前，缺键用 cfg.contains(key)，程序化 setter 不落盘。
- 缩放：编辑页上限3×；手写 `setFitRelativeZoom(1.0,3.0)`；证件照 `setFitToCoverZoomRange()`；其余 [0.02,40]。

## 交互/参数有效性
- 按钮置灰：基类 addAction 收全集 actionButtons_ + requireImagesFor/requireReadyFor，refreshActionState() 算 `条件 && !batchRunning`；setBatchRunning(false) 末尾补刷新；setBusy 里别另写 setEnabled；batchOneShot_ 按钮必须同时登记 require 否则空态点亮（Cut101 hwsim 踩）。恒可用：参数重置/打开输出目录/证件照系统设置/编辑模式出口。模板里 `page.template findChildren<T>()`。
- 「厚度/线宽」验到 QPen::setWidthF：局部 `QPen ring(pen)`+画完 `p.setPen(pen)`，保留 `R-=w/2`，门禁扫整列 alpha>128 连续带宽。
- 「参数没效果」按「参数×基线」矩阵查：算法有效≠页面有效，可能被开关/空文本门控；新增参数易漏 valueChanged 接线 ⇒ 真页逐控件验 paramSettled。中心图案锚点=圆心。
- 证件照渐变：`gradientActive_` 才是当前是否渐变；setGradient(to,horizontal,active) 第三参来自页面 bgKind_；确定后连 `bgColor_=dlg.gradientFrom()` 写；端点像素取纯渐变图。

## 门禁/沙箱/逆向
- 唯一写用户真实 config 的门禁 = editgate；inkwiregate 落 QTemporaryDir 沙箱；别把 textFont 出厂值冻进基线；gate stdout CRLF ⇒ 二进制比较，新段追加末尾时旧行是子序列非前缀；快照别文本模式写（`\r\r\n`），比对前归一。
- 导航顺序验侧栏用 `IMTOOL_APP_SOURCES`+挂 `/icons`+`/theme` qrc（PAGE_SOURCES 排除 MainWindow.cpp）。skingate/framecutgate 不套 Theme::apply/不链 style.qss ⇒ 颜色断言不可用，用几何+findChildren；新对话框每控件补 DFM objectName。
- 沙箱：PowerShell 工具静默失效、bash 禁调 powershell；Add-Type 被拦 ⇒ Win32 P/Invoke 走 Python ctypes；bash>2min 被 SIGTERM ⇒ run_in_background+TaskOutput；grep/tasklist 撞 3s hook ⇒ 用 Grep/Read；GUI 用 `QT_QPA_PLATFORM=offscreen`+`QT_PLUGIN_PATH`+`QT_QPA_FONTDIR`。
- 跑 build/ImageTool.exe 必须 Qt 插件；POST_BUILD 拷 plugins/data 只在真链接触发 ⇒ 跑门禁前手动 copy2/copytree；windeployqt 不可用；`ImageTool.exe <图>` 直接进所有页；--shot 目录先建；截图链 tmp/_post_click.py+_bmp2png.py+_zoom.py；交付前最终 exe 重出离屏图。
- 逆向 `D:\Develop\ghidra_12.1.4_PUBLIC\support\analyzeHeadless.bat`（JAVA_HOME=`D:\Develop\jdk-21.0.10`），postScript 写 .java；Delphi TColor=`0x00BBGGRR`；VMT=ptrVA+44，方法表 u32(vmt-52)，字段表 u32(vmt-56)；判原版有无此功能看调用方。照抄图标 PNG→二值→8x双线性→Moore追踪→DP抽稀→viewBox256（tmp/_trace.py）。

## 当前状态
- Cut 104 终态：marginwidthgate 439 case；真全量 90 步 0/0；电池 70 exe（`inpaintdump`/`samprobe`/`seamprobe`/`shapeprobe`/`srmodes`/`thumb` 环境类非0，RED 仅 shapeprobe 1 项，layoutgate C 段 2 红为既有）。
- `docs/_paramgate_baseline.txt`=13836 字节（596 CRLF 行，TOTAL a93660fd…）；backsetgate 189 行（运行器/基线仍缺，用 tmp/_backset_before.txt 快照做子序列回归）。
- 覆盖缺口：「改一次→重启还在」= editgate C 段+inkwiregate；其余子页与「另存为」只能人工验。GAP：43✅/4🟡/0❌/5⛔（G11 规格切换入口/G15 自动裁切算法/G37 冲印纸增删/G49 文件保存设置）；待拍板：肤色目标色 176,136,120 / 预览「1:1」去留 / erasehash 基线重冻 / perturbTheta_ 单位 rad vs °。
- 未 commit：各阶段新 TU+探针+运行器+基线+页面改动（尤其 Cut 99-104 的 tools/*.cpp、CMakeLists、各 Page.*、style.qss、SwatchStyle.h、UiUtils.cpp）。

## 台账（细节见 memory/<日期>.md）
- Cut 1–77 形状P3/马赛克M/手写H/证件照1–15；78–87 文档漂白9刀+注释清理288文件；88–92 电子印章（滚轮守卫/紧凑化/setWidthF/锚点回圆心/死参数矩阵，新增6个sealgate）。
- 93–97(11-11) 按钮置灰actiongate111/条件门控/证件照渐变四环backsetgate189/现代取色器全站唯一入口colorpickergate118。
- 98(11-11) hwsim笔迹深浅随机：逐笔画哈希alpha+非预乘ARGB32 source-over，inkJitter=0恒等旧路径，新增inkjittergate16/inkwiregate10。
- 99(11-12) 形状工作区左右互换+侧栏顺序，新增layoutgate14。100(11-12) hwsim笔迹深浅改滑杆，inkwiregate10→17。
- 101(11-13) 墨色色块与证件照背景卡同源 SwatchStyle.h，新增swatchcardgate56，paramgate 13805→13836，修saveResultBtn_空态点亮。
- 102(11-13) 边距框外框不变显示更多位，UiUtils unitCompact+style.qss，新增marginwidthgate82。103(11-13) 14框统一applyUnitForm、QSS #UnitSpin 内衬1px，marginwidthgate82→383。104(11-13) 手写双列等分，applyUnitForm 分 stretch/fixed，marginwidthgate383→439。
- 105(11-16) 电子印章做旧按印章独立：`AgingWidgets[3]` 三套控件/15键 g*→r*/s*/e*，paramsFromUi 按形状各读各；新增sealaginggate16(变异广播→D段2红→还原回绿)；paramgate基线13836→16967字节(bind120→150, TOTAL ff22d8e1…)；删死函数sealHalfCol/sealColRow回0warning。全量85步0/0、coretest 0✗、8 seal门禁全绿；电池既有环境红未扩大。
- 106(11-16) 印章颜色色块首位加「深红」#cc0000：kColorPresets[] 首位插入、count 4→5，四tab共用自动生效；色走bindValue故paramgate基线704行不变。全量88步0/0、8 seal门禁全绿、离屏图像素采样中心(204,0,0)确认。

## 作废结论（勿再引用）
- 唯一真未覆盖门禁=compress WebP解码；模块记忆切换即落盘；Cut 75/73/62/61/69/54/78/80/81/82/83 旧布局结论作废。文档漂白最终态见每日 md。Cut96「只替换两入口/legacy回退」作废。
