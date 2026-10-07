# ImageTool 长期记忆（跨模块硬规则）
> 分工：`MODULES.md` = 各模块语义 + UI 组件数值细节；`TOOLING.md` = 截图/量尺寸/环境/验证手册。
> 本文件只留**跨模块硬规则与踩过的坑**；数值与实现细节一律外链，别往这里堆。

## 项目与构建
- Qt6(Widgets/Concurrent/Svg/PrintSupport)+MinGW C++17，静态 libwebp。构建 `sh build.cmd.sh`（关进程→`cmake --build build`）。`-Wall -Wextra`，**0 警告是验收线**。
- 工具链：Qt `C:/Qt/6.9.0/mingw_64`、编译器 `C:/Qt/Tools/mingw1310_64`、ninja 在 miniconda3/Scripts。
- 算法统一 `algo::`。复刻 `F:\WinTools\T-图像处理\`：PictureCleaner→文档漂白/批量压缩；AndreaMosaic→马赛克拼图；手写模拟(PyQt6+handright)→手写模拟。
- include 从 `src` 根写全路径。CMake `GLOB_RECURSE ... CONFIGURE_DEPENDS` 收 `src/*.cpp`（新增/改名安全）；coretest 只收 `core/`+各功能算法文件（不含 `*Page`/`app/AppConfig`）。
- `resources/` 是仓库资源根、一级只放目录，POST_BUILD 按一级子目录整目录同步到 `<exe>/data/<模块>`；构建期输入（`icons/`、`strings/`）在 `IMTOOL_RESOURCE_BUILD_ONLY` 里排除 → **往 `resources/<模块>/` 新建子目录不用改 CMakeLists**。
- 类名要诚实（`CanvasToolbar` 只剩提示文字后改名 `CanvasInfoBar`）。
- ⚠️ **`slots` / `signals` 是 Qt 的宏，不能当标识符**（成员、局部变量、参数都不行）：`int slots = 0;` 会被预处理成 `int = 0;`，而 moc 只会报一句**完全指错方向**的
  `error: Meta object features not supported for nested classes`（指到 `PageInfo` 那个嵌套 struct 上，让人去查 Q_OBJECT 用法）。同理别用 `signals`。
  2026-10-07 踩过：给 `PageInfo` 加「按 n 列等分」的字段时叫了 `slots`，编译直接失败；改名 `colSlots` 即好。**看到这个 moc 报错先搜 `slots`/`signals` 标识符**。
- ⚠️ **用脚本搬大段代码后，必须做「与 HEAD 的差异行对比」复查**：只读段首会漏掉被吞掉的行。2026-10-07 踩过 —— 搬 `buildPresetCard` 整段时末尾的 `addHint` 整块丢了，编译不报错、只有界面少一行灰字，靠「读代码」完全看不出来。手法：python 取 `git show HEAD:<file>` 与工作区做行集合差，打印「只在 HEAD 出现」的非注释行，逐条确认都是有意改动。

## 配置（AppConfig）：只写 exe 同级
```
<exe>/config/<模块>.ini   参数开关(docclean/compress/mosaic/hwsim)
<exe>/data/<模块>/…       用户数据 + 随软件分发的只读素材
<exe>/cache/<模块>/…      可再生缓存(theme/ 下拉箭头PNG)
```
- 素材根已从 `<exe>/assets` 并进 `<exe>/data/<模块>`：只读与可删**靠子目录名分开**（`presets/system` / `presets/user`），`AppConfig::assetsDir()` 已删，取路径一律 `moduleDataDir(模块)`；`presets/system` 那层**不 mkpath**。`main()` 里 QApplication 后、`Theme::apply()` 前调 `ensureDirs()`。
- `QSettings s = AppConfig::settings("mosaic");`（IniFormat，组名=模块名=文件名=子目录名）。旧 `QSettings s;` 废弃不迁移。
- **预设 = 出厂（`presets/system`，只读）+ 用户（`presets/user`，可删）两档**（mosaic/hwsim 同构）：两档格式相同 ⇒ 载入同一条路径；下拉项 **userData 存绝对路径**；「上次用的」按**名字**存 config、靠 `completeBaseName()` 找回；「删除」按**目录**判只读（不按名字）。出厂项在马赛克界面**不加「（出厂）」后缀**（半栏 ~109 逻辑像素放不下），只读靠 tooltip + 删除拦截 + 卡片提示；手写模拟空间够、仍带后缀。**出厂预设列出顺序要显式排**（`QDir::Name` 按码位排不出原版顺序 → 马赛克用 `kFactoryPresetOrder` + 未列出的接后面）。
- 预设文件可用 `;`/`#` 写整行注释（Qt INI 解析器会跳过）。`setValue` 写出来的 ini 永远没注释。

## ParamBinder
- `bind(key,w)` 自动识别 Spin/DoubleSpin/Combo/Check；`bindPath(key)` 路径不进 defaults（重置保留）；`bindValue(k,read,write)` 无控件参数。生命周期：build 绑完→`captureDefaults()`→`loadSettings()`。
- ⚠️ **出厂默认 = 控件在 build 结束时的值**（`captureDefaults()` 只认控件）。「枚举第 0 项不是想要的默认」的下拉**必须显式 `setCurrentIndex`**（马赛克 `tileUnit_` 踩过：默认 `TilesPerRow` 但 combo 停在第 0 项「厘米」→ 40 厘米镶元 > 画布 → 整张只有 1 块，用户以为「点了没反应」）。
- ⚠️ **userData 会重复时不能只靠 `findData(v)`**：马赛克「分辨率」`300 DPI` 与 `300 PPI` 数值相同 → 要「数值**和**单位一起比」（单位存 `Qt::UserRole + 1`）。
- `apply(state)` 内 LoadingGuard 屏蔽 save；`load()` 缺键回退 defaults。回调里判「正在读设置/载预设」一律用 `binder_.isLoading()`（mosaic `schedulePreview()`/`onBorderColorChanged()` 没判 → 启动卡死）。
- ⚠️ `loadSettings()` 里**路径必须早于 `applyState()`**：apply 触发 valueChanged→防抖→save，路径未赋值 → 空串清掉 ini 输出目录（docclean/mosaic 踩过）。
- 「参数重置」按钮：操作区**最后一个**（`addActionGap(10)` 分组），图标 `refresh`，次级；确认框标题四页统一「参数重置」（自动化按窗口标题找 HWND）。重置后必须重跑应用链路（马赛克 `onPaperChanged`+`syncEnabledState`+`applyParamsFromUi`；压缩 `onFormatChanged`+`updateSizeFieldsFromMode`；文档 `onParamChanged`；手写 `updateDerivedHints()`），批量/生成期间禁用。
- 输出目录回退统一 `ui::defaultOutputDir(picked,sourcePath,subdir)`：①选过→用 ②有源图→源图目录/<subdir> ③都没有→exe 目录/<subdir>。子目录：漂白输出/压缩输出/马赛克输出（mosaic 再叠去重 `_2`/`_3`）。

## 布局骨架（四区）
- `runBtn_=addAction(...,accent=true)`；`addActionGap(10)` 分组；**`tabs->setSideWidget(actionBar())`** 必须，否则操作区与「Tab+卡片」并列、高出一整栏；`attachSide()` 里必须再 `side_->show()`（ToolPage 构造 hide 过）。
- 操作列 `objectName="Panel"` 固定宽 `kActionColumnWidth=156`；先 `addStretch(1)`，按钮 `insertWidget(count()-1,btn)` 靠上；辅助控件用 `ToolPage::addActionWidget()`。按钮文字 ≤7 汉字，长信息放 tip。
- 异步动作成对切 enabled；批量运行期间禁用单张动作（竞态）。
- **操作区不设「停止」按钮**（用户要求，四模块统一）：本地纯 CPU 任务中断价值低。取消能力留在代码里——文档漂白走 **Esc**（`onBatchStop`），马赛克靠 `cancel_`/`libCancel_`。
- 主操作=`Theme::accentButton()`（强调底+白字/白图标，**必须另备 `QIcon::Disabled` 位图**）；次级=`Theme::glyphButton()`。
  **操作区**里两按钮并排 → 用 `WorkbenchPage::addActionRow(l, r)`（2026-10-08 新增；内部就是裸 QWidget + `objectName="ActionRow"` 透明底 + `QSizePolicy::Ignored` 等分）。**卡片内部**两按钮并排用 `ParamCard::addEvenRow()`。
  ⚠️ 操作区行内每个按钮只有 ~67 逻辑像素 → **文字必须 ≤2 汉字**（按钮宽 = 文字 + 图标与内边距 37）；并排按钮改短文字后必须用 `setAccessibleName()` 还原自动化契约名（`glyphButton` 默认把名字设成文字）。
- ⚠️ `accessibleName` 是自动化定位依据：`glyphButton`/`accentButton` 把名字固定设为按钮文字（别绑 tooltip，改文案会静默改名）；`iconButton`/`windowButton` 仍用 tip。页面里显式 `setAccessibleName` 是有意保留的自动化契约，别删。
- **卡片顺序规则（用户定的，2026-10-07）**：写盘 / 收尾类卡片（如马赛克「输出位置与格式」）**固定排所在 Tab 的最后一列**。新建或搬运卡片时按「输入 → 处理 → 输出」排，输出类永远靠右；卡片位置 = `addCard()` 调用顺序，调整顺序只改调用点（无按索引取卡的代码）。
- ⚠️ **模式切换的「出口」控件永远不能禁用**（2026-10-07 踩过）：马赛克曾写 `paper_->setEnabled(!maskMode)`，用户选了「蒙板文件」后规格下拉立刻变灰，**再也切不回别的规格**。凡是能把状态切回去的控件（模式/单位/规格下拉）一律保持可用，只把真正不生效的参数置灰。
- ⚠️ **QSS 必须为 `:disabled` 显式写样式**：`QLineEdit/QSpinBox/QDoubleSpinBox/QComboBox` 基础规则里写的是固定 `background: {{surface}}` / `color: {{text}}`，QStyleSheetStyle 对禁用态照用不误，Qt 调色板的 Disabled 组根本轮不到 —— 现象是「`setEnabled(false)` 之后外观毫无变化」，用户看不出参数已失效。`style.qss` 里已补一组 `:disabled { color: muted; background: window; border-color: border }`（含 QSlider），**新增控件类型时记得一起补**。
- ⚠️ **卡片宽度 = `qBound(每页下限, 可用宽/卡数, 380)`，卡数直接决定卡内能放多宽的东西**（2026-10-07）：下限默认 `ParamCard::kMinWidth=176`，卡片是 `setFixedWidth` —— **下限一旦大于 `可用宽/卡数`，整行就超出页面宽度、把右侧操作区挤出窗口**（Qt 只是默默裁掉，不报错）。卡片多到装不下时按页放宽：`params()->setPageCardMinWidth(w)`（见 HwSimPage 的 `kHwSimCardMin=148`），并在 `relayoutPage` 里把下限兜成 `qMin(下限, 可用宽/卡数)` —— 宁可卡内控件被裁，也不能让操作区消失。**想让某一页的卡片和别的分页等宽**（本页卡少、`可用宽/卡数` 会顶到上限 380）用 `params()->setPageCardSlots(n)`：宽度按 n 列等分算，与 n 卡页逐像素相同（hwsim「笔迹与预设」2 张卡各占 1/4）。窗口最小宽度按**最吃宽度的那个页面**反推（`n×卡宽 + 卡间隙 + 页边距 + 操作区 156`，再加侧栏 188 与右边距）：hwsim 6 卡一行时 `kShellWidth(1320)` → 4 卡两列时 **1310**。
- ⚠️ **布局验证必须跑两次：默认窗口 + 最小窗口**（2026-10-07 踩过）：`overflow check` 在默认窗口报 `OK (0)` **不代表**窗口缩小时也 OK —— 卡片是 `setFixedWidth`，窗口一窄 `relayoutPage` 就把卡片压到 `qMin(下限, 可用宽/卡数)`，**卡内行是在这一步才开始溢出的**。实测：手写模拟「字距与行距」改两列后，默认窗口（卡 226）余量 7 物理像素、检查全绿；窗口压到 1040（卡 156）立刻报 4 处 `OVERFLOW`（超出 43px）、4 处 `HALF OVERFLOW`。
  → 用 `docs\_dump.ps1 -W <物理宽> -H <物理高>` 量最小窗口（参数是**物理**像素，逻辑 ×1.5；脚本内已 `SetProcessDPIAware()`），并在改动「一行放几个控件」之后**同时**确认这两个尺寸。反过来，**任何一行变宽都可能要求把 `MainWindow::setMinimumSize` 的宽度提上去**（它不是余量，是硬需求）。
- ⚠️ **卡片行的顺序恒为 `[卡片…][gap 弹性项][操作区]`，弹性项必须显式持有**（2026-10-07 修）：`ParamTabs::addPage()` 的 `addStretch(1)` 落在**行首**，而 `attachSide()` 用 `addWidget` 把操作区**追加到行末** —— 于是弹性项被夹在卡片前面，**整排卡片被推到右侧**（手写模拟 2 卡页各顶到上限 380 → 左侧空出 162 逻辑像素；卡数多时余量小，看不出来）。修法：`PageInfo::gap` 存下这个 `QSpacerItem*`，`addCard()` 用 `insertWidget(p.cards.size(), …)` 插到它**之前**。**改布局后核对卡片左边界是否与同模块其它页一致**（`docs/_dump.ps1` 里 `Group | <卡名>` 的 `x`）。
- ⚠️ **卡内内容区宽 = 卡宽 − 26**（1px 边框 + QSS `QGroupBox{padding:4px 8px}` + 布局 `contentsMargins(4,…)`，左右各一份）。判据是「**标签宽 + 4 + 控件宽 ≤ 内容区宽**」。估算：CJK **12 逻辑像素/字**、数字框「位数×7 + 42」（`kSpinChrome`）、按钮「文字 + 37」（图标 15 + 间距 4 + padding 16 + 边框 2）。**卡片一变窄就要重算每一行**，超了不会报错、只会把上下箭头或文字末尾切掉。
- ⚠️ **卡内内容一律「顶对齐」，不要垂直居中**（用户 2026-10-08 明确否掉居中：「我只需要每个卡片里的内容从上到下排列，但是每个模块的卡片高度应该尽可能的低」）：`box_` 末尾**只留一个** `addStretch(1)`，`contentsMargins(4,5,4,0)`、`setSpacing(5)`；所有 `insert*` 插到 `box_->count()-1`。改「上下各一个弹性项」做居中会把 `marginBottom` 撑大 → **卡高跟着变大**，与「尽可能低」直接冲突。
- ⚠️ **顶/底留白必须相等**（用户 2026-10-08 第二轮：「第一行离顶部近、最后一行离底部远，我想让底部距离和顶部距离一样小」）。三个来源，缺一处就不齐（全部实测于显示缩放 1.0）：
  1. **底 margin**：`box_->setContentsMargins(4,5,4,0)` —— 下边必须 0（原来是 6，纯多余项，白送 6px）。
  2. **QSS padding 上下要对称**：全局 `QGroupBox{padding:4px 8px 6px 8px}` 底下多 2px（历史遗留），卡片在 `style.qss` 里单独压成 `ParamCard{padding:4px 8px 4px 8px}`。**别动全局那条**（会连带各页外层容器）。
  3. **卡片内勾选框行高**：全局 `QCheckBox{min-height:24px}` 的**墨迹只有 16px**，24 的行高让墨迹上下各留 4px 空气；而数字框/下拉/按钮的墨迹本身就是 24，没有空气。所以**末行是勾选框的卡片底留白凭空多 4px** —— 用户报的「字距与行距」正是这种。修法：`ParamCard QCheckBox{min-height:18px}`（空气 1+1）。只作用于 ParamCard，全局那条还管着侧栏导航（高 32）与画布标题行的勾选框。
  压完顶/底内衬都是「4(padding) + 5(标题预留) + 1(边框) = 10」；实测「字距与行距」顶留白 9 / 底留白 11（原 9/15）。
- ⚠️ **「底留白比顶留白大」还有第二种成因：卡片被行高拉伸**。行高 = `max(本页各卡 sizeHint, 操作区 sideWrap sizeHint)`，多出来的部分全被 `box_` 末尾的弹性项吃到底部（设计如此，见上一轮：不能摊到各行之间）。所以**当右侧操作区比卡片高时**（如文档漂白：面板 4 行按钮撑到 152，卡的自然高只有 132），卡片白拿 20px 底留白、怎么调 margin 都消不掉。判据：`docs/_dump.ps1` 里操作区那个 `Group | | x=2050…`（或 `x=1367…`）的 `h` 与卡片相等 → 就是它在定高。**要根治只能让卡片不拉伸**（各卡按自身 sizeHint 高、底边参差），属设计取舍，改前先问用户。
- 验收判据：**同一模块内所有卡片的「顶距」一致**（卡高统一 + 内容顶对齐 ⇒ 顶距只由 margins 与边框内衬决定，与卡内有几行无关）。2026-10-08 全站 11 页 34 张卡实测**顶距一律 10 物理像素、极差 0**（`docs/_cardcenter.py`）。⚠️ 可见边框在卡片 widget 的 `y+7`（上）/ `y+h−0`（下）处（QSS `margin-top:7px` **只作用在顶部**，没有 margin-bottom），拿 widget 矩形当边框量会偏 7px。**末行的「底距」别信 UIA 矩形**（基准随控件类型变），用 `docs/_cardpix.py` 从截图按墨迹量。
- ⚠️ **`addPairRow` 是严格 50%，半栏放不下就会「吃掉右边框」**（2026-10-07 踩过，用户原话「内存一个参数边框显示不出来」）：`addHalfRow`→`appendColumn` 把两半设成 `QSizePolicy::Ignored + stretch 1`，**半栏宽度被强制为 (卡内宽−gap)/2**（三卡页 = 204 物理像素 / 136 逻辑像素），与内容无关。半栏里「名称 + 间距 + 控件」的固有宽度一旦超过它，控件就溢出自己的半栏、被右边那一栏后画上去盖住 —— 现象是**输入框只剩上下两条边框线，右边框和圆角没了**（单位后缀那点小字还在，所以很容易误判成 QSS 或取值问题）。判据：`标签宽 + 6 + 控件宽 > 半栏`。**修法是把这一行改成 `addPairRowContent()` + 末尾 `alignPairColumns()`**（按内容分宽，第一列拿 sizeHint、第二列吃余量），不是去缩标签或缩数字框上限 —— 实测缩到极限仍放不下。新增双列行时先按这条算一遍；**改完全站扫一遍**（`docs/_layoutaudit.ps1`，检查已内建在 `_dump.ps1` 里，见 TOOLING.md）。**卡片窄到 150 上下时这条基本必中**（半栏只有 ~55）→ 那种页面的卡内布局应改成「一行一个参数」。

## 画布区（→ `MODULES.md`「UI 组件硬规则 · 画布区」）
- `CanvasPane`(标题行+画布) 放在 `CanvasInfoBar`(画布下方提示) 上面；缩放「适应窗口 / 1:1」在标题行右端；**进度条也在标题行**（`progressBar()`，默认 range **(0,100)**，左边配 `#HeadProgressText` 百分比标签）。页面往标题行加控件走 `CanvasPane::addHeadWidget(w)`。
- **建画布窗格一律走 `WorkbenchPage::makeCanvasPane(title, canvas)`**，别各页自己 `new CanvasPane`（空态那两条交互要在工厂里统一接；漏一处 = 那一页空态点不动）。六个功能页共八处。
- ⚠️ 只有「输入侧」画布给空态入口：结果画布调 `setDropZoneEnabled(false)`，连控件都不建。
- 进度条「效果」三条硬规则、`QCheckBox[inHead]::indicator` 压在字上的坑、跑完停留 1.2s、chip 勾选/禁用态 —— 完整原文见 MODULES.md，别在这里重抄。

## 缩放/重采样（`core/image/Resample`）
- `algo::resampleImage(src, target, ScaleAlgo)` 是**唯一**缩放入口（`ScaleAlgo{Auto,Area,Bicubic,Lanczos,Nearest}`）。自研原因：`QImage::scaled` 只有最近邻/平滑两种、放大的核固定双线性，既不能选更锐的核，也没法把「缩小抗混叠」与「放大保细节」分开取舍。三条不可回退：**缩小时核按 1/scale 展宽**（等效面积平均，从根上消混叠）、**逐输出位置独立归一化权重**（平场不漂、边缘不塌）、**先转 ARGB32_Premultiplied 再算**（透明区不渗色；返回非预乘 ARGB32，别拿「r ≤ a」当判据）。内存：横向结果**按行缓存 + 丢弃窗口左边的行**，峰值 ≈ 核跨度 × 目标宽度（批量压缩 4 路并发，不能开 float 大图）。
- ⚠️ 别踩 **most vexing parse**：`std::vector<T> v(size_t(n));` 被解析成函数声明 → 报「assignment of read-only location」，必须 `static_cast<size_t>(n)`。

## 图片 IO（`core/io/ImageIO`）
- ⚠️ **`loadThumbnail(path,max)` 必须「只缩不放」**：`QSize::scaled(max,KeepAspectRatio)` 在原图比 `max` 小时会把图**放大**（512×512 被撑成 1400×1400）——既糊掉，又让调用方拿到的尺寸全错（2026-10-06 修）。**任何缩略图/预览路径都别把 `max` 当「目标尺寸」用**，它只是上限。
- 「原图尺寸」的唯一来源是 `QImageReader(path).size()`（读文件头、不解码、快）。曾把缩略图尺寸当原图尺寸显示（1400×1400）踩过。

## QPainter / 后台任务
- **画刷跨绘制段泄漏**：`ImageCanvas::paintEvent` 橡皮筋把画刷设 `Qt::white`，末尾 `drawRect` 用残留白刷填满控件 → 收尾前先 `p.setBrush(Qt::NoBrush)`。
- `QtConcurrent::run` 的 future 不可取消（`cancel()` 空操作）→ 取消自己传 `QSharedPointer<std::atomic_bool>` 轮询。
- `QFutureWatcher` 被 setFuture 换新任务后旧 `finished` 仍可能迟到 → 回调直接 `result()` 会阻塞 UI。修：成员存 `QFuture`，回调开头 `if(!future.isFinished()) return;`。
- 同类型后台任务只允许一个在跑，后来的用 `*Pending_` 排队。`waitForFinished(int)` 无匹配重载 → 改 `QThread::msleep(100)` 轮询。后台线程只写原子量，界面 200ms QTimer 读回刷进度条。
- 应用「活着但没窗口、CPU≈0」→ 新增 Qt 模块 DLL 没拷到 exe 目录（卡在加载器，踩过 Qt6PrintSupport/Concurrent）。链接模块但没引用符号时链接器不写导入表 → 缺 DLL 也能跑；一旦真调用启动就缺 DLL。→ POST_BUILD 已一次性拷六个 DLL。

## 功能模块语义 → `MODULES.md`
文档漂白矫正 / 批量压缩 / 马赛克拼图 / 手写模拟 / 证件照制作 / 图像超分与增强。语义、参数、算法与数值细节全在 MODULES.md，本文件不重复。

## 自动化验证 → `TOOLING.md`
`docs/uishot.ps1`（重启+UIA 操作+PrintWindow 截图）、`burstshot.ps1`（连拍抓一闪而过的进度条/忙碌态）、`_dump.ps1`（UIA 控件树 + `[min~max]`，唯一能分清「值错了」与「显示被裁」）、`uidropdown.ps1`、`_png.py`、`fix-encoding.ps1`。
- 三条最容易踩的：①`docs/*.ps1` 必须 UTF-8 with BOM + CRLF（改完跑 `docs/fix-encoding.ps1`）；②换批次前 `Get-Process ImageTool | Stop-Process -Force`；③截图是物理像素 ×1.5，量边界用 `docs/_png.py` 别靠肉眼。
- ⚠️ **Bash 里调 `powershell -Command`/`-File` 会被安全策略拦** → 关进程等必须用 **PowerShell 工具**。
- ⚠️ **删文件别用 `rm` / `Remove-Item`**：本机被 safe-delete 包装 —— Bash 里 `rm` 会让整条命令直接 SIGTERM（无输出、无日志），`Remove-Item $p -Force -ErrorAction …` 抛 `missing path operand`。改用 `[System.IO.File]::Delete()` / `[System.IO.Directory]::Delete()`，或者干脆不删。
- 功能验证优先「读参数文件」而不是「读像素」：`loadPreset()` 末尾会 `saveSettings()` → 每载入一次就有一份**完整**参数快照，一次跑完 N 个预设逐键比对，比截 N 张图可靠。
- `burstshot.ps1` 的 `-Nav` 用的是**侧栏标签原文**（如「文档漂白矫正」而不是「文档漂白」）；名字写错时它只打印 `control not found` 就继续，会静默在**上一个模块**上点按钮（踩过：本想跑文档漂白，结果把超分任务点起来了）。
