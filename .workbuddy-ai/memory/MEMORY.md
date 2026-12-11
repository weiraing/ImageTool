# ImageTool 记忆索引

细则职责：`HARDRULES.md`（构建/编译坑）· `RULES.md`（约定）· `MODULES.md`（模块终态）· `TOOLING.md`（工具与门禁）· `CURRENT_STATE.md`（模块终态全文 + Cut 台账）· `memory/<日期>.md`（历次实测）· `docs/_rev/HANDOVER.md`（逆向）· `GLOSSARY.md`（名词）。本文件只留索引与最易复发的铁律；细节不要堆回这里。

## 铁律

- 注释默认不写；必须写时一行 `//`（≤80 字，函数内≤1 行）。禁复述、编号、装饰线、变更记录、死代码。
- 构建：Qt 6.10.2 / MinGW GCC13 / C++17，Qt 根 `D:/Develop/Qt/6.10.2/mingw_64`；手工 reconfigure 必须带 `-DCMAKE_PREFIX_PATH=<Qt 根>`（缓存里没存），且 `find_package(Qt6 …)` 组件表要含 `ZlibPrivate`（optipng 链 `Qt6::ZlibPrivate`，漏了任何 reconfigure 都失败）。`cmake --build build -j 4` 只出 ImageTool + 五层库；门禁 `cmake --build build --target gates -j 4` 或 `sh build.cmd.sh gates`。默认高并行会崩 moc；`--clean-first` 非真全量；include 从 `src` 根写全路径；重编前确认 GUI 未占 `build/`。整体验收 `sh tools/battery.sh <outdir> <基线目录>`（自动编 gates、跑登记项、`gatelog.py` 判红绿）。
- 分层：`imtool_core` → `imtool_infer`（`GpuAdapters`/`DeviceNames`/`DevicePlan`/`OrtRuntime`/`OrtTensor`/`OnnxSession`）→ `imtool_algo` → `imtool_ui` → `imtool_pages` → exe。源码按目录过滤互斥，别跨层 include。
- 设备串唯一真源 `src/infer/DevicePlan.{h,cpp}`：`auto` / `dgpu` / `igpu` / `cpu` / `dml:<完整显卡名>`，无 CUDA 档，GPU 统一 DirectML；`create` 逐档建会话（末尾恒 `cpu`），运行期降档走 `runMultiWithFallback` / `runGenericWithFallback`，建会话前 `OnnxSession::prepareRuntime(dllDir)`。模块里禁写死 `"dml"`/`"cpu"`；模型级不兼容写进各模块设备偏好表。
- 参数链路：build → `captureDefaults()` → `loadSettings()`；`bind()` 后必须 `touchParams()`；`bindParams()` 在 `wireSignals()` 前。改出厂默认未必生效（改动即存整表）。删参数要删整条链路（UI / 落盘 / bind / 成员 / 默认名）。
- UI：控件级 QSS 必须带 `#Obj{...}` 选择器（`QTipLabel` 也中招）；固定尺寸/字号/底色用 objectName min/max 四条 + 控件级 QSS，不用 `setFixedSize/setFont/QPalette`；带单位数字框用 `applyUnitForm`；色块唯一源 `SwatchStyle.h`。QSS 属性 `min/max-height` 会压过 `setFixedSize`；对话框内联样式表的占位符必须写成 `{ID}`/`{BG}` 带花括号，裸写会被 Qt 当非法值**整表丢弃**（`projectDialogStyle` 曾因此一直是死表）；要钉行高 24 就在 QSS 里 min+max 同写 22（内容），别用 `setFixedHeight`——`QSpinBox` 的 sizeHint 会到 28。参数页超高统一 `ui::wrapParamScroll()`；窗口默认 1200 / 最小 1100，nav 56、右栏 300 不随窗缩。
- `ParamCard`：`addRow` 的 label 与 widget 不联动显隐，藏整行要连 label；`hugSpin` 宽度要算外圈 6px + 内圈 `SC_SpinBoxEditField`/`SE_LineEditContents`，先 `ensurePolished()`。卡内多组单选必须各自显式 `QButtonGroup`，同父 `autoExclusive` 会串组。
- 居中/几何：`QRect::right()` 是 inclusive，算对中心统一 `x()+width()`；居中守卫用 `isHidden()` 而非 `isVisible()`。预览标题 `#PanelTitle` QSS 不写 padding；`CanvasPane::setHeadVShift` 钉 margins 且 `showEvent` 重钉。
- 复刻原版像素对话框时几何必须经 `originalPx()` 按屏幕 DPR 折算（150% 屏上逻辑 818×704 → 物理 824×744），别直接把原版物理像素写进 `setGeometry`。颜色选择一律走 `ColorPickerDialog::getColor()` 门面，禁直接 `QColorDialog`（`colorpickergate` 全站扫描）。
- 门禁：环境须套主题 + 字体；断言扫整块；几何断言先 `show()+processEvents()+layout()->activate()`；变异要打生效点并还原回绿；覆盖不到的分支不算验证过。像素门禁别拿「预乘源 + 平滑缩放」冻数值，随机源按输入定种。纯计时取三轮最小 + 变异阈值行。列表双击要 press→dblclick→release，落点别取列表模式 `visualItemRect` 中心。
- 未跟踪文件（`tools/`、`docs/` 被忽略）改前备份到 `tmp/refactor_backup/`；删文件用 Python `os.remove`，每批≤10、批后双验。目录约定：`third_party/` 包、`build/` 构建、`tmp/` 临时、`docs/` 文档、`tools/` 自研；根目录不放其它文件。
- 反编译原版（Delphi/VCL `Resize.exe`）：REA MCP 本机不可用，直接驱动 Ghidra `analyzeHeadless.bat`（`JAVA_HOME=D:/Develop/jdk-21.0.10`），`-process Resize.exe`（程序名非路径）、`-scriptPath` 绝对路径、postScript 用 `.java`（无 Jython）；自定义方法别叫 `findBytes`。算法层用 QFont 会让 `QCoreApplication` 门禁 fail-fast，这类测试放 QApplication 门禁或纯图片夹具。
- ONNX：工具链用 `D:/Develop/miniconda3/python.exe`；`optimize_models.py fp16-onnx` 后必须接 `fix_onnx_cast_types.py`；ORT 1.24 rank-0 fp16 常量图在 `ORT_ENABLE_ALL` 下 LayerNorm 融合断言失败（RMBG2 fp16 图直接 `ORT_ENABLE_EXTENDED`）。
- GCC13/Qt6：`std::array<T,N> x={{…}}`；禁命名 `slots/signals/emit`；`.cpp` 内 Q_OBJECT 要 include 对应 `.moc`；抽出 TU 的 `tr()` 换 `QCoreApplication::translate`；无 Q_OBJECT 禁 `findChild<T>`；`QLabel::pixmap()` 按值；QComboBox 仅 hasFocus 滚轮换项 → 页面装无条件 Wheel 守卫；同父 autoExclusive 不能 `setChecked(false)`。
- 按钮置灰走基类 `addAction` + `requireImages/requireReady` + `refreshActionState`；`batchOneShot_` 必须登记 require。
- 拖动排序：图片上按下后的 MouseMove 必须吞掉（`pressOnItem_`），否则 `ExtendedSelection` 的跨图拉框连选把多选组拆成一张，还画出粘鼠标矩形；继续交回 Qt 的只有非图片起手/未按左键。

## 当前状态（索引）

- 主窗口 56px 11 图标竖排；七页继承 `SidebarPage`，右栏 300，参数页统一滚动。
- 抹除六档 AI 全走 `infer::OnnxSession`；设备偏好表在 `FillModel.cpp::aiDevicePreference()`；MAT/big-lama 首建失败落 CPU，环境 `IMTOOL_FILLMODEL_DEVICE` 覆盖一切。会话用完即放（编辑页 15s / 超分 60s + 切页），统一出口 `algo::releaseInpaintSessions()`，门禁 `memgate` D 段。
- 超分页设备下拉 = 自动（优先独显）/ 仅独显 / 仅核显 / 逐块显卡 / CPU，出厂 `auto`。内容感知缩放精确档用 vendored liblqr 0.4.0。
- 图像处理页：左列三段（CanvasPane 预览 / QStackedWidget 列表·CompareCanvas / 列表标题行 + 四行信息区）；右栏页签「处理设置」「效果」等。尺寸/压缩/定位/旋转/效果卡细则、拖放排序、分屏、列表底色/大卡片、拖入图片等全部细节见 `CURRENT_STATE.md` 与 `memory/2026-12-09.md`。
- 紧凑条模块（超分→马赛克→形状→内容感知缩放→风格化→证件照→文档漂白）图片列表标题行**没有**「切换视图」键；该键只属于图像处理页 `detachToolbarTo`。用户 2026-12-08 明确纠正过。
- 其余模块终态、门禁基线、既有红名单、Cut1–118 台账 → `CURRENT_STATE.md`。
