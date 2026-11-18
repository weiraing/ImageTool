# ImageTool 记忆索引（精简 2026-11-18）

> 细则见 `.workbuddy-ai/memory/HARDRULES.md`、`RULES.md`、`MODULES.md`、`TOOLING.md`；每刀实测见 `memory/<日期>.md`；逆向见 `docs/_rev/HANDOVER.md`；名词见 `GLOSSARY.md`。改规则先改 RULES.md，再同步一句到这里。

## 铁律
- 注释默认不写；仅不写会改错时写一行 `//`（≤80字，函数内≤1行）；禁复述、编号、装饰线、变更记录、死代码。
- Qt 6.10.2 / MinGW GCC13 / C++17，Qt 根 `D:/Develop/Qt/6.10.2/mingw_64`。真全量重编用 `cmake --build build -j 4`，要求 0 error / 0 warning；默认并行会崩 moc；`sh build.cmd.sh` 忽略 argv 且 `--clean-first` 非真全量。include 从 `src` 根写全路径；重编前确认 GUI 未占 `build/`；`QFile::open()` 要接返回值。
- 门禁独立编译页面 TU，改页面必须全量重编。冻「接线后可观测值」或「渲染像素」；环境须套主题+字体；断言扫整块别取单点；变异要打生效点，并还原→重编→回绿，还原用内存快照。几何断言必须先 `show()+processEvents()+layout()->activate()`。
- 未跟踪文件（`src/features/{shape,edit,docclean}/`、新 TU、`tools/`、`docs/_*.txt`）改前备份；删文件用 Python `os.remove`，每批≤10，批后双验并留清单。
- 字节脚本按原换行写：CRLF 文件包括 `RubberDialog.cpp`、`detailgate.cpp`、`shouldergate.cpp`、`IdPhotoPage.*`；LF 文件包括 `StainDialog*`、`SkinRegionDialog*`、`BackEditDialog*`、`DocCleanPage*`、`ParamBinder*`、`AppConfig*`、`zoomprobe.cpp`、`framecutgate.cpp`；bytes 字面量禁中文。
- GCC13/Qt6 坑：`std::array<T,N> x={{…}}`；`-Wdangling-reference` 对 `const T&` 误报可按值承接；禁命名 `slots/signals/emit`；`.cpp` 内 Q_OBJECT 要 include 对应 `.moc`；抽出 TU 的 `tr()` 换 `QCoreApplication::translate`；纯算法落 `<模块>/` 而非 `ui/`；无 Q_OBJECT 禁 `findChild<T>`；`QLabel::pixmap()` 按值；`QMouseEvent` 补 globalPos。

## 文案、样式与布局
- 用户可见文案用 `tr()`，代码读回用 `QStringLiteral`；清单为 `resources/strings/imtool_<语言>.ts` + `tools/strings.py sync`。目前两者物理缺失，Cut 96+ 新 `tr()` 未 sync，恢复后补。
- 固定尺寸/字号/底色用 objectName 的 min/max 四条 + 控件级 QSS，不用 `setFixedSize/setFont/QPalette`。验像素：ensurePolished→品红打底→render→取样（品红 R>230&&B>230&&G<120）。裸 QWidget 必带父与 objectName；QSS min/max-height 量内容区，外框另加 padding+border；双属性选择器把 hover/pressed/disabled 写全。
- 自适应宽容器勿让 `setFixedWidth` 泄进 `minimumSizeHint`；参数区不再套 QScrollArea；量宽用 1310×900 沿父链找；滑杆行用 `ParamCard::addSlider/addSliderPair/addSliderWith`。双列等分用 `addPairRow(..., Ignored)`、`kPairGap=16`、名称列 `labelWidth=60`；`UnitSuffixPlacer` 同时听宿主与内部 QLineEdit 的 Resize。
- 带单位数字框用 `applyUnitForm(QAbstractSpinBox*, unit)`（hugSpinBare→objectName `UnitSpin`→unitCompact→attachUnitSuffix→setFixedWidth(max-8)）+ QSS 内衬 1px。色块唯一源为 `SwatchStyle.h` 的 `cardSwatchSize()`/`cardSwatchStyle()`。删参数要删整条链路：UI、落盘、bind、头成员、默认名。
- Qt6 QComboBox 仅 hasFocus 滚轮换项，页面装无条件 Wheel 守卫并转发最近 QAbstractScrollArea 的 viewport，下拉弹层仍可用；同父 autoExclusive 单选不能 setChecked(false)，选组里另一个；QDialogButtonBox 在 Windows 是 AcceptRole 居左，需手动 HBox。

## 状态、交互与门禁
- 只写 exe 同级 `config/<模块>.ini`、`data/`、`cache/`；预设分 `presets/system`（只读）与 `presets/user`；截图前备份 `build/config/app.ini` 的 `module=` 并还原。
- ParamBinder 顺序：build→captureDefaults()→loadSettings()，bind() 后必须 touchParams()（300ms 防抖+离散立即+closeEvent flush），bindParams() 在 wireSignals() 前；改出厂默认未必生效（改动即存整张键表），需版本迁移或删行（留备份）。
- 门禁会设 `IMTOOL_CONFIG_DIR` 重定向，构造真页前务必重定向，否则洗用户 ini；重定向后 `settings()` 返回 `<redirect>/<module>.ini`。验证持久化时在沙箱 `qunsetenv("IMTOOL_NO_SAVE")`；组键用 allKeys() 找。编辑页缩放上限 3×，证件照用 setFitToCoverZoomRange，其余 [0.02,40]。
- 按钮置灰走基类 addAction + requireImages/requireReady + refreshActionState（且 !batchRunning）；batchOneShot_ 必须登记 require；恒可用出口包括参数重置、打开输出目录、证件照系统设置、编辑模式出口。「参数没效果」按参数×基线矩阵排查，确认真页逐控件接线。
- 门禁三件套 = `docs/_<x>gate.py` + `_<x>gate_baseline.txt` + `tools/<x>gate.cpp`。验收 = coretest exit 0 且 0 ✗（勿数 ✓）+ 全量重编 + 电池（glob `build/*.exe`）。editgate 是唯一写真实 config 的门禁；inkwiregate 用 QTemporaryDir。gate stdout 为 CRLF，用二进制比较；快照勿文本模式写。
- 仿真/逆向：bash 禁调 PowerShell；Add-Type 被拦则用 Python ctypes；bash>2min 用后台任务；GUI 用 `QT_QPA_PLATFORM=offscreen`+`QT_PLUGIN_PATH`+`QT_QPA_FONTDIR`；跑 exe 前手动拷插件/data（POST_BUILD 仅真链接触发）。Ghidra：`D:\Develop\ghidra_12.1.4_PUBLIC\support\analyzeHeadless.bat`，JAVA_HOME=`D:\Develop\jdk-21.0.10`；Delphi TColor=`0x00BBGGRR`，VMT=ptrVA+44。
- ONNX 工具链用 miniconda3 base（`D:/Develop/miniconda3/python.exe`，带 onnx/onnxconverter_common/ort/numpy），默认 workbuddy python 无 onnx。`optimize_models.py fp16-onnx` 转换后**必须**接 `fix_onnx_cast_types.py` 修复 fp16 图的 Cast `to` 属性（转换器只改 value_info 不改节点，ORT 加载报类型不匹配）；`verify_sam2_fp16.py` 做数值+IoU 校验。fp16 I/O 只在 DML/GPU 提速，纯 CPU 路径反慢（ORT CPU fp16 转码开销）。

## 当前状态（截至 11-18）
- 裁剪比例终态（11-18）：参数名「长宽比例」，首项「自由」，无重置/反转按钮；框外重画有效新框自动回落自由（拖手柄/平移/误触不触发）。新增 cropratiogate 三件套。
- 适应窗口图标终态（11-18）：`regular/fitFrame.svg` = 四个指向四角的箭头，箭头头两翼 90°、中央留空；`Theme.cpp` 的 `fitFrame` 语义名共享，编辑页与 CanvasPane 各模块同时生效。iconfitgate 增 C 段验像素。
- 最近基线：paramgate 16967 字节（bind 150），sealaginggate 新增于 Cut105；marginwidthgate 439 case；旧 Cut104 的 13836 字节/a93660fd 基线已作废。backsetgate 无运行器/基线，用 tmp/_backset_before.txt 子序列回归。
- AOT 终态（Cut113）：换 Places2 权重（ee1b465f），辅助洞仅恰好 1 个连通选区触发，只进 mask 不写回；`planAuxHole()` 按最空旷方向推近图边、辅助洞取短边 2%，受 dCap 保主洞≥100px。Cut110–112 的距离方案均作废。
- LaMa 已真走 DML（rank-5 MatMul 模型 + DML 失败回退 CPU）；`lama_manga.onnx` 无需改，瓶颈曾是 AiAnime 恒 CPU 的过期闸门。
- SAM2 智能笔终态（11-18）：`models/sam/sam2_{encoder,decoder}.onnx` **已恢复 fp32（用户要求，125MB）**，fp16 版本留档 `tmp/backup/sam_fp16/`（53MB+11MB），fp32 原件另存 `tmp/backup/sam_fp32/`。`Sam.{h,cpp}` 保留 `encFp16_/decFp16_` 自适应探测（fp32 时 inputFp16()=false 走原路径，行为与改动前完全一致，无需回退代码）；恢复后 DML 编码 130ms、掩码与历史 fp32 逐像素相同。fp16 曾实测 DML 编码 75ms（快 43%）、IoU≥0.986，INT8 已否决（多点 IoU 0.889、DML 结果错误 IoU 0.056/慢 20 倍）；MobileSAM 转 fp16 亦否决（三重坑跑不通，且其 fp32 43MB 本就比 SAM2 fp16 小）。若要重新启用 fp16，直接从 `tmp/backup/sam_fp16/` 覆盖回 `models/sam/` 即可。
- 未 commit：Cut99–113 的新 TU、探针、门禁/基线、页面改动、模型及 tools/。模型与 tools/ 被 .gitignore 忽略。覆盖缺口：多数子页持久化与「另存为」仅人工验；GAP 43✅/4🟡/0❌/5⛔。
- 台账：Cut1–87 形状/马赛克/手写/证件照/文档漂白；88–106 电子印章系列；107–113 LaMa DML 与 AOT 修复。细节只查 `memory/<日期>.md`，不在本文件续写长台账。

## 作废结论（勿再引用）
- compress WebP 唯一未覆盖门禁、模块记忆切换即落盘、Cut75/73/62/61/69/54/78/80/81/82/83 布局结论、Cut96「只替换两入口/legacy 回退」均作废。
