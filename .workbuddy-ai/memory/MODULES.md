# ImageTool 功能模块细节

> `MEMORY.md` 的配套文件。跨模块的布局/样式/后台任务规则在 `MEMORY.md`，工具与截图手册在 `TOOLING.md`。
> 这里只放「每个功能模块自己的语义与实现要点」+ UI 组件的**具体数值细节**。

## UI 组件细则（ParamCard / ParamTabs / Theme）
> 硬规则与陷阱的**一句话版本**在 `MEMORY.md`；这里是可查的数值与实现细节。

### 卡片布局数值
- 卡宽自适应：`relayoutPage` 里 `w=qBound(qMin(lo,fit), fit, hi)`（`fit = avail/n`、`hi = maxW`、`lo` = 每页下限，见 `setPageCardMinWidth`）+ `setFixedWidth`（相同则跳过防递归），`addCard` 与 `resizeEvent` 都调；`avail` 已扣操作区宽。实测窗宽 1333（扣 156）：3 卡→302px/张；4 卡→224px/张。
  · ⚠️ **下限不能硬顶**（写成 `qBound(lo, fit, hi)` 就是 bug）：卡片是 `setFixedWidth`、布局压不动，`w > avail/n` 时整行溢出页面宽度，把右侧操作区**挤出窗口右边缘**（Qt 只是默默裁掉，不报错）。窗口被压到比 `n×下限` 还窄时宁可卡内控件被裁。
  · 行内顺序恒为 **[卡片…][gap 弹性项][操作区]**。⚠️ `addPage()` 的 `addStretch(1)` 落在**行首**，而 `attachSide()` 是 `addWidget` 追加到**行末** → 弹性项被夹在中间靠前的位置，卡片被推到右侧（手写模拟 2 卡页各顶到上限 380 时左侧空出 162 逻辑像素）。修法：`PageInfo::gap` 存下这个 `QSpacerItem*`，`addCard` 用 `insertWidget(p.cards.size(), …)` 插到它**之前**。
- 卡片宽度**按页可调**（两个接口，都必须在 `addPage()` 之后、`addCard()` 之前调用）：
  · `setPageCardMinWidth(w)`：放宽**下限**（默认 `ParamCard::kMinWidth(176)`）。用于「卡片数多、按默认下限算出的总宽超出可用宽」的页（手写模拟 4 卡页用 148）。
  · `setPageCardSlots(n)`：宽度**按 n 列等分计算**（n ≥ 实际卡数）。用于「本页卡少、`可用宽/卡数` 会顶到上限 380」的页 —— 手写模拟「笔迹与预设」只有 2 张卡但要求每张占 1/4 列宽，于是与 Tab 1 的 4 张卡**逐像素等宽**。`relayoutPage` 里扣卡间隙也用 n 而不是实际卡数，两页才完全一致。
  ⚠️ 没有「按页放宽上限」的接口（旧文档里写过的 `setPageCardMaxWidth` 已不存在），上限恒为 `kMaxWidth(380)`。
- 成对行宽预算：每半 =(卡内宽−6)/2，卡内宽≈卡宽−18。302px 卡→每半 139px 够用；224px 卡→每半 100px，标签最多 2 汉字（「4 汉字+68px 框」=122>100 → 框被推到卡外，右边框线+上下箭头一起消失，Qt 不报错）。
- 三列行预算：`卡内宽 = 卡宽 − 26`（实测 460 卡 → 内容宽 434，与 `addHint` 的 651 物理/434 逻辑对齐），每列 =(卡内宽−2×gap)/3。139px 列够放「4 汉字标签 + hugContents 下拉(99 物理)」和「☑Deep Zoom 工程(118 逻辑)」。
- 卡高 = max(操作区, 最高卡)，一行≈29 逻辑像素。⚠️ `QTabWidget` 高取所有页 sizeHint 最大 → 某 Tab 最高的卡会把另一 Tab 一起撑高，改完两个 Tab 都要截。
- 卡内各行**从顶部紧密排列**（`box_` 末尾一个 `addStretch(1)` 兜底，`insert*` 一律插到 `box_->count()-1`），否则卡被操作区拉高后 Qt 把多出高度摊到各行间。
  · ⚠️⚠️ **不要改成「上下各一个弹性项」做垂直居中**（2026-10-08 试过、用户当场否掉：「我不要垂直居中……只需要每个卡片里的内容从上到下排列，但是每个模块的卡片高度应该尽可能的低」）。居中还会把底 margin 撑大 → 卡高变大，与「尽可能低」直接冲突。
  · 验收口径（`docs/_cardcenter.py`）：**同一模块内所有卡片的「顶距」必须一致**（卡高统一 + 内容顶对齐 ⇒ 顶距只由 margins 与边框内衬决定，与卡内有几行无关）。2026-10-08 全站 11 页 34 张卡实测**顶距一律 10 物理像素，极差 0**；卡高 证件照 177 / 文档漂白 152 / 批量压缩 128 / 马赛克 169 / 手写模拟 122 / 超分 130。
  · 顶距 = 10 的构成（**显示缩放 1.0**）：`contentsMargins.top()=5` + QSS `ParamCard{padding-top:4}` + 边框 1 ≈ 10。可见边框在 widget `y+7`（QSS `QGroupBox{margin-top:7px}` **只作用顶部、无 margin-bottom**；1.5 缩放下则上下各内缩 9/4）。
  · ⚠️ 卡高比「内容块 + 顶距 + 底 margin」还多约 7 物理像素，那是 QSS `margin-top:7px` 给标题留的那条 —— **消不掉**，别去追。
- **顶留白必须 = 底留白**（用户 2026-10-08 要求：某卡「第一行离顶部近、最后一行离底部远，想让两处一样小」）。底留白有三个来源，缺一不可：
  1. **布局底 margin**：`box_->setContentsMargins(4,5,4,0)` —— 下边原为 6，是纯多余项，改成 0。
  2. **QSS padding**：全局 `QGroupBox{padding:4px 8px 6px 8px}` 底下多 2px（历史遗留）→ 卡片单独压成 `ParamCard{padding:4px 8px 4px 8px}`。
  3. **卡片内末行勾选框行高**：全局 `QCheckBox{min-height:24px}` 的**墨迹只有 16px**（上下各 4px 空气），而数字框/下拉/按钮墨迹本身就是 24 → **末行是勾选框的卡片凭空多 4px 底留白**。修法：`ParamCard QCheckBox{min-height:18px}`（只作用卡片内；侧栏导航高 32 与画布标题行仍用全局 24）。
  实测「字距与行距」卡（缩放 1.0）：改前 **顶 9 / 底 15**、卡高 129；改后 **顶 9 / 底 11**、卡高 122（无内容被裁）。
  · ⚠️ **第二种成因：卡片被行高拉伸**。右侧操作区比卡片高时（文档漂白面板 4 行按钮撑到 152，卡自然高只有 132），多余高度全落底部弹性项 → 底留白凭空变大（18）。根治 = 让卡片按自身 sizeHint 定高、底边参差，属设计取舍，**未改代码，须先问用户**。
- 行内控件外框总高统一 **24 逻辑像素**。QSS `min-height` 是内容区高，须扣 border+padding：QPushButton 18 / QLineEdit·QSpinBox·QComboBox 22 / QCheckBox·QRadioButton·QSlider 24。
- 尺寸基调：Tab padding 4px 12px / min-width 42；QGroupBox margin-top 7 / padding 4px 8px 6px 8px；**卡内 margins 4/5/4/0 / spacing 5**；**ParamCard 单独 `padding:4px 8px 4px 8px`、`ParamCard QCheckBox{min-height:18px}`**（见 `resources/theme/style.qss`）。

### 行 helper
- 短设置塞一行：`addSliderWith` / `addInlineRow` / `addPairRow` / `addSliderPair` / `appendSlider` / `addHalfRow` / `addEvenRow` / `addEvenLabeledRow`。
- `addHalfRow`：两半各 50%（`objectName="RowHalf"` + 水平 sizePolicy=**Ignored**，否则 Qt 只把剩余空间对半）。
- `addEvenLabeledRow(names, widgets, gap, spacing)`：按 N 等分，每组 = `appendColumn()` 的 `#RowHalf`（水平 **Ignored** → 严格 1/N），组内「名称紧贴控件、余量留组末」。
  · 传**空名**要写够个数（`{QString(), QString(), QString()}`）—— `Q_ASSERT(n == names.size() && n == widgets.size())`，传空 `QStringList` 会 n=0 断言失败。
  · ⚠️ QCheckBox 不吃 stretch（实测「文字报告」w=106 而非整列 208）：`canGrowHorizontally` 对它返回 false → 复选框紧贴文字、余量留列末，正是想要的效果，不用手动 `addStretch`。
  · 动作按钮行要等分时，`Theme::iconButton` 默认 `setFixedSize(24,24)` → 先 `setMinimumWidth(0)` + `setMaximumWidth(QWIDGETSIZE_MAX)` + `setFixedHeight(24)` 放开宽度。
- 名称列按内容自适应（用户要「滑块离文字近一点」）。代价（已接受）：两半滑块长度不等、多行左边缘锯齿；要严格对齐才显式传 `labelWidth`/`leadingWidth`。
- 控件紧贴自己的名称：只给**能长大**的控件 stretch；判据 `canGrowHorizontally(w)` = 策略含 GrowFlag **且** `maximumWidth()!=minimumWidth()`。⚠️ 无条件 `addWidget(w,1)` 会把固定宽控件顶到半栏/行最右（实测空 46 逻辑像素）。
  · ⚠️ `canGrowHorizontally()` 定义必须留在 `ParamPanel.h`（内联静态成员）：`addRow()` 是模板，实例化在各页面 TU，挪回 .cpp 匿名命名空间 → 那些 TU 只见永不满足的声明 → 链接期 undefined reference。
- 三 helper 名称→控件间距一致：`addPairRow` 半栏内固定 4、`addRow` 4、`addInlineRow` 默认也 4（原 10 → 比同卡「字号+数字框」空一截）。
- 数值标签宽度按取值域最长字符串 QFontMetrics 算并**左对齐**（固定宽不抖动）。

### 数值框 / 下拉框宽度
- 数值框一律 `ParamCard::hugSpin(spin)`：取「min/max 格式化串 + 前后缀 + specialValueText + 当前 text」最长者 QFontMetrics 宽 + `kSpinChrome=42` 后 `setFixedWidth`。⚠️ 必须在设完 range/decimals/suffix/prefix/specialValueText **之后**调；前后缀（如 " MB"）必须算进去。
  · 换算：文字区 = 宽−27（padding 0 5px + 箭头各 15px）。实测 9pt 微软雅黑同显「100」：宽 48→只画「10」✗；56/64→完整 ✓ → 临界 48~56，故 3 位数落 62；10 位数（种子）要 110。裁掉时不报错不出省略号，只能放大截图或 UIA 读值比对。
- 下拉框一律 `hugContents(combo)`（页面自建 QComboBox 手动调）；条目别太长（顶破卡片致重叠），解释放 `setToolTip()`。⚠️ `addComboRow` 只 addItems、不设 userData → 页面用 `currentData()` 必须自己 `setItemData`，否则全读 0。
- ⚠️ **可编辑下拉（`setEditable(true)`）不能用 `hugContents`**：`AdjustToContents` 按「当前文字」估宽，输入框为显示光标把文字左移，换长档位就裁字（实测「无限次」只画出「限次」）。改为按**最长条目** `QFontMetrics::horizontalAdvance` + `setFixedWidth(w+48)`（马赛克 `hugEditableCombo()`）。
  · ⚠️ `hugEditableCombo` 必须把 `placeholderText` 也算进宽度：档位很短、占位很长时（马赛克「分辨率」档位最长只有「1200」、占位是「自定义」），只按档位定宽会把清空后的提示裁掉。
  · ⚠️ 给下拉条目拼「（本机不支持）」这类后缀会把下拉撑到排不进半栏：马赛克「格式」25 项里最长 `视频马赛克（未压缩） (.AVI)（本机不支持）` → `hugContents` 定宽 **264** 逻辑，加标签 24 + 间距 4 = **292 > 半栏 214**（卡宽 460）→ 该项只能单独占一整行。**加后缀/改条目文案前先算最长条目宽**。
- 并排前**先量**：`docs/_dump.ps1` 给出每个控件的物理宽（÷1.5 = 逻辑）。半栏 =(卡内宽−间距)/2；某组「标签+控件」实测宽 ≤ 半栏才 `addPairRow`。⚠️ 卡宽变了（380→460）就要**重算**——老注释里「并排会被裁」的结论可能已经过期。

### 框内右侧小字淡化单位（`ui::attachUnitSuffix`）
- 给带单位的输入框（马赛克「分辨率」）在框内右侧贴一个**小字、淡化、不可编辑、鼠标穿透**的单位标签；单位因此**不进 itemText / 输入框文本** —— 用户改不掉，`currentText()` 读回来是纯数字。
- 实现：`QLabel`（`objectName="UnitSuffix"`）挂成 combo 的子控件 + `UnitSuffixPlacer` 事件过滤器，在 combo 的 `Resize/Show/StyleChange` 与 label 的 `LayoutRequest` 时重定位（右边缘 = combo 宽 − `kDropDownWidth(16)` − `kUnitGap(6)`），并给 `lineEdit()->setTextMargins` 右侧留出单位宽度。
- 宽度：`attachUnitSuffix` 读 `combo->maximumWidth()`（`hugEditableCombo` 用 `setFixedWidth` 定死）再加 `kDropDownWidth + kUnitGap + 单位宽 + 4`，`setFixedWidth` 回去。→ **必须在 `hugEditableCombo` 之后调**。
- 字体/颜色都在 `attachUnitSuffix` 里用**控件级样式表**设（`color:#9AA0A8; font-size:8pt`；字号同时也 `setFont`，因为要先量宽给 combo 加宽）。
  ⚠️ 不能写全局 `QLabel#UnitSuffix`：实测挂在 QComboBox 下的 QLabel 收不到全局样式表的 ID 选择器（`#UnitSuffix`、`QLabel#UnitSuffix`、`QComboBox QLabel` 全不命中），颜色会被 `QGroupBox QLabel{color:{{text}}}` 按默认深色画出来（实测像素 #1B1B1B）。排查手法见 TOOLING.md「量颜色」。
- 换单位用 `ui::setUnitSuffix(label, unit)`（改文字 + 立即重排）。
- ⚠️ **`attachUnitSuffix` 会把宿主的「最小宽」抬到 `sizeHint + kUnitGap + 单位宽 + 4`**（宿主是定宽的走 `setFixedWidth`，否则走 `setMinimumWidth`）。所以它**只适合放在整行**（`addRow`），
  **不能塞进半栏**：半栏只有 ~97 逻辑像素，裸 QSpinBox 的 `sizeHint` 实测 ~102 → 抬完下限 ~125，
  父容器 `RowHalf` 直接把它裁掉（2026-10-06 压缩页「宽/高」踩过：`px` 只剩半个 `p`）。
  半栏里带单位时把单位写进行名或 tooltip（文档漂白页「DPI」行就是这么做的）。
- **弹层列表仍要显示单位**（用户口径：档位照抄原版 `300 DPI` / `50 PPI`）：itemText 只有数字，单位由 `MosaicPage.cpp` 的 `ResItemDelegate` 在**弹层绘制时**追加（数值/单位都在 itemData）。⚠️ `setItemDelegate()` 会顶掉 Qt 私有 `QComboBoxDelegate` → `insertSeparator()` 的分隔线消失，必须自己补（`sizeHint` 给分隔项 7px 窄行 + 画一条 `Theme::kBorder` 横线）。

### 操作区（`WorkbenchPage::addAction*`，右上竖列）
- 建按钮：`addAction(text, glyph, tip, accent)`（`accent=true` → `Theme::accentButton`，其余 `glyphButton`）。
  都是「插到列末弹性项之前」，所以**调用顺序 = 从上到下的顺序**。
- `addActionGap(px)` 插间距（分组用）、`addActionWidget(w)` 插自定义控件（进度条等）。
- `addResetAction(tip)` / `addOpenOutDirAction(tip, dir[, shortText])`：几个模块共用的动作，
  构造与连接都收在基类（前者自动带 `addActionGap(10)`）。`shortText` 是 2026-10-08 为窄场合加的
  —— 文字缩短时无障碍名仍固定为「打开输出目录」。
- **`addActionRow(left, right)`：把两个已建好的按钮并排成一行两列**（2026-10-08 新增；用户要求
  「打开与保存两个按键并成一行，左打开右保存」）。实现 = 从竖列里 `removeWidget` 摘出来 → 塞进一个
  `objectName="ActionRow"` 的裸 QWidget + QHBoxLayout → 再 `addActionWidget(row)`。两个按钮的水平策略
  设成 `QSizePolicy::Ignored`（同 `ParamCard::addEvenRow`），否则 Qt 按各自 sizeHint 分宽、一宽一窄。
  ⚠️ **行内每个按钮只有 `(kActionColumnWidth 156 − 16 − 6) / 2 ≈ 67` 逻辑像素**，而按钮自身要
  「文字 + 图标 15 + 图标间距 4 + 内边距 16 + 边框 2」= **文字 + 37** → **文字最多 2 个汉字**
  （24 + 37 = 61 ≤ 67；3 个字 73 就会裁掉尾巴）。所以并排的按钮要把文字缩到 2 字，再用
  `setAccessibleName()` 把无障碍名还原（`glyphButton` 默认把名字设成文字，改文案会**静默改名**，
  `docs/_hwsim_export.ps1` 按「导出图片」定位）。
  ⚠️ 它恒等分，想要「左窄右宽」得另写 —— 别指望 stretch 参数。
  ⚠️ 调用时机：必须在两个按钮都建好之后、且**在 `addResetAction()` 之前**（它插到列末，
  想让它排在重置按钮上面就得先调）。

## 参数重置 / 参数持久化（四页统一，第三十三阶段全部改走 `ParamBinder`）
**四页（docclean / compress / mosaic / hwsim）的参数读写与重置已全部收敛到 `src/app/ParamBinder.{h,cpp}`**
（API 见 `MEMORY.md`）。各页不再有 `captureDefaults()` / `currentState()` / `defaults_` / `loading_`。
- 右上操作区末尾一个「参数重置」按钮（`Theme::glyphButton("refresh", …)`，次级样式，`addActionGap(10)` 单独分组）；
  点击 → `binder_.reset(this, 模块名, 参数列举文案, 会保留的路径文案)` → `QMessageBox::question(标题「参数重置」,
  …, Yes|No, **默认 No**)` → 确认后参数回出厂默认 + `saveSettings()`。
- 确认框标题**四页统一为「参数重置」**（便于自动化按窗口标题定位 HWND），正文各自写明本模块会重置什么、什么会保留。
- 出厂默认值的**单一来源** = 构造末尾 `binder_.captureDefaults()` 抓的快照（即各控件的构造初值）。
  `binder_.load()` 的缺省回退与「参数重置」共用同一份 → 「无 ini 首启」与「重置后」必然一致。
- **用户选的路径不算参数，重置保留**：文档页 `outDir`；马赛克页 `tileDir` / `outDir` / `maskPath` / `excludeDirs`；
  手写模拟 `fontPath` / `bgPath` / `outDir`（马赛克重置时额外把蒙板按钮与排除目录按钮文案还原）。
- `binder_.apply()` 内部用 **LoadingGuard** 屏蔽期间一切 `save()`（控件赋值会触发 `toggled`/`currentIndexChanged`
  连锁 → 不屏蔽会被回写覆盖）。压缩页末尾还要补 `onFormatChanged()` / `updateSizeFieldsFromMode()` 刷新可用态与尺寸联动；
  马赛克页补 `onPaperChanged()` + `syncEnabledState()` + `applyParamsFromUi()`。
- 验证法（ini 差值）：把 ini 改成一堆非默认值 → 跑 `docs/_resetdialog.ps1 -Nav <模块名>` 点确认 →
  与「出厂默认基线」逐键 diff。**实测四页都只剩路径键不同，其余 100% 回到默认。**

## 文档漂白矫正（`src/features/docclean/`）
- 四角检测 `algo::detectCorners(src, {fast, sigma})`：fast=true 缩 480px 最近邻（快），false 缩 960px 平滑（准）；
  sigma 0.5–3.0 默认 1.8（对应参考软件 `ConersDetectSigma`）→ 检测前 boxBlur 半径 `clamp(sigma*2.5+0.5, 1, 9)`。
- **自动检测 vs 透视校正**（两个复选框，语义必须保持）：
  `自动检测` 只负责「找四角」（切图时检测并显示成橡皮筋，一键处理/批量时写入 `Item::quad`）；
  `透视校正` 负责「套用变形」。预览/单张/批量三处统一：`Item::quad` 优先 → 否则只有两者同时勾选才自动检测并校正。
- 漂白 3 种算法：`Realtime`(均值背景除法) / `Fast`(中值背景除法) / `Adaptive`(Sauvola)；
  2 种方式：`BlackWhite` / `Color`（按饱和度阈值保留红蓝笔与公章）。
  强度/深度有「小/中/大」三档预设按钮 30/60/90（对应 `BlockSetting`/`DepthSetting`）。
- 单张动作：`onProcessOne()` = 可选检测四角写 `Item::quad` → setStatus(1) → schedulePreview()
  → **仅当勾「处理后自动保存」才** saveItem()；`onSaveOne()` = 无条件 saveItem()。
  第二十二阶段定稿：保留两个按钮靠文案分工（用户明确选择，不要合并）。
  ⚠️ 已知不一致（未改）：`onSaveOne` 不检测四角。
- 卡片结构（第二十四阶段）：Tab1「调整矫正」= 图像调整(3) / 漂白(4) / 矫正与裁切(3)；
  Tab2「后处理与输出」= 图像后处理(4) / 输出规格 / 文件输出。全部并成 4 行，卡片约 152 逻辑像素。
  2026-10-08：删掉「输出规格」卡底那句「「按原图」保留原尺寸 / DPI / EXIF；A4、B5 规格化并居中。」，
  信息并入 `paper_` 的 tooltip（改成「按原图＝保留原尺寸 / DPI / EXIF；A4、B5＝按 DPI 规格化并居中」）。
  卡高 228 物理像素前后不变（本页行高由操作列 228 定）。
- 页面成员 `QList<QPushButton *> oneShotBtns_` 收集一键处理/保存/打印/**参数重置**，`setBatchUiRunning()` 统一
  `setEnabled(!running)`，各 slot 开头 `if (batchRunning_) return;` 双保险。
- **参数持久化**：`config/docclean.ini` 组 `"docclean"`。第三十三阶段改为 `ParamBinder`：构造函数末尾
  33 条 `binder_.bind(...)` + `bindPath("outDir")` + `bindValue("bgColor")`（`bgColor_` 无控件，读写走 lambda）。
  挂在 120ms 预览防抖上「改动停手即保存」，所以 `quality_` / `prefix_` / `suffix_` / `outFormat_`
  这几个原本不触发 `onParamChanged()` 的控件都补了连接。
  ⚠️ `loadSettings()` 里 `outDir` 必须**在 `applyState()` 之前**落地（否则防抖回调里的 save 会用空串清掉 ini）。
  输出目录属于「用户选的路径」→ 重置时保留。
- 出厂默认值对齐参考软件 `PictureCleaner.ini`（`F:\WinTools\T-图像处理\PictureCleaner-v1.1.5.0607-免费版\PictureCleaner\`）：
  按原图 / 不横向 / 不自动校正 / 快速检测 / σ=1.8 / 黑白方式 / 实时算法 / 强度 60 / 深度 60 / 各项后处理关闭 / DPI 300。
  **有意的偏差**：`autoDetect=true`（参考 `AutoDetectConers=False`，但参考的「一键」本来就会检测四角）、
  `autoSave=false`（参考 `AutoSave=True`，但我们有独立的「保存」按钮，默认自动落盘会与它重复）、
  `quality=92`（参考 50/75 偏低）、`suffix=_漂白`（参考 `new`，文案更清楚）。
- **两处 file-scope helper（第三十三阶段·续 3 抽取，匿名命名空间，`DocCleanPage.cpp` 顶部）**：
  · `applyItemEdits(src, rotate, inverted, crop, quad, p)` = 「旋转 → 反色 → 裁切 → 透视校正」链。
    `buildDisplay()` 传 `QPolygonF()`（不校正）、`buildBase()` 传 `it.quad`，批量 lambda 也调它 ——
    **必须 file-scope 是因为批量线程 lambda 不能捕获 `this`**（只能捕获快照值）。
  · `buildOutputPath(dir, srcPath, p, pngFormat, prefix, suffix)` = 输出文件名（含扩展名规则）。
    成员 `outputPath()` 与批量 lambda 共用。⚠️ 抽取时消掉一处语义分叉：批量原写 `!jpgOut`（=`index != 1`）、
    成员写 `== 0`，统一成 `bool pngFormat = outFormat_->currentIndex() == 0`（「保持原格式」都不进这里，故等价）。
  · 顺带删掉 `buildBase(it, withQuad)` 的**死参数** `withQuad`（`false` 从未被调用）。
- **输出目录回退**走 `ui::defaultOutputDir()`，子目录名 `漂白输出`（原先用 `QDir::homePath()` 且不带子目录名，已统一）。
- 操作区四个按钮补了显式 `setAccessibleName`（`开始处理`/`打印`/`保存`/`停止`）——
  `Theme::glyphButton/accentButton` 第三十三阶段已改为「用按钮文字当名字」，这几处属**冗余但有意保留**的自动化契约。
- **处理范围取消（2026-11-27 用户下达）**：本页不再有共享的「范围」下拉 —— `buildWorkArea()` 里
  `files_->setScopeSelectorVisible(false)`；`binder_.bind("scope", …)`、`range_` 别名、
  `scopeChanged` 提示联动、`setBusy()` 里的范围置灰、`refreshActionTips()` 全删。
  单张链路（实时预览 / 保存 / 打印）只作用于**工作区当前图**；`onBatchRun()` 恒 `collectWorkSet()`，
  只有点「批处理」才逐张处理并保存**图片列表全部**（默认写到各源图目录的 `漂白输出/`）。
  「参数重置」确认文案也不再提范围。`actiongate` 的 `docclean/batch-scope` 段冻隐藏控件 / 无 bind 键 /
  固定提示 / 3 张真实产出；`paramgate` 基线 bind 25→24、删除 `key scope`。
  （旧口径存档：2026-10-08 起范围下拉在左栏标题行，`onRun()` 曾 `scopeAll() ? onBatchRun() : onProcessOne()`。）


## 批量压缩与格式转换（`src/features/compress/`）
- 单 Tab「压缩设置」**4 张卡片**：**压缩参数**(格式/质量/预计)、
  **缩放**(缩放滑块 / 宽|高 两列 / 缩放算法)、
  **编码选项**(☐调色板量化+颜色数 / ☐WebP 无损)、
  **输出**(输出方式下拉 / 后缀 / 输出目录按钮 / 动态说明)。
  - 2026-10-08：删掉「编码选项」卡底那句「量化仅对 PNG 生效\n无损仅对 WebP 生效」——
    `quantize_` 的 tooltip 写着「仅输出格式为 PNG 时可用」、`lossless_` 的写着「仅输出格式为 WebP 时可用」，
    完全重复。卡高 192 物理像素前后不变（本页行高由操作列 192 定）。
  - ⚠️ **不能变 5 张卡**：卡宽 = 可用宽/卡数 → 5 张时每张只剩 ~179 逻辑像素，
    半栏掉到 ~73，而数字框「框体开销」实测 ~46 逻辑像素（QSS `padding:2px 8px` + 上下按钮 + 边框），
    连 1 位数都放不下。所以一路都是**合并**而非新增：先「输出文件」+「处理范围」并成「输出与范围」，
    2026-10-06 再把「输出尺寸」改名「缩放」、把「输出与范围」重构成「输出」，始终维持 4 张卡、卡宽 226 逻辑不变。
- 「☐调色板量化」仅 PNG 可用、「☐WebP 无损」仅 WebP 可用（`onFormatChanged` 里 setEnabled），tooltip 写前提。
- **缩放算法**（`core/image/Resample.h` 的 `algo::ScaleAlgo{Auto,Area,Bicubic,Lanczos,Nearest}`）：
  下拉条目顺序必须与枚举一致（不设 userData → `ParamBinder` 按下标存，键 `scaleAlgo`）；
  `Auto` = 缩小→Area、放大→Bicubic。改条目文案/顺序要同步改枚举与 ini 语义。
- **预览实时生效**：`onImageChanged` 缓存缩略图 `thumb_`；参数变（260ms 防抖）→ `compressForPreview`
  后台**真编码再解码**画到画布（有损块效应/量化色带只有走一遍编解码才看得见）。防抖一次同时驱动预计大小与预览。
- **「输出方式」三档互斥**（`algo::OutputMode{Overwrite=0, RenameInPlace=1, PickDir=2}`，取代旧的
  `bool overwriteSource` 复选框 —— 那个复选框本来就只是三档里的一档）：
  | 档 | 写到哪里 | 界面联动 |
  |---|---|---|
  | `Overwrite` 覆盖原图片 | 源文件本身（不可撤销） | 格式/后缀/目录 **全禁用**，强制保持原格式 |
  | `RenameInPlace` 原路径重命名（**出厂默认**） | 源文件同目录，名字 = 原名 + 后缀 | 后缀可用，目录按钮禁用（显示「源目录」） |
  | `PickDir` 指定路径 | 用户选的目录（未选回退「源目录/压缩输出」） | 全可用 |
  - `overwritesSource(m)` 是「这是不是破坏性操作」的**唯一答案**，`imtool_algo` 与 UI 层共用
    （`onRun` 的确认框、强制原格式、`finishBatch` 的重读预览都靠它，别再各自写 `== Overwrite`）。
  - 下拉**不设 userData** → `ParamBinder` 按下标存（键 `outputMode`），**枚举值必须等于下拉下标**。
  - 卡内最后一行是**动态提示** `outputHint_`（`objectName "Hint"` + `setWordWrap(true)` + `card->addWidget()`），
    随档位改文案，且**用具体文件名而不是抽象描述**（后缀是用户可改的 → 用他当前填的那个拼示例）：
    覆盖→「直接写回源文件，不可撤销」/ 重命名→「写在源图旁：a.jpg → a_min.jpg」（空后缀时换成危险提示）/
    指定→「写到上面选的目录，原图不动」。⚠️ `suffix_->textChanged` 里必须同时刷它（示例里含后缀）。
  - `outputDir()` 按档返回：非 `PickDir` 一律 = 当前图所在目录（批量时用它做基准），`PickDir` 才走
    `ui::defaultOutputDir(outDir_, curPath_, "压缩输出")`。⚠️ **`compressFile(srcPath, outDir, params)` 的
    `outDir` 参数同样只在 `PickDir` 档生效**（`RenameInPlace` 内部改用 `QFileInfo(srcPath).absolutePath()`，
    `Overwrite` 直接用 `srcPath`）—— 调用方想「就写到这个目录」**必须显式把 `params.outputMode` 设成 `PickDir`**。
    ⚠️ 踩过：`tools/coretest.cpp` 那处调用传了 `outDir + "/压缩输出"` 但用的是**默认参数**（默认档 = RenameInPlace），
    结果静默往**厂商原素材目录** `F:\WinTools\...\测试图\` 写了 3 个 `*_webp.webp`；失败时 `QSaveFile::open`
    报「无法写入输出文件」且 `res.outPath` 被**清空**，日志里只剩空路径，根本看不出它想往 F: 盘写。
    → 给已有参数加「某种模式下我会忽略你」的语义时**必须 grep 所有调用点**，默认值最危险。
  - ⚠️ **产物回收（`collectWorkSet`）按档分别处理，写错会清空整个工作集**：
    `PickDir` → 排除**输出目录**（沿用老做法）；`RenameInPlace` → 输出目录**就是源目录**，
    用「排除输出目录」会把所有源图一起排掉 → 改成**按后缀识别产物**（`completeBaseName().endsWith(suffix)` 的跳过）。
    **非递归也要拦**：否则每跑一次就多一层（`a.jpg → a_min.jpg → a_min_min.jpg`）。
    ⚠️ 遗留边界：切档位后上一档留在源目录的 `_min` 产物会被当普通输入再压一遍（`PickDir` 下出现 `_min_min`），
    这是「模式互不知情」的必然结果，不是 bug；真要治得靠产物登记表，目前不做。
  - 落盘一律 `QSaveFile`（原子写，中途失败不会留下半张图）；`Overwrite` 批量前弹确认框（标题「确认覆盖源文件」，
    自动化靠这个标题找 HWND）；完成后 `onImageChanged(curPath_)` 重读预览。
  - ⚠️ `onFormatChanged` 要同时刷 4 件事：`setEnabled` 那一串 + `refreshOutDirButton()` + `updateOutputHint()`；
    输出方式下拉的 `currentIndexChanged` 直接转调 `onFormatChanged(format_->currentIndex())`（复用同一条刷新链）。
- **并行批处理**：`QtConcurrent::mapped` + `QSharedPointer<QSemaphore>(kMaxParallel=4)` 限流
  （图片编码 CPU + 内存双密集，4000×3000 解码后约 48MB，不能按核数全开）；
  `QFutureWatcher::resultReadyAt` **逐张回填**结果行；`finished` → 汇总节省比例 + 耗时 + 跳过张数。
- **结果列表**：`setSortingEnabled(true)`（填充期间关闭，避免每插一行重排）；数字列排序靠
  `ResultItem::operator<` 读 `Qt::UserRole` 里的原始数值（默认字符串排序会把 "1.2 MB" 排在 "900 KB" 前）。
  右键菜单 = 打开 / 在资源管理器定位 / 复制输出路径；双击 = 定位（`explorer.exe /select,<path>` 必须连写）。
- **「缩放」卡 = 一行「缩放」滑块（20~200%）+ 一行「宽 | 高」两列 + 一行「缩放算法」，三者联动**
  （2026-10-06 取代原「限制长边」；同日先从「压缩参数」独立成卡、卡名「输出尺寸」，再改名「缩放」）。
  ⚠️ 改名只动 `addCard(tr("缩放"))` 一处，但 `_dump.ps1` 的 `cards:` 行、`_outmode.ps1` 之类的
  按名定位脚本、以及用户报障时说的卡名都会跟着变，改名前先 grep 一遍「输出尺寸」。
  - `algo::SizeMode{None,Percent,Width,Height}` 记「**最后一次操作的是哪个控件**」→ 三种语义互斥：
    拖滑块 = `Percent`（**每张图各自**缩到该百分比，保留各图原有尺寸差异）；填宽 = `Width`、
    填高 = `Height`（**所有图统一**到该尺寸，另一边按各图自身比例算）。都允许放大。
  - `resizeForOutput()` 在 `prepareForFormat` **最开头**应用（必须排在格式预处理之前，
    否则先量化再缩放会把色带插值糊掉）；预览 / 预计 / 输出共用同一路径。
    缩放走 `algo::resampleImage()`（`core/image/Resample.cpp`），核由 `params.scaleAlgo` 选 ——
    **不要再写回 `QImage::scaled(..., SmoothTransformation)`**（那样「缩放算法」下拉就失效了）。
  - 换算基准 `baseW_/baseH_` = `QImageReader(path).size()` 读**文件头**（不解码，快）——
    ⚠️ **不能用 `thumb_`**（那是 ≤1400 的预览缩略图，小图还会被放大，见下条）。
  - 联动用 `syncingSize_` + `QSignalBlocker` 防死循环；`setKeyboardTracking(false)` 防逐字符抖动；
    回调里判 `binder_.isLoading()`。
  - ⚠️ **没选图时不派生也不清零**（`updateSizeFieldsFromMode` 直接 return）：清零会把 ini 里
    「统一宽度 1920」这种设定清掉，下次启动就丢；只记 `sizeMode_`，等选了图再派生。
  - `sizeMode` 没有对应控件 → `binder_.bindValue("sizeMode", …)`（进出 defaults、被重置）。
  - ⚠️ **宽/高的数字框必须是「可伸缩裸 QSpinBox + stretch」，不能用 `ParamCard::makeSpin`**：
    半栏只有 ~97 逻辑像素，`makeSpin`（`hugSpin` 定宽，按 30000 五个字 + `kSpinChrome`）会顶破半栏，
    父容器 `RowHalf` 把它裁掉（实测右侧的 `px` 后缀只剩半个 `p`）；`attachUnitSuffix` 更狠 ——
    它按 `sizeHint` 抬下限（裸 QSpinBox 实测 ~125），也会顶破。
    与超分页「切片 / 重叠」同一做法（`SuperResPage::buildParamPages` 的 `putSpin`）。
  - ⚠️ **行名用「宽」「高」而不是「宽度」「高度」**：半栏 97 里，两字名占 24，留给数字框 ~69，
    减去「框体开销」（上下按钮+边框+内边距）~42 只剩 ~27 → 只放得下 4 位数，上限 30000 的末位被裁。
    缩成一字后数字框拿到 ~81，6 位数也放得下。单位 px 写在 tooltip 里（半栏塞不下框内单位）。
  - ⚠️ **0 要显示成「—」**：`setSpecialValueText(tr("—"))`。`outWidth/outHeight == 0` 的语义是
    「未设置（按比例，不改尺寸）」，直接显示「宽 0」看着像坏值（用户截图反馈过）。
    `setSpecialValueText` 只在 value == minimum 时换文案，不影响输入 —— 但**必须用真键盘验一遍**
    （填 512 显示 512、填 0 又变回「—」），`ValuePattern.SetValue` 走不到逐键校验那条路。
- **工作集 = 左侧「照片列表」里的全部图片，不递归子目录**（`files_->currentImages()`）。
  ⚠️ 2026-10-08 起语义变了：从前是「目录树当前目录下的图片」（目录是任务边界），
  换成 `ImageListPanel` 后**列表本身**就是任务边界 —— 加进来几张就处理几张，
  `currentFolder()` 只剩「选中项所在目录」的意思。`algo::findImages()` 现在有调用方了
  （「添加文件夹里的照片」用它扫一层，**不递归**）。
  ⚠️ 2026-10-08 又加了一层：**列表本身还要被「范围」下拉再筛一次** ——
  `scopeAll()` 为假时工作集退化成 `{files_->currentImage()}` 这一张（且**不做产物后缀过滤**：
  用户自己点的那张，哪怕它就是上一轮的产物也该照压）。主操作提示由 `refreshRunTip()` 现算，
  构造函数里 `bind("scope", …)` 必须在 `captureDefaults()` 之前、`buildWorkArea()` 之后。
  实测：列表全部 → 3 张全出；当前图片 → 只出 1 张。
  2026-10-06 删掉了「包含子目录」开关（连同 `recursive_` / `skipExisting_` 两个成员、`CompressResult::skipped`、
  `compressOne()` 这个只为了「跳过已存在」而存在的包装，以及 CompressPage 里已无用的 `FileScan.h` include）。
  - ⚠️ 不能改用「排除输出目录」做产物去重：「原路径重命名」的输出目录**就是源目录本身**，
    排除它等于把整个工作集清空。产物识别只能**按后缀**（`completeBaseName().endsWith(suffix)`）。
  - 移除「跳过已存在」后，**产物一律重新编码**（重跑就是重压一遍，符合「按了就开始压」的直觉）。
- **空后缀是个数据安全口子**：`原路径重命名` + 空后缀 + 保持原格式 → `outputPathFor()` 返回的路径
  **与源文件完全相同**（`a.jpg → a.jpg`），等于绕过「覆盖原图片」那个确认框直接毁原图。
  两道防线：①`updateOutputHint()` 在该组合下把说明换成「后缀为空 → 会覆盖源文件」；
  ②`onRun()` 里直接拦下并弹「后缀不能为空」提示框（**不是**静默改成默认后缀 —— 静默改参数更糟）。
- **参数持久化**（`config/compress.ini`，组名 `"compress"`）：
  - **不要只在析构里保存** —— 进程被强杀/崩溃时析构不执行，参数全丢。改为挂在 260ms 防抖上「改动停手即保存」；
    `setOutDir()` 单独触发一次保存（开关类参数已全部走 `bind()`，不再需要各自补连接）。
  - ⚠️ **`loadSettings()` 期间必须屏蔽 `saveSettings()`**（第三十三阶段起由 `ParamBinder` 的 LoadingGuard 负责）：
    `setChecked` 会触发 `toggled` → 保存，而那一刻后面的项还没读出来 → 会把刚读到的值用旧值覆盖掉。
    踩过：`recursive` 被写成 `false`，重启后永远恢复不出来（该开关已删，但这条教训对任何新开关都成立）。
  - 出厂默认值走 `binder_.captureDefaults()` 快照（`binder_.apply()` 套用），`binder_.load()` 的缺省回退与「参数重置」共用。
- **底部「信息条 + 汇总」是同一行**（`buildWorkArea()` 末尾）：`canvasBar_`（`CanvasInfoBar`，左）
  与 `totalLabel_`（`#Hint`，右）放进同一个 `QHBoxLayout`，**canvasBar_ 吃 stretch**（文件名很长时
  先压缩它，右侧汇总始终贴右）。演进：原来是**上下两行** —— canvasBar_ 独占一行（左对齐）+
  footer 里 totalLabel_ 又一行（右对齐）；空态时两条都在说「去左边选目录」却错位成两行
  （用户反馈「不在同一行」）→ 2026-10-06 合并成一行，顺带把空清单文案从
  「清单是空的 · 在左侧选一个放图片的目录」缩成「清单为空」去重（引导语由同行左侧的 canvasBar_ 承担）。
  ⚠️ 另两个模块（docclean / mosaic）的 `canvasBar_` 后面**直接结束、没有这一行汇总**，别照着加。
- **画布信息条文案 = 文件名 + 原图尺寸 +（预览时）输出尺寸**：`face_test.jpg  512 × 512 px · 压缩预览 256 × 256 px`。
  ⚠️ 尺寸取 `baseW_/baseH_`（文件头），**不能取 `thumb_`** —— `loadThumbnail` 以前会把小图放大，
  512×512 的图显示成 1400×1400（见 `MEMORY.md`「图片 IO」）。


## 马赛克拼图（`src/features/mosaic/`，第二十八阶段）
参考软件 = **AndreaMosaic** 的中文封装（`图片以马赛克拼图生成.exe`，窗口标题就是 AndreaMosaic）。
配置文件 `AndreaMosaicSettings12x9.txt` 的默认值：`MosaicSizeWidth=42 / Height=29 cm`、`ResolutionSize=300`、
`TileSize=40 tilesxrow`、`MultiSize2=0`、`MultiSize4=0`、`TileDuplication=0`、`DuplicateSpacing=3`、
`Pattern=Landscape`、`ColorChange=30`、`TileVariants=103`、`IntegralTiles=1`、`BorderSizeWidth=0`。
界面分区（`docs/_ref.png`）：马赛克源图(＋/－/下拉/缩略图) / 尺寸参数 / 镶元参数 / 变形方式 /
载入·保存设置 / 马赛克图信息(两列六行) / 状态。
⚠️ **别想从这个 exe 里抠参数**：它是**自解压封装包**（内含 4 个变体 exe：
`AndreaMosaic.exe` 4:3 / `AndreaMosaicCinescope.exe` 16:9 / `AndreaMosaicDSLR.exe` 3:2 /
`AndreaMosaicSquare.exe` 1:1），而且 **UPX 压缩 + `requireAdministrator`** ——
扫字符串扫不到（`upx -d` 解包后也只有变体名和手册 PDF，全是 LZMA）；
`subprocess.Popen` 报 `[WinError 740]`；UIA 看不到它的窗口；鼠标点击注入也进不去（会话隔离）。
**权威参数来源 = 官方手册 PDF**：`docs/_am/manual.pdf` → `docs/_am/_pdftext.py`（纯标准库解析器）
→ `docs/_am/manual.txt`（110,731 字符）。这三个文件保留，其余解包产物已清理。
另有一份 1:1 参数模板：`%APPDATA%/AndreaMosaic/AndreaMosaic Standard/AndreaMosaicSettings12x9.txt`（64 键）。

### 算法（`Mosaic.h/.cpp`）
- 画布 = 纸张(cm)/2.54 × DPI，**截断**不四舍五入（42×29 @300PPI 正好 4960×3425，与参考软件一致）。
- **画布按源图宽高比等比装入纸张上限**（`MosaicParams::sourceAspect`，0 = 铺满拉伸）。
  参考软件把纸张尺寸叫「上限尺寸」而不是「画布尺寸」，就是这个意思。
- 镶元宽 = 画布宽 / 每行块数，高 = 宽 / 样式宽高比（横版 4:3 / 竖版 3:4 / 正方形 1:1）；行数 = 画布高 / 镶元高。
  - ⚠️ **横版 / 竖版 / 混合 / 混合2 都走同一套「横向条带」模型**（第四十三阶段按原版白图逐缝重做，
    2026-10-10 又用原版 **MaskFile** 逐块钉死，见下面「★ 带式格点」段）。
    竖版 = 基准矩形**真 90° 转置**：格宽 = `th`、带高 = `tw`（**取整后的镶元像素尺寸**，
    不是实数 `tw/A`），列数 ≈ 横版的 A 倍。
    以前写成「格宽 tw、格高 tw·A」（4:3 → 17×22.7），列数、块形、块数比三样都不对；
    后来写成「实数 `tw/A` + 把画布均分」也不对（每块宽度变实数 78.6，原版是 79，62 列累积差 24 px）。
    - 朝向判据 = **`patternUsesPortraitGrid(p)`**（`Mosaic.cpp` 匿名命名空间）：
      竖版族恒真；横版族恒假；**花式「1横M竖」、混合/混合2「1横M竖」原版也整幅转 90°**。
      ⚠️ 平手（N == M）两族**判得不一样**（实测）：花式 `{1,1}` 算**横版节距**（`c.second > c.first`）、
      混合 `{1,1}` 算**竖版节距**（`c.second >= c.first`）。别「统一」这两条。
      **`algo::cellIsPortrait()` / `baseCellIsPortrait()` 和 `algo::patternRowSpan()` 已外壳化删除**；
      `PatternDef::rowSpan` 的含义见下条。
    - 「（N行）」= **错缝循环长度**，不是一格叠 N 块：0 号带与画布左边缘对齐，第 r 条带格线
      **右移** `(r mod N)·cw/N`（`bandShift()` 换算成「左移 cw − d」）。实测首缝横版
      2行 17/8.4、3行 17/5.6/11.2、5行 17/3.4/6.7/10.1/13.4，竖版同口径。
      ⚠️ 这套相位跟混合2 的「奇数号带左移半格」差一个带号，两条都是量出来的，**别互相统一**。
    - 带一律**从画布顶部按整数带高累加**，**末带裁到画布下边缘**（`while (y < H)`）：
      横版 / 竖版族画布本来就是 `floor(上限/节距)·节距`，一定是带高的整数倍 ⇒ 累加 ≡ 均分，
      一条规则覆盖全族。⚠️ **末带哪怕只剩 2 px 也要留**（原版 MaskFile 实证：混合（1横1.3竖）
      @4654×3346 的第 9 条带就是 2 px 高）—— 早先「残带丢掉、余量摊给前一条」是错的。
    - 带内格线也**按整数格宽从 0 累加**（`bandCells()`），**末块裁到画布右边缘**：
      横版带排 `ceil(W/tw)` 列、竖版带排 `ceil(W/th)` 列（4876/79 = 61.7 → **62** 列，最后一列裁小）。
    - `planCellList` 与 `mosaicInfo` 两处**必须同步改**，否则信息面板与实际排布对不上。
  - ⚠️ **`pattern_` 下拉的 userData 是「原版下拉里的下标」，不是 `MosaicPattern` 枚举值**
    （第三十六阶段修）。`allPatterns()` 的顺序是原版下拉顺序（横版/横版2行/竖版/竖版2行/花式…），
    枚举值却是另一套顺序 —— 第 2 项是 `Portrait`(4)，而 `MosaicPattern(2)` 是 `Landscape3`。
    取值一律走 `algo::patternAt(下标)`，别写 `MosaicPattern(下标)`。
    踩过：下拉选「竖版」而信息面板显示「横版（3行）」。ini / 预设文件里存的都是这个下标（无需迁移）。
- ⚠️ **花式/混合的「N横 M竖」是「块数比例」，不是镶元形状**（第三十七阶段修）。
  `patternBaseAspect()` **一律返回 `tileAspectValue(p.tileAspect)`**（横版 4:3 / 3:2 / 16:9 / 1:1），
  **不许**对 kind 3/4/5 返回 `patternAspect`。踩过：把「3横1竖」的 `3.0` 当成镶元宽高比 →
  镶元被算成 145×48 的 3:1 长条、列数腰斩到 34、带高 437，预览上的格子又稀又怪，跟参考软件完全对不上。
  参考软件实测：花式（3横1竖）+ 4:3 镶元 = **96×72 与 72×96 两种朝向**，横竖列宽 96 / 72；
  它的「51 × 38」也是按 4:3 算出来的。修后本项目 = 镶元 **95×71**、样式 **52×39**（参考 96×72 / 51×38）。
- **花式（kind 3）= 参考软件同款的「45° 斜排」，两层整数格点（第四十二阶段定案：7 个样式全走斜排）**
  - 单位格：`U = tw/pu`、`V = th/qu`，`(pu,qu)` 就是镶元宽高比（4:3→4×3、3:2→3×2、16:9→16×9、1:1→1×1）。
    **横版块 = pu×qu 格 = tw×th**、**竖版块 = qu×pu 格** —— 4:3 时两者面积相同 ⇒ 「N横 M竖」就是块数比 N:M。
  - 格点（`planCellList()` kind==3，`buildMosaic` 与叠加层共用一套）。**当前定案 = 「残差」表述**
    （2026-10-10 用原版 MaskFile 逐块验证，100 块档 5 张掩码**缺 0 多 0**）：
    格点写成 `r = (c1 + march·c2) mod Px`，`march = N·pu + qu`、`Px = qu·pu·(N+1)`；
    非转置（N横1竖）`c1 = x, c2 = y`，横版块 `r ∈ {k·pu}`、竖版块 `r == Px − qu`；
    转置（1横M竖）`c1 = y, c2 = x`，横版块 `r == 0`、竖版块 `r ∈ {qu + k·pu}`。
    ⚠️⚠️ **锚点在画布原点，不是画布中心** —— 早先按「中心方框起排」写，相位整整差了 qu/2 格，
    预览格和成品完全对不上（**这才是用户说的「预览格不一样」的真凶**）。
    ⚠️⚠️ 保留判据在**花式坐标**里、两边**不对称**：`c1 + d1 > 0 && c1 <= e1`（**含**右/下端点）
    且 `c2 + d2 > 0 && c2 < e2`（**不含**）；`e1/e2` = 画布在该方向上的**单位格数**。
    端点那一列只露 1~2 px，但原版确实把它们算作镶元（p5 少了它们只有 104 块，面板写 107）。
    - ⚠️ 端点块在**我们的格点里宽度会退化成 0**（`sx·Ux` 正好 = W）—— 夹到 `W` 而不是 `W−1`，
      块**仍在清单里**（块数不变）但不覆盖任何像素 ⇒ 既不交叠也不漏铺。
      早先夹 `W−1` 会硬造 1 px 碎块压在左邻身上，`coretest`「严丝合缝」交叠从 0 涨到 **250**。
    - 旧表述（`α = −march·r + Px·m` 那套 + `aOrg/bOrg` 中心起排）**已废**，别再照着改。
    ⚠️ 竖版**不是** `α = (Px−qu) + qu·a, β = qu·a + Py·b` —— 那条对角线格点只在 N == qu 时与真实格点重合，
    N=1/2/5 会同时漏铺 + 交叠（第四十一阶段的坑）。
    实测 `griddump <i>`（4:3）：4→0.995、5→1.994、6→3.017、7→0.499、8→0.332、25→4.975、26→0.199，
    七个样式一律 `holes = 0`、`overlap = 0`、内部非整块 0、`center cell … OK`。
  - **斜排对任意 N:M 都闭合，但对镶元宽高比挑：必须 `pu == qu + 1`**（4:3、3:2）。理由：某条 β 行里
    横版块留出的槽位集合 `R = {march·j − qu | j=1..qu} ∪ {qu·march − qu + qu·t | t=0..pu−qu}`，`|R| = pu`；
    一块竖版跨 pu 行、每下一行槽位左移 march 格 ⇒ 竖版走的必须是 R 内**公差 march 的等差路链**，
    这种链只在 `pu == qu + 1`（R 末段退化成一个 qu 宽槽）时存在 —— 16:9（16×9）穷举 R 无路链。
    16:9、1:1 ⇒ 退回「竖版竖直条带 + 横版铺砖」兜底（零缝零交叠，但块数比会偏离 N:M）。
    判据已封装成 `algo::parquetUsesDiagonal(pattern, aspect)`，块数比核对用 `parquetGroupCounts()`。
  - 「1横M竖」= 同一套格点沿对角线**镜像**（α↔β，U 仍配 x、V 仍配 y）；镜像后**朝向标记要翻转**
    （形状映射自动反了，忘了翻就是 1381 块「内部其他形状」误报踩过）。
  - ⚠️ **别再写「斜排必然带 1u 缝、要靠 3b 补平」**：那是早期按「行带 + 贪心顶高」建模的产物。
    原版实测零缝（`docs/_ref3.py`/`_ref4.py` 逐像素量：竖版 pitch ≈58.7px、每下一带左移 15 格），
    `buildMosaic` 末尾的「缺口补平」段已删除，coretest 用「漏铺 == 0」把这条钉住。
  - 参考软件量测依据（4:3）：行高分布 72(主)/96、列宽分布 96(主)/72 = 4u×3u 与 3u×4u 两种块；
    H:V 块数比 3.06~3.13（`docs/_tiles2.py` / `_ratio.py` / `_refmodel.py`）。
    竖版格点逐格量过 1横1竖 = (21,0)+Z(−7,1)+Z(24,0)、2横1竖 = (33,0)+Z(−11,1)+Z(36,0)、
    3横1竖 = (45,0)+Z(−15,1)+Z(48,0) —— 全是 `(Px−qu) − march·k` 这一条；
    1横2竖 与原版线框图（`docs/RW_7.png`）同为「两竖成列 + 单横」斜行（白图对照渲染是临时产物，已清理）。
    ⚠️ 上面这两条是**早期白图/预览尺度**的量测，已被 MaskFile 的「残差」表述取代（见上面 ★ 段），
    留着只当背景。
- ⚠️ **别回退的三版废模型**（记在 `docs/_sky.py` mode A/B）：随机累加器+贪心最低列（2.64:1，竖块自发连成列）、
  赤字计数器（1.82:1）、逐列独立随机相位（横缝 1503 个不同 y，叠加层糊成乱网）。
  共同毛病：把「行带」当成铺砌单位 —— 真正的单位是上面那两层整数格点。
- **混合（kind 4）= 横向条带按 `k 横 : m 竖` 循环**（`mixedBandCycle()`，从画布**顶部**起、
  一条横版带打头，**不是**中心起排也**不是**逐列交替），带序实测：1.5→2:1、2.3→3:1、3.8→5:1、
  6.0→8:1、1.3→1:1、2.7→1:2、4.0→1:3、6.7→1:5 ⇒ **块数比 = k : m·A**（「1.5横 1竖」实测 1.50）。
  **混合2（kind 5）与它只差一条：奇数号带整体左移半格**（两端各出一块半宽镶元）。
  两种带各自与画布左右边缘对齐（混合无相位、混合2 按带号奇偶）。
- ★ **画布口径 + 带式格点（2026-10-10 用原版 MaskFile 定案，权威证据）**
  - **画布 = `floor(上限/列节距)·列节距 × floor(上限/行节距)·行节距`**，节距按朝向选：
    横版节距 `(tw, th)` → 4876×3397 = 46·106 × 43·79；竖版节距 `(th, tw)` → 4898×3392 = 62·79 × 32·106
    （A3 42×29cm @300ppi）。朝向判据见上面 `patternUsesPortraitGrid()`。
    **31 个样式 × 2 尺度全部命中**，对表脚本 `docs/_amgrid/_verify32.py`（按**样式名**配对 ——
    原版下拉是 32 项 = 31 样式 + **第 21 项是分隔线**，下标 22..31 对应我们 21..30，按下标对会错位）。
    `coretest` 已把「画布口径对表参考软件（31 样式 × 2 尺度）」钉成硬断言。
  - ★★ **MaskFile = 全分辨率真值**：原版设置 `CreateMaskFile = 1` 会额外吐
    `<名> MaskFile.bmp` —— **图案本身**，每块镶元一个**唯一颜色** ⇒ 颜色数 == 块数，
    bbox 就是每块的真实像素矩形。采集脚本 `docs/_amgrid/_amgen.ps1`；
    对表脚本 `_final2.py`（花式逐块）/ `_mixrects.py`（混合、横竖版**逐块像素矩形**）/
    `_mixcmp.py`（带级）/ `_overlay_cmp.py` + `_rectcmp.py`（**带容差的**边界/矩形比对，见下）/
    `_sizehist.py`·`_edgeprobe.py`·`_rowprobe.py`（结构探针）。
  - ★★★ **比对必须带容差**（2026-10-10）：原版按整数镶元尺寸累加、我们按 `round(单位坐标×U)`，
    **逐块都漂 1~3 px**（远角累积到 **5 px**）⇒ 精确逐像素/精确元组比会把**每一块都判成不同**
    （花式 p4 假阳性「只原版 90% / 只我们 89%」）。正确口径 = `_overlay_cmp.py … [tol]`
    （边界像素 ±tol 覆盖）与 `_rectcmp.py … [tol]`（矩形贪心配对）。实测：
    **混合 / 混合2 / 横版 / 竖版 tol=3 → 真缺 0、真多 0**；**花式 tol=6 → 配对 104/106**
    （剩 2 个是端点碎块 `x=4776 w=4`）。⚠️ 比对前必须**排除画布外框** `x=0` 列 / `y=0` 行
    （我们一定画、原版没有「换色」）—— 排除前恒定 +7984 px 假阳性。
  - ★★ **面板口径 = 渲染外接矩形**（2026-10-10 用面板实测值钉死）：原版「马赛克图信息」报的
    「N横+M竖」是**块的摆放矩形宽≥高记横**，不是样式朝向 —— 错缝行首块只有 `cw/N` 宽
    （478/3 = 159 < 358）就被记成「竖」，所以「横版（3行）」是 `84横+12竖` 而**不是** 96横。
    原版下拉 22..25（⇒ 我们 21..24）实测 / 我们模型（5000 像素 + 100 块，镶元 478×358）：
    | 样式 | 原版画布 | 原版块数 | 原版横/竖 | 我们 |
    |---|---|---|---|---|
    | 横版（3行）| 4780×3222 | 96 | 84横+12竖 | 96 块 84横+12竖 ✓ |
    | 横版（5行）| 4780×3222 | 97 | 86横+11竖 | 97 块 86横+11竖 ✓ |
    | 竖版（3行）| 4654×3346 | 95 | 0横+95竖 | 95 块 0横+95竖 ✓ |
    | 竖版（5行）| 4654×3346 | 96 | 0横+96竖 | 96 块 0横+96竖 ✓ |
    **四个数全中**，`coretest` 已钉成「横版/竖版（N行）面板口径对表参考软件（4 个样式）」硬断言
    —— 它顺带把**错缝相位**钉死（相位错，宽<高的块数不会是 12/11）。
  - ⚠️ **已知残留（别重复调查）**：原版格点按**整数镶元尺寸累加**，我们按
    `round(单位坐标 × U)` 换算 ⇒ 全分辨率下漂 1~5 px。表现两处：
    ① 右/下端点块原版留 1~4 px、我们退化成 0 px（仍计数、不画）；
    ② 2000 块 / A3 档画布**最底一像素行**原版还有 3 块 1 px 高的碎块 ⇒ 面板块数
    **2054 vs 原版 2057**（差 0.15%，预览尺度 0.7 px，肉眼不可见；100 块档没有这个差）。
    ⚠️ 试过把判据改成 `c2 <= e2`（保留整条端点行）会多 12 块 —— **不是规则问题，是漂移，别改判据**。
- **`mosaicInfo()` 的块数一律「直接数一遍 `planCellList()` 结果」**（所有样式，不只花式），
  不能用 `cols × rows`：花式有收边碎块、错缝带每带多一块裁边镶元（改之前面板写
  「34 × 58 = 1972 块」、实际只排出 204 块）。每行上千块（`cols×rows > 300000`）时退回解析式，
  免得在界面线程上为报个数而建上百万个格子。
- **信息面板「镶元样式」一行，花式要报实际块数**（`algo::patternIsParquet()` 判分支）：
  写成 `花式（3横1竖）· 2465 块`，不写 `52 × 39 = 2028 块` —— 否则跟下一行「镶元合计 2465」对不上。
  参考软件那行写「51 × 38 = 1996 块」，1996 也是它的**实际**块数（51×38 只有 1938，它自己也对不上，但两个数一致）。
- ½ 镶元 = 格子横向对半切 2 块；¼ 镶元 = 2×2 切 4 块；按百分比随机挑格子（`QRandomGenerator(seed)` 可复现）。
- 复用次数 / 复用间距：限制同一素材的使用次数与邻域重复；约束太紧时逐级放宽（先放弃间距，再放弃次数）。
- 颜色修改 %：把整块镶元按「目标格平均色 − 素材平均色」× 比例平移，缩略图尺度下更还原源图。
- 变形 = D4 群 8 元素：0..3 原图/旋90/旋180/旋270，4..7 各再叠一次水平镜像（6 == 垂直翻转）。
  **特征提取与绘制必须用同一个 `QTransform`**（`mosaicVariantTransform`），否则朝向不一致。
- 匹配：平均色粗筛前 32 张 → 8×8×3 特征精排；源图缩到 ≤2400（`kMaxWorkEdge`）再逐格采样。
- `MosaicLibrary::loadFromFolder`：`QtConcurrent::mapped` **并行**解码 + 预处理，用 `loadImageScaled`
  （解码器缩放）直接缩到镶元尺寸并丢弃原图。73 张 ≈ 0.9s。
- **`tilePixelSizeLimit()`**（按纸张上限算镶元尺寸）才是素材库的载入尺寸 ——
  否则换一张方向不同的源图就会把上千张素材重载一遍。
- **`buildMosaic` 的几何必须由 `params.tilePixelSize()` 推导，不能用 `lib.tileSize()`** ——
  界面生成缩略预览时只缩纸张、不重载库，用库里的尺寸算行数会让格子宽高比整个错掉（画出来是压扁的）。

### 界面（`MosaicPage.h/.cpp`，**3 Tab**，第三十四阶段合并定稿）
Tab 与卡片分配（**一个 Tab 最多 3 张卡片** —— `ParamTabs` 里一页内所有卡片同处**一个水平布局**，
一行排开、等高；想放第 4 张必须先合并卡片，否则每张只剩 ~230px 会裁字）：
- **画布与镶元**（生成前必碰）：画布尺寸 / 镶元与细分 / 素材与预设
- **匹配与颜色**（原「匹配与变形」+「颜色与边框」两页合并）：变形方式 / 匹配与优先级 / 颜色与边框
- **输出与高级**（原「输出」+「高级」两页合并）：附加产物 / 性能 / 输出位置与格式
  （2026-10-07 用户要求两次调整：①「素材与预设」进 Tab1 —— 素材是镶元的取用来源，
  「输出位置与格式」回 Tab3；②**「输出位置与格式」固定排所在 Tab 的最后一列** ——
  这是用户定下的通用规则「写盘/收尾类卡片永远放每页最右」，已抄进 MEMORY.md「布局骨架」）
- 「变形方式」的 6 个朝向开关（原始 / 镜像 / 垂直翻转 // 旋转 90 / 180 / 270）排成
  **三列等分**（`addEvenLabeledRow` 两次、名称传空串），按「不旋转 / 旋转」语义分两行。
  ⚠️ 三列列宽实测 ~130 物理像素，而「旋转 180 / 270 度」的 sizeHint 已到 130~132 —— **余量为 0，
  文案再加一个字就会被静默裁掉**（`docs/_dump.ps1` 量过：90 度 121、180 度 132、270 度 130）。
- **蒙板模式（尺寸单位 = 蒙板文件）下的启用矩阵**（`syncEnabledState()` 一处收口）：
  **保持可用** = 规格、尺寸单位（这两条是切回非蒙板模式的出路）、蒙板图按钮、复用次数/间距；
  **置灰** = 宽 / 高 / 分辨率（`!maskMode`）、镶元尺寸单位 / 数值 / 样式 / 宽高比 / ½ / ¼（`!maskMode`）。
  ⚠️ 曾把「规格」写成 `setEnabled(!maskMode)` → 选了蒙板文件就锁死，切不回去（2026-10-07 BUG）。
  「画布尺寸」卡的底部提示也随模式换口径：蒙板下显示「成品尺寸 = 蒙板图尺寸（按源图比例裁剪）」，
  否则「输出像素 = 宽高 × 分辨率」（`canvasHint_`，`ParamCard::addHint` 现在返回 QLabel*）。
- 操作区：**生成马赛克**(强调色) / 保存结果 / 间隔 / 打开输出目录 / 参数重置。
- 工作区：左 `ImageListPanel`（选源图）+ 中画布 + 富文本两列「马赛克图信息」表 + `CanvasInfoBar` + `CanvasPane`（含标题行进度条）。

⚠️ **2 卡页 → 3 卡页会让半栏从 214 掉到 ~138，所有并排行都要重算**（第三十四阶段踩过）：
「文件名 + 保存一个新的马赛克图」需 174 → 并排必被 `QComboBox` **静默**裁字（不报错、不加省略号）；
「避免连续」+ 档位下拉需 148 → 在三组等分行里溢出卡片外、下拉箭头被切掉（定宽控件超份额只溢出不缩）。
合并/搬卡片后必须逐行复核，判据是 `docs/_dump.ps1` 的 `x + w` 有没有超出卡片内右边（= 卡 x + 417）。
⚠️ 同一次也踩到「**空表上调 `hugContents`**」：`preset_` 的条目是运行时 `refreshPresets()` 才加的，
空表算出的宽度只够画空框 → 「（选择预设）」最后一个「）」被静默裁掉。修法是建完再 `setMinimumWidth(最长占位项 + 36)`。
⚠️ 提示文字（`addHint`）卡内宽只有 ~278 逻辑像素 ≈ **每行 23 个汉字**：写成一整句会自动折成 3~4 行，
把整页顶高一行（`QTabWidget` 取所有页最大高度）。要短就**显式 `\n` 断成两行、每行 ≤22 字**。
2026-10-08 用户要求「能省则省」，本模块又清了一轮：删掉 4 条（边框描边→并入 `borderSize_` tooltip、
「素材几十张时选自动」→并入 `imageDetail_`、「位置优先级只影响挑素材」→并入 `tileArea_`、
「进程数只影响载入速度」→并入 `threadCount_`），「朝向」那条从 2 行压成 1 行
（`勾得越多朝向越多，但文字/人脸会被转过去。`，21 字）。**只保留 2 条**：动态的 `canvasHint_`
（随模式换口径，必须留）和「以上都只在「保存结果」时生效。」（跨控件、1 行）。
⚠️ 实测**两个 Tab 的卡片行高 253 物理像素前后完全没变** —— 那两页的行高由右侧操作列（253）定，
卡片本来就在拉伸状态，删提示只是把卡底留白变大。想要真紧凑得先压操作列。

- **「颜色与边框」卡的「边框颜色」行 = `边框颜色 [自定义 ▾] [色块]`**（2026-10-07 用户要求）：
  ①下拉末项文案由原版 `nnn,nnn,nnn RGB值` 改成 **`自定义`** —— 条目文字由
  `algo::borderColorName(i)` **一处生成**（`rangeCombo(11, …)`），改文案只动 `Mosaic.cpp` 那一个函数；
  ②右边补一个**实时色块**（当前会画出来的边框色，选「自定义」时显示取色器选的那个）。
  色块 = `Theme::iconButton("image", tip, 24)` + 14×14 QPixmap 图标，范式同手写模拟墨色块
  （`HwSimPage::syncInkSwatch`）—— **纯图标、绝不能 setText**（`setFixedSize` 会裁成一条缝），
  按 `devicePixelRatioF()` 出图否则 1.5× 屏描边发虚。三件套一行走 `addRowLayout(4)` + `addStretch(1)`
  （`addRow` 只收一个控件，放不下三个）。
  取色值用 `borderColorFromUi()` **直接读 UI**，不读 `params_.borderCustom`（binder setter 阶段 `params_` 还是旧值）。
  色块可点开系统调色板（`QColorDialog`）；选完**必须 `QSignalBlocker` 再 `setCurrentIndex(Custom)`**，
  否则 `currentIndexChanged → onBorderColorChanged()` 会**再弹一次**取色器。
  构造函数 `loadSettings()` 之后必须补一次 `syncBorderSwatch()`：全新安装 ini 里没有 `borderCustom`，
  binder setter 不会被调用，色块会停在占位图标上。

**双列合并：`addPairRow`（严格 50/50） vs `addPairRowContent`（内容宽列）**（第三十四阶段·续）：
- `addPairRow` 两列各占一半（列内 `QSizePolicy::Ignored` + stretch 1 ⇒ **宽度被强制为
  (卡内宽−gap)/2，与内容无关**；3 卡页 = **204 物理像素 / 136 逻辑像素**），
  **只在两组都塞得进半栏**时用。
- 当左组（如「分辨率 + 4800 数字框」= 285）本身已超半栏时，用 `addPairRowContent(nameA,a,nameB,b)`：
  两列按 `sizeHint` 取内容宽、行末补弹性项；列宽不齐的用**同一张卡内**的 `alignPairColumns()`
  一次性把第一列统一到最宽（`setFixedWidth`），保证同行右列起始 x 对齐。
- ⚠️ **「塞得进半栏」要按 `标签宽 + 6 + 控件宽` 实算，别凭印象**。2026-10-07 复发过一次：
  性能卡「内存上限」(72) + 6 + 数字框 (157) = **235 > 204** —— 数字框为什么 157？
  `hugSpin` 按**上限值 `64000`（5 位）** 定宽，`attachUnitSuffix` 再加
  `kUnitGap(6) + "MB"(19) + 4 = 29`。现象是**输入框只剩上下两条边框线，右边框和圆角没了**
  （框内的 `MB` 小字照常显示，所以极易误判成 QSS 或取值问题），
  但它的右边界 1337 仍在卡内（1519）→ **`_dump.ps1` 的 `overflow check` 照样报 `OK (0)`**。
  ⚠️ 缩标签 / 缩数字框上限都**修不掉**（48+6+98=152 仍 > 136 逻辑像素），
  唯一出路是把这一行换成 `addPairRowContent`（235 + 9 + 173 = 417 = 卡内宽，正好）。
- ⚠️ 两列都「紧贴名称」的列必须在列内 `addStretch(1)`，否则 `alignPairColumns` 加宽第一列后
  「名称 + 控件」会被拉开一截。
- ⚠️ 转换的目的是**同卡内对齐**，不是为了好看：只有当同卡内**已经有**一行 `addPairRowContent` 时才值得把
  邻行也转过来；孤立一行（数值|比例、½|¼ 镶元、后缀|结束动作）保持 `addPairRow` 更省事也更整齐。
  ——**但这一条只在不溢出时成立**：超了半栏就必须转，没有「孤立所以可以用 addPairRow」的余地。
- 马赛克现用 `addPairRowContent` 的行：画布尺寸「分辨率|单位」「宽|高」、镶元与细分「复用|间距」、
  附加产物「避免连续|分割单位」「分割宽|分割高」、**性能「内存上限|进程数」**。
  仍用 `addPairRow` 且**实测都还塞得下**：素材与预设「预设|记住上次设置」(36+6+162=204，正好贴边)、
  匹配与颜色「修改|…」「反差|…」「中等细节|…」、颜色与边框「边框单位|…」。
- ⚠️ 改完**跑全站扫描**：`docs/_layoutaudit.ps1`（6 模块 11 Tab 约 2 分 15 秒）→
  `grep -E "half check|HALF OVERFLOW" docs/_layoutaudit.log`。半栏溢出是**类问题**，
  每加一行双列都可能复发，别等用户一格一格报。

**布局细节（第三十三阶段·续 6）**：
- 「颜色与边框」的**通道权值**部分「红 / 绿 / 蓝」一行用 `addEvenLabeledRow({红,绿,蓝},{wRed_,wGreen_,wBlue_})`
  —— 三组各占 1/3、严格等分（原 `addInlineRow` 只在末尾补弹性项，三组全堆左边、右侧空一大片）。
- 马赛克页**所有数字框（18 处）**改 `ParamCard::hugSpin(...)` 按取值域最长值定宽，删掉旧的 `setFixedWidth(56/88/…)`；
  压力测试（ini 全设上限）确认「64000 MB」「4000 MB」「100000」「4800」「100.00」「-1 自动」全部完整不裁。
  典型宽度：颜色修改 100%→111、权值 100→94、中等细节「-1 自动」→123、内存块 4000 MB→139、
  内存上限 64000 MB→150、分割宽/高 100000→126、分辨率 4800→111、网页宽度 4000→117、边框 100.00→120。
- `resolution_` 行去掉 `addWidget(resolution_, 1)` 的 stretch，改 `addWidget` + 行末 `addStretch(1)`（同上「紧贴名称」规则）。

**可编辑档位下拉（`numCombo`）的宽度 = 最长档位 vs 占位文字**（第三十四阶段·续 2）：
- `hugEditableCombo` 取 `max(最长档位文字, placeholderText)` + 48。而这些框的档位都很短
  （「0%」「10 块」「500 次」「nnn %」），**占位文字反而最长** → 宽度由占位决定。
- 实测：占位写「自定义 块 / 自定义 次 / 自定义%」时 复用次数/复用间距 = 150、½ 镶元 = 142；
  占位统一改成「自定义」后降到 129 / 126。颜色修改 150→126，网页宽度 ~180→156，避免连续 144→129。
- 这一改直接解决了「½ 镶元 / ¼ 镶元」那行：两组各 208 → 192 ≤ 半栏 204，右侧下拉框的圆角边框不再被裁
  （`addPairRow` 严格 50% 时半栏只有 204）。
- ⚠️ `numCombo()` 因此**不再收 `customUnit` 参数**；单位仍由 `setNumComboValue(c, v, unit)` 传
  （写自定义文本 `"12%"` / `"7 次"` 用），两者本来就互不相干 —— 只是以前顺手用同一个字符串做了占位。
- 复用行的实测宽度：½ 镶元组 192（标签 60 + 间距 6 + 框 126）、复用组 171（36+6+129）、
  附加产物「避免连续」组 207（72+6+129）、「分割单位」组 177（72+6+99）。

**参数候选必须对齐原版手册**（`docs/_am/manual.txt`，第 33–39 页是蒙板规则）：
尺寸单位 8 项（厘米/毫米/米/英寸/英尺/像素/百万像素/蒙板图）、镶元尺寸单位 8 项、颜色权值修改 5 档、
边框颜色 11 项、文件格式 11 项、子目录 3 模式、分割单位 3 项、素材目录模式 3 项、结束动作 3 项、
信息显示单位 3 项、进程优先级 8 项。逐 Tab 的候选清单快照在 `docs/_combos.txt`。
⚠️ **原版没有「镶元宽高比」下拉** —— 它是「启动哪个变体 exe」决定的（4:3 / 16:9 / 3:2 / 1:1 四个 exe），
我们加的这个是额外便利，不是复刻项。

**两档生成**：
- 预览（**默认关**，画布标题行「实时预览」勾上才自动，参数改动停手 700ms）：只把**纸张**等比缩到长边 1600px（DPI 不动）再拼 → 1200×1600、约 80ms。
  ⚠️ 纸张和 DPI 都缩就是缩了两次，实测只剩 517×357 这种看不清的预览。
  ⚠️ 开关只拦 `previewDebounce_` 的 **timeout 回调**（`if (livePreview_) startBuild(false)`），
  `schedulePreview()` 照旧起表 —— 防抖那一次还要负责 `saveSettings()`（「改动停手即保存」不能因为不出图就丢）。
  关着时改参数：参数/信息表/格子框架照常实时刷新，画布上仍是上一张图，`applyParamsFromUi()` 会把提示改成
  「参数已修改，画面上还是上一次的结果，点「生成马赛克」更新」（否则用户以为「改了没反应」）。
- 全尺寸（点「生成马赛克」/「保存结果」）：按真实像素生成。A3@600PPI/100 块 = 18000 块，**817ms**。
- 「保存结果」在只有预览时会自动先跑一次全尺寸再落盘（成员 `saveAfterBuild_`）。
- 参数持久化 `config/mosaic.ini` 组名 `"mosaic"`（防抖里保存 + LoadingGuard 屏蔽 `save()`）；
  第三十三阶段改走 `ParamBinder`：绑定表在 `buildParamTabs()` 末尾（原 `bindCombo/bindSpin/bindDSpin/bindCheck`
  四个成员函数与 `combos_/spins_/dspins_/checks_/defaults_/loading_` 六个成员已删除）；
  `binder_.bindPath("tileDir"/"outDir"/"maskPath")`；`bindValue("borderCustom")`（QColor）、
  `bindValue("excludeDirs")`（QStringList，写回时调 `syncExcludeDirsButton()`）。
  `wireSignals()` 的 `onChange` 循环改为遍历 `binder_.boundWidgets()` + `qobject_cast` 分派。
  出厂默认值走 `binder_.captureDefaults()` 快照。默认值逐项核对过原版 `AndreaMosaicSettings12x9.txt`：
  `cm 42×29 / ppi 300 / tilesxrow 40 / Landscape / 4:3 / MultiSize2,4=0 / TileDuplication=0 /
  DuplicateSpacing=3 / ColorChange=30 / balanced / IntegralTiles=1 / BorderColor=0(None) /
  BorderSizeUnit=pixel / BorderSizeWidth=0 / FileFormat=Jpeg / Priority=LOWEST / 200·1500MB /
  Prority R,G,B=1 / MediumDetail=-1 / FinalAction=ask / TilePriorityArea=CENTER_WIDE / TilePrioritySize=AUTO`。
  ⚠️ **变形复选框必须在 build 里显式 `setChecked`**（原始+镜像+旋转90+整块铺满）——
  否则首次运行（没有 ini）时全部不勾 → `mosaicEnabledVariants` 退回 `{0}`，只允许原图。
  ⚠️ `autoSave_`（记住上次设置）同理，出厂默认勾上。
- `MainWindow::openFiles()` 已补 `mosaicPage_->loadInitialFiles()`（原来只喂给 doc/compress 两页）。

### 处理模式 MosaicProcessing + 自定义镶元变体（2026-10-10，对齐原版手册 p.14/p.18）
原版 `More Options ▸ Mosaic Processing` 三档，手册只给**性质**不给算法：
- `HighQuality`（**原版默认档**）= 成品更好，代价是内存占用更高。
- `Faster` = 「uses the best image for every tile」，省内存、质量一般更低。
- `CustomVariants` = 「**based on High Quality**」+ 允许自定义镶元变体。
（配置键 `MosaicProcessing=standard`；界面下拉 userData = 枚举序号 0/1/2。）

本实现按这条性质重建（`MosaicParams::processing`，`Mosaic.h` 里 `enum class MosaicProcessing`）：
- **差别只在「选图次序」，打分函数两档完全相同**（`Mosaic.cpp` 里那个 `scoreOf` lambda）。
  ★★★ 三个调用点（Faster 的 `consider` / High Quality 的稀缺度 `idealScoreOf` / 预选清单）
  **必须都走 `scoreOf`**，否则两档不是同一条尺子，对比失去意义。
- `HighQuality` 的预扫（`if (highQuality && !cells.isEmpty())`）：先为**每一格**算出
  `cellFeat` / `cellShort`（这就是「内存占用更高」的来源），再按 `scarcity = idealScoreOf()`
  （本格最好也只能到这个分，**忽略复用约束**）**降序**排序 —— 最没得挑的格子先挑，
  好素材因此被让给最需要的格子。`cellOrder` 重排后主循环按 `oi` 走、`ci = cellOrder[oi]`。
  ⚠️ 占位（`coverAll`）也要跟着 `oi` 走，不能再用 `ci`。
- `Faster`：两个缓存容器留空，逐格 `shortlistOf()` 就地算，`cellOrder` 保持原序 → 与旧行为一致。
- ⚠️ **进度条按两趟报**：预扫 `(0, N]`、逐块 `(N, 2N]`（`progress(oi+1, N*2)` / `progress(N+oi+1, N*2)`）；
  Faster 没有预扫，分母仍是 `2N`，所以它只走到 50% —— 百分比含义是「工作量」，与档位无关。
  否则预扫那一段界面看着像卡住。

**自定义镶元变体**（`algo::tileGroupKey()`，载入时解析进 `MosaicTileSource::groupKey`，
与档位无关地一直带着，切档不必重载素材库）：
- 命名约定 = 文件名（`completeBaseName`）里**第一个 `___`（三个下划线）之前**的部分。
  `Lizard.jpg` / `Lizard___Original.jpg` / `Lizard___Rotated45.jpg` / `Lizard___CroppedToEye.jpg`
  四张 → 同一个键 `Lizard`。⚠️ `i > 0` 才算分隔符，所以 `___lead.jpg` 不分组（键 = 自己）。
- `CustomVariants` 下建 `unitOf[]`（文件 → 图）与 `unitFiles[]`（图 → 成员文件）；
  其余档位 `unitOf[t] = t`、`unitFiles[u] = {u}` ⇒ **同一套代码自动退化成「只看这一张」**。
- ★★★ **复用计数（次数 / 间距 / 「用过没」）一律按「图」（unit）记**，不按文件：
  `useCount/usedAt/usedOnce` 尺寸 = `unitCount`；`consider()` 收一个文件下标，但内部扫
  **整组 `unitFiles[unitOf[t]]` × 全部几何变形**（手册原文：3 文件 × 8 变形 = 24 张）。
  手册明说 High Quality / Faster 会把 `Lizard___X.jpg` 当成三张**不同**的图。
- `res.usedTiles` 也按图数（原版「Mosaic Information」的 List 计数口径）。
- 「使用全部图片」按图占位：`coverAll` 判 `unitCount`、`coverStride = cells/unitCount`、
  强制位取 `unitRep[unitOrder[coverNext++]]`（`unitRep` = 每组的代表文件）；
  退化路径（素材比格子多）也要 `unitSeen[]` 去重。
- ⚠️ **加档位/加分组只改 `Mosaic.h` 的枚举 + `mosaicProcessingName()`**；界面下拉是
  `rangeCombo(3, …)`，userData = 序号，`MosaicPage::applyParamsFromUi` 里
  `params_.processing = MosaicProcessing(processing_->currentData().toInt())`。
- 回归：`coretest` 新增 3 条硬断言（分组键 7 例 / 高品质 vs 快速归属不同 / 变体档 usedTiles 3→1），
  见「验证」段。证据图 `docs/mosaic_processing_card.png`、`docs/mosaic_processing_popup.png`。
- ⚠️ 仍未做（用户当时只选了①②）：③ 三个**死开关** `threadCount`/`memoryMaxMB`/`priority`
  （在 `Mosaic.cpp` 里 **0 引用**，只声明不用）；④ 有意省略的原版功能（网页输出 / 文本报告 /
  Deep Zoom / 视频）。

### 蒙板 / 不规则马赛克（`algo::analyzeMask`，第三十阶段）
把「马赛克图尺寸」的单位选成 **`LenUnit::MaskFile`（蒙板图）** 就进入该模式。此时
**镶元尺寸 / 样式 / 镶元边框全部被忽略**（原版手册明说），画布尺寸 = 蒙板尺寸按源图宽高比裁切。
- 蒙板先 `KeepAspectRatioByExpanding` 缩到工作分辨率再**居中裁切**（与 `outputSize()` 的裁切语义对齐）。
- 展平成一维 `QVector<QRgb>`，**每通道量化 16 级**（`constexpr int kQ = 16;`）后做 4 邻域连通域（显式栈）。
- 分类：`white = 三通道全 > 224`（= 背景，不铺砖，用边框色填）；
  `black = 三通道全 < 40`（= 并入最近色块）；`valid = !white && !black && n >= minArea`。
- **多源 BFS** 把 black / 太小 / 无效区域并入最近的 valid 色块，**白区当墙不吞**。
- 扫描线游程重建 `QRegion`：`shape.setRects(runs[id].constData(), runs[id].size())`。
  ⚠️ **Qt6 删掉了 `QRegion::transformed`** → 用 `QTransform::map(const QRegion &)`。
- `MosaicPlacement` 有 `QRegion shape`（空 = 普通矩形）；`buildMosaic` 末尾参数 `const QImage &mask`；
  区域用 `setClipRegion` 后**一次** `drawImage`，画布底色 = 边框色（`None` → 黑）。
- `loadMask()` 只在 `maskAnalyzedFor_ != params_.outputSize()` 时才重跑 `analyzeMask`。
- ⚠️ **`onSizeUnitChanged()` 必须 `if (binder_.isLoading()) return;`** —— 否则 `loadSettings()` 恢复出 MaskFile
  而 `maskPath` 为空时，会在**启动瞬间弹出选文件对话框**卡死整个应用。
- ⚠️ 同源的坑：`onBorderColorChanged()` 也要判 `binder_.isLoading()` —— 边框色若存的是「自定义」，
  读设置时会弹取色器把启动卡死（第三十三阶段补的守卫）。
- `loadMask()` 拆出 `syncMaskButton()`；路径为空或图读不出时按钮退回「选择蒙板图…」+ `maskButtonTip()`。
- ⚠️ `onPaperChanged()` 对 MaskFile 早退，`sizeW_/sizeH_` 必须在构造里就 `setValue(42.0/29.0)`。
- 官方示例蒙板已收进 `docs/testdata/masks/`（7 张，来自原版安装包 `MaskFile Examples`）；
  逐张的色块数/不规则数见 `2026-10-03.md` 第三十阶段。

### 输出与素材列表
- 分割马赛克 `SplitUnit{Pixel, Tiles, ColumnsRows}`：只填一维时按成品宽高比自动推另一维。
- Deep Zoom：256px 金字塔 `<base>_files/<level>/<col>_<row>.jpg` + `deepzoom/2008` 的
  `<Image TileSize="256" Overlap="1" Format="jpg">` XML。
- 素材目录模式 `TileDirMode{Include, OnlyRoot, Exclude}`（`OnlyRoot` 用 `QDirIterator::NoIteratorFlags`；
  `Exclude` 在 `QDir::fromNativeSeparators` 后按前缀排除）。
- 「载入镶元列表」：UI 线程先读好 `<素材目录>/镶元列表.txt`（跳过 `#` 行），后台 `lib->filterByPaths(keep)`。
  实测：关 = 74 张，开 = 62 张（与列表 62 条一致）。
- 参数预设：整份参数快照存 `data/mosaic/presets/<名字>.ini`（组 `"preset"`），
  `config/mosaic.ini` 的 `mosaic/lastPreset` 记住上次用的，启动自动选回；
  预设名要过 `sanitizeFileName()`（Windows 非法字符 + 结尾的点）。
  `deletePreset()` 直接删文件并顺手清掉 `lastPreset`。

### 出厂预设：复刻参考软件「载入/保存设置」下拉（第三十五阶段）
仓库 `resources/mosaic/presets/system/*.ini` → 运行时 `<exe>/data/mosaic/presets/system/`，**7 份、只读**，
格式与本项目「另存为…」的预设**完全一致**（`[preset]` 组 + 同一套键名），所以载入走同一条代码路径。
`.ini` 里用 `;` 写文件头注释（实测 Qt 的 INI 解析器会跳过 `;` 与 `#` 整行 —— 用
`C:/Qt/Tools/mingw1310_64/bin/g++.exe` 编了个 20 行 QSettings 小程序验过）。

| 出厂预设 | 原版设置文件里的键 | 本项目的键=值 | 含义 |
|---|---|---|---|
| `缺省设置` | `[(Auto Save)]` 全段 | 见下（唯一一份写全的） | A3 42×29cm / 300PPI / 40 块镶元x行 / 横版 / 修改30% / 间隔3 / JPEG95 |
| `横版` | `TileUnit=tiles` `TileSize=2000` `Pattern=Landscape (2 rows)` `DuplicateSpacing=4` | `tileUnit=3 tileSize=2000 pattern=1 dupSpacing=4` | 横版（2行） |
| `竖版` | `Pattern=Portrait (2 rows)` | `pattern=3`（其余同上） | 竖版（2行） |
| `花式` | `Pattern=Parquet (3:1)` | `pattern=6` | 花式 （3横 1竖） |
| `混合` | `Pattern=Mixed (1:3)` | `pattern=10` | 混合 （2.3横 1竖） |
| `使用全部图片` | （只有 `UseAllImages`） | `pattern=10 dupSpacing=4 useAllImages=true` | 见下「实测差异」 |
| `视频马赛克图` | `MosaicSizeUnit=pixel 1280×720` `TileUnit=tiles 300` `Pattern=Landscape` `DuplicateSpacing=3` `FileFormat=avi_uncompressed` | `paper=18 tileUnit=3 tileSize=300 pattern=0 dupSpacing=3` | **有意不写 fileFormat** |

- **原版下拉共 9 项，这里只做 7 项** —— 剩下两项不是参数集而是**动作**，本项目另有承担者：
  `(上一张马赛克图)` → 「记住上次设置」勾上时启动即恢复上次全部参数；
  `(自动保存)` → 同一开关（改参数即存）。
  原版 `(缺省设置)` 也另有「参数重置」按钮，保留成预设只为与原版下拉逐项对应。
- **两处有意偏离原版**（都写在对应 `.ini` 的文件头注释里）：
  ① `视频马赛克图` 不写 `fileFormat` —— 本工具不支持视频镶元、写不出 `.AVI`，
     照抄会让「载入预设 → 保存结果」必然失败；只复刻尺寸/镶元/样式/间距。
  ② `使用全部图片` 实测在原版里点它**主界面零变化**（该开关在「更多选项」对话框里），
     退出时写回的 `UseAllImages` 仍是 0（试用版可能没接上）——这里按名字的语义显式打开。
- **下拉项 userData = 预设文件绝对路径**（出厂在 `data/<模块>/presets/system`、用户在 `presets/user`，不能再靠名字反推）；
  `mosaic/lastPreset` 仍存**名字**，`refreshPresets()` 按 `completeBaseName()` 找回。
  `savePreset()` 的预填名取自 `QFileInfo(currentData()).completeBaseName()`。
- **列出顺序**：用户预设（`QDir::Name`）在前，出厂预设在后；出厂那批按 `kFactoryPresetOrder`
  排成原版下拉的顺序（缺省设置 → 横版/竖版/花式/混合 → 使用全部图片 → 视频马赛克图）。
  ⚠️ 不能直接靠 `QDir::Name` —— 它按 Unicode 码位排，会变成
  「使用全部图片 / 横版 / 混合 / 竖版 / 缺省设置 / 花式 / 视频马赛克图」。
  表里没提到的文件接在后面，所以「往 `resources/mosaic/presets/system` 里丢一个 .ini 就能用」。
- **`deletePreset()` 按目录判断**（`QFileInfo(file).absolutePath() == factoryPresetDir()`），
  不按名字 —— 用户起个同名预设也不受影响；拒绝时弹信息框提示可以「另存为…」存副本。
- **`loadPreset()` 会保留 `autoSave` 的当前值**（`loaded.insert("autoSave", autoSave_->isChecked())`）：
  `autoSave` 是普通参数、在 `defaults_` 里是 `true`，不特别处理的话载入任何预设都会把
  用户特意关掉的「记住上次设置」又打开。参考软件里「自动保存」本来也是**另一个**预设项。
- 名字长度：出厂名最长 6 个字（`使用全部图片`/`视频马赛克图`），与占位项 `（选择预设）` 等宽，
  正好卡在「预设」那半栏（`addPairRow` 的 50% ≈ 109 逻辑像素）里 —— 实拍弹层 162×273 物理像素，
  7 项全部完整显示、无省略号。**没有加「（出厂）」后缀**：加了会变成 10 个字，那半栏放不下。
  只读这件事靠 tooltip + 删除拦截 + 卡片提示表达。
- 验证：`docs/_ourpreset2.ps1` 逐个**选中**出厂预设（2026-10-07 起没有「载入」按钮了），
  每步把 `build/config/mosaic.ini` 另存一份（`loadPreset()` 末尾的 `saveSettings()` 会写全 66 个键）
  → 快照与上表逐键吻合。`docs/_presetdel.ps1` 验删除拦截（弹「删除参数预设」框、文件仍在）。
- **「选中即生效」（2026-10-07 改）**：原先「选中 + 点载入」两步，现由
  `connect(preset_, &QComboBox::currentIndexChanged, this, &MosaicPage::loadPreset)` 一步到位，
  「载入」按钮已删（`presetLoadBtn_` 成员一并删）。⚠️ 槽被下拉直接驱动后，
  `loadPreset()` 的 `file.isEmpty()`（= 选中占位项「（选择预设）」）分支**必须静默 `return`**
  —— 选回占位项现在是最常见的操作，弹框会变成「随便点一下就挨一句提示」且卡死自动化。
  手写模拟那边也是选中即套用，两个模块现在一致。
- **卡内语义分组**：`buildPresetCard()` 里预设组前有 `card->addSeparator()` ——
  上半张卡是「素材范围」（目录模式 / 排除目录 / 载入·保存镶元列表），
  下半张是「整套参数」（预设 / 记住上次设置 / 另存为 / 删除），两件事用细线隔开。
  预设按钮行只剩两个（另存为新预设 / 删除预设）。

### 预览图上的「布局框架」（第三十六阶段）

复刻参考软件：**改参数 → 预览图上直接画出每一块镶元的格子**（原版预览区里那层细网格）。
- ★ **颜色 / 线宽（2026-10-10 用户要求「改为红色，醒目些，粗细一致」）**：
  - 颜色 = `Theme::kMosaicGrid(235, 25, 25)`（**纯红、不透明**）。深灰在花花绿绿的源图上
    太不显眼。走 `ImageCanvas::setOverlayLines(lines, color)` 的**双参重载**；
    单参重载仍用默认 `Theme::kOverlayGrid`（证件照的头部/眼睛辅助线用那个，别改）。
  - ⚠️⚠️ **线宽要「粗细一致」必须把坐标取整**：`imageToView()` = `offset_ + p * zoom_` 是
    **小数**，1.0 宽的笔在那种位置**有时铺 1 px、有时铺 2 px**（描边矩形的边正好压到像素
    中心时两侧都被填）—— 这才是用户看到的「有的线粗有的线细」（**不是**共线叠画那个问题，
    那个第四十三阶段已经用区间并集修掉了）。现在：`qRound()` 取整 + `pen.setWidth(1)` +
    **`pen.setCosmetic(true)`**（固定 1 设备像素，不随缩放变粗）+ `Qt::FlatCap`，
    仍然关抗锯齿、仍用 `drawLines(QVector<QLine>)`。
  - 验证：`docs/_ovred.py <截图>`（红像素数 + 线宽直方）。实测网格关 → 红像素 0；
    网格开 → 70177 px、竖线 27050 个采样 / 横线 30791 个采样**全是 1 px**，不一致 0。
- ⚠️ **共线段必须求并集**（第四十三阶段修）：叠加层是半透明笔（alpha 165）逐条画的，一条线画两遍
  就明显深一截 —— 用户量到的「线条粗细不一」即此。花式/混合里竖版块的长边正好压在横版块一串边的
  **延长线**上，所以「整段相等才去重」一定漏；现在按「方向 + 固定坐标」定组、组内对 [起,止) 区间求并集。
  `coretest` 的「布局框架格线不叠画」用例对 31 个样式断言共线重叠 == 0。

- **算法侧**：`algo::planGridLines(params, out, mask, maxCells=6000)` → 返回**画布坐标**的
  `QVector<QLineF>`，相邻格子共用的边按坐标去重（15×6 的网格是 6×16+7×15 条线，不是 90×4 条）。
  格线来自 `planCellList(params, out, mask)`（匿名命名空间）——**和 `buildMosaic` 共用同一份格子规划**
  （含 ½/¼ 细分的 `QRandomGenerator(seed)`），所以预览里画出来的框架与真正生成出来的排布**逐块一致**。
  格子数 > maxCells 直接返回空：密到那个程度叠加层只是一片黑，还拖慢每帧重绘。
- **画布侧**：`ImageCanvas::setOverlayLines(QVector<QLineF>)`（**图像坐标**），在 `paintEvent` 里
  图像之后、标尺/橡皮筋之前绘制：`p.setClipRect(ir.adjusted(-1,-1,1,1))` + **关掉抗锯齿**
  （1px 网格线一抗锯齿就变成两条 30% 灰的线，密起来糊成一片）+ `QPen(QColor(16,18,22,165), 1.0)`
  半透明深灰（压得住亮部、不糊死暗部）+ 一次 `drawLines(pts)`。缩放/平移自动跟着走（`imageToView`）。
- **页面侧**：`MosaicPage::refreshOverlay()`。画布上显示的是**成品** → 用 `builtParams_`
  （生成那张图的那份参数）；显示的是**源图** → 用 `params_`。换算一律
  `scale = 显示图尺寸 ÷ out`（源图被 `IgnoreAspectRatio` 拉伸铺满画布，成品本身就是画布，同一个公式）。
  - ⚠️ **必须用 `builtParams_` 而不是 `params_`**：预览档会把画布等比缩到长边 1600
    （`previewParams()`）。镶元单位是「块镶元 x 行」时列数不变、缩放能对上，但单位是**厘米/英寸/像素**
    时预览的列数 ≠ 全尺寸的列数（实测 300px 镶元：全尺寸 15 列、预览 5 列）—— 用当前参数算就会
    在 5 列的画面上画出 15 列的网格。
  - 调用点：`updateSourceView()` / `onBuildFinished()`（成功分支，先 `builtParams_ = buildParams_`）/
    `applyParamsFromUi()`（**仅 `result_.isNull()` 时** —— 显示源图时框架可以立刻跟着参数走，
    不用等 700ms 防抖；显示成品时要贴着那张成品，等新一轮预览出来）/ `applyState()` /
    `onImageChanged()` 的两个失败分支（清空）。
  - `startBuild()` 里存 `buildParams_ = p`，`onBuildFinished()` 成功才提交给 `builtParams_`。
- **显示开关**：「网格」按钮在**画布窗格标题行**（`CanvasPane::addHeadWidget()`，
  插在「适应窗口」左边，与「1:1」同为 `compact` 20 高、宽 44）。默认开。
  - ⚠️ QPushButton 默认**没有 `:checked` 外观** → Theme 里加了
    `QPushButton[toggle="true"]:checked { background/border: accent; color: #FFFFFF; }`
    （排在基础规则之后，靠「属性选择器 + 伪类」的特异性覆盖 hover/pressed）。
  - 状态经 `binder_.bindValue("showGrid", …)` 存进 `config/mosaic.ini`。⚠️ 控件不在参数卡片里，
    `binder_` 只按值读写 `showGrid_`，所以 `applyState()` 与 `onResetParams()` 之后要
    `syncGridToggle()` 把控件状态补回来（用 `QSignalBlocker` 包住，别再触发一轮 save）。
- **「实时预览」按钮**：同一行、在「网格」左边（先 `addHeadWidget` 的排左边），同样 `toggle` 属性、宽 68 高 20，
  **默认关**。持久化与回填和「网格」完全同构：`bindValue("livePreview")` + `syncLiveToggle()`
  （`applyState()` / `onResetParams()` 各补一刀）。行为细节见上面「两档生成」。

### 批量生成（「范围 = 列表全部」，2026-10-08 新增）
来源 = 左栏标题行的共享「范围」下拉（见「图片接口区 · 标题行的『范围』下拉」与 `RULES.md`）。
本模块的**源图**就是列表里的图，所以「列表全部」= 逐张源图各拼一张马赛克并落盘。
- 状态：`batchQueue_`（待跑源图）· `batchMode_`（进行中）· `batchTotal_/batchDone_/batchFailed_` ·
  `quietSave_`（落盘静音）· `batchAfterLib_`（等素材库）。
- 方法链：`onRun()`（`scopeAll() && all.size() > 1` 才进批量）→ `startBatch(paths)` →
  `startBatchNext()` → 【`files_->selectImage(path)` → `imageChanged` → `onImageChanged()` 异步载图】
  → 回调里 `startBatchBuild()`（`saveAfterBuild_ = true; startBuild(true)`）→ `onBuildFinished()`
  里 `doSave()` + 推进 → `finishBatch()`（页脚「批量完成：成功 N 张，失败 M 张 · 输出目录 …」）。
- ⚠️ `selectImage()` 在「已经是当前项」时**不发信号** → `startBatchNext()` 要自己补一次
  `onImageChanged(path)`，否则队列会停在这一张上。
- ⚠️ 批量期间 `setBusy(batchMode_)`：`onBuildFinished()` 里**不能无条件 `setBusy(false)`**，
  否则两张之间面板解冻、用户点列表就把队列带偏。
- ⚠️ `startBuild()` 里两个交互框批量时必须绕开：内存上限超限 → 记 `batchFailed_` 后跳下一张；
  `cols/rows ≤ 1` 的「看起来像没生成」提醒 → `if (full && !batchMode_)` 整段跳过（否则一张一个框）。
- ⚠️ `doSave()` 里 3 处 `QMessageBox::warning` 与「结束动作」（`finalAction` 打开目录/询问）
  都要 `!quietSave_` 守卫 —— 一张开一次资源管理器没法用。
- 载图失败（`img.isNull()`）也要 `batchFailed_ << path; startBatchNext();`，别卡住队列。
- 实测：4 张源图全出，页脚「批量完成：成功 4 张 · 输出目录 …」，列表 4 行全绿。

### 未复刻（已确认超出「静态图片工具」范围，代码注释里写明）
视频抽帧（`FrameCountFromVideoTile`/`FrameRateFromVideoTile`/`FourCC`/`ReverseLoop`/`ExtractStaticVideo`）、
原版镶元图窗口独立的 `Required Folders` / `Video Folders` 列表、`MAX[n]` 逐文件复用上限、
`.AMC` 列表文件格式、每张马赛克单独的 `Mosaic Settings.txt`（文字报告覆盖同样列）。

### 遗留
- 「停止」按钮的取消路径只在代码层验证过：最快 817ms 就跑完 18000 块，`-Invoke` 固定间隔 2s，
  抓不到「正在跑」的窗口。机制与压缩页同源（原子标志轮询）。

## 手写模拟（`src/features/hwsim/`，第三十二阶段）

复刻 `F:/WinTools/X-效率文档/手写模拟`（**PyInstaller + Python 3.8 + PyQt6**，核心是 `handright` 库）。
参考软件是 Qt Designer 绝对定位的 848×592 单窗体；本项目按四区骨架重排为 **左预览 / 右文字输入**。

### 素材（仓库 `resources/hwsim/` → 运行时 `<exe>/data/hwsim/`，共 ~69 MB）
```
fonts/       6 个手写体 TTF（云烟体/华阳手写体/李国夫手写体/汉呈吴红生钢笔楷书/神韵英子楷书/青叶手写体）
backgrounds/ 17 张纸张底图 + 桂电/ + 西安交大/ 两个子目录
presets/system/  4 个出厂预设 .txt（华阳体 A4本子 / 华阳体 A4白纸 / 华阳体 桂电红纸 / 楷书 红作文纸）
```
- CMake POST_BUILD 用 `copy_directory` 同步（**不是 `copy_directory_if_different`** —— 后者要 CMake 3.26，
  本项目 `cmake_minimum_required` 是 3.22 会被拦）。
- **预设文件格式 = 参考软件的 18 行纯文本，顺序固定不能改**（这样两边的预设可以互相直接读）：
  `red, green, blue, fontPath, bgPath, wordSpacing, wordSpacingSigma, lineGap, lineGapSigma,`
  `fontSize, fontSizeSigma, perturbX, perturbY, perturbTheta, marginUp, marginLeft, marginRight, marginDown`。
- 预设里的**路径写相对素材根目录**（`fonts/xxx.ttf`、`backgrounds/xxx.jpg`），
  `resolveAssetPath()` 按 `<exe>/data/hwsim` 解析；另存为时 `portableAssetPath()` 反向写回相对路径。
  参考软件自己存的是绝对路径（`C:/Users/Administrator/Desktop/...`）——那种也读得进来，只是换机器失效。

### 算法（`HwSim.h/.cpp`，命名空间 `hwsim`）
流程：**排版 → 二值掩膜 → 4 连通域切笔画 → 每笔画高斯平移+旋转后落墨**。
三处「改了就不像手写」的细节（与 handright 严格对齐）：
1. `gauss(mu, sigma)` 在 **σ==0 时直接返回 mu、不消耗随机数**（否则 σ 全 0 时随机序列也会推进，输出不可复现）；
2. 笔画顺序 = 包围盒内 **y 外层、x 内层**扫描时「首次命中」的先后，洪泛压栈顺序固定 **上/下/左/右**；
3. 旋转 `θ==0` 直接返回原点（跳过三角函数），保证 σ=0 时输出完全确定。
- **PIL → Qt 的锚点差**：PIL `draw.text((x,y))` 默认锚点 `"la"`（上升线），Qt `drawText(QPointF)` 是**基线**
  → `drawChar()` 里 `y + fm.ascent()` 补回来。
- 参数映射（照抄参考软件）：`line_spacing = 字竖直间距 + 字号`；
  `right_margin = 右边距 − 2 × 字水平间距`；`fill = 墨色 RGB`。
- ⚠️ **换行判断必须取反**（2026-10-07 修，用户报「右边距调节好像没什么变化」）：
  `layoutPage()` 里压到右边距的条件是
  `x > w - rightMargin - fs && (!endChars.contains(ch) || x > w - fs)` ——
  **普通字符到边界就换行**，只有行尾标点（`endChars = "，。"`）允许「悬挂」在本行末尾
  （中文避头尾：标点不出现在行首），但挂出纸张之外也必须换行。
  原实现写成 `&& endChars.contains(ch)`（**只有标点才检查右边界**）→ **汉字永远不换行**，
  整段文字一路排出纸外被裁掉，右边距形同虚设。这类「边界判断 + 集合成员测试」的 `&&`/`!`
  写反不会报错、只会静默失效，改排版逻辑时先拿「无标点长文本」跑一遍。
  实测（字号 200 / 纸宽 4200 / 左边距 250）：修前 37 字挤成 1 行且被裁；
  修后 `marginRight=50` → 3 行（行宽 3900）、`marginRight=1500` → 4 行（行宽 2450）。
  `x > w - fs` 是兜底 —— `rightMargin` 在字距很大时会是负数，光靠右边距判断会永不换行。
- **段落缩进 `paragraphIndent`（本项目扩展，2026-10-10 加，参考软件没有这个字段）**：
  **只缩「每段的第一行」** —— 段的边界 = 页首 + 每个**硬换行**（`\n`）之后；
  因压到边距**自动折行**出来的新行**不缩进**（否则整段每行都缩进 = 变成「左边距」）。
  实现：`layoutPage()` 里一个 `bool paragraphStart`，初值 `(start == 0) || text.at(start-1) == '\n'`
  （**续页接着排同一段时不能再缩一次**），每行开头 `x = marginLeft + (paragraphStart ? indent : 0)`
  然后立刻置 false，只有 `\n` 分支把它置回 true。竖版**对称**：缩每段的**首列**（列首）向下，
  `y = marginUp + (paragraphStart ? indent : 0)`。
  ⚠️ **默认 0** ⇒ 出厂行为与参考软件逐字节一致（老用户的输出不变）；
  ⚠️ **不进 18 行预设**（那是参考软件的格式），只落 `config/hwsim.ini`，读预设时用当前值补齐。
  ⚠️ `validate()` 里只在 `indent > 0` 时追加一条：缩进后首行必须还放得下一个字
  （横版 `w ≥ 左边距+缩进+字号+右边距`、竖版 `h ≥ 上边距+缩进+字号+下边距`）——
  缩进过大时那一行会被整行跳过（不报错、也不缩进），提前拦下来免得用户对着空行发懵。
- `validate()` 对应 handright 的 `_check_template` 五条：底图有效 / 尺寸 ≤ 65535 / 字体有效 /
  `h ≥ 上+行距+下` / `字号 ≤ 行距` / `w ≥ 左+字号+右` / `字水平间距 > −字号//2`。
- 多页：整页装不下就续页（`render()` 返回 `QVector<QImage>`）；`next <= start` 时判死循环并报错。

### 界面（`HwSimPage.h/.cpp`，**2 Tab（字体与排版 4 卡 + 笔迹与预设 2 卡各占 1/4）**，第三十三阶段·续 9 布局定稿）
原为 4 Tab / 9 卡 → 2 Tab × 4 卡 → 2 Tab × 3 卡 → 1 Tab × 6 卡 → 2 Tab（4 + 2）→ **Tab 1 的
「字距与行距」「页边距」「字体与墨色的字号行」改两列、Tab 2 卡片按 1/4 列宽**
（2026-10-07 用户要求「卡片内改两列布局 + 第二个 tab 每张卡占 1/4」；2026-10-08 追加
「字体与墨色的字号/字号波动改两列 + 字距与行距两组之间加分隔线」）。
- **Tab 1「字体与排版」4 张卡**（四等分一行）：字体与墨色 · **纸张与页边距** · 字距与行距 · **排版**。
  （2026-10-10：原「纸张底图」+「页边距」合并成「纸张与页边距」，腾出的第 4 个卡位给新「排版」卡。）
- **「排版」卡 = 3 行 + 1 条分隔线**（2026-10-10）：`[横版][竖版]` —分隔线— `[方向][左侧][右侧]`
  — `缩进 [0]`。
  · 第 3 行「段落缩进」是 2026-10-10 加的：`ParamCard::makeSpin(0, 5000, 0, …)`，
    ⚠️ **可见标签用 2 字的「缩进」**（最窄卡内容区只有 122，而「段落缩进」= 48+4+70 = 122 正好贴边、
    没有余量），`accessibleName` 仍是**「段落缩进」**（标签可缩、契约名不动）。
    实测（`docs/_dump.ps1`）：标签 36 + 框 105 物理像素，右边距卡片右边 **168 px**，`overflow check: OK (0)`。
  · ✅ **卡高没变（实测 190 物理像素，加行前后一致）**：加行前排版卡内容底边 298、
    加行后 345，而卡片内底边 ≈ 362 —— **余量从 64 px 缩到 17 px**。
    也就是说 190 这个高度本来就有富余（由别的卡/最小高决定），加一行吃掉了富余但没撑高卡片；
    ⚠️ 但 17 px 已经很薄，**再往「排版」卡加一行就会顶破卡片下边框**（Qt 不报错，只会把最后一行裁掉）。
  · ⚠️ 想不涨高只能把「缩进」塞进第 1 行（`[横版][竖版]` 后还剩 163 物理像素，
    「缩进」36+4+105 = 145 勉强够）—— 但那一行就成了三组控件，违反「一行两个参数值 → 等分」的约定，**不做**。
- **Tab 2「笔迹与预设」2 张卡**：笔画抖动 · 预设与输出。拆分理由：「笔画抖动」是笔迹本身的随机性、
  「预设与输出」是整页级存取 —— 都不参与「纸张 + 排版」的日常微调；输出/存取类卡片按约定排所在 Tab 最后一列。
  本页调 `params()->setPageCardSlots(4)` → 两张卡各占 **1/4 列宽**（与 Tab 1 的四张卡逐像素等宽），
  右半边余下两个列宽的空档。
- **卡内布局按卡、按行决定**（2026-10-07 起不再全页统一）：
  · **一行一个参数**：字体与墨色（内置+字体下拉 / 选择字体… / 墨色+下拉+色块）·
    纸张底图（内置+底图下拉 / 选择底图…）· 笔画抖动（水平位移 / 竖直位移 / 旋转 / 种子）·
    预设与输出（预设下拉 / 另存为… / 删除 / 输出…）。
    ⚠️ 带下拉框的行**放不下两列**：「内置 + 下拉框」= 24+4+94 = 122 > 半栏 97，改成两列会溢出。
  · **一行两个参数（两列）**：
    字体与墨色 → 「字号 [200] 波动 [0]」；
    字距与行距 → 「字距 [0] 波动 [0]」—分隔线—「行距 [50] 波动 [0]」+ ☐按格子排版；
    页边距 → 「上 [200] 下 [500]」/「左 [250] 右 [500]」。
    ⚠️ **4 字标签必须缩成 2 字**（字号波动 / 字距波动 / 行距波动 → 统一叫**「波动」**）：
    4 字标签两列要 115+6+115 = 236 > 内容区 199，用户确认过这个取舍。页边距的上/下/左/右本来就是 1 字。
    三个「波动」语义相同（各自基准值的随机浮动幅度），tooltip 里写全（「字距随机浮动幅度」等）。
    ⚠️ helper **不统一**：页边距用 `addPairRow`（严格 50/50，半栏 97 ≥ 93 ✓，符合
    「一行两个参数值 → 等分」的默认规则）；「字号/字距/行距 + 波动」三行必须用
    `addPairRowContent` + `alignPairColumns()` —— 等分半栏只有 97，而「字距 + 数字框」= 24+4+70
    = **98，超 1px**，数字框的上下箭头会被裁掉。按内容分宽后 98+6+91 = 195 ≤ 199 ✓。
    ⚠️ `alignPairColumns()` 只管 `contentRows_`（各行的第一列容器），**跨行、跨分隔线都能对齐** ——
    所以「字距/行距」两行即使中间插了分隔线，第二个数字框仍然严格对齐（实测都在 x=1521 物理）。
- **「字距与行距」卡里字距组与行距组之间有一条分隔线**（2026-10-08 用户要求）：`card->addSeparator()`，
  插在两次 `addPairRowContent()` 之间即可（它内部 `insertWidget(count()-1, …)` 插在末尾弹性项之前）。
  四个参数两两成对、长得一模一样，不加线容易看串行。实测分隔线 300×13 物理像素
  （= 内容区满宽 200 × (1px 线 + 上下各 4px 空隙)）。
- 全部 `addHint` 已删（用户要求）；工作区那行「纸张 4200×5940 px ｜ 行距…」是**动态算出来**的
  （`hintLabel_`，`updateDerivedHints()`），不属于卡片提示，保留。
- ⚠️ **宽度账（2026-11-27 起，改这张页布局前必须重算）**：`SidebarPage` 右参数区**固定 300**，
  窗口缩放只挤左列预览/文字区，卡片宽度不再随窗口变；卡内容区实测 **248**（非 236）。
  卡内内容区 = 卡宽 − 26.7（1px 边框 + QSS `padding 4px 8px` + 布局 `contentsMargins(4,…)`，左右各一份）。
  以下为 11-27 前的历史实测：默认窗口 1320 时每张卡 226（内容区 199）；最小 1310 时 222（195）。
  实测（`docs/_dump.ps1`，物理像素 ÷1.5）：字号波动/水平位移/竖直位移 `48+4+63=115`；
  「字距」`24+4+70=98`、「波动」`24+4+63=91`（两列 98+6+91=195）；「上」`12+4+77=93`（两列 192）；
  墨色 `24+4+66+4+24=122`（贴边）；「选择字体…」按钮 97；「输出…」按钮 97。
  CJK 按 **12 逻辑像素/字**、数字框按「位数×7 + 42」估算。
- ⚠️ **窗口宽度历史（2026-10-07）**：曾按 4×222 两列行下限把最小宽顶到 1310（侧栏 188 + 参数区 1092）。
  11-27 改版后这套算法作废：nav 固定 56、参数区固定 300，实测最吃宽度的页面 hint 只有 768（图像处理）/
  720（文档漂白），`MainWindow` 默认宽 1200、最小宽 1100 由 `windowwidthgate` 冻结；改卡内行宽后要重跑该门禁。
- ⚠️ **`ParamTabs` 默认下限是 `ParamCard::kMinWidth(176)`，本页两个 Tab 都要显式放宽**：
  `params()->setPageCardMinWidth(kHwSimCardMin /*148*/)`（写在 `addPage()` 之后、`addCard()` 之前）。
  不放宽 → 4×176 超出可用宽度，而卡片是 `setFixedWidth`、布局压不动 → 右侧操作区被挤出窗口右边缘。
  `ParamTabs::relayoutPage` 里下限还做了 `qMin(下限, avail/列数)` 兜底
  （宁可卡内控件被裁，也不能让操作区消失 —— 见该函数的 ⚠️）。
- ⚠️ **窄卡里的下拉框必须能压缩**：`ParamCard::hugContents()` 会把水平策略设成 `Fixed`
  （宽度 = 最长条目），在 122 宽的内容区里直接顶破卡片右边界。本页统一走
  `makeComboCompact(combo, minW)`：保留 hugContents 的**弹层**宽度（展开不裁字），
  再把控件策略改成 `Preferred` + `setMinimumWidth(minW)` —— `setMinimumWidth` 会顶掉
  `QComboBox::minimumSizeHint`（后者按**当前条目**算）。实测 内置字体/内置底图 min 60 → 实得 94；
  墨色 min 64 → 实得 66；预设列表 min 60（长预设名「华阳体 A4本子（出厂）」在窄卡里被省略号截断，
  弹层里是全名，可接受）。
- ⚠️ **按钮文字必须短**：按钮宽 ≈ 文字 + 图标 15 + 图标间距 4 + QSS `padding 8×2` + 边框 2
  = 文字 + 37。「选择字体文件…」（7 字 84）算到 121，只剩 1px 余量 → 缩成「选择字体…」（5 字 60）。
  输出目录按钮的 `syncDirButton()` 前缀只能是「输出」（「输出目录：output」= 136，
  实测被裁成「输出目录：outpu」）；无障碍名仍是「输出目录」，自动化不受影响。
  ⚠️ 「另存为…」与「删除」**不能并排**（`addEvenRow` 在内容区 122 时各分 59，而按钮自身要 85 / 61）
  → 拆成上下两行、各占满一行。Tab 2 卡片 226 宽（内容区 200）时并排其实放得下（各 98 ≥ 85），
  但拆行是唯一在**两种宽度下都安全**的排法（不要因为「现在够宽」就改回并排）。
- ⚠️ **QSpinBox 要显示 3 位数（0～255 / 0～500）宽度必须 ≥ 64**：实测 52 → 只画出「12」（值其实是 122，
  UIA 读得到、就是画不下）；56 → 末位被裁；62 刚好；**64 留余量**。原因是 QSS 给了
  `padding: 0px 5px` + `::up-button/::down-button { width: 15px }`，文字区只剩 `宽 - 27`。
  本页页边距（-5000~20000）实测 115、字号（1~2000）105、波动类（0~200）94。
- **字体颜色行 = `墨色 [常见墨色 ▾] [■]`**（2026-10-07 用户要求，替换原来的 `R [64] G [64] B [64] [■]`）：
  下拉 7 种常见手写墨色（纯黑 / 蓝黑 / 蓝色 / 深灰 / 墨绿 / 棕色 / 红色）+ 末项「自定义…」，
  右边一块实时色块（点它也能开系统调色板）。色块是 `Theme::iconButton(…, 24)` 的**纯图标按钮**，
  `syncInkSwatch()` 里**绝不能 setText** —— 一旦有文字，`setFixedSize(24,24)` 就把文字裁成一条缝；
  按 `devicePixelRatioF()` 出图否则 1.5× 屏上描边发虚。
  ⚠️ **行首标签缩成「墨色」（24）而不是「字体颜色」（48）**：窄卡里标签 + 色块已经占掉
  48+4+4+24 = 80，下拉只剩 42 —— 连 2 字墨色名都显示不全。`accessibleName` 仍是
  「字体颜色」（UIA 脚本按它定位），tooltip 也写明「字体颜色」，所以改标签不影响自动化与可发现性。
  ⚠️ **参数仍然是 `red` / `green` / `blue` 三个键，不是枚举** —— 18 行预设格式要和参考软件互通，不能改。
  所以下拉**不参与 `binder_.bind()`**，改用三条 `bindValue`（getter 读 `inkColor_` 的分量，
  setter 走 `setInkColor()`），语义与控件绑定完全一致：进 `defaults_`、被「参数重置」复位、参与预设读写。
  `inkColor_`（`QColor`）是**唯一真值来源**，`paramsFromUi()` / `savePresetFile()` 都读它；
  出厂默认靠 `inkColor_` 的成员初值 `QColor(0,0,0)`（`captureDefaults()` 抓 getter 那一刻的值）。
  ⚠️ **反查必须 `QSignalBlocker`**（`syncInkCombo()`）：命中某个常见墨色就选中它，否则停在末项
  「自定义…」；`setCurrentIndex` 会发 `currentIndexChanged`，而该槽对「自定义…」的处理是**弹调色板** ——
  不屏蔽的话读 ini / 载预设时会把启动**卡死在取色器上**。
  ⚠️ 「自定义…」的 userData 是**无效 QColor**（用「有效 / 无效」区分，比另存一个魔数下标稳，
  以后往色表里加减颜色不用改判断）；用户在该项上取消取色时要把下拉退回实际颜色对应的那一项，
  否则会错位成「下拉写着自定义、色块却是上一个颜色」。
- **选中底图 = 预览立刻出图**（2026-10-07 用户要求）：`syncBackgroundPreview()` 把当前纸张铺到预览画布，
  **五个调用点**收口 —— 启动（构造函数末尾）/ 内置下拉 `onBgComboChanged` / `onPickBackground` /
  载入预设 / 拖图进来。以前只有点「生成预览」才第一次出图，选了什么纸在界面上完全看不出来。
  它同时 `pages_.clear()` + 隐藏页码行 + `exportBtn_->setEnabled(false)`：换了纸，旧结果就是错的，必须作废。
  ⚠️ **别自己 `fitView()`**：`ImageCanvas::setImage` 在「从空到有 / 尺寸变了」时内部会 fit，
  而渲染结果与底图**同尺寸** → 生成时不会重置用户调好的缩放；`onRenderFinished` 里原来的
  `if (first) fitView()` 因此删掉（否则「底图预览后手动缩放 → 首次生成」会被打回默认视角）。
  ⚠️ **渲染是异步的，换纸要带代次**：`bgGeneration_` 在 `syncBackgroundPreview()` 里 +1、
  `renderGeneration_` 在 `onRender()` 里记下，`onRenderFinished` 开头不等就丢弃结果
  （否则「点了生成又马上换纸」时新纸上会冒出旧纸的字迹）。
- `种子`（10 位，最大 2000000000）= `ParamCard::hugSpin(seed_)` **+ `seed_->setMinimumWidth(70)`**：
  hugSpin 按「最长值」给 112 逻辑像素（10 位全显示），`setMinimumWidth` 把下限放开让它在窄卡里能压缩。
  ⚠️ **不能改成「不设宽度 + `addRow` 吃余量」**：Tab 2 的卡片宽到 380（内容区 354）时种子框会被
  `addRow` 的 stretch 拉到 326，与同卡其它数字框（94 / 99）完全不成比例（实测就是踩了这个）。
  ⚠️ 也**不能只用 hugSpin 不给下限**：窄卡内容区只有 122，112 + 「种子」标签 24 + 间距 4 = 140 > 122
  → 数字框右侧的上下箭头被卡片边框裁掉。setMinimumWidth(70) < 122−24−4 = 94，所以两档宽度都安全。
  实测：Tab 2（卡宽 380）里种子框 = 168 物理像素 = 112 逻辑，未被拉伸。
  （旧记录：3 卡时代给 110 宽，默认 68 只显示 6 位、96 仍差一位。）
  下拉框放不下长名字时靠 `syncAssetComboTips()` 把完整名字写进 tooltip 兜底。
- **名称 → 控件的间距已统一成 4 逻辑像素**（第三十三阶段·续 5）：本页 `内置 + 下拉框`、
  `旋转 + 数字框`、`种子 + 数字框` 四处走 `addInlineRow` 且**用默认 spacing**，
  而它原来的默认是 10，比同一张卡里的「字号 + 数字框」(4) 空出一截（用户反馈「输入框离文字太远」）。
  → 把 `addInlineRow` 默认 spacing 改成 **4**（其余页面都显式传了 spacing：docclean 5/6/4/0、
  compress 0、mosaic 4，故不受影响）。`addPairRow` 半栏内固定 4、`addRow` 也是 4。
- 操作区：`生成预览`(accent) · **[`打开` | `导出`] 一行两列**（`addActionRow(openDirBtn_, exportBtn_)`，
  紧跟主操作）· `addActionGap(10)` · `参数重置`。
  ⚠️ 并排后每个按钮只有 ~67 逻辑像素 → **文字必须缩到 2 字**；无障碍名用 `setAccessibleName()` 还原成
  「打开输出目录」「导出图片」（`docs/_hwsim_export.ps1` 按后者定位）。`addOpenOutDirAction` 的第三个
  参数就是给这种窄场合传短文字用的（无障碍名不变）。
- 工作区 `makeSplitter({左, 右}, {3, 2}, {760, 380})`：左 = `CanvasPane("预览")` + 页码行 + 提示行；
  右 = 「文字内容」标题 + 字数统计 + `QPlainTextEdit`。
- **`导出图片` 的可用性取决于 `pages_`** → `onRenderFinished()` 里必须 **先 `pages_ = r.pages` 再 `setBusy(false)`**
  （写反了按钮会一直是灰的）。
- 参数改动**防抖 500ms 自动重绘**（只在已经出过图之后，避免一进页面就狂算）。
- 后台渲染 `QtConcurrent::run` + `QFutureWatcher`；同类任务只允许一个在跑，后来的用 `renderPending_` 合并。
- 扩展（参考软件没有的）：`按格子排版` 复选框（**现挂在「字距与行距」卡里** —— 它的步进就是
  「字距 + 字号」，本来就绑在一起）、`随机种子`（0=每次随机，非 0 可复现）、多页页码下拉。
- ⚠️ **`accessibleName` 不能和可见文字重名**：右侧标题 QLabel 文字是「文字内容」，输入框就得叫「文字输入框」；
  预设下拉不能叫「参数预设」（Tab 改名后虽不再直接撞车，但这条约束要一直守住）。重名会让 UIA 命中错的那个元素。
- 参数持久化 `config/hwsim.ini` 组名 `"hwsim"`：第三十三阶段改走 `ParamBinder`
  （18 条 `binder_.bind` + `bindPath("fontPath"/"bgPath"/"outDir")`；原 `currentState()`/`captureDefaults()`/`loading_` 已删）。
  预设文件是**纯文本 18 行**（不是 ini），`loadPresetFile()` 读出后直接 `binder_.apply(state)`（LoadingGuard 自动屏蔽回写）。
  ⚠️ `loadSettings()`/`applyState()` 里**路径先落地**再写控件（同 docclean / mosaic 的通病）。

### 离线自检（`tools/coretest.cpp` 的「=== 手写模拟」段）
从 `../resources/hwsim` 找素材（兜底 `data/hwsim`），`QFontDatabase::addApplicationFont` 加载字体
（⚠️ **coretest 因此改用 `QGuiApplication`**，`QFontDatabase` 在 `QCoreApplication` 下不可用），
渲染固定种子样本落盘，并断言：同种子可复现、深色像素占比、网格模式可出图、超长文本续页、非法参数被拦。



## 证件照制作（`src/features/idphoto/`，证照之星复刻）

**算法层（全部可进 coretest）**
- `IdSpecs`：23 条规格 / 5 分类（常用·证件·签证·考试与职业·生活），`pxW/pxH>0` 覆盖 mm/dpi 换算
  （考试报名类官方只给像素，如四六级 144×192）。`headTopPct/eyePct` 是裁剪模板两条辅助线的位置。
  ⚠️ 分类/名称是中文 const char*，出规格表**必须 `QString::fromUtf8`**——用 QLatin1String 会乱码（踩过）。
- `IdMatting`：纯色背景抠图 = 四边种子泛洪（全局容差 tol + 邻接容差 tol/2，且邻接候选须离参考色
  1.6·tol 内防漂移）→ fg 占比 5%~95% 之外放弃（原样返回）→ 形态学收缩/扩张 → 盒式模糊羽化。
  `estimateHeadCrop`：肤色（YCbCr 宽域）最大连通域定位，面部高 = min(盒高, 盒宽×1.35) 压掉肩膀
  （早先用「逐行宽度突变找肩线」会在头顶窄行误触发，整框报废）；眼线=面部高 42%，反解裁剪框。
- `IdPipeline::runIdPipeline` 是**唯一真源**（预览/保存/排版/coretest 同一入口）：
  缩放到规格 px → autoWb/磨皮（换底前）→ 抠图 → LUT 调色（mapOpaque 跳过 alpha=0，纯底不被染色）
  → 锐化按 alpha==255 回贴（卷积会越透明边界采样）→ 铺底。Filters::sharpen 转 RGB32 丢 alpha，回贴守住了。
- `IdLayout`：纸张**竖向基准** mm（六寸 102×152！A4 210×297），横放 transpose；`maxGrid` 钳行列上限；
  `layoutSheet` 居中网格 + 虚线裁切线 + 每格证件号码。

**UI 层**
- ⚠️ **本页没有「处理范围」**（2026-10-08 用户明确排除）：证件照一次只做一张，成品就是当前选中的那张。
  左栏 `files_` 建好后立刻 `files_->setScopeSelectorVisible(false)`，标题行只留「图片列表」+ 视图切换按钮
  —— 摆一个按了没反应的控件比不摆更糟。（另一个没有的是手写模拟，它压根没有 `ImageListPanel`。）
- `ImageCanvas::setCropAspect` 锁比例裁剪：角点手柄对角为锚、边中点手柄沿中轴对称展开，钳回图像范围。
  辅助线（头顶/眼线）用既有 `setOverlayLines` 随 cropChanged 重算。
- 原图画布**不挂标尺**（源图 dpi 未知，毫米刻度密成一团没意义）；成品挂 Mm 且 `setDpi(spec.dpi)`。
- 背景色/规格 id 走 `binder_.bindValue`（回调对）；背景图路径 bindPath（重置保留）。
- 排版打印 = 模态 QDialog：排版预览 + 打印（QPrinter）+ 保存整版图。

### 重构与优化（同日第二轮）
- **去色晕**：`cutoutColorKey` 羽化后半透明像素按 `fg=(px−(1−α)·bg)/α` 反解，bg 取 3×3 邻域
  不透明背景均值、取不到退全局参考色；必须放在「写 alpha」**之前**两段式。
- **头发感知**：`estimateHeadCrop` 在肤色框顶往上扫 `qGray<90` 且覆盖 ≥15% 盒宽的行（上限
  faceH×0.6），锚点移到发顶；眼线仍按肤色框 `top + faceH×0.42`。
- `runIdPipeline(..., bool* mattingApplied)`：稀疏采样 alpha<200 判定抠图是否生效（兜底返回
  原图时全 255 → false）；预览 watcher 类型随之变 `QFutureWatcher<QPair<QImage,bool>>`。
- **ImageCanvas 两条新规**：① Crop 模式改「框外压暗」(20,23,28,96) 取代框内 tint；
  ② `resizeEvent` 里 `!userZoomed_` 就 `fitView()`——滚轮缩放过则永不自动适配；fitView 清标记。
  方向键微调裁剪框（Shift=10px）需 `setFocusPolicy(ClickFocus)`。
- **顺序雷**：`buildSheetTab` 末尾调 `syncRowColLimits` 时 gap_ 还是 nullptr → 段错误
  （症状：进程活着无窗口，gdb 才能看到 SIGSEGV）；守卫写成 `!cols_||!rows_||!gap_||!landscape_||!paper_`。
  `applyCurrentToCanvas` 必须 `updateSpecUi()`（设 cropAspect）**先于** `ensureDefaultCrop()`。
- ini 恢复兜底：存下的 specId 在下拉里找不到 → 直接采用下拉当前项，防「显示 A 出图 B」。

### 图标轻量化 + 目录树（同日第五轮，最终口径）
- 风格定档：**regular 圆角描边为主**（fill 只留 chevronDown/chevronUp/run/stop 四个）。
  语义修正：compress=arrows-in-line-horizontal（原 file-zip 语义不符）、新增 load=
  download-simple（马赛克「载入」原用对勾）、upLevel=arrow-bend-up-left（树「向上一级」）。
- 导航图标随选中态变色：addNavItem 里 connect(toggled) 重取 Theme::icon(…, kAccentHover)。
- 目录树：iconSize 22×20 / 缩进 14（用户反馈「每行过高」）；路径栏 pathLabel_ → pathEdit_
  （QLineEdit#TreePath，回车 navigateTo，不存在橙框 900ms）；「向上一级」按钮 + Backspace
  快捷键 goUpLevel()；缩略图目标尺寸同步减半。
- ⚠️⚠️ **kStyleTemplate 截断事故**：正则式区间替换 [mapping-start : 'QPixmap glyphPixmap'
  首次出现处] 把中间的整个 QSS 模板删了（'QPixmap glyphPixmap' 的首次匹配是 arrowUrl 前的
  **前向声明**，不是定义！）。无 git，靠「QSS 是 exe 里的编译期字面量、截断后没有成功链接过」
  从 ImageTool.exe 的 .rdata 提取救回（定位 `QWidget {
    color: {{text}}`，NUL 截尾）。
  **规矩：无版本控制时，大段替换必须先备份原文件；声明性搜索锚点要确认唯一性与语义。**

### 图标系统（同日第四轮，Phosphor）
- `Theme::icon` API 不变（语义名/px/颜色），`glyphPixmap` 改为 **QSvgRenderer 渲染**：
  读 `:/icons/<style>/<语义名>.svg` → 替换根节点 `fill="currentColor"` 为目标色 → 2x 超采样
  → `setDevicePixelRatio(2.0)`。映射表在 `iconResource()`（匿名 ns），新增图标 =
  下载 SVG 进 `resources/icons/<style>/` + 登记一行；资源经 `qt_add_resources(BASE=icons 目录)`，
  ⚠️ FILES 必须是**相对路径**（GLOB 加 RELATIVE），绝对路径会让 CMake 报 QT_RESOURCE_ALIAS 错。
  ⚠️ `arrowUrl`（下拉框/数字框箭头的 QSS data-url）也走 glyphPixmap，二者有声明顺序依赖，
  glyphPixmap 在 arrowUrl 之后定义 → 需要前向声明。
- Phosphor 取图：cdn.jsdelivr.net/npm/@phosphor-icons/core@2.1.1/assets/<style>/<name>-<style>.svg
  （regular 的文件**无后缀**：regular/minus.svg）；fill 圆角饱满，窗口按钮用 regular。
- **图标只有「填充路径」一种画法**：全库 93 个 SVG 里 `grep stroke` = 0，挖空靠 path 自身
  （外轮廓 + 内轮廓两条子路径，nonzero 反向绕）。`glyphPixmap` 原本只替换 `fill="currentColor"`；
  2026-10-09 起**同时替换 `stroke="currentColor"`**（纯新增，老图标无一使用，零回归）——
  为镜像图标那「描边的一半」用 stroke 画（比手工挖空稳、圆角自然）。QSvgRenderer **不认**
  currentColor，不换色会退成黑色。
- **镜像图标 `flipH` / `flipV`（2026-10-09 定稿）**：同一个三角形被镜像轴一分为二，一半实心一半描边。
  `flipH` = 朝上的三角形被竖轴切开（左实右空）＝左右镜像；`flipV` = 朝右的三角形被横轴切开（上空下实）＝上下镜像。
  ⚠️ **左右镜像绝不能借用 `invert`**（半圆）：那个字形在「文档漂白」页是**反色**、在裁剪卡里是**反转比例**，
  借用一次就把那两处也带跑偏。使用点：小工具条 `miniFlipH_/miniFlipV_` + 「图像」页 `水平翻转/垂直翻转`；
  `invert` 仍归 `DocCleanPage` 反色与 `cropInvert_` 反转比例。
- **缩放入口一对 `fitFrame` / `actualSize`（2026-10-09 新增，全部页面统一）**：
  `fitFrame` = 方框轮廓 + 四角**小方点**（对角外偏）；`actualSize` = 「1」+ 点 + 「1」+ 下划线。
  ⚠️ **别再拿 `fitSize` 当「适应窗口」**：它的 path 渲染出来是个**字母 T**（实测，同 `move`/`text` 那个坑）；
  `fit` 是两条斜箭头，语义是「放大」。⚠️ **`oneToOne` 也不能用**（圆角方框 + 数字 1），
  与小工具条里「1:1」的文字观感对不上。四角标记**别画 `<circle>`** —— 15px 下渲染成圆斑，
  要用 `<rect rx=9>`；外偏量按参考图定在 x=14/206、y=26/194。
- 画布标题行按键统一样式：马赛克「实时预览/网格」与「1:1」去掉 flat 属性 → 边框+底色；
  勾选态仍是 QPushButton[toggle] 的强调色底。CanvasPane::addHeadWidget 统一打 inHead 属性
  （QCheckBox[inHead] chip 规则已就位，隐藏 indicator、选中态强调色）。
- 目录树：ensurePopulated 改 QCollator numericMode 自然排序（文件夹在前）；图片 tooltip 带大小；
  右键菜单「在资源管理器中打开/显示（explorer /select）」+「复制完整路径」。

### 布局精简（同日第三轮，最终口径）
- Tab 合并成两页：「规格与抠图」（规格模板/抠图/背景）、「色彩与输出」（色彩优化/排版/输出）。
- **操作区保持 156 单列**（与其他模块一致），只留一键完成/保存成品/排版打印/参数重置 4 个动作；
  「智能裁剪」按钮 +「显示裁剪框」复选框以 `addEvenRow` 放进规格模板卡（6 行 → 4 行）。
  ⚠️ **Cut 37 已删「智能裁剪」与「设置尺寸…」两个自创入口**（用户裁定原版无此二者）：规格卡
  第 1 行现只剩「规格设置」按钮 + 「显示裁剪框」勾选框（`addWidget` 单控件满行）；Cut 35 起
  操作区第 2 行是「打印 | 保存」并排（原「保存成品/排版打印」两整行）。
  ⚠️ **Cut 39 又把裁剪入口补回来了**（这次是**原版真有**的）：对应原版主菜单 `PM_PhotoCut`
  的两项「自动裁切 / 手动裁切」（第三项「自定义尺寸裁切」`Visible=False` 不复刻）。
  **Cut 40 按用户裁定去掉下拉外壳** ⇒ 规格卡第 2 行 = 手拼一行三控
  `[自动裁切][手动裁切][☑ 显示裁剪框]`（两钮 `Ignored`+stretch=1 等分，勾选框 stretch=0 贴右；
  objectName `Btn_AutoCut` / `Btn_ManualCut`；卡片高度不变、仍 4 行）。
  ⚠️ 曾做过「操作区两列网格」（ToolPage::setActionColumns + colSpan），因 156 宽的单元格
  （67px）放不下 4 字图标按钮、加宽又违背同宽诉求而**放弃并还原** —— 别再走这条路，
  降操作区高度的正解是把动作移进参数卡。
- **参数双列**：抠图卡 = 自动抠图 + 容差（独占）+「边缘羽化|收缩」pair；背景卡 = 类型 +
  「渐变至|方向」pair + 色板 +「方向|背景图」pair；排版卡 =「纸张|方向」pair +「列|行」even
  +「自动排满|裁切线」even + 间距 + 号码。⚠️ 手动建的 `paper_` 下拉不要先 `addComboRow` 再
  `addPairRow` —— 会把控件从第一行拽走，留一行孤立标签（踩过）；要并排就手动 new + hugContents。
- 复选框文案缩短（自动排满/裁切线/横放/横向），完整语义放 tooltip。
- **卡底提示全删（2026-10-08，用户要求「能省则省」）**：4 条 `addHint` 归零，信息改挂控件 tooltip ——
  「裁剪框锁定比例/拖手柄/方向键」→ `cropShow_`；「容差越小越保守」→ `tolerance_`；
  「发丝自动去色晕」→ `mattingOn_`；「磨皮只作用于肤色」→ `smooth_`；
  「纯色/渐变/图片各用什么」→ `bgKind_`（原来那句「其余背景取颜色」与 `bgImageBtn_` 的 tooltip 重复，直接删）。
  ⚠️ 两个 Tab 的卡片行高 268 → **244 物理像素**（178.7 → 162.7 逻辑），**已经触底**：
  再矮不了是因为右侧操作列（4 个动作 + 重置）自然高就是 244。想让本页更紧凑得先动操作列。

## 图像超分与增强（`src/features/superres/`，第六模块，2026-10-06）
- 引擎：**进程内 ONNX Runtime**（`Onnx.h/.cpp` 用 `LoadLibrary` 取 `OrtGetApiBase`，不链导入库），
  EP 顺序 DML（DirectML，任意 DX12 显卡）→ CPU。`OnnxSession::create(model, device)` 里
  `device != "cpu"` 就先试 DML，**失败静默回退 CPU**（所以 "auto" 与 "dml" 实际是同一条路）。
  模型：`<modelsRoot>/onnx/*.onnx`（超分 4 个）+ `matting/u2netp.onnx` + `face/*` + `ddcolor/*`；
  开发布局 `build/../superres/models`，发布布局 `<exe>/data/superres/models`。
- 四种模式：AI 超分放大（tile/padding 切片、可二次放大 16x）/ 背景移除（u2netp，二值或软边缘）/
  人像增强（GFPGAN + 人脸检测 + 解析）/ 黑白照上色（DDColor large/tiny）。
- **模式矩阵**（`updateModeUi()` 按模式整行显隐 + 自动换默认后缀；2026-10-06 四模式端到端实测全过）：

  | combo key | 界面名 | 默认后缀 | 专属参数行 | 引擎模型 |
  |---|---|---|---|---|
  | `upscale` | AI 超分放大 | `_x4`（16x 勾选时 `_x16`） | 超分模型、二次放大至 16x、**切片/重叠** | `onnx/RealESRGAN_*.onnx` 4 个 |
  | `matting` | 背景移除（抠图） | `_cut` | 边缘（二值/软边缘） | `matting/u2netp.onnx` |
  | `face` | 人像增强 | `_enhanced` | 背景同步 2x 超分 | `face/GFPGANv1.4 + detection_Resnet50_Final + parsing_parsenet` |
  | `color` | 黑白照上色 | `_color` | 上色模型（large/tiny） | `ddcolor/ddcolor_modelscope.onnx` |

  ⚠️ **切片/重叠（`tileRow_/paddingRow_`）只在 upscale 显示** —— u2netp/GFPGAN/DDColor 都不用切片，
  留在界面上会让人以为调了有用。后缀换默认值的条件是「当前后缀为空**或**等于任一模式的默认后缀
  （含 `_x16`）」⇒ 用户手改过的后缀不会被覆盖。
- **端到端实测判据与量级**（用 `tools/srmodes.cpp` 跑，见 `TOOLING.md`；这些数字是「正常」的基线，
  以后回归时对照）：超分输出尺寸 = 输入 × scale（x4plus/x2plus/anime6b/general 全对，16x = ×16）；
  锐度 9~15 而双线性放大只有 4.7（**这是「超分」不是「插值」的硬证据**）；抠图二值 alpha 恰 2 档、
  软边缘 200+ 档、四角 alpha = 0、前景占比约 37%（寿司照）；人像增强检测人脸 1 张、尺寸不变、
  脸部中心 240×240 区域平均差 4.7（**整图平均只有 1.2 —— 因为修复只作用于脸，别用整图均值判断有没有生效**）；
  上色输入饱和度 0.000 → 输出约 0.4、96% 像素有色。
- ⚠️ **首次创建 DML 会话会打一条 `[E:onnxruntime:] … DmlGraphFusionHelper.cpp(588) … 80070057` 到 stderr，
  这是无害的**：某个算子图融合失败后 ONNX Runtime 自行回退到通用实现。证据：`dmlActive()` 仍为 true、
  GPU 比 CPU 快 4.7~6.8×、两者输出**平均差 0.16 / 最大差 3（/255，纯浮点取整差）**。
  GUI 是 WIN32 子系统没有控制台，用户看不到；**不要**为了消掉它去调 log severity，那会连真错误一起吞掉。
- 界面：单 Tab 3 卡（模式与模型 / 输出 / 引擎与性能）；动作区 开始处理(accent) + 打开输出目录 + 参数重置
  ——**不设「停止」**（与另四模块一致，取消能力留在 `Engine::cancel()`，管线每个 tile 边界检查）。
- **推理设备下拉只有 GPU（DirectML）/ CPU 两项**，没有「自动」档：GPU 可用性靠**后台真建一个 DML 会话**
  探测（`startDeviceProbe()`，用最小的 u2netp 建会话；`OnnxSession::dmlActive()` 判断是否真落在 DML 上，
  **不是**看 dll 在不在），探到不可用就把 GPU 项置灰不可选、自动落到 CPU、原因进 tooltip 与「引擎就绪 · %1」
  提示行；探测期间不禁用（「没验过」≠「不可用」）。详见「UI 组件硬规则 · Theme/样式表」里的置灰画法。
- ⚠️ 探测结果回写选中项时**不要存 ini**（`deviceSync_` 守卫）：否则某次没探到 GPU 就把用户选的 `dml`
  写成 `cpu`，下次再也自动不回去。
- **「模型目录」= 一个占满整行的目录按钮**（2026-10-08 用户要求「那个参数变成一个按键」）：
  `Theme::glyphButton("folder", …)` + `card->addWidget(engineBtn_)`，**没有 QLineEdit**。
  文字 = `模型目录：<目录名末段>`，tooltip = 目录里该有什么 + 完整路径（`syncEngineButton()`）。
  `engineDir_` 是唯一真源（`bindPath("engineRoot", &engineDir_)` 只读写它）；`refreshEnv()` 里
  **不要再写 `engineDir_ = engineRoot_->text();`** —— 那会把刚探测/刚选好的目录覆盖回旧值。
  调用点三处：构造函数（模型根自动探测之后）、`engineBtn_` 点击后、`onResetParams()`。
  代价：**不能手打路径**，只能走目录选择对话框（这正是用户要的）。
- 「引擎与性能」卡里 `切片`/`重叠` 是**一行两列严格等分**（`card->addHalfRow(6)` + `putSpin`：半栏里
  `addWidget(label)` + `addWidget(spin, 1)`，数字框吃满半栏 ⇒ 两框等宽）。`tileRow_/paddingRow_` 存
  `halves.*->parentWidget()`，供 `mode=matting` 时整行隐藏（已实测隐藏/显示都正常）。
  ⚠️ **别自己 new QWidget + QHBoxLayout 拼这一行**：两半会按 sizeHint 抢宽度（一宽一窄），
  且裸 QWidget 被全局 `QWidget{background}` 刷出灰底横带（用户明确要求「不要底色」）。
- 工作区（`buildWorkArea()`）：**纵向分割器两格** —— 上「预览」(`CanvasPane`)、下「结果表」，
  `split->setSizes({480, 180})` + `results_->setMinimumHeight(110)`，**与「批量压缩」页完全同构**。
  演进史（别再往回改）：第三轮曾是「表 + 日志」两窗格 + 8px 灰把手 → 第四轮套零间距容器拼成一块
  （高度 201→173）→ **第五轮把日志整个删掉**（用户「下部分的红框不要了」）。
- **处理范围（2026-10-08）**：`onRun()` 里 `files_->scopeAll() ? collectWorkSet() : {files_->currentImage()}`；
  单张模式不做产物后缀过滤，也不再报「产物均已存在，已全部跳过」（那句只属于列表模式）。
  新增 `refreshRunTip()` + `scopeChanged` 连接；`bind("scope", …)` 在构造函数绑定表末尾
  （该页 `captureDefaults()` 本来就在 `buildWorkArea()` 之后，只多一行 bind）。
  `binder_.reset(...)` 的 resets 文案加了「处理范围」。实测：列表全部 → 3 张全出（`t0_x2.png`…），
  当前图片 → 只出 1 张。
- 结果表 5 列：`文件 | 尺寸 | 结果 | 耗时 | 输出`，列序常量
  `enum ResultCol { ColFile, ColSize, ColResult, ColElapsed, ColOut }`（文件头匿名 namespace）。
  ⚠️ **全页只用常量取列，别写裸下标** —— 加一列时漏改一处就静默串列（踩过：右键菜单/进度行）。
  「尺寸」列：`fileStarted` 先填原始尺寸，`fileFinished` 升级成 `原始 → 产物`；
  `imageSizeText()` 走 `QImageReader::size()`（只读文件头，不解码像素，逐文件调不心疼）。
- 原「运行日志」的信息去向（日志区已删，别再找 `log_`）：
  失败原因 → 结果列 + 该行 tooltip；开始横幅/结束汇总 → 页脚 `totalLabel_`；
  引擎加载错误（`Engine::logLine`）→ 页脚 `totalLabel_` + tooltip；
  引擎未就绪的缺失清单 → **结果表空态提示** `emptyHint_`。
- 空态提示 `emptyHint_`：`results_->viewport()` 的**子控件**，跟随视口尺寸居中铺满
  （`updateEmptyHint()` 管文案与显隐，`eventFilter` 管视口 resize），样式 `#TableEmptyHint`。
  文案三段：引擎未就绪（缺 N 项）/ 待处理 N 张 / 请先选目录。⚠️ 表格里没有行时才显示。
  ⚠️ **绝不能设 `Qt::WA_TransparentForMouseEvents`** —— 鼠标穿透的控件收不到 ToolTip 事件，
  挂在上面的「缺失清单」tooltip 永远不弹（踩过）。
  ⚠️ 它**不在 UIA 树里**（Qt 的 item view 只暴露 item，不暴露 viewport 的其它子控件）→
  验证只能靠 `docs/_tipshot.ps1 -At x,y` 按截图坐标悬停，见 `TOOLING.md`。
- ⚠️ 引擎目录自愈（`modelsOk` 只查 `matting/u2netp.onnx`，不满足就换成第一个默认根**并写回 ini**）
  让「验未就绪路径」变复杂 —— 造法见 `TOOLING.md`。

## 图像编辑（`src/features/edit/`，第七模块，2026-10-08；复刻 GiliSoft Image Watermark Master）

**不复用 `WorkbenchPage` 四区骨架**，自己分三区：`EditToolBar`（标签栏：图像/裁剪/抹除/绘制/滤镜/文字）
+ `EditMiniBar`（常驻小工具条）+ `EditCanvas` + `EditControlArea`（右侧固定 **300** 宽，`#EditControlArea`
白底）。**没有左栏图片列表**，所以也不走 `makeCanvasPane()`。

- **`EditCanvas` 是编辑专用画布控件（不是 `ImageCanvas` 的子类）**：一个控件同时承担
  浏览 / 选区（画笔·橡皮·矩形·多边形·套索）/ 绘制（直线·曲线·矩形·椭圆·箭头）/ 文字 四套交互，
  同一时间只启用一套（由当前工具决定）。图像数据不在这里改 —— 它只把动作翻译成图像坐标的选区/形状后发信号。
  · ⚠️ 画布空态**仍走 `CanvasDropZone`**（`EditCanvas::dropZone()` / `layoutDropZone()` / `syncDropZone()`），
    几何用 `CanvasDropZone::geometryIn(size())`，与六个功能页**逐像素一致**（用户 2026-10-09 要求）。见「画布区」那节。
- **`EditSession` 是撤销栈**：`push(EditOp)` / `canUndo()` / `canRedo()`。绘制/文字/滤镜都复用
  `EditOp::Type::Text` 这条「叠加一张预先画好的图」的路（`textOverlay`），
  **一次操作 = 一次撤销**（滤镜+自动优化要合成一次 push，分两步会破坏这个不变式）。
- **抹除算法（`Inpaint.*`，2026-10-10 重构后拆成 8 个文件）**五种填充：
  `Smooth`/`Edge`/`Texture`/`Ai`/`Texture2`，默认 `Texture`。全部是本地算法、不联网。
  `kPatch = clamp(holeSpan/6, 9, 21) | 1`、`kIter = 5`，PatchMatch + 泊松式融合。
  · **实测性能**：1200×800 图、440×240 选区（约占 11%）→ **2.3~2.6 s**；跑在 `QtConcurrent` 工作线程上，
    期间界面照常响应，状态栏显示「处理中…」、跑完显示「已抹除 · 用时 xxxx ms」。
    成本 ≈ 正比于选区面积 × log(搜索窗) —— 大图 + 大选区会到几十秒，这是算法固有代价，不是卡死。
  · ⚠️ **忙碌光标**：`EditPage::setBusy()` 的 set/restore 必须严格配对（曾经写成
    `set(busy?Wait:Arrow)+if(!busy)restore()`，导致 Wait 永久留在 override 栈上 → 「点移除后卡住、鼠标转圈」）。
    详见 `RULES.md`。
  · 验证台架 `docs/_editremove.ps1`（真实鼠标涂选区 → 点移除 → 截图 + 光标断言），见 `TOOLING.md`。

### 图像编辑模块 · 2026-10-10 重构后的文件结构与不变式

> 用户要求：「按照软件工程以专业的角度重构图像编辑模块、优化代码」+「全部重构，但要保证**抹除方式的效果**和重构前一致」。
> 硬验收线 = `tools/erasehash.exe` 的 46 例 + TOTAL 与 `docs/_erasehash_baseline.txt` **逐字节相同**。

**抹除算法（`src/features/edit/`，原 `Inpaint.cpp` 4601 行 → 8 个文件）**

| 文件 | 内容 |
|---|---|
| `Inpaint.cpp` | 只剩 `removeRegion()` 分派 + `maskToBits`/`dilateBits`/`holeBounds`（约 195 行） |
| `InpaintInternal.h` | `namespace algo::detail`：`kDir[8][2]`、`M2Rand`、5 个 fill 入口原型 |
| `MsvcSort.h` | **唯一**一份 MSVC introsort 复刻 + `HeapPop` 策略模板（`awSort`/`hpSort`） |
| `FillBasic.cpp` | `fillSmooth` + `fillEdge` |
| `FillTexture.cpp` | m2（AntiWatermark Texture）+ `textureOutsideBand` |
| `FillAi.cpp` | AI 引擎 |
| `FillTexture2.cpp` | HitPaw 引擎（`fillTexture2`） |
| `MaskOps.cpp` | 公开掩码工具（`makeMask`/`drawCircle`/`drawLine`/`fillRect`/`fillPolygon`/`inverted`/…） |

- ⚠️⚠️ **两处「MSVC introsort 复刻」原本就不一样，不能合并**：堆排序收尾 ——
  AntiWatermark 是 `val=a[last]; a[last]=a[first]`（MSVC `_Pop_heap_unchecked`），
  HitPaw 是 `swap(a[first],a[last-1]); val=a[last-1]`。差异只用 `HeapPop` 策略参数隔离。
  自证探针 `docs/_msvcsort_equiv.cpp`：846 组（size 0..5000 × keyRange 1/2/5/17/1e6 × 3 ideal 含强制堆排序
  + 2 万等键）**差异 0**。⚠️ 46 例 erasehash 覆盖不到等键 tie-break —— 首次错误合并时它和 coretest **都过**了，
  是等价性探针才抓出来的。**先建探针再合并。**
- ⚠️ 拆分后 `Inpaint.cpp` 用 `detail::fillXxx(...)` 显式限定；其余仍在各文件匿名命名空间。

**页面（`src/features/edit/ui/`，原 `EditPage.cpp` 2259 行 → 7 个 TU + 1 内部头）**

| 文件 | 内容 |
|---|---|
| `EditPage.cpp` | 构造/析构、① 标签栏 / ② 画布区 / ③ 控制区搭建、`tool`/`setTool`/`applyToolToCanvas`、载入 |
| `EditPageCards.cpp` | 5 张工具卡片（`makeCropCard`/`makeRemoveCard`/`makeDrawCard`/`makeFilterCard`/`makeTextCard`） |
| `EditPageWire.cpp` | `wireSignals`（全页唯一的 connect 集中地） |
| `EditPageActions.cpp` | 各工具动作（旋转/翻转/裁剪/抹除/绘制/滤镜/文字/存盘） |
| `EditPageCanvas.cpp` | 画布回调（选区、形状、裁剪框、文字框、缩放） |
| `EditPageState.cpp` | `setBusy` + `refreshXxx` 系列 + `commit`/`renderShapes` 等辅助 |
| `EditPageEvents.cpp` | 拖放 / 键盘 / `eventFilter` |
| `EditPageInternal.h` | `namespace editpage`：界面口径常量（`kRemoveModes`/`kCropRatios`/`kPresetColors`/`kBrush*`/…）+ `availableFonts()`/`isTextEntry()` |

- ⚠️ C++ 没有「部分类」：同一个类的成员函数可以分散在多个 TU（链接期合并）。**加新成员函数要先挑文件**
  （按上表口径），别随手塞进 `EditPage.cpp`。`EditPageInternal.h` 同时充当 7 个分片的公共前置头
  （项目头 + 共用 Qt 头都收在那里），每个分片只需一行 include。
- ⚠️ 各分片开头有 `using namespace editpage;`（有注释说明）：`editpage` 是本页私有命名空间，
  放开名字查找是为了让搬过来的函数体**一个字都不改**（拆分只做搬移）。
- ⚠️ `EditCanvas::paintEvent` 同样拆成骨架 + 8 个私有方法：
  `paintImage`/`paintMaskOverlay`/`paintSmartPoints`/`paintShapes`/`paintLiveSelection`/
  `paintLiveShape`/`paintCropFrame`/`paintTextBox` —— **调用次序 = 叠放次序（下→上），别调换**。
- **画布控件（`src/features/edit/ui/`，原 `EditCanvas.cpp` 1125 行 → 4 个 TU + 1 内部头）**

| 文件 | 内容 |
|---|---|
| `EditCanvas.cpp` | 构造、各 `setXxx`/getter、缩放与坐标换算（**视图数学**） |
| `EditCanvasPaint.cpp` | `paintEvent` 骨架 + 8 个分层绘制方法 |
| `EditCanvasInput.cpp` | 鼠标 / 滚轮 / 键盘 / 裁剪框命中与拖动 / 绘制收尾 |
| `EditCanvasDrop.cpp` | 空态投放区（`CanvasDropZone`）与控件事件（show / resize / 拖放） |
| `EditCanvasInternal.h` | `namespace editcanvas`：`kHandleTol`/`kCropHandleMove`/`kMaskOverlayAlpha` |

  · ⚠️ `viewToImage`/`imageToView`/`imageRectView` 是**唯一**的坐标换算口径，交互与绘制都必须走它们。
  · ⚠️ 输入三个函数里「先判模式、再分发」的长 switch **别拆** —— 拆了就看不出「某个模式下这一步会被谁吃掉」。
  · ⚠️ 本页是**唯一**允许弹「打开图片」对话框的入口（画布本体左键点击已摘掉）。
- ★ **`EditSession::pushComputed(op, result)`**：语义与 `push()` 完全一致，唯一差别是不调 `applyOp`、
  直接用调用方算好的图。**界面抹除必须用它** —— 原来 `onRemoveRun` 在工作线程算完 `out` 之后调 `push(op)`，
  `push` 会**丢掉 `out`、在 UI 线程上从头再算一遍**：CPU 翻倍，而且界面正好冻在第二遍上
  （连「已用 x 秒」的 QTimer 都发不出来 —— 「扔线程池」只兑现了一半）。
  · ⚠️ 契约：`result` 必须就是 `applyOp(current_, op)` 的结果。目前只用于 `Type::Remove`；
    类型不是 Remove / 掩码缺失或尺寸不符 / 结果图尺寸不符 → **自动退回 `push()`** 自己算。
  · 等价性由 `erasehash` 的 `== pushComputed ≡ push ==` 段守着（5 模式 × 当场/撤销/重做 + 兜底分支），
    输出末行 `EQ PASS`；**这一段故意排在 `cases`/`TOTAL` 之后**，不搅进 TOTAL 的口径。
- ⚠️ `EditSession` 的撤销/重做是**从基础图重放**（`replayTo`），**没有缓存**（旧头文件注释里写的 `cached_` 并不存在，
  2026-10-10 已改正）。所以操作栈很长时单次撤销会明显变慢 —— 已知限制，别再照旧注释以为有缓存。

## 形状拼图（`src/features/shape/`，第八模块，2026-10-10；复刻 Shape Collage Pro）

参考软件 = `F://WinTools//T-图像处理//图像形状生成`（Qt4，专利 pending）。**行为级复刻**，排布不逐像素对齐。
> ⚠️ 2026-10-11 **同参数一致性审计结论 = 不一致**（原版照片数 30–36 vs 我们 9；覆盖率 62% vs 20%）：
> 审计报告 → `docs/_rev/sc/VERDICT.md`；原版内核反汇编规格 + 复刻计划 → `docs/_rev/sc/ENGINE_SPEC.md`。

**布局（用户指定，与参考软件相反）**：上部分 Tab 参数区 + 右上操作区，下部分**左预览 / 右图片列表**
（参考软件是「左照片列表 / 中预览 / 右参数」）。走标准 `WorkbenchPage` 四区骨架：
`buildParamPages()` 三个 Tab（形状和尺寸 **3 卡** / 外观 3 卡 / 先进 3 卡，**每个 Tab 都 `setPageCardSlots(3)`**
保证卡片逐像素等宽）、`buildActions()`（创建拼贴 · 保存结果 · 参数重置）、
`buildWorkArea()`（`makeSplitter({center, files_}, {1,0}, {910, kFileColumnWidthWide}, "workspace")`）。

⚠️ **2026-11-12 起（用户要求）已互换，上面的旧布局只作历史**：下部分改为**左图片列表 / 右预览**，
`buildWorkArea()` = `makeSplitter({files_, center}, {0,1}, {kFileColumnWidth, 910}, "workspace")`，
与压缩/文档漂白/超分/马赛克同口径；空态提示同步改成「在左侧图片列表里添加照片」。
旧 `[shell] workspace="826,270"` 存档仍能被固定宽栏保护 + stretch 吃掉剩余，不会压窄预览（`layoutgate` B 段）。

⚠️ **2026-10-11 优化三则（用户要求）**：
- **图片列表栏显式加宽 1/3 → 270**（默认 `kFileColumnWidth = 202`）。为此 `WorkbenchPage::setFilePanel()`
  签名开了 per-page 口子：`setFilePanel(ImageListPanel *panel, int width = kFileColumnWidth)`，
  **只有用户明确要求的页才传别的值**（宽度仍然只在这里 `setFixedWidth` 钉死，页面自己不许碰宽度）。
- **预览区关掉中央空态**：`canvas_->setDropZoneEnabled(false)` —— 用户不要那个「点击 / 拖入图片」，
  关掉且从未创建过时 `syncDropZone()` **根本不建** `dropZone_` 子控件。
- **Tab1 必须凑满 3 张卡**（形状 / 尺寸 / 排布）：卡片宽度 = 可用宽 / 卡数，只摆 2 张时右侧空掉整整三分之一。
- **「图片间距」一行摆完**（2026-10-11 修）：`图片间距 [手动] [━━●━━] [59 %]` —— 名称 + 模式按钮 + 滑块 + 数值
  同一行（原版就是一行，见 `docs/_rev/sc/_sc_orig_size_tab.png`）。之前滑块单独占一行、左侧没有任何名称，
  用户反馈「看不出关联性」。⚠️ 卡内容区 410 物理像素，这一行是 `72+6+87+6+滑块+6+115` ⇒ 滑块只剩 ~109 物理（≈73 逻辑），
  已经接近 QSlider 的最小宽；再加控件就会顶破卡片右边框。
- **「图片数目」仍要两行**（名称 + 按钮一行，`全部 / 手动 / 150` 一行）：挤一行要 441 物理 > 410，放不下。

**文件分层**：`ShapeCollage.{h,cpp}`（算法，`namespace shapecollage`，**不许 include QWidget**）+
`ui/ShapePage.{h,cpp}` + `ui/ShapePageCards.cpp`（**9 张卡**的声明式排版）。落 `config/shape.ini`。
导航项 `addNavItem("shape", tr("形状拼图"), "shape", …)`，原插在**手写模拟与超分之间**；**2026-11-12 起移到「马赛克拼图」正下方**（手写模拟顺延到它后面，`MainWindow::buildSidebar()` 与 `pages` 列表同步）；字形 `regular/shape`
（**2026-10-11 重画** = 心形轮廓 + 2 块错落的照片砖。原「圆 + 2×2 方格」不贴合；参考软件自己的图标也是
「心形 + 彩色照片砖」，但缩到导航 ~15px 后必须靠**尺寸差 + 高度错落**拉开层次 —— 试过 3 块砖 = 读成「骷髅脸」、
2 块等高并行 = 「豆豆眼」。）

**参数口径**：四个尺寸参数（拼贴尺寸 / 照片尺寸 / 图片数目 / 图片间距）**恒有且只有一个「自动」**，
由 `resolveAuto()` 从另外三项反解。单位换算固定 300 DPI（`kPrintDpi`）。形状 6 种、背景 3 种。

**参数区间与出厂默认（2026-10-11 逐项对齐参考软件）**：`ShapeCollage.h` 的 `namespace limits`
（`kSpacingMin=0` / `kSpacingBaseMin=25` / `kSpacingBaseMax=200` / `kSpacingMax=500` / `kBorderMaxX10=1000` /
`kRandomnessMax=100` / `kAvgAngleMax=180` / `kMaxAngleMax=180` /
`kShadowBaseX10=50` / `kShadowMaxX10=500` / `kTextSpacingMax=300`）。⚠️ **滑块量程 = 数值 × 10**（边界 3.3% ⇒ 滑块 33）。
出厂默认 = 参考软件出厂 JSON：`autoParam = CollageSize`、`collageW/H = 1280/800`、`spacingPct = 67.0`、
`borderColor = #F3F3F3`、`borderPct = 3.3`、`randomness = 50`、`textBold = false`（Arial 常规体）、
`textFontFamily = "Arial"`（`gui_factory.json` 的 `shape.font.family`，**不是「空 = 系统默认」**）、
`textSpacing = 100`、`animate = true`。
⚠️ 出厂默认 = **build 结束时的控件值**（`ParamBinder`）⇒ **改默认要同时改 `ShapePage.h` 的成员初值**。
⚠️ 单位下拉顺序 = 像素 / 厘米 / 英寸 / 毫米；「随机性」用 `无 ——滑块—— 随机` 静态文本（无独立数值框）。
文案对着参考软件 .qm 的中文译文抄（`docs/_rev/sc/zh_all.txt`，125 条权威译文）。

**阴影偏移量程是「分层」的（2026-10-11 修，探针 `docs/_rev/sc/_scshkey.ps1` + `shkey*.log`）**：
参考软件里这两条滑块**不是** ±50%，而是
- **常态量程 ±5%**（滑块 ±50）—— 出厂值 1.0% 时按 `End`/`Home` 只能走到 ±5.0%；
- 值更大时滑块量程**撑到刚好装下**（5.5 → ±55、7 → ±70、11.5 → ±115、20 → ±200、50 → ±500），
  **X/Y 共用一个量程**（X=20/Y=3 时两条都是 ±200）；数值框固定 ±50%；
- **会话内只增不减**（11.5 拖回 10.5 后按 `End` 仍回 11.5）⇒ 只在「读到/输入更大的值」时长大。
- 复刻实现：`limits::kShadowBaseX10=50`（滑块初始量程）+ `ShapePage::growShadowRange()` /
  `resetShadowRange()`；调用点 = `applyState()` 开头（必须先于 `binder_.apply()`，否则超量程值被夹成 5.0）、
  两个数值框的 `valueChanged`、`onResetParams()`。
- 踩过的坑：探针用 `SendKeys` 往数值框敲「60」，Qt 逐键校验 ⇒ 只留下「6」→ 读回 6.0；
  **别把这种读数当成量程上限**（真上限要按 `End`/`Home` 问滑块）。

**「图片间距」量程也是分层的（2026-10-11 修，探针 `docs/_rev/sc/_scarrange.ps1` + `arrange_*.log`）**：
- **滑块常态量程 25..200（%）** —— 原版出厂值 67 时按 `End`/`Home` 只能走到 200 / 25；我们原来写死 0..500，大了 2.5 倍。
- 值超出去时**滑块量程撑到刚好装下**（300 → 25..300，0 → 0..200），硬上下限 0..500
  （写 1000 / 5000 被夹到 500）；会话内**只增不减**（300 拖回 67 后 `End` 仍回 300）。
- **数值框保持硬量程 0..500**：原版在常态量程下直接敲 300 是能进去的（`sptype2_300.log`）——
  说明被撑大的只有滑块。⚠️ 别把数值框一起收窄，否则用户打不进 >200 的值。
- 复刻实现：`limits::kSpacingMin/kSpacingBaseMin/kSpacingBaseMax/kSpacingMax` +
  `ShapePage::growSpacingRange()` / `resetSpacingRange()`；调用点 = `applyState()` 开头（必须先于 `binder_.apply()`）、
  数值框 `valueChanged`、`onResetParams()`。

**角度数值框的显示格式（2026-10-11 修）**：原版是
`平均角度 = 180°`（**数字与度号之间无空格**）、`最高角度 = ± 180°`（**前缀「± 」**）。
取证 = 原版截图逐列扫暗像素（`_sc_orig_home.png` 平均角度：`0` 止于 x=920、`°` 起于 x=923 ⇒ 2px 正常字距；
而阴影 `−5.0 %` 的 `%` 前有 7px ⇒ 那才是真空格）。
- `ShapePageCards.cpp`：`avgAngleSpin_->setSuffix(tr("°"))`；`maxAngleSpin_->setPrefix(tr("± "))` + `setSuffix(tr("°"))`。
- ⚠️ 别照抄同卡里百分比框的 `" %"` 写法；⚠️ `setPrefix` 必须在最后一次 `hugSpin()` **之前**
  （`longestSpinWidth()` 已把前后缀算进宽度，顺序反了会裁字）。
- 自检 `docs/_shape_angle.ps1` → UIA `ValuePattern` 直接读回文本：`平均旋转角度值 = '0°'`、`最高旋转角度值 = '± 60°'`。

**「观赏布局动画」回放（2026-10-11 新增）**：
- 算法侧 `Result::frames`（`QVector<QImage>`）：`layoutItems()` 里 `record()` 记帧。
  ⚠️⚠️ **落位阶段也必须记帧**（`kPlaceFrames = 12` / `placeStep`）：最远点采样本来就把照片摆得接近终态、
  松弛无事可做，只记松弛过程的话紧凑形状（圆形）相邻帧只有 ~1.3% 像素不同、整段回放**看着像静止画面**。
  做法 = 未落位的照片先堆在**形状质心**（格分支堆在格中心），再逐张落位、每 `placeStep` 张 `record()`。
- ⚠️ **关掉动画时最终位置逐字节不变**：`frames == nullptr` 时 `record()` 是空操作、赋值循环照走
  ⇒ 开不开动画**不影响排布结果**。
- UI 侧 `startAnimation()` / `stepAnimation()` / `stopAnimation(bool showFinal)` / `renderAnimFrame()`：
  `QTimer` **35ms** 一帧；冻结 `animParams_` / `animPhotoPx_`；`animBase_` = 背景 + 形状剪影 + 可选 `animClip_`，
  每帧只重画照片（单层阴影 + 边框 + `drawImage`，末尾 `animClip_` 做 `DestinationIn`）；
  缩略图按 `imageIndex` 缓存（`animThumbs_`，≤192px）。
  ⚠️ `onRun()` / `onResetParams()` / 析构 都要 `stopAnimation(false)`；`onBuildFinished()` 里
  `frames.size() > 1` 才回放，否则直接 `canvas_->setImage(result_)`。

**算法（参考软件官网 how-it-works 的字面翻译）**：初始撒点 → 力导向松弛（排斥 + 包含）+ 步长退火
（`step = 0.9(1−t)² + 0.05`，160 轮）→ **交替投影收尾**（240 轮）。
- ⚠️⚠️ **初始撒点必须是「最远点采样」**，不能是「洗牌后取前 n 个」。12 张从 30+ 个候选里随机取，
  实测会挤成一条**斜带**、心形左上留一大片白 —— 照片看着都在形状里、也都没重叠，肉眼要盯半天才发现。
  改成最远点采样后铺开度 0.4 → 0.8。
- ⚠️⚠️ **排斥力必须用真旋转矩形的最小平移向量（OBB-SAT）**，不能用轴对齐外接框（AABB）。
  184px 的正方形转 60° 后 AABB 是 251px、面积虚大 1.87 倍 ⇒ 等价于要求照片之间留出远超需要的间距，
  心形这种「可用面积只比照片总面积大一点」的形状会**在几何上根本排不下**，表现为收尾阶段
  永远在「推开又推回」之间振荡（实测重叠 54px 消不掉）。换 OBB-MTV 后重叠 → 0px。
- ⚠️⚠️ **包含力（越界回推）力度必须和排斥力同一个量级**。最初只推一个定长单位向量（每轮位移 ≈0.5px），
  排斥按重叠量成比例（每轮可达上百像素）⇒ 照片被甩出形状后**再也回不来**（心形右侧挂着一张只剩细边的照片）。
  改成按**穿透深度**成比例（`PushFlow::at()` 多返回一个 `d`，单位像素）。
- ⚠️⚠️ **收尾阶段取「穿透最深的那个角」的方向与深度，不能取 8 个采样点的平均**：照片横跨细笔画
  （文字 / 定制）时左右两边的推回方向正好相反、平均下来互相抵消 —— 位移恒为 0，迭代再多轮也推不动。
- ⚠️ **`PushFlow` 是低分辨率 BFS 流场**（`kFlowGrid = 160` 格，每格存「指向最近形状内格子」的单位向量
  + 到它的距离），对文字 / 定制这类**非凸**形状也成立（用质心吸引会把照片吸进笔画的空档里）。
  流场是**量化**的：一格 ≈ 画布/160，所以「贴着边界」的照片必然还剩几个像素的读数，判据要给容差。
- ⚠️ **自动照片尺寸还要受「笔画宽度」约束**（`shapeStrokeWidth()`）：按**面积**反解出的尺寸塞不进笔画，
  转个角度对角线就超了，只能戳出去被掩膜裁掉、形状认不出来（实测 "K" 笔画 ≈99px，按面积算出 94px、
  转 60° 后对角线 133px）。做法 = 低分辨率掩膜上的**倒角距离变换**取 90 分位 ×2。
  取 90 分位而不是均值（长条形距离值在 [0,半宽] 上近似均匀，均值×2 只有真宽度的一半）、
  也不是最大值（笔画交汇处的鼓包会顶高）。
- ⚠️⚠️ **形状外的像素靠 `CompositionMode_DestinationIn` 按掩膜裁掉**（`jagged == false` 且非长方形/格）——
  但**这一刀只能落在「照片 + 边框 + 投影」上，背景必须铺满整张页面**。
  用户 2026-10-11 反馈「背景设置应该为整体页面」（截图 `ShapeCollage.exe_20261011_170149.png`：
  黑底 + 定制「爪印」形状时，整张 1668×1604 的页面**全是黑的**，照片只是排成爪印的样子）。
  形状只决定「照片排在哪」和「照片要不要被裁边」，**背景永远铺满整页**。
  旧实现把背景和照片画在同一层、最后一起 `DestinationIn` ⇒ 背景被裁成形状剪影
  （爪印是黑的、页面四角透明，预览里显示成棋盘格）。
  做法（`renderCollage()` 收尾）：背景**画在裁剪之后**，用
  `CompositionMode_DestinationOver` 垫到照片层底下 —— 照片不透明处保留照片、透明处填背景。
  ⚠️ 别改回「先 `out.fill(bgColor)` 再画照片」（背景又会被裁）；也别在 `QPainter` 活着的时候
  调 `out.fill()`（Qt 不允许对正在绘制的图 fill）。
  `BgKind::Transparent` 不补背景 ⇒ 页面保持透明，**这才是「形状剪影 PNG」的正确来源**（四角透明）。
- ⚠️ 动画回放同一条口径：`renderAnimFrame()` 末尾 `animClip_` 做完 `DestinationIn` 之后必须调
  `paintBackgroundUnderneath()`（`ShapePage.cpp` 匿名命名空间的自由函数）把背景补回照片底下 ——
  不补的话回放里是「形状剪影」、两秒后落成品又变成整页，同一份参数前后不一致。

**「文字」入口 = 「文字形的拼贴形状」对话框 + 「更多」旁的「订制形状」方框（2026-10-11 新增，
用户反馈「文字功能完全不一样、更多右边的方框要有文字提示」）**：

原版取证（`docs/_rev/sc/_scshape.ps1` → `shape_*.log`，截图 `_sc_shape_tab1/_sc_shape_fontdlg/_sc_shape_symtab.png`）：
形状卡（`/1/7/1/1/1`）里就 **9 个控件**：`长方形/格/心形/圆形`（左列）· `文字` radio + `形状` 编辑框(45x27 物理) +
`...` 按钮(52x24) · `更多` radio + `订制形状`（**role=41 静态文字，60x60 物理**）。
点 `...` 弹出**独立窗口**「文字形的拼贴形状」（906x659 物理）。

- **新文件** `src/features/shape/ui/TextShapeDialog.{h,cpp}`（`namespace shapeui`）：
  `TextShapePreview`（白底 + 黑字掩膜，`buildShapeMask()` 实时重算；掩膜 255 = 形状内部 ⇒ 画成黑）
  + `TextShapeDialog`（`文字：`+输入框 / 预览 / 字体下拉 + `B`/`I` / `选项`「文字间距」滑块 **0..300** + 数值框 + `垂直文本`
  / `符号` 字符表 + `插入` / `关闭`）。`关闭` = `accept()`，`ShapePage::openTextShapeDialog()` 负责回写。
- **「符号」页（2026-10-11 二次修，用户报「符号太小 + 原版双击即插入」）**：
  - 原版字符表格子 **30x29 物理**、字高 ≈18 物理（填格率 ≈62%）；我们原来 26x26 逻辑格子（39 物理）
    + 12px **控件**字体 ⇒ 字高只有 ~11 物理，小一半。现在 `kSymbolFontPx = 18`（逻辑）+ `kSymbolCellPx = 24`
    ⇒ 字高 ≈19 物理，与原版同大。
  - ⚠️⚠️ **字号/族/粗斜必须落在 `QListWidgetItem` 上**（`it->setFont(f)` → `Qt::FontRole`）：
    控件字体在 polish 时会被全局 `QWidget { font-size: 12px }` 重算掉，**族与粗斜一起丢**
    （同 `文字：` 标签那个坑，见 `RULES.md`）。条目字体不受样式表影响。
  - ⚠️ **双击即插入**（`QListWidget::itemDoubleClicked`），`插入` 按钮保留为备用入口。
  - 验证 `docs/_shape_textdlg2.ps1`（真双击 = `mouse_event` 两次 down/up、间隔 80ms，Qt 双击间隔取系统值）：
    条目 34x36 物理、双击 'A' ⇒ 对话框文字 `AB → ABA` 且关闭后卡片也是 `ABA`。
- ⚠️ **形状卡上只有这一颗 `...` 按钮**：字体 / 粗斜体 / 字距 / 竖排 / 符号**全在对话框里**，
  卡片上不许再摆这些控件（原来那行「字距 + 竖排」已删；原版卡上就没有）。
  `textSpacing_` / `textVertical_` 因此**没有控件**了 ⇒ `ParamBinder` 改用 `bindValue` 挂普通成员。
- ⚠️⚠️ **`...` 按钮和文字输入框「始终可用」，而且点 `...` 会自动把「文字」选上**（2026-10-11 第五轮修，
  用户报「文字选中功能体验不如原版」）。原版实测（`docs/_rev/sc/_scprobe2.ps1` → `probe2.log`，
  判据 `accState`：`UNAVAILABLE=0x1` / `CHECKED=0x10`）：
  [A] 长方形选中时这两者都**没有** `UNAVAILABLE` ⇒ 始终可用；[B1] 点输入框只拿焦点（`+4=FOCUSED`）
  不切形状；[B2] 点 `...` ⇒ **「文字」自动被选上**再弹窗；[C] 点「订制形状」⇒ **「更多」自动被选上**再弹窗（完全对称）。
  ⇒ `syncShapeState()` 里原来的 `setEnabled(isText)` 两行**已删**（那正是「必须先手动选中文字」的来源），
  两个 connect 改成「先 `setChecked(true)` 再开对话框」的 lambda。**别把禁用逻辑加回来。**
  `refreshCustomPreview()` 之前那个「没定制过就画心形缩略图」的兜底已删 —— 原版没定制过时就是一块**两行文字**方框，
  画心形会让人误以为「当前形状 = 心形」。
- ⚠️ **「订制形状」方框尺寸必须写死在 QSS**（`#ShapeCustomPreview`）：构造期 `setFixedSize(40,40)`
  **只锁住宽度**，高度被通用 `QPushButton { min-height: 18px }` 按 sizeHint 重排成 34 逻辑（实测 60x51 物理）。
  QSS 的 min/max 是**内容区**尺寸 ⇒ 写 38 + 2px border = 40 逻辑 = 60 物理，与原版同大。
  见 `RULES.md` 的「QSS 尺寸/字号两条坑」。
- ⚠️⚠️ **方框里显示「缩略图」还是「提示文字」—— 判据只有一条**（2026-10-11 用户反馈后定稿，
  `ShapePage::refreshCustomPreview()`）：**图里真有形状** —— 按 `hasShapeContent()` 判「**存在暗像素**」
  （与算法层 `paintCustomMask()` 的 `lum<128` 同源）。没有 ⇒ 回到原版那块**两行文字**「订制/形状」。
  - ⚠️ **与「哪个形状单选被选中」无关**：用户明确要求「去掉那个条件」（原先要求「更多」被选中才显示缩略图，
    现已删除）。`syncShapeState()` 里**也**把 `refreshCustomPreview()` 调用删了 —— 方框内容不跟单选走，
    没必要每次切单选都重读文件 + 重绘。`syncShapeState()` 现在只剩 `customShapePreview_->setEnabled(true)`。
  - ⚠️⚠️ **必须判内容，不能只判「文件在不在 / 加载成不成功」**：在「订制拼贴形状」里一笔不画直接点
    「完成」会存下一张**纯白 PNG** —— 文件存在、能加载、`isNull()` 为假，旧代码只判这个 ⇒ 方框被填成
    一块空白，看着像控件坏了（用户截图就是这个状态）。
  - ⚠️⚠️ **渲染时机只有两处**：① `loadSettings()`（启动时）② `pickCustomShape()`（「完成」返回 Accepted）。
    **点形状单选不会重读文件**（`syncShapeState` 里那条调用已删）⇒ 测试时「改文件 + 点单选」是**无效**的，
    必须走「开「订制形状」→ 点「完成」」这条真实路径；而「空白」前提必须在 **`Start-Process` 之前**
    就把 `custom_shape.png` 写成纯白，否则启动时渲染出来的根本不是空图（探针上一轮四个假阳性就是栽在这）。
  - **验证**（`docs/_shape_entry.ps1` 段 [E]，量方框的**墨量**，因为无障碍名固定「订制形状」看不出内容）：
    更多+空白图 **336** 暗像素 ⇒ 文字提示；长方形+空白图 **336** ⇒ 文字提示；
    更多+真画过（走「完成」真实路径）**1097** ⇒ 缩略图；长方形+真画过 **1097** ⇒ **仍是缩略图**。
    判据 `LooksLikeHintText = dark < 700`（⚠️ **别拿「有墨行数」判**：两行文字也占 34 行，跟缩略图的 37 行分不开）。
    四态对照图 `docs/_shape_custombox_4states.png`。
- ⚠️ 字体下拉的出厂值是 **Arial**（`gui_factory.json`）；旧 ini 里的空串在对话框里兜到 Arial（自愈）。
- 探针 `docs/_shape_textdlg2.ps1`（**必须用真实鼠标点击**，见 `TOOLING.md`）→ `_shape_textdlg2.log`：
  已验 = 方框 60x60 物理、`文字：` 标签 81x36（18px 放大生效）、字体下拉 `Arial`、
  文字间距滑块 `[0 ~ 300]`、对话框改 AB/150 → 关闭后卡片 `形状文字 = 'AB'` 且落盘 `shape.ini`。

**订制拼贴形状 · Preset 下拉（`shapeui::ShapeEditorDialog`，2026-10-11）**：
- **口径 = 只列原版那 10 个形状**：`1(Custom) + 10(形状) + 1(打开文件夹)` = **12 项**。
  ⚠️ 曾一度扩成「目录里的全部 59 个 mask」= 61 项，用户随后明确要求**收回原版那 10 个**
  （原话「让下拉回到原版那 10 个」）⇒ **别再改成扫目录**。
- `buildPresetItems()`（成员函数）是**唯一建表处**：
  ① 函数内 `static const PresetDef kDefs[]` **恰好 10 条**（`{文件名, tr("中文名")}`）；
  ② 存在性过滤（`QFileInfo::exists` 不过的直接跳过，缺资源不崩）；
  ③ 结果落 `presetFiles_` / `presetNames_`（两表**同序同长**），再 `addItem(tr("Custom"))` + 图标项 + `addItem(tr("打开文件夹"))`。
  - ⚠️⚠️ **不扫目录**：早先那版 `QDir::entryList({"mask-*.png"})` 追加循环**已删**。
    目录里另有 49 个官网 mask，它们只是给「装载」按钮/手工替换用的素材，**不进下拉**。
    要加下拉项 ⇒ 往 `kDefs` 加一行；改回扫目录会一次冒出 59 项（`_shape_presets_check.py` 会报 ✗）。
  - ⚠️⚠️ **表必须写在成员函数体内**：文件作用域的表，`tools/strings.py` 会把 `tr()` 归到**最近的 `struct`**
    （`PresetDef`）⇒ `.ts` 落到错误上下文、英文翻译失效。同理 `name` 存的是**已 `tr()` 过的 `QString`**。
  - ⚠️ **10 条顺序 = 原版弹窗顺序，别动**；第 8 个是 **`mask-star2.png`（不是 `mask-star.png`）** ——
    像素比对 IoU 0.891 vs 0.800，原版用的是**宽扁五角星**。
- ⚠️ **「打开文件夹」= 动态末项 `count()-1`（现在恒为 11），仍不许写死序号**。
  原版第 12 项叫 **`More`**，点了**开浏览器**跳 `shapecollage.com/shapes?utm_...`（原版取证
  `docs/_rev/sc/_scprobe3.ps1` → `probe3.log` + `_sc_p3_after_last.png`）。**用户指定**本地化成
  「打开文件夹」：`openShapesFolder()` = `QDir().mkpath(shapesDir())` +
  `QDesktopServices::openUrl(QUrl::fromLocalFile(shapesDir()))`
  （与马赛克 `FinalAction::OpenFolder` 同一约定）。**别照原版改回 `More`/开网页。**
  ⚠️ 目录只在构建期同步 mask 时创建 ⇒ **先 mkpath**，否则资源管理器什么都不做。
- ⚠️ **下拉必须一次显示全部项**：`presetCombo_->setMaxVisibleItems(presetCombo_->count())`。
  Qt 默认 `maxVisibleItems=10` ⇒ 12 条会出滚动条、最后一项看不见（原版正是如此：弹窗 164×424 带滚动条）。
  12 项时弹窗 `194×510` 物理，12 条全在框内（`_shape_entry.log` [D1]）。
- `onPresetChanged()`：`index == kPresetCustom` → 直接 `return`；`index == count()-1` →
  **先 `setCurrentIndex(kPresetCustom)` 再 `openShapesFolder()`**（动作项不该停在选中态）；
  其余 → `canvas_->setImage(shapeMaskImage(presetFiles_.at(index - 1)))`。
  **不再**调 `onLoad()`（那是「装载」按钮的活）。
- `shapeIcon()` 带**进程内 `QHash` 缓存**（mask 都是 512×512，重开对话框别重新解码）；
  `shapeMaskImage()` 读不到文件时对**原版那 10 个**走 `fallbackPath()` 手绘兜底，其余返回空（白图）。
- **验证**：
  - 静态：`python docs/_shape_presets_check.py` —— 解析 `kDefs[]` 对表，断言
    **恰好 10 条 == 原版那 10 个（顺序一致）/ 无重复 / 资源齐全 / 函数体里没有 `entryList`**。
    当前输出 `⇒ 下拉条目总数 = 1 + 10 + 1 = 12`。
  - UI：`docs/_shape_entry.ps1` 的 [D1]/[D2]（可见条目数 == 12 / `End` 后末行 = 「打开文件夹」/
    `Return` 后资源管理器 `CabinetWClass` 窗口 0→1 且组合框复位 `Custom`）。
  - ⚠️ **条目总数别想从 UI 读**（Qt6 未展开时 0 个 `ListItem`、展开后只实例化可见行），见 `TOOLING.md`。

**「外观」Tab = 按原版复刻（2026-10-11 第九轮，用户报「这个 tab 功能效果和原版差异较大」）**：

原版取证：`docs/_rev/sc/_scappear.ps1` → `appear_*.log`（MSAA 控件树）+ `_sc_ap_*_preview.png`
（role=40 方框 @(1482,873) 331×109 的裁剪），用 `D:/Develop/miniconda3/python.exe`（PIL/numpy）逐像素扫描。
本页 3 卡 = **背景 / 边界 / 预览**。

- **背景卡的「照片」右侧 = 拖放方框，不是文字按钮**（`ui/BgPhotoDropZone.{h,cpp}`，`namespace shapeui`）：
  原版是 **65×65 物理**（≈43 逻辑）的方框，中间一行灰字提示、**点它弹「选择背景照片」、把图拖进去即当底图**。
  - 我们钉 **58×58 逻辑**（= 87 物理，比原版略大一圈，与卡内其它控件同高对齐），QSS 规则名 `#ShapeBgDropZone`。
  - ⚠️⚠️ **必须在构造里 `setObjectName(QStringLiteral("ShapeBgDropZone"))`** ——
    初版忘了设，QSS 规则**完全没命中**，方框按 sizeHint 排成 **111×36 物理**（一块扁条），
    看着像「坏了的按钮」。QSS 尺寸见 `RULES.md`「QSS 尺寸/字号两条坑」。
  - ⚠️ 别自己 `setFixedSize`：高度会被通用 `QPushButton { min-height }` 吃掉（同 `#ShapeCustomPreview` 的坑）。
  - 布局：与「照片」单选 **顶对齐**同一行（`row->addWidget(bgPhotoRadio_, 0, Qt::AlignTop); row->addWidget(bgPhotoDrop_, 0, Qt::AlignTop);`）。
  - **别退回「选择底图…」文字按钮** —— 丢的不是外观，是「**把图直接拖进来**」这个交互（用户原话点名）。
  - 实机验证 `docs/_ap_drop.ps1` → `_ap_drop.log`：点方框 ⇒ `#32770`「选择背景照片」1281×801；
    方框 `accLocation` = 90×90 物理（58 逻辑 + 2px border ×2）。
- **预览卡的小样 = 原版几何（唯一基准）**，`ShapePage::refreshPreviewCard()` 按**设备像素**画：
  | 量 | 原版物理像素 | 说明 |
  |---|---|---|
  | 预览控件 | 331 × 109 | 原版那块 role=40 方框的整块尺寸 |
  | 小画布 | 134 × 109 | 在控件里**水平居中**，背景三态**只铺这块** |
  | 样例照片 | 100 × 75（4:3） | **只有一张** = 图片列表的**第一张** |
  | 四边留白 | 14 | 从**边框外沿**到小画布边（照片到小画布 = 17） |
  | 边框 | `borderPct%` × 照片宽 | 出厂 3.3% ≈ 3.3px；色 = `borderColor`（出厂 #F3F3F3） |
  | 投影 | 向外 4 像素 | 4 档灰阶 **136 / 183 / 219 / 243**（α = **120 / 72 / 36 / 12**），半径 = 照片宽 4% |
  - ⚠️⚠️ **整块小样按「设备像素」画，不按逻辑像素**（这是「比原版大一半」的根因）：
    原版是不吃 DPI 缩放的 Win32 程序，它的预览块在屏幕上就是 134×109 **物理**像素；
    我们界面是 1.5× 的 Qt，照逻辑像素画会得到 177×144 物理（旧实现）。
    做法 = `w = qRound(width()*dpr)` 开 pixmap、**用设备像素当坐标系画**，最后
    `pm.setDevicePixelRatio(dpr)` 让 QLabel 按逻辑尺寸摆回原位。常量 `kBaseCanvasW/H = 134/109`
    直接就是设备像素，`s = canvasW / 134` 正常恒为 1.0。
  - ⚠️ 控件尺寸必须让 `逻辑 × dpr` 是**整数**：`previewSwatch_->setFixedSize(220, 74)`
    （220×1.5 = 330、74×1.5 = 111）。写成 221×73 会得到 331.5×109.5，pixmap 比控件大 1 像素、
    小画布被切掉一行（实测量到 107 行而不是 109）。控件留 1px 上下边距，小画布居中。
  - 缩放规则：小画布 = 134×109 居中；**装不下时先压留白、再缩照片**（边框厚度不许被压）。
  - ⚠️ **预览里的照片 = 图片列表的第一张**（原版口径；用户截图 `ShapeCollage.exe_20261011_170149.png`
    里 68 张照片时小样显示的正是列表首张黑白山水）。列表为空才退回 #CCCCCC 灰占位块
    （早期没装照片的探针 `_sc_ap_*_preview.png` 量到的就是这块灰）。
    实现 = `refreshPreviewPhoto()`：取 `files_->currentImages().first()`，**按路径缓存**缩略图
    （`algo::loadThumbnail(path, QSize(512,512))`）—— `refreshPreviewCard()` 会被滑杆的
    `valueChanged` 反复打到，那里绝不能读磁盘。照片按 4:3 框**铺满后居中裁**（`cover`）。
  - ⚠️⚠️ **投影必须是 4 层「互不叠加的环」**：`QPainterPath` + `Qt::OddEvenFill`，
    第 i 层 = 「外扩 `band*(i+1)`」减「外扩 `band*i`」（`band = max(1.0, photoW*0.01)`，即 1% 照片宽/层），
    整环 `translate(off)`（`off` = 阴影偏移量 × 照片宽，**取整**）。
    初版用 4 个**实心矩形**叠加，SourceOver 把 α 累加成 0.67 的近黑 —— 实测扫描线是
    `1380(219) → 1383(158) → 1386(255)` 的**硬黑边**，而原版是 `243/219/183/136` 的四档平滑灰。
  - ⚠️⚠️ **照片 / 边框 / 投影半径必须全部对齐到整数像素**（`photoPxW/H`、`borderPx`、`qRound(band*i)`）。
    小样是硬边（`Antialiasing=false`）、环与环只差 1 像素；矩形边界一旦落在半像素上，
    光栅化按「像素中心是否在带内」取整 ⇒ **4 档里会有 1 档一个像素都取不到、整档消失**
    （实测我们的控件是逻辑像素再被 1.5× DPR 最近邻放大，`band=1.376` 时右/下各少一档：
    只量到 `135,183,243` 而没有 `219`）。
    另外**逐档要用「累计取整」**（`r_i = qRound(band*i)`，环 = `r_{i+1} − r_i`），
    用 `band*(i+1)` 逐档独立取整会让某档宽度变 0。
    修完实测（`docs/_ap_ours_now.png`，出厂外观参数）：
    右 `135,135,183,219,219,243` / 下 `135,183,183,219,243,243` / 左 `183,183,219,243,243` /
    上 `183,219,219,243`（左/上少最深那档 = 被 +1px 偏移压到照片底下，与原版同构）。
  - ⚠️ **背景三态只铺小画布**（不是整张卡）：颜色 = `bgColor`；**透明 = 不涂**（露出卡片底）；
    照片 = 有底图就画、没有填白。原版就是这样，别把背景铺满整个预览卡。
  - ⚠️ **原版预览里只有一张照片**，不是我们原来那三张彩色占位块。
- ⚠️⚠️ **改小样后必须接的刷新信号**（漏一个就出现「改了参数小样不动」）：
  `borderSpin_`（**数值框**的 handler 里要**显式**调 `refreshPreviewCard()` —— 它内部 `setValue` 被
  `QSignalBlocker` 挡了，滑块的 `valueChanged` **不发**）、`borderSlider_`、`shadowXSlider_`、
  `shadowYSlider_`、`noShadowCheck_` 的 `toggled`、`syncColorSwatches()`（三个背景单选 + 颜色 + 底图路径）。
  `bgPhotoDrop_` 的 `photoDropped` ⇒ 存路径 + 自动选中「照片」+ 刷新小样 + `saveSettings()`。
- **「颜色：」右边的色块 = `ColorSwatchButton`（40×23 物理的宽矩形，不是小图标）**：
  `ui/ColorSwatchButton.{h,cpp}`（**全局作用域**，无 namespace），`paintEvent` 自绘
  白底 + 颜色 + 1px `#666666` 描边（`Antialiasing=false`、`adjusted(0.5,0.5,-0.5,-0.5)`）。
  QSS 规则 `#ShapeColorSwatch`（40×23 + `border:none` + `background:transparent`）。
  ⚠️ 旧实现是 `Theme::iconButton("image", …, 24)` 画 14×14 小图标 —— 视觉重量完全对不上。
  ⚠️ 「颜色：」「尺寸：」都带**全角冒号**（对齐原版 `.qm`）。
- **对照验证**：`docs/_ap_factory_ini.py apply|restore`（临时把 `build/config/shape.ini` 改成出厂外观参数
  白底/白边框/border=33 再截图对照）；对照图 `docs/_ap_cmp3.png`（两边 134×109 小画布 3× 上下叠）。
  收尾**务必 `restore`** 回用户原值（`bg=0` / `border=22` / `noShadow=false`）。
- **实机抓图探针**：`docs/_ap_shot.ps1`（空列表）与 `docs/_ap_shot2.ps1`（启动时把
  `docs/_tmp_photos/*.png` 喂进列表，验证「小样 = 列表第一张」）。
  ⚠️ 两者都要**抢前台**（`ShowWindow(SW_MINIMIZE)`→`SW_RESTORE` + `BringWindowToTop` +
  `SetWindowPos TOPMOST/NOTOPMOST`）—— 只调 `SetForegroundWindow` 会被 Windows 前台锁拒掉，
  `CopyFromScreen` 抓到的是**别人**的窗口（实测抓到过状态栏）。
  ⚠️ 截图的坐标来自 MSAA `BoundingRectangle`，`[int]` 截断 ⇒ 真值带 .5 时**整幅偏移 1 像素**，
  量几何时要先减掉这 1px（原版 `_sc_ap_*_preview.png` 也是同一手法裁的）。
- 文案：删掉「选择底图…」「底图：%1」「背景照片」「选一张照片当背景」等 5 条后跑
  `tools/strings.py sync` ⇒ 新增 3 / 失效删除 5；`check` = 源码 1543 / 清单 1543 / 缺 0 / 失效 0。

**验证工具链（本模块新增）**：
- `build/shapeprobe.exe <outDir> [图片…]` —— 6 种形状各跑一遍，落盘成品 + 掩膜，并给**客观数字**：
  越界采样点数 / 最深穿透 / 重叠对数 / 铺开度 / 覆盖率 / 角透明。判据分形状给：
  紧凑形状（长方形·格·心形·圆形）越界 ≤ 5% 照片尺寸 + 铺开度 ≥ 0.55；
  细长形状（文字·定制）越界 ≤ 50%（笔画可能比照片还窄，几何上塞不进去）+ 覆盖率 ≥ 0.6。
  不传图片时自己造 12 张合成照片，可裸跑。**排布质量看截图看不准**，必须靠这些数。
- `docs/_shape_e2e.ps1` —— 载入 12 张 → 改拼贴尺寸看自动项反解 → 生成 → 保存对话框写盘，全链路。
  ⚠️ 出厂自动项改成「拼贴尺寸」后「拼贴宽/高」默认可用、而「照片尺寸」默认禁用 ⇒ 脚本要先点
  `照片尺寸自动` 才能 `Set-Spin`（Qt 对 disabled 控件的 UIA 写入是**静默忽略**）。
- `docs/_shape_dump.ps1` / `docs/_shape_shot.ps1` —— 三个 Tab 的控件树与截图
  （`_shape_shot.ps1` 每个 Tab 各自 try + 末尾 `== 失败项：N ==`）。
- `docs/_shape_anim.ps1` —— 连拍 26 帧看动画（`$Mode="screen"`）。
  ⚠️⚠️ **`PrintWindow` 抓不到动画**：窗口持续重绘时 `PrintWindow(hwnd, hdc, 2)` 返回的是**旧内容**
  （实测 43 帧几乎全同、误以为动画没生效），必须 `Graphics.CopyFromScreen` + `SetForegroundWindow`。
- `shapeprobe` 的 ⑤ 断言：开了 `animate` 却 `frames.size() <= 1` ⇒ ✗（帧数 ≤1 等于没有动画）。

### 「观赏布局动画」——反汇编复刻（2026-10-11，Ghidra 12.1.4）

用户口径：「原版创建到完成的过程中预览会出现图片组合过程动画，要求**源码级别复刻**」。
逆向工程：`docs/_rev/sc/gproj_sc`（`scproj`，导入 `ShapeCollage.exe` = PE32 x86 MinGW，
2 361 656 B，**符号已 strip**）。驱动方式见 `MEMORY.md`「本机 Node 管道 stdio 被全局掐死」。

**原版的机制（`FUN_00447e28`，11 951 B，全二进制最大的应用函数，跑在 QThread）**：

```c
local_2bc = _DAT_0052e028;               // 帧间隔初值 = 66.0 ms（double）
local_274 = local_1d4 / _DAT_0053939c;   // 步长初值 = 误差 / 5.0（float）
do {
    ...按 local_274 把照片朝平衡位置推一轮（位置 + 朝向都在收敛）...
    FUN_00444120(...); FUN_00494644(param_3);   // 渲染一帧 + emit progress(int, const QImage)
    if (local_2a0 != 0) {                       // ← 第 0 轮不节流
        gap = now() - local_2cc;
        if (gap < local_2bc) QThread::msleep(round(local_2bc - gap));   // ★ 只补差额
    }
    local_2cc = now();
    ...收敛判据（见下）...
    if (++local_2a0 == 0x96) break;             // 上限 150 轮
    local_2bc *= _DAT_0052e030;                 // 帧间隔 *= 0.95
    local_274 *= _DAT_005393d0;                 // 步长   *= 0.975
    local_26c *= _DAT_005393d8;                 // 朝向系数 *= 0.85
    local_2c4  = local_1d4;                     // 记住上一轮误差
} while (true);
```

- **信号**：`progress(int, const QImage)` 是引擎类的第 8 号信号，emit 包装 `FUN_00493200`
  （78 B，两参数，元对象 `DAT_0052e078`）；另有 `FUN_0049468c`（对象 `DAT_0052e088` 的 0 号）
  在引擎起止各发一次，收工时发 `100`（进度百分比）。
- **★ 是「边算边发帧」，不是「先记完再回放」**：我们的实现反过来（先记 `Result::frames` 再回放），
  因为本实现的松弛只要几十毫秒、边算边播等于一闪而过。**这一点是有意的差异，不是没复刻到**。
- **收敛退出**（`_engine.c:1397-1447`，`local_2cd` 标志）：`err = Σ单张能量 / N`，
  相对改善 `rel = |(prevErr − err)/prevErr|`；**未收敛 ⟺ `round < 10 || (rel >= 1e-5 && (prevErr < err || rel >= 1e-6))`**；
  一旦「已收敛」先置 `local_2cd=1`、**再满足一次才收工**（连续两次）⇒ 150 只是上限，**实测只跑 77 轮**。
  ⚠️ **2026-10-11 修正**：早先记的 `0.4472136(1/√5)` / `0.345268` 是**读错了** —— 那是
  `005393c4`、`00539374` 两个 **float**，被当成 double 的低半读了；真阈值是 **1e-5 / 1e-6**。
- 关键常量（`ScDump.java` dump，注意 **double 是两半、低半在前**，且本区 **float/double 混排**）：
  `0052e028`=66.0、`0052e030`=0.95、`00539320`=0.5f、`0053939c`=5.0f、`00539398`=**−0.5f**（高斯核）、
  `00539358`=**2π**（double，高斯归一）、`00539328`=−DBL_MAX（softmax max 初值）、
  `00539330`=**354.891356446692 = ln(DBL_MAX)/2**（log-sum-exp 稳定项）、
  `005393b8`=0.1（初始网格间距系数）、`005393c0`=1e-5、`005393c8`=1e-6、
  `005393d0`=0.975、`005393d8`=0.85、`005393b0`=100.0f、`0053933c`=10.0f（收敛最小轮数）。
  ⚠️ `local_26c`（每轮 ×0.85）是**位置随机抖动**幅度（初值 `0.5*max(photoW,photoH)`），
  **不是「朝向系数」**（旧记忆这条也是错的）。
- **排布内核 ≠ 官网那套**（2026-10-11 反汇编确认）：二进制里是「**随机抖动（×0.85 退火）+
  高斯核 softmax 排斥（步长 `local_274` ×0.975 退火）**」——
  对每个同格邻居 `j`：`q = dᵀ M_j⁻¹ d`（`M_j` = 旋转椭圆）、`w = −0.5q − log(2π√det M_j)`、
  `dir = (d/|d|)·(1/√q)`，softmax 加权平均后 `p_i += sign·avg·local_274`。
  完整规格 + 未决项 → `docs/_rev/sc/ENGINE_SPEC.md`；
  同参数一致性审计（原版 62% 覆盖 / 我们 20%，张数 35 vs 9）→ `docs/_rev/sc/VERDICT.md`。
- ⚠️ `local_274` **不是「剩余距离的比例」**：它乘在**下降方向**上
  （`_engine.c:1158/1166` 的 `delta * sign * local_274`，delta 是 softmax 加权后的方向）。
  量纲跟我们的归一化推进不同，**不能照抄**，只能按实测曲线拟合。

**原版实测基准**（`docs/_rev/sc/anim_frames`，220 帧 @13.07ms，12 张标记色）：
整段 **≈1974 ms**、**77 次重画**（≈26 ms/次）。几何进度：0.110@65ms、0.260@118、0.613@353、
0.669@471、0.776@706、0.921@941、0.947@1412、0.985@1764、1.000@2000。
⚠️ 起点**不是**叠在质心：12 个标记质心的 RMS 半径 f000 已是终态的 **0.975 倍**
（`_anim_spread.py`）——是**随机撒开 + 随机朝向、互相压着**，靠松弛「拆开」。
单色可见面积 f000→f153 涨 23%（1.000→1.233）也印证是「重叠 → 不重叠」，不是缩放。

**我们的实现**（`ShapeCollage.cpp` + `ui/ShapePage.cpp`）：

| 项 | 值 | 依据 |
|---|---|---|
| `kMaxFrames` | **76**（=75 中间帧 + 1 终帧） | 原版实测 77 轮；填满预算后松弛 `record()` 触顶落空，避免静止尾巴 |
| 进度律 | `p += kAnimStep0 · 0.975^k · (1−p)` | 衰减因子来自反汇编；初始值按实测曲线拟合 |
| `kAnimStep0` | **0.115** | `_engine_model.py` 拟合（0.12→RMS 0.0416，0.15→0.0683）；再解「75 步正好收到 p≈0.98」 |
| 起点 | 形状内随机候选点 + **随机整圈朝向** | 实测 RMS 半径 ≈ 终态；朝向来自 `local_26c`（每轮 ×0.85） |
| 朝向插值 | **走最短弧**（±180° 折叠） | 直接线性插值会让 179°→−179° 整圈倒转 |
| 回放间隔 | `max(17, round(66 · 0.95^k))` ms | 66/0.95 来自反汇编；**17ms 地板见下** |

⚠️⚠️ **17 ms 地板是「为了对齐观感」的补偿，不是反汇编常量**：原版那半句
`msleep(目标间隔 − 已耗时)` 里的耗时是**它自己渲染一帧**的时间（≈20 ms，它每轮要渲染整张拼贴帧），
且只补差额 ⇒ **原版实际帧周期 = max(66·0.95^k, ≈20ms)**，后段全被渲染耗时顶穿，77 轮跑出 1974 ms。
我们每帧只画**预览尺寸**（实测 1.6 ms/帧）⇒ 照抄 66 ms 只会跑 **1414 ms**（在 `stopAnimation()` 里
用 `QElapsedTimer` 量的），比原版快 40%，观感就是「一闪而过」。加 17 ms 地板后实测 **1957 ms**、
录屏量到 **2045 ms**，与原版 1974 ms 差 <4%。嫌它不纯粹可以直接删 `kAnimMinIntervalMs`。

**其他两条硬口径**：
- ⚠️ 定时器必须 `Qt::PreciseTimer` + `setSingleShot(true)` **每帧 `start(下一个间隔)`** ——
  间隔是变的，而且后段掉到 17 ms，`CoarseTimer` 的 ~15 ms 粒度会把节奏抹平。
- ⚠️ 动画起点/朝向用**独立 RNG**（`QRandomGenerator arng(seed ^ 0xa5a5c3c3)`），不碰主 `rng`；
  朝向在动画段结束后**必须还原成精确终值**（末帧 p<1，插值结果不是终值），否则后面的松弛会拿到错朝向。
  **不变量**：开/关动画的成品**逐字节相同**（`_shape_anim_invariant.md5`，每次改动都要复验）。

**验证工具链（本模块新增）**：
- `docs/_anim_ours.ps1 -Mode rec -CapRect auto -Interval 0 -Frames 200` —— 带 12 张标记图启动
  → 形状拼图 → **真实点击「创建拼贴」并立刻开录**（`RealClick $win "创建拼贴" 0`；默认那个
  900 ms 的 `$tail` 会让 f000 落在动画中途，量出的时长系统性偏短）→ 连拍到 `docs/_ours_frames/`。
- `docs/_rev/sc/_anim_window.py <帧目录> <crop> <间隔ms>` —— 逐帧几何进度 + 绝对时间。
- `docs/_rev/sc/_anim_end.py <帧目录> <crop> <间隔ms>` —— 用「与终帧的像素差」找动画真正的结束时刻
  （比几何进度稳，不受标记遮挡影响）。
- `docs/_rev/sc/_anim_spread.py <帧目录> <帧号表> <crop>` —— 标记质心 RMS 半径（铺开度）+ 单色面积。
- `docs/_rev/sc/_anim_cmp2.py <原版帧目录> <起止> <crop> <我们帧目录> <起止> <crop> <输出>` ——
  归一化时间上逐点并排对照。最新对照图 `docs/_rev/sc/_anim_cmp6.png`。
- `docs/_rev/sc/_engine_model.py` —— 按进度律数值拟合实测曲线。
- ⚠️ 量「实际时长」最可靠的是**在 `stopAnimation()` 里用 `QElapsedTimer` 自己记**：录屏采样
  只有 ~35 fps，而动画后段是 17 ms/帧，**必然 aliasing**。

## UI 组件硬规则（跨模块；2026-10-04 从 MEMORY.md 迁入，腾注入配额）

### ParamCard/ParamTabs 硬规则（数值见 MODULES.md）
- 第一个 Tab 放常用；建完 `selectFirst()`。**一 Tab 最多 3 卡**——同页所有卡片同处**一个水平布局**（`p.row` 是同一个 `QHBoxLayout`，一行排开、等高），卡宽=可用宽/卡数；放第 4 张每张只剩 ~230px、成对的「标签+输入框」被裁字 → **先把卡片合并**（马赛克「匹配与颜色」由 5 卡压成 3 卡）。
- ⚠️ **卡片在页间搬家 = 卡宽变了，所有并排行必须重算**。3 卡页卡内宽只有 ~278 逻辑像素（2 卡页 ~434），半栏从 214 掉到 ~138：原本能并排的会被 `QComboBox` **静默裁字**（不报错、不加省略号），或定宽控件在三组等分行里**溢出卡片外**（`QHBoxLayout` 对超份额的定宽控件只溢出不缩）。判据：`docs/_dump.ps1` 里每个控件 `x+w` ≤ 卡 `x+417`（物理像素）。
- ⚠️ **用户硬规则「元素不要遮挡」**：任何控件的边框/箭头都必须完整画出来，宁可压文案也不许被卡片或相邻控件盖住/裁掉。`docs/_dump.ps1` 会逐控件比右边界并打 `OVERFLOW`，末行给 `overflow check: OK (0)`。**每次改完布局必须跑，三个 Tab 都跑**；「cards: N […]」是识别自检，N 不对先修检查器（识别失败会一条都不报 = 假阴性）。
- ⚠️ **占位文字决定可编辑下拉框宽度**：`hugEditableCombo` 取「最长档位 **和** 占位」的较大值，「自定义 块/次/%」比所有档位都长 → 被撑宽 10~24 物理像素 → 放进「一行两列」直接顶破卡片。**占位只写「自定义」**，单位交给档位文字与 tooltip；`numCombo()` 因此不再收 `customUnit` 参数。
- `ParamCard::addSeparator()`：**卡内分组细线**（1px，上下各留 4px），用于「上面一组开关 / 下面一组配套参数」的语义分组。马赛克已有两处用它：「附加产物」= 上面两个保存开关 ｜ 下面 4 项分割参数；「素材与预设」= 上面「素材范围」｜ 下面「整套参数」。实现是 `#CardSepWrap` 容器 + 1px 的 `#CardSep`，**两层都要在 `style.qss` 里显式写背景** —— 全局 `QWidget{background:window}` 会把它们刷成一条灰带。
- 马赛克「附加产物」的分割组是 **2 列 × 2 行等分**（两行都用 `addEvenLabeledRow`，列间距 8）：`☐ 分割马赛克图 ｜ 分割单位`、`分割宽 ｜ 分割高`。半栏 135 逻辑像素，最宽的「分割马赛克图」~100、「分割单位 + 像素」~110，还有余量；**文案变长前先量**（等分列超份额只溢出不缩）。
- ⚠️ **空表上调 `hugContents`/`hugEditableCombo`，运行时才填条目的控件宽度会按空框算**（马赛克「预设」下拉，条目由 `refreshPresets()` 后加 → 「（选择预设）」最后一个「）」被静默裁掉）。修法：建完按最长占位项 `setMinimumWidth(fm.horizontalAdvance(占位项)+36)`；用户自填的长名字交给 Qt 省略号。
- ⚠️ **`addHint` 每行只有 ~23 个汉字**（卡内宽 ~278）。整句会自动折成 3~4 行，而 `QTabWidget` 高度取**所有页**最大 → 一个 Tab 的提示把别的 Tab 一起顶高。要短就**显式 `\n` 断两行、每行 ≤22 字**，细节留给 tooltip。
  2026-10-08 起口径更严：**能省则省** —— 只解释某一个控件的，直接改成那个控件的 `setToolTip()`；跨控件/随模式变的才留卡底且断成 1 行。⚠️ 但**删提示 ≠ 卡片变矮**：行高 = max(最高卡片的自然高, 右侧操作列的自然高)，实测只有证件照制作真降了（268→244），马赛克/批量压缩/文档漂白三页纹丝不动（行高由操作列定）。详见 `RULES.md`「卡片提示」。
- ⚠️ **同一页卡片行数要接近**（卡高按页内最高卡算）：1 行的卡跟 7 行的卡同页会被拉成 7 行高的空卡。按「主题 + 行数」一起分组（「结束动作」1 行 → 并进「输出位置与格式」）。
- **数字框 `setRange` 上限按「这个框最宽的语义」定**：`QSpinBox`/`QDoubleSpinBox` **逐键校验**，文本超出 `maximum()` 那一位被**静默丢掉**。踩过：马赛克「镶元尺寸」按厘米定 `setRange(1,400)`，但含义跟「单位」下拉变（像素/块镶元…）→ 用户想输 `2014` 只得到 `201`。现为 `1~9999`。上限放宽后要**重调 `hugSpin`**（按取值域最长数字串定宽）。大值不会静默出错：`mosaicTileSize` 把格宽钳在 `qMax(4, out.width()/cols)`。
- **验证「输入类」问题必须真键盘敲**：`ValuePattern.SetValue`/`RangeValuePattern.SetValue` 直接设值、**绕过逐键校验** → 测不出「输不进去」。要 `SetFocus`→`SendKeys "^a"`→`SendKeys "2014"`→读回值；定位用 `AndCondition(Name, ControlType.Spinner)`（只按名字会命中同名卡片）。
- **卡片内容默认规则（用户下达）**：①一行**三个参数值 → 等分**（`addEvenLabeledRow`）；②**数字框一律 `hugSpin`**，禁止写死宽度；③一行**两个参数值 → 等分**（`addHalfRow`/`addPairRow`），**除非一个过宽**才 2/3 + 1/3。~~例外（用户指定左对齐）：手写模拟「字体与墨色」墨色行（R/G/B 三框 + 色块按钮塞不下三等分）~~
—— 该行 2026-10-07 已改成「下拉 + 色块」，不再是三参数行，例外不再成立。
- **色块 / 取色控件的统一范式**（两处实现：`HwSimPage::syncInkSwatch`、`MosaicPage::syncBorderSwatch`）：
  `Theme::iconButton(…)` + QPixmap 图标（**纯图标，绝不能 setText**；按 `devicePixelRatioF()` 出图，
  否则 1.5× 屏描边发虚）；点色块 = 开 `QColorDialog`，**选完若要同步改下拉/枚举就必须 `QSignalBlocker`**，
  否则 `currentIndexChanged` 会回头再弹一次取色器。
- ⚠️ **「一行两列等分」只能走 `addHalfRow`/`addPairRow`，别手拼 `QWidget + QHBoxLayout`**：手拼的两个坑是
  ① 两半按 `sizeHint` 分剩余宽度 → 一宽一窄（不是 50/50）；② 裸 `QWidget` 容器会被全局
  `QWidget{background}` 刷出一条灰底横带（用户会直接反馈「不要底色」）。`addHalfRow` 的两半是
  `objectName="RowHalf"`（QSS 里透明）+ 水平策略 `Ignored`，天然严格对半、无底。验证用 `_png.py scan`
  量两半的 x 边界与像素色（应见纯 `#FFFFFF`）。
- 下拉框读值优先 `currentData()`，无 data 回退 `currentIndex()` → 枚举用 `rangeCombo()`。
- ⚠️ **`rangeCombo()` 的 userData 是「下标」不是枚举值**，只在「枚举顺序 == 下拉顺序」时安全。马赛克「样式」按原版下拉顺序（≠ `MosaicPattern` 枚举顺序）→ `Enum(currentData().toInt())` 静默取错项（选「竖版」显示「横版」）。**建下拉用哪个函数取名字，读值就用同一个函数取枚举**（马赛克用 `algo::patternAt(下标)`）。ini/预设里存的**一直是下标**，换映射不用迁移数据。
- **带单位的输入框统一 `ui::attachUnitSuffix(控件, 单位)`**（全局规则，支持 QComboBox 与 Spin/DoubleSpin）：单位画在框内右侧、8pt 灰字(#9AA0A8)、鼠标穿透、不进焦点链；**禁止 `setSuffix()`**（会并进输入文本、同字体同色、可一起选中删掉）。⚠️ 必须在 `hugSpin()`/`hugEditableCombo()` **之后**调；⚠️ 数字框 `lineEdit()` 是 protected → 用 `findChild<QLineEdit*>()`；⚠️ **加宽量不要再算箭头/按钮宽度**（`kSpinChrome(42)` 与 `hugEditableCombo` 的 `+48` 已含），多算 16px 一进「一行两列/三列」就顶破卡片右边界（踩过：马赛克「内存块」）。

### 行容器 / 空态 / 光标 / 图标（2026-10-10 从 MEMORY.md 迁入，腾注入配额）
- ⚠️⚠️ **藏掉一整行**：把行包成 `QWidget` 再 `hide()`，**不能**只藏里面的标签/控件 —— 卡片是
  `QVBoxLayout`，`ParamCard::addSlider/addRow` 塞进去的是**布局**不是控件，空布局照样占 `spacing`，
  会剩一条空白。包成 QWidget 后 `QWidgetItem` 变 empty，整行连间距一起消失。
  （首次踩：编辑页「画笔大小」行；做法见 `EditPage::refreshBrushSizeRow()` 的 `#ActionRow` 容器。）
- ⚠️ **忙碌光标** `setOverrideCursor()`/`restoreOverrideCursor()` 压弹栈**严格配对** —— 错一次就永久
  留 Wait，用户报「卡死」。用成员 `cursorOverridden_` 记账，别靠局部作用域。
- ⚠️ **空态点击热区 = 只有 `CanvasDropZone` 那一块**（用户 2026-10-10：「点击红框才会弹出文件浏览框，
  其他区域不弹出」）。`ImageCanvas` 本来就只有它；`EditCanvas::mousePressEvent` 曾在 `image_.isNull()`
  时对**左键任意位置**发 `openRequested`（整个画布成热区），已删。回归脚本 `docs/_dropzonehit.ps1`。
- ⚠️ **图标禁用/选中态**：QSS 接管绘制后 `QIcon::Disabled` 不生效 → `ui::paintIconOnState(btn,glyph,px,
  normal,disabled,checked?)`；**选中态没有 QEvent**，靠它内部接 `toggled` 换图。⚠️ **别凭名字猜 SVG
  形状**（`undo2`=直箭头、`redo`=时钟、`move/text/fitSize`≈字母 T）→ 撤销/重做 `undoArc`/`redoArc`、
  移动 `moveAll`、适应窗口 `fitFrame`、1:1 `actualSize`；**图标换名但无障碍名一律不动**。
- ⚠️ 编辑页**裁剪框**：初始取景 = 整图居中 **2/3**（`EditPage::initialCropRect()`；打开图片 / 进裁剪页 /
  裁剪或旋转之后都走它）。⚠️ 「重置」是回**整张图**，别和初始取景混。`EditCanvas::hitCropTarget()`
  返回 **8 = 框内部（整框平移）**、0..7 = 八个手柄、-1 = 未命中；平移用按下时的 `cropStartRect_` 当基准。
  回归脚本 `docs/_editfix.ps1`。
- ⚠️ **「选目录 / 选文件」只用一个按钮**（文字 = `前缀：目录名末段`、tip = 完整路径）；值真源放页面成员，
  **别从控件回读**。

### Theme/样式表
- 颜色图标一律 `Theme::`。白+三层灰：kSurface/kSidebarBg #FFFFFF、kWindowBg #F0F1F3、kCanvasBg #E4E5E8；强调 kAccent #2F6FEB / Hover #1E5AD6 / Pressed #1747B0 / Soft #E9F0FE；文字 #16181C / #5F646C / #9AA0A8；kSuccess #12A150、kWarning #D97706。应用字体 Microsoft YaHei UI 9pt。
- ⚠️ 全局 `QWidget{background}` 会连复杂控件自身一起刷 → 凡定义子控件样式的控件都要显式 `background:transparent;`；裸 QWidget 容器放白面必须 objectName + 透明底（#RowHalf、#ActionRow）。别用 `#Panel > QWidget` 兜（会刷掉输入框白底，只能逐容器标）。
- ⚠️ **手工搭的「标签+控件」行**（不是 `ParamCard::addRow`，而是自己 `new QWidget` 当 holder）**必须给 holder 标 `objectName="ActionRow"`**，否则在白卡片上刷出一条窗口灰横带 —— 超分页 `makeParamRow()` 踩过：`超分模型` / `二次放大至 16x` 两行各有一条 ~8 逻辑像素高的 `#F0F1F3` 带，用户直接反馈「这两个参数取消底色」。`ParamCard::addRow()` **天然免疫**（控件直接进卡片 layout，中间没有容器），所以同一个卡片里 `模式` 行干净、`超分模型` 行发灰，看着像「有的行有底、有的行没有」，很容易误判成样式规则串了。`#ActionRow` 现在的语义 = **任何「纯排版用、不要自己的底」的裸行容器**（不只两按钮行），已有用户：docclean ×2、hwsim 页码行、mosaic 预设三按钮行、superres 模式行。
- `QGroupBox::title` 不要 background（边框线会穿文字下方）。卡片内控件禁用时必须显式 `:disabled` 颜色。
- `QCheckBox/QRadioButton::indicator` 不要写 width/height（方框左边框中段消失），不要全自绘（对勾丢）→ 规则体留空交原生。⚠️ 原生勾选填充取 `QPalette::Accent`(Qt6.6+) → `Theme::apply()` 里 `setColor(Accent,kAccent)`。
- **下拉/数字框箭头必须自备图片**：QStyleSheetStyle 接管容器子控件后完全接管绘制、不回退原生箭头 → `Theme::arrowUrl()` 现画 2× 透明 PNG 落 `cache/theme`（带缓存）。项目无 .qrc/.svg，图标全 QPainter 在 16×16 网格现画。
- 「属性选择器+伪类」特异性高于单伪类 → 排基础规则之后即可覆盖，不需 !important。
- ⚠️ **挂在 QComboBox 底下的 QLabel 收不到全局样式表里的 ID 选择器**：`#Foo`/`QLabel#Foo`/`QComboBox QLabel` 都不命中（实测被 `QGroupBox QLabel{color:…}` 按默认深色画出来）。这类标签必须挂**控件自己的** `setStyleSheet()`。别「顺手」挪回全局，会静默失效。
- ⚠️ **`QComboBox::setItemDelegate()` 会顶掉 Qt 私有 delegate → `insertSeparator()` 的分隔线凭空消失**（只剩空行）。自定义 delegate 要自己把分隔线画回来：`sizeHint()` 给分隔项一条窄行（~7px），`paint()` 里画 `Theme::kBorder` 横线。
- ⚠️ **下拉里「不可用」的项要自己画灰**（超分页 `DeviceItemDelegate` 是现成样板）：`QStandardItem` 去掉
  `ItemIsEnabled|ItemIsSelectable` → QComboBox **鼠标点和方向键都跳过**它（这就是「不可以选中」），
  但**它不会自己变灰** —— `initStyleOption` 虽然清了 `State_Enabled`，样式却去取 `QPalette::Disabled/Text`，
  而全局 `QWidget{color:…}` 早把各色组刷成了同一个深色。→ 自绘：`o.state &= ~State_Enabled` +
  显式 `setColor(QPalette::Disabled, Text/HighlightedText, kTextMuted)`，再
  `style()->drawControl(CE_ItemViewItem,…)`。**不能**回头调 `QStyledItemDelegate::paint()`（它会重跑
  `initStyleOption` 把自己的 palette 改动丢掉）。项的原因文案走 `Qt::ToolTipRole` + delegate 的
  `helpEvent()`（弹层里没有控件可挂 tooltip）。QSS 的 `::item:disabled` 不可靠，别指望它。
- ⚠️ **把两个控件「拼成一块」的接缝写法**（通用手法，完整说明在 skill
  `qt-stitch-widgets-into-one-card`；超分页第四轮用过、第五轮因为删掉日志而撤掉了）：套一个
  `spacing=0 / margins=0` 的容器，然后 ① 上面那个去掉**下边框 + 下方圆角**；
  ② 下面那个去掉**上方圆角**、保留左右下边框与下方圆角，靠它自己的 1px **上边框当分隔线**。
  ⇒ 视觉上是一张圆角卡里夹一条发丝线。**别把下面那个的左右/下边框也去掉**，那样整张卡在它那一段
  就没有外轮廓了。ID 选择器的特异性足以盖掉 `QTreeView`/`QPlainTextEdit` 基础规则里的
  `border`/`border-radius`/`padding`（`border` 简写与 `border-*-radius` 长写按属性各自比特异性）。
  ⚠️ 顺带：原来挂 `#Hint` 的控件在这里要换自己的 objectName —— `#Hint{background:transparent}` 会透出
  窗口灰，看着像一条多余的灰带（这正是用户当初的抱怨）。
- ⚠️ **`#TableEmptyHint`（结果表空态提示）别复用 `#EmptyHint`**：后者是「虚线框拖放区」的画法
  （虚线边框 + 面底 + 12px 内边距），浮在表格中间很怪；空态提示只要纯文字 + `background:transparent`，
  让表格自己的白底透出来。⚠️ 鼠标穿透（`WA_TransparentForMouseEvents`）**不能加** —— 加了收不到
  ToolTip 事件、挂在它身上的 tooltip 永远不弹（见超分模块那条）。
- ⚠️ **QSS `min-height` 会覆盖代码里的 `setMinimumHeight`/`setFixedHeight`**。外框高 = `min-height + 上下 padding + 2×border`。基础 `QPushButton{padding:2px 8px;min-height:18px}` → 24；`[iconOnly]`(padding 0) → 20；`[compact]`(`padding:0 7px;min-height:18px`) → 20。**想让并排两按钮等高，就得让 padding 一致**，光调 C++ 没用。

### 无边框窗口/自绘标题栏
- 标志 `Qt::Window|CustomizeWindowHint|WindowSystemMenuHint`，**不要 FramelessWindowHint**（丢系统缩放/吸附/投影）。窗口矩形比客户区每边大 ~7 逻辑像素。`#TitleBar` 高 32；`#WinBtns` 透明底；窗口按钮尺寸必须写样式表（QSS min-height 覆盖 setFixedSize）。
- 拖动/双击最大化/边缘缩放走 nativeEvent WM_NCHITTEST：排除三个窗口按钮子矩形；自己数两次 WM_NCLBUTTONDOWN 兜底双击；lParam/GetWindowRect 是物理像素，mapFromGlobal 要逻辑。


### 画布区（预览窗格，跨模块；2026-10-04 从 MEMORY.md 迁入）
- 结构：`CanvasPane`(标题行+画布) 放在 `CanvasInfoBar`(画布下方一行提示) 上面。四模块统一。
- **缩放入口「适应窗口 / 1:1」在 `CanvasPane` 标题行右端**（用户要求，从底部工具条搬上来）：直接 `connect` 到 `canvas_`（`fitView`/`zoomTo`），高 20 逻辑像素、与左侧「目录」行图标按钮同高。文档漂白两个窗格**各管各的**。
  **2026-10-09 起两个键都只显示图标**（用户：「不要合并换成两个图标显示」+「两个都只显示图标」+「全部页面」）：
  `Theme::iconButton("fitFrame"/"actualSize", …, 26)`，同款 iconOnly 样式（padding 0 + border-radius 6）。
  ⚠️ **无障碍名一律没动**（仍是「适应窗口」/「原始比例」）—— `uishot.ps1 -Invoke`、`burstshot.ps1`
  按这些名字定位控件，改名会让脚本静默点不到。`progressBar()` 的 `head_->count() - 2` 也不用改（尾随按钮个数没变）。
- **2× / 标尺 / 滚轮反转 三个入口已取消**（用户要求）——`ImageCanvas::zoomTo`/`setRulerUnit`/`setWheelReversed` 都保留（同「不设停止按钮」）。
- **缩放上下限两套口径（2026-10-10，手写模拟预览「滚轮范围」）**：
  `ImageCanvas` 默认是**绝对倍率** `[kAbsMinZoom 0.02, kAbsMaxZoom 40]`（1:1 按钮要的 100% 在里面）。
  新增 **`setFitRelativeZoom(minFactor, maxFactor)`** 切到**相对适应窗口**：
  `minZoom() = fitZoom()×minFactor`、`maxZoom() = max(fitZoom()×maxFactor, minZoom())`；
  `fitZoom() = max(1e-6, min((w−kFitMargin)/iw, (h−kFitMargin)/ih))`（`kFitMargin = 24`），
  **每次取值现算** ⇒ 窗口尺寸/图像一改，上下限自动跟着变（不需要缓存、也没有「失效」问题）。
  `fitView()` 改成 `zoom_ = clamp(fitZoom(), minZoom(), hi)`，其中
  `hi = fitRelative_ ? maxZoom() : kAbsFitMaxZoom(20)` ——
  ⚠️ **绝对模式下上限仍是 20，不是 `maxZoom()` 的 40**：小图（比画布小 20 倍以上）自动适配时
  历史上就只放到 20 倍，写成 `maxZoom()` 会**静默改变另外 7 个画布**的行为。`zoomprobe` ⑤ 钉住了这条。
  `zoomTo()` 把倍率 `clamp` 到 `[minZoom(), maxZoom()]`。
  ⚠️ **相对模式下「想缩到比下限还小」时要把 `offset_` 归位到 `centeredOffset()`** —— 否则用户在偏离中心的点上滚到底，纸会飞出视野只剩灰底。
  `resizeEvent`：没手动缩过 → `fitView()`；手动缩过 → 把当前倍率夹回新范围并回中。默认（`fitRelative_ == false`）行为一字未变。
  · 手写模拟预览：`canvas_->setFitRelativeZoom(1.0, 3.0)` —— **下限 = 纸最长的一边贴预览边界、上限 = 适应窗口 × 3**。
  · ⚠️ 上限只有适应窗口的 3 倍（预览窗格 ~316 逻辑像素高、纸 5940 高 ⇒ 约 15%）⇒ **「1:1」按钮永远够不到**。
    按「摆个按不动的控件比不摆更糟」收掉它：`CanvasPane::setActualSizeVisible(false)`（新增，只藏「原始比例」那枚，
    成员 `actualBtn_`）。**「适应窗口」保留** —— 它就是下限。
    ⚠️ 用 `setVisible(false)` 而不是删控件：它仍留在标题行布局里，`head_->count()` 不变（`progressBar()` 的 `count()-2` 假设不受影响）。
  · 验证：`tools/zoomprobe.cpp`（新建，链 `imtool_ui`）15 条算术断言 —— 初始倍率 = 下限、上限 = 下限 ×3、
    下限时最长边缝隙 ≤30 px / 短边完整、滚轮到顶 = 上限且不越界、到底 = 下限且**与适应窗口逐像素相同**（证明回中）、
    未配置画布仍是绝对 `[0.02, 40]` 且能到 40 倍、**小图自动适配上限仍是 20**。⚠️ **不要试图从截图量倍率**（见 `TOOLING.md`）。
  · ⚠️ **平移（拖动图片）只在本画布矩形内生效**（用户 2026-10-10 明确要求：
    「拖动移出预览区域便不再生效」，且要**对所有功能页生效**）。做法是把 `event->position()`
    **夹进 `[0,width()]×[0,height()]`** 再算增量 ⇒ 移出期间增量恒为 0（画面停住），
    移回来从边缘接着算、**不会跳**。`ImageCanvas::mouseMoveEvent` 的 `dragging_` 分支与
    `EditCanvas::mouseMoveEvent` 的 `panning_` 分支**逐字同构，改一处必须改另一处**。
    ⚠️ 不能只判 `contains` 就 `return` —— `dragStart_` 会停在出界前的位置，回来时整体跳一次。
    ⚠️ Qt 的**隐式鼠标抓取**会让出界后的 move **照样送进来**（与光标在哪个控件上无关），
    所以这个夹取**必须自己做**，光靠「事件送不到」是不成立的。
    ⚠️ 语义是「暂停」不是「作废」：拖回画布内会**恢复**跟手（实测 C2→D 有变化）。
    只改了**平移**；画笔涂抹、裁剪框手柄、文本框这些拖拽**没动**（用户只说了「拖动图片」）。
    验证：`docs/_canvasdrag.ps1` + `docs/_dragdiff.py`（手写模拟，左键）、
    `docs/_editdrag.ps1` + `docs/_editdragdiff.py`（图像编辑，中键）——两页都 PASS。
- **进度条在 `CanvasPane` 标题行**（`CanvasPane::progressBar()`，懒创建，插在标题与「适应窗口」之间）：`setFixedHeight(20)`+`setFixedWidth(140)`，忙时才 `setVisible`。⚠️ 必须配 `QProgressBar[inHead="true"]{height:20px;}` —— 基础规则写死 `height:6px`，不覆盖会压成细条（同 `QPushButton[compact]` 的坑）；用 Expanding 也长不大（标题行左弹性项吃余量）→ 写死宽度。文档漂白没动：它的进度条在**右侧操作列**（`addActionWidget`，8px 高）。
- **进度条「效果」三条硬规则（2026-10-06 定稿）**：
  1. **默认 range 是 (0,100)，不是 (0,0)。** `(0,0)` 在 Qt 里是「不确定进度」：走来回滑动的忙碌动画，而且**所有 `setValue()` 被静默忽略**。超分页从前就没改过 range → 它那条进度条永远在滑两个蓝块，代码里报的进度一个都没显示（用户投诉「进度条效果不对」的根因）。真要不已知进度的页面自己 `setRange(0,0)`。
  2. **百分比数字放在条子**外面**（`#HeadProgressText`，`CanvasPane` 建的兄弟 QLabel）**，不用 QProgressBar 自带文字：Qt 把文字画在 chunk **之上**，深色字压蓝底 / 白色字压浅轨道，总有一头看不清。标签 `setMinimumWidth(32)`（不是 fixedWidth —— 数字长度会变，钉最小宽防抖；「已停止」这类长文案能自己撑开）。它随条子同显同隐（`CanvasPane::eventFilter` 盯 `QEvent::Show/Hide` + `valueChanged`）。
  3. **跑完停在满格 1.2s 再收起**（`WorkbenchPage::setBatchRunning(false)` + `kProgressLingerMs`）。从前是「先 `setVisible(false)` 再 `setValue(100)`」—— 顺序反了，用户永远看不见它走到过 100%。⚠️ 只有 `format()` 仍是默认 `%p%` 时才替页面推到满格；文档漂白中止后把 format 改成「已停止」，再填满就自相矛盾。因此**页面必须在下一次开跑前把 format 还原成 `%p%`**（`DocCleanPage::onBatchRun` 有），否则那行文案会一直粘着。
- **页面往标题行加控件 → `CanvasPane::addHeadWidget(w)`**（插在「适应窗口」左边，与 `progressBar()` 同段，顺序可预期）。目前只有超分页用（「对比原图」chip）。
- ⚠️ **`QCheckBox[inHead]` 的 `::indicator` 必须同时写 width/height **和** border/background**（四样一起）。只写 `width:0;height:0;` 时 QStyleSheetStyle 会把绘制转交原生样式，而原生样式拿到的是塌成 0 宽的子控件矩形 —— 它照样在那个位置画出一个复选框方框，**正好压在第一个字上**（症状：「对比原图」的「对」上叠一个深色小方框，看着像渲染花了）。补上 `border:none;background:transparent;` 后才由样式表自己画（0×0 什么都不画）。
- **叠加层**：`ImageCanvas::setOverlayLines(QVector<QLineF>)` —— **图像坐标**线段，画在图像之上、标尺/橡皮筋之下，缩放平移自动跟随。要点：`setClipRect(ir.adjusted(-1,-1,1,1))` 裁到图像内；**关抗锯齿**（1px 线一抗锯齿就变两条 30% 灰线）；半透明深灰 `QColor(16,18,22,165)`；一次 `drawLines(QVector<QPointF>)`（点成对）。传空列表 = 不画。
- **空态入口（2026-10-06 新增）**：画布没图时中间那块「点击或拖入图片」= `src/ui/widgets/CanvasDropZone.{h,cpp}`。
  - **为什么做成真控件**（继承 `QPushButton`，外观全自绘）而不是画在 `paintEvent` 里：
    ①UIA 看得见、能按名字定位、能 `InvokePattern.Invoke`（画上去的像素只能硬编码坐标，验证脚本没法写）；
    ②悬停高亮 / 手型光标 / 拖放高亮全是 Qt 原生行为，不用手写状态机；③八个画布共用一份。
  - 自绘内容：**先 `p.fillRect(rect(), kCanvasBg)` 自铺底**（子控件拿不到父控件背景，不铺会露出更亮的窗口底色，
    看着像在画布上贴了张白纸）→ 虚线圆角框（`QPen::setDashPattern({5,4})`，内置 `Qt::DashLine` 在这个长度上
    点划太稀）→ `Theme::icon("image", 44)` → 主文案「点击或拖入图片」（DemiBold，比正文大一点）
    → 次文案「支持 JPG、PNG、WebP、BMP 等常见格式」（`elidedText`，窄画布收省略号）。
  - 尺寸/位置由 `CanvasDropZone::geometryIn(canvasSize)` 给（**静态函数，几何的唯一真源**）：
    **居中 + 按画布尺寸收缩**（`qMin(300, w-40)` × `qMin(180, h-40)`），
    因为文档漂白/证件照是左右两个半宽画布，固定 300 宽会顶到边。实测八个画布都是 `450x270` 物理像素。
    ⚠️ 2026-10-09 之前这段公式在 `ImageCanvas::layoutDropZone()` 里，**图像编辑页的 `EditCanvas` 另写了一套**
    （`qBound(150, w*0.42, 320) × qBound(96, h*0.28, 180)` + 文字画在框外）→ 用户指着编辑页要求
    「显示和功能和其他功能一样」，才把它抽成静态函数、两边共用。**别再各写一份。**
  - **懒建 + 空态才显示**：`syncDropZone()` 在 `setImage`/`showEvent`/`resizeEvent` 里调。
    ⚠️ **别在 `paintEvent` 里建子控件**（绘制中改控件树）。
  - **两个宿主**：`ImageCanvas`（六个功能页八画布）与 `EditCanvas`（图像编辑页，**它不复用 `ImageCanvas`**，
    是编辑专用的画布控件）。两者的 `dropZone()` / `layoutDropZone()` / `syncDropZone()` **逐字同构**，
    改一处必须改另一处；`EditCanvas` 靠 `image_.isNull()` 判显隐，没有 `setDropZoneEnabled` 那种开关。
  - ⚠️ **只有「输入侧」画布给入口**：`ImageCanvas::setDropZoneEnabled(false)` 关掉结果画布
    （文档漂白的「漂白结果」、证件照的「成品」）—— 那两块装的是**产物**，摆「点击或拖入图片」是在
    邀请一个没意义的动作。关掉时**连控件都不建**。
  - 两条交互出口：点击 → `ImageCanvas::openRequested()`（页面/主窗口去弹对话框）；拖入 →
    `filesDropped()`（**用 `algo::expandDropUrls()`，和 `WorkbenchPage::dropEvent` 同一个展开函数**，
    拖到空态与拖到页面别处行为必须一致）。
  - ⚠️ **建画布窗格一律走 `WorkbenchPage::makeCanvasPane(title, canvas)`**，别各页自己 `new CanvasPane`
    —— 空态那两条交互要在工厂里统一接（漏一处 = 那一页的空态点不动）。六个功能页共八处。
  - ⚠️ **自绘控件调字号时，`QFont::pointSizeF()` 可能是 -1**（全局 QSS 写的是 `font-size:12px`，
    像素字号灌进控件字体后 `pointSizeF()` 返回 -1）：`setPointSizeF(-1 + 1.5)` = 0.5pt → 文字小到看不见，
    症状是「图标和次文案都在、主文案凭空消失」。按控件当前单位加：
    `if (f.pointSizeF() > 0) 加 pt; else if (f.pixelSize() > 0) 加 px;`
    （`UiUtils.cpp::attachUnitSuffixImpl` 早有 `if (f.pointSizeF() > 1.0)` 的同类防护。）
- ⚠️ **可勾选的次级按钮必须自己写 `:checked` 样式**：QPushButton 默认勾选态与未勾选**完全一样**（等于没有状态反馈）。Theme 里有 `QPushButton[toggle="true"]:checked`（强调底+白字），排在基础规则之后靠特异性覆盖 hover/pressed。
- **`QCheckBox[inHead="true"]`（chip 样式的勾选项，如超分页「对比原图」）**：勾选态 = `accentSoft` 底 + `accent` 描边 + `accentHover` 字色，**故意不用** `QPushButton[toggle]` 那套实心蓝底（那套是给「网格 / 实时预览」这类模式开关的，压在进度条旁边会和填充块抢视觉）。⚠️ **不要加 `font-weight: 600`** —— chip 没有固定宽度，字一粗整枚就变宽，右边的进度条与按钮跟着左右挪几像素，每勾一次抖一下。禁用态另写 `:disabled`（浅底+灰字），否则和可用态一模一样、用户不知道「为什么点不了」。
- ⚠️ UIA 里 **checkable 的 QPushButton 报成 `CheckBox`**（不是 Button），只支持 `TogglePattern`、**没有 `InvokePattern`**。

### 图片输入区（`ImageListPanel`，跨模块；2026-10-08 取代 `FolderTreePanel`）

- **形态**：`标题行（「图片列表」 + 右端「范围」下拉 + 视图切换按钮）` + `1px 细边框列表`（空态是列表正中的灰字「把照片拉到这里」）+ `底部工具条`：
  `[+]` 添加照片… · `[文件夹]` 添加文件夹里的照片… · `[−]` 从列表移除选中 · `清除列表` ·（弹性）· 右端 `N 照片`。
  用户给的目标图就是这个扁平列表（不要资源管理器式目录树）。
  ⚠️ 标题 2026-10-08 从「照片」改成「图片列表」（用户要求，见当日日志）；右端的计数**仍是「N 照片」**。
  ⚠️ **没有图例行**（2026-10-08 用户要求删掉「底部一行小字说明」，`setLegend()` 已整个移除）——
  面板就是「标题 → 列表 → 工具条」三段，别再加回任何说明文字。
- **标题行的「范围」下拉**（2026-10-08 用户要求「将范围那个控制按键移到图片列表右边」）：
  `scopeLabel_`（「范围」二字）+ `scope_`（`objectName = PhotoListScope`，两项 `当前图片`=data 0 /
  `列表全部`=data 1，默认 0）。宽度 = 最长条目 + 26（`hugContents` 之后 `setMaximumWidth` 封顶），
  高 = `Theme::kHeadButtonHeight`(20)。QSS 必须补 `#PhotoListScope{min-height:18px;padding:0 4px}`
  + `::drop-down{width:14px}` —— 不补则 QComboBox 默认 `min-height:22` 把标题行撑到 24 逻辑像素，
  两边表头错位（踩过）。用法/接线/宽度账见 `RULES.md`「处理范围」。
  ⚠️ **标题行宽度预算已贴边**（2026-10-08 实测 @150%，物理像素）：`图片列表` 81 · 弹性 24 ·
  `范围` 36 · 6 · 下拉 111 · 6 · `切换视图` 39 = **303**（=202 逻辑），**富余只剩 24 物理（16 逻辑）**。
  往标题行再加控件之前先按这个式子算一遍。
- **宽度 = `WorkbenchPage::kFileColumnWidth = 202`，由 `setFilePanel()` 一处 `setFixedWidth` 钉死。**
  ⚠️ 必须是**固定宽度**，不是分栏的初始宽度：`QSplitter::setSizes()` 只是起点，窗口一缩小会按比例
  压窄所有栏，退出时把压窄后的**绝对值**写进 `config/<模块>.ini` 的 `[shell]workspace`
  （实测各页存成了 240 / 228 / 270，切模块左栏就跳）。`setFixedWidth` 让 `min == max`，
  `qGeomCalc` 照 min/max 夹住 → 那一栏压不窄、拖不动。页面**不要再自己写宽度**。
  副作用：面板旁那个 6px 分栏手柄拖起来没反应（手柄本身不可见，只是光标是分栏光标）。
  ⚠️ 2026-10-08 用户要求「宽度缩小 1/4」：270 → **202**（= 270 × 3/4，取整）。
  ⚠️ **改这个常量之后，各模块 `config/<模块>.ini` 里存的旧宽度会变成「毒药」**：存档那一栏
  > 固定宽度时，`QSplitter` 把它夹回 `maximumWidth` 会把差额**丢掉**（不分给别的栏）→
  左栏右边凭空多出一段空隙。`makeSplitter()` 里已加「固定宽度的栏改写成它的固定宽度」的修正，
  所以**只改常量是安全的**；但如果你在别处绕过 `makeSplitter()` 自己拼 `QSplitter`，要记得这条。
- **契约与旧面板同名同签名**（`currentFolder/currentImages/currentImage/setStatusColor/refresh/
  setInteractionEnabled` + `folderChanged/imagesChanged/imageChanged`），所以六个功能页与
  `WorkbenchPage` 只改了类型名与 include，`connect` 一行没动。新增 `addPaths(QStringList)`。
- **任务边界 = 列表本身**（见批量压缩一节的 ⚠️）。`currentFolder()` 保留 = 选中项所在目录。
- 语义细则：目录走 `algo::findImages(dir, /*recursive=*/false)`（**只扫一层**）；去重键 = `cleanPath()+toLower()`
  （Windows 大小写不敏感，`C:\A.JPG` 与 `c:\a.jpg` 是同一张）；`syncCurrent()` 在「没选中但有内容」时
  取第一张所在目录当 `folder_`。缩略图走 `ui::requestThumbnail`（**`max` 只是上限，只缩不放**），
  缓存 `QHash<QString,QIcon>` + `thumbOrder_` FIFO 上限 600（`kMaxCachedThumbs`；2026-10-08 因网格模式
  把解码尺寸从 102×78 提到 160×120 而从 1500 降下来，内存仍是 ~45MB）。
- 空态标签 `emptyHint_` **挂在 `list_->viewport()` 上**并 `WA_TransparentForMouseEvents`
  （挂在面板上会被列表盖住；不设穿透会吃掉拖放）。
- QSS：`#PhotoList`（直角 + `borderStrong` 1px + `padding:2px`）/ `#PhotoEmpty`（`muted`）/ `#PhotoCount`（`secondary`，11px）。
  已删 `#FolderTree*` 与 `QLineEdit#TreePath[warn="true"]` 两组规则。
- ⚠️ **工具条那一行是固定宽度预算，202 逻辑像素刚好摆满、余量为 0**（2026-10-08 实测 @150% DPI，
  物理坐标换算成逻辑）：`[+] 24 · 4 · [文件夹] 24 · 4 · [−] 24 · 12 · 「清除列表」66 · 12 · 「N 照片」32`
  = **202**，`addStretch(1)` 分到 **0**。半栏/等分列放不下**不报错，只会吃掉最右端**。
  所以：①`addSpacing` 已从 20 收到 8（更贴近参考图里「清除列表」紧挨 `[−]`）；
  ②**往这一行加任何东西之前先按上面这个式子算一遍**；③改完必须量默认窗口 + 最小窗口两次
  （`docs/_dump.ps1`），看 `half check` 与「N 照片」的 `x + w` 有没有越过面板右边界。
  实测五页完全一致：面板 `x=604..907`（物理），`清除列表` `x=742 w=99`，`0 照片` `x=859 w=48` → 正好收到 907。

#### 两种布局：列表 / 网格（2026-10-08 用户要求「在图片列表那个文字右侧添加视图图标，点击可以切换布局」）

- **接口**：`enum class ViewMode { List, Grid }` + `viewMode()` / `setViewMode()`。标题行右端 `viewBtn_`
  （`Theme::iconButton`，图标 16，`setFixedHeight(Theme::kHeadButtonHeight)`）。
  ⚠️ 它的 `accessibleName` **固定成「切换视图」**，不许跟着 tip 走 —— `Theme::iconButton` 默认把名字
  设成 tip，而 tip 随布局在「切换为网格视图 / 切换为列表视图」之间变，自动化按名字找就会时灵时不灵。
- **按钮图标画的是「点下去会变成什么」**，不是当前状态：列表模式画四宫格（`grid`）、网格模式画三横线（`list`）。
  见 `syncViewButton()`。加 tip 一起看就没有歧义。
- **偏好全局一份**：`config/app.ini` 的 `app/photoListView` = `list` / `grid`（`readViewMode()` / `writeViewMode()`）。
  五个功能页的左栏是同一个东西，不共用一个值就会出现「这页网格、翻过去还是列表」，看起来像坏了。
  构造时读一次；`showEvent()` 里**只读**对齐（值本来就一样时写回去纯属白碰磁盘）。
- 参数（`ImageListPanel.cpp` 匿名命名空间）：
  | 常量 | 值 | 说明 |
  |---|---|---|
  | `kThumbDecode` | 160×120 | 解码上限 = 网格最大显示尺寸 80×60 的 2 倍（150% 缩放够清晰） |
  | `kMaxCachedThumbs` | 600 | ≈45MB（一张 160×120×4B ≈ 75KB） |
  | `kRowIcon` | 40×30 | 列表模式一行一张 |
  | `kGridIcon` | 80×60 | 网格模式缩略图 |
  | `kGridCell` | 88×100 | 网格单元（**宽度是算出来的，见下**） |
  ⚠️ 两种模式**共用同一份缩略图缓存**，所以解码上限按**大的**那个显示尺寸取。
- ⚠️ **`kGridCell` 宽度必须算，不能试**（算错不报错，只静默退化成单列）：
  `202`（面板）`− 2`（`#PhotoList` 的 1px 边框 ×2）`− 4`（其 `padding: 2px`，QAbstractScrollArea
  的 padding 会挤掉视口）`− 10`（`QScrollBar:vertical { width: 10px }`）= **186 逻辑像素可用**。
  88×2 = 176 放得下、88×3 = 264 放不下 → 有/无滚动条都是**稳定两列**。
  **92 时 186/92 = 2.02，只剩 2px，实测直接掉成一列**（右半栏空着）。
- ⚠️⚠️ **QListView 的 IconMode 有三个静默退化坑，缺一个网格就不对**（2026-10-08 全部踩过）：
  1. **`setGridSize()` 不会让网格换行**。静态网格布局（`QListModeViewBase::doStaticLayout`）的列数算法是
     `wrap ? max(1, (视口宽 + spacing) / (gridWidth + spacing)) : 1`，而 `wrap` **默认 false**，
     `setViewMode` / `setGridSize` 都不会替你打开 → 必须补 `setWrapping(true)`。
  2. **`setViewMode(IconMode)` 会把 `Movement` 改成 `Free`**（图标可拖着摆位）。本列表的条目顺序就是
     工作集顺序，显式按回 `QListView::Static`。
  3. **`resizeMode` 默认 `Fixed` = 只排一次版**。面板构造时视口还是默认的 640×480（还没进页面布局），
     按那个宽度算出来是「一行 7 个」；等真正落到 202 宽的分栏里**不会重排**，条目就留在旧坐标上被面板
     裁掉 —— 现象是「只看到 3 列、而且只有 4 个条目」，像列表没加载全。必须 `setResizeMode(Adjust)`。
- ⚠️ **省略模式要跟着布局换**：`setTextElideMode(ElideMiddle)` 时 `QCommonStyle` 走**省略分支**、
  压根不看 `WrapText` 标志，`setWordWrap(true)` 就成了死代码（现象：网格里文件名显示成
  「Polig...s.png」而不是折成两行）。所以网格用 `Qt::ElideNone`、列表用 `Qt::ElideMiddle`。
- **排查手法（值得复用）**：怀疑「控件属性设了但布局没照做」时，别靠截图像素猜 —— 在 `applyViewMode()`
  里临时挂一段诊断，把 `viewport()->size()`、`gridSize()`、`iconSize()`、`viewMode/wrap/movement/`
  `wordWrap/uniformItemSizes/spacing/flow/resizeMode/layoutMode` 和各条 `visualRect()`/`sizeHintForIndex()`
  写到 `<exe>/listdebug.txt`，用 `QTimer::singleShot(1500, …)` 等布局落定，验证完删掉。
  ⚠️ 必须加 `if (!isVisible()) return;` —— 六个页面各有一份面板，隐藏的那些停在 640×480 默认尺寸，
  写出来的数据（「8 个条目全在 y=0 一行」）会把人带偏。
- **图标资源**：`resources/icons/regular/list.svg`、`grid.svg`（Phosphor Icons v2.1.1，MIT，
  `viewBox="0 0 256 256" fill="currentColor"`）；`Theme.cpp` 的语义名映射登记 `list` / `grid`；
  `CMakeLists` 的 `file(GLOB_RECURSE ... CONFIGURE_DEPENDS)` 自动收，**新增图标不用改构建**。
- **新共享常量 `Theme::kHeadButtonHeight = 20`**：标题行里图标按钮的高度。`CanvasPane` 与
  `ImageListPanel` 两个表头都钉它，两行才等高。⚠️ 必须显式 `setFixedHeight` —— `Theme::iconButton`
  只 `setFixedSize(26,26)`，样式表里 `QPushButton` 的 `min-height` 会盖掉最小高度。
- **布局无关的属性留在构造函数、布局相关的全部收进 `applyViewMode()`**（视图模式 / 图标尺寸 / 换行 /
  省略模式 / 对齐 / gridSize / uniformItemSizes），免得同一条属性两处各写一份、改一处漏一处。

---

## 附：图像编辑页 · 抹除卡片（`EditPage::makeRemoveCard()`）硬规则详版

> 2026-10-10 从 `MEMORY.md` 外链过来（那份是**每次对话整份注入**的索引，约 16 KB 就截断，
> 所以把这种「只在一个页面里才用得上」的细节挪到本文件）。内容与挪动前**逐字一致**。

- 卡片顺序照原版：`去除模式`(2×2) → `选择完成后自动去除水印`勾选项 → 分隔 → `选区工具` → `画笔大小` → `清除选区`/`外扩` → 卡底提示 → 分隔 → `移除`。⚠️ 区块标题 2026-10-10 从「填充方式」**改回**「去除模式」。⚠️ **复选框的无障碍名 = 可见文字**（`makeCheck` 后**别**再 `setAccessibleName` 短名，否则脚本定位不到）。⚠️ **滑杆的数值标签只显示数字**，单位放 tooltip。
- ⚠️ **「画笔大小」= 滑杆 2..100 默认 50**（原为 1..400 数字框默认 36）。常量 `kBrushMin/Max/Default`；**口径没变 = 界面值是直径**，画布要半径 ⇒ `setBrushRadius(qMax(1, v/2))`（默认 50 → 半径 25）。⚠️ `wireSignals()` 里必须**补推一次初值**（connect 只在变化时触发，而 `EditCanvas::brushRadius_` 默认 18 ≠ 25）。
- ⚠️⚠️ **显隐照原版：只在「画笔」下出现**（`refreshBrushSizeRow()`，判据 `tool()==Tool::Remove && selectGroup_->checkedId()==kSelectBrush`；调用点 = `selectGroup_->idClicked` + `applyToolToCanvas()`）。**橡皮/矩形/多边形/套索/智能笔全隐藏** —— 画笔与橡皮共用同一个 `brushRadius_`，藏起来不会让橡皮「没尺寸」。要改成「橡皮也显示」只改这一处判据。这行用 `appendSlider()` 塞进自拼的 `QWidget`（`#ActionRow`），不用 `addSlider()`（为了能整行 hide）。
- ⚠️ **顶部工具标签栏 5 个图标 = 原版 GiliSoft 线稿字形 `tabCrop/tabRemove/tabDraw/tabFilter/tabText`**（2026-10-10 用户：「图片编辑抹除图标使用项目 `GiliSoftImageWatermarkMasterPortable` 里的对应部分」）。源 = `Images/btnTab{Crop,Remove,Draw,Filter,Text}_Normal.png`（57×48，白线稿）。⚠️ **必须新开名字**：`crop` 还被「文档漂白」页与裁剪卡「裁剪所选」用、`text` 还被「添加文字」用、`filter` 就是 sparkle。⚠️ 线稿按**5 个的并集 bbox** 归一化（按自身 bbox 会放大到糊掉、还会抹平相对大小）。字形登记在 `src/ui/Theme.cpp` glyph 表；`EditPage::buildToolBar()` 的 `tabs[]` **只换字形列**，文字/顺序/无障碍名/`Tool` 枚举值一个不动。工具链 → `TOOLING.md`「从原版 PNG 描边还原 SVG 图标」。
- ⚠️ **选区工具 6 个按钮 = 原版描边字形 `selPen/selEraser/selRect/selPolygon/selLasso/selSmartPen`，图标 22px**（15×1.5→22，与 QSS `toolPick{min-height:22px}` 对齐）。**不能复用 `brush`/`eraser`/`square`**（顶部工具标签栏与绘制页还在用）；**无障碍名「画笔/橡皮/矩形/多边形/套索/智能笔」一律不变**。字形由 `docs/_awicons/trace.py` / `trace_smartpen.py` 逐像素描边还原（校验图 `verify.png` / `smartpen_verify.png` 全黄）。⚠️ **加按钮只能追加在末尾** —— `EditCanvas::SelectTool` 枚举值 = `selectGroup_` 的 id = `kSelectBrush..kSelectSmartPen` 序号，**三处必须同步**。
- ⚠️ **选区是文档状态的一部分**（`EditSession::mask()`，靠 `EditOp::Type::Select` 前进）——撤销/重做/重放都要跟着游标回退，规则集中在 `EditSession::advanceMask()`（Select 换新；Remove 与几何变换丢掉；Filter/Text 保留）。画布侧「一次选区做完了」发 `EditCanvas::maskCommitted()`，**别用 `maskChanged`**（涂抹中每帧都发，会灌几百步）。⚠️ 撤销/重做后同步选区必须**在 `refreshCanvas()` 之后**（`setImage` 会按尺寸差重置掩码）。
- ⚠️ **「选择完成后自动去除水印」**（`autoRemove_`，**默认不勾、本页无 ParamBinder 所以不落配置**）：勾上后 `onMaskCommitted()` 与**智能笔每次分割完**都调 `maybeAutoRemove()`。⚠️ 闸门必须含 **`!canvas_->maskEmpty()`** —— 橡皮在空白处蹭一下也会发 `maskCommitted`，自动弹「还没有选区」纯属骚扰。⚠️ **复用 `onRemoveRun()`**，忙碌光标/进度秒数/`EditOp::Type::Remove` 与手动点一致。⚠️ 副作用：勾上后智能笔变成「点一下就去掉」。

## 附：马赛克拼图 · 分格与对表深水区

> 2026-10-10 从 `MEMORY.md` 外链过来（那份**每次对话整份注入**，约 16 KB 就截断）。内容与挪动前**逐字一致**。

- ⚠️⚠️ **比对「模型 vs 掩码」必须带容差**：原版按整数镶元尺寸累加、我们按 `round(单位坐标×U)` ⇒ 逐块漂 1~3 px（远角 5 px）。精确逐像素/精确元组比会把**每一块都判成不同**（花式 p4 假阳性「只原版 90.23% / 只我们 89.06%」；原版未配 105 / 模型未配 103）。实测：**混合/混合2/横版/竖版 tol=3 → 真缺 0、真多 0**；**花式 tol=6 → 配对 104/106**（剩端点碎块）。⚠️ 还要**排除画布外框**（我们必画 `x=0`/`y=0`，原版无「换色」→ 恒定 +7984 px = 3214 + 4771 假阳性）；⚠️ 「格线」= **换色的那一列/行**（下一块**首像素**，列 `xb` 而非 `xb−1`）⇒ 比边界只画**左/上**边缘（左右都画会 +122% 的假阳性）。
- ★★ **面板口径 = 渲染外接矩形**（块摆放矩形**宽≥高记「横」**，**不是样式朝向**）：错缝行首块只有 `cw/N` 宽（478/3 = 159 < 358）记成「竖」⇒ 「横版（3行）」是 `84横+12竖` 而非 96横。原版下拉 22..25 实测（5000 像素 + 100 块，镶元 478×358）：横版3行 `4780×3222 / 96 / 84+12`、横版5行 `4780×3222 / 97 / 86+11`、竖版3行 `4654×3346 / 95 / 0+95`、竖版5行 `4654×3346 / 96 / 0+96` —— 我们**四个数全中**，`coretest` 已钉成硬断言。⚠️ `_amgen.ps1` 的 `SetSel()` 用方向键走下拉，**下标 ≥22 生成不落地**（`click=True` 但无文件）；面板数值够用，不必重跑。
- ★★★ **「原版尺寸口径」**（`mosaicMetrics()` ①②③④⑤）：画布 = 源图长宽比内接 S×S（S = 纸张限制长边）；`ci = sqrt(tileSize·canvasAR/tileAR)`、`tw = floor(cw/ci)`、`th = floor(tw/a)`、`cols = floor(cw/colPitch)`、`output = cols·pitch × rows·pitch`。⚠️⚠️ **竖版带格宽用取整后的 `th`**。★★★ **`patternUsesPortraitGrid()`：花式「1横M竖」与混合「1横M竖」原版也整幅转 90°**（列节距 = `th`、行节距 = `tw`）⇒ 画布 `4898×3392` 而非 `4876×3397`。⚠️ 平手两族判得不一样：花式 `{1,1}` 算**横版**、混合 `{1,1}` 算**竖版**。
- ★★★ **花式斜排（`pd.kind == 3`）**：格点建在「单位格」`pu × qu`（4:3 → 4×3）；**转置族 x/y 单位对调**（`Ux = th/qu`、`Vy = tw/pu`）。残差 `r = (c1 + march·c2) mod Px`（正放 `c1=x,c2=y`；转置 `c1=y,c2=x`），`march = nGroup·pu+qu`、`Px = qu·pu·(nGroup+1)`：正放 横版 `r ∈ {k·pu}`、竖版 `r == Px−qu`；转置 横版 `r == 0`、竖版 `r ∈ {qu+k·pu}`。★★★ **锚点在画布原点（不是中心！）**；保留判据 `c1+d1>0 && c1<=e1 && c2+d2>0 && c2<e2`（**右/下端含、左/上端不含**）。100 块档 5 张 MaskFile **逐块对得上**。⚠️ **端点块**（`sx·Ux` 正好 = W）夹到 **`W`**（不是 `W−1`）⇒ 宽度 0、仍计数；夹 `W−1` 会造 1 px 碎块压在左邻身上（`coretest`「严丝合缝」交叠 0→250）。
- ★★★ **带式格点（`pd.kind != 3`）必须用「整数镶元尺寸累加」**：横版带 格 `tw×th`、带高 `th`；竖版带 格 `th×tw`、带高 `tw`；带从画布顶部累加、**末带裁到下边缘（哪怕只剩 2 px 也要留）**；带内格线也从 0 按整数格宽累加、末块裁到右边缘（竖版带排 `ceil(W/th)` 列 = 62）。⚠️ 别用 `W/round(W/tw)` 均分：每块宽度变实数 78.6（原版 79），62 列累积差 24 px。**验证 = `_mixrects.py` 逐带 x 区间完全一致（混合 12 张 + 横竖版 4 张）**；`_verify32.py` 31 样式画布口径全绿；`coretest` 钉「31 样式 × 2 尺度」。


---

## 形状拼图 · UI 布局演进与卡片高度账（2026-10-13 从 MEMORY.md 下沉）

- `docs/_rev/sc/VERDICT.md` —— **同参数一致性审计**（原版 vs 我方，含实测数字与复现命令）。
- `docs/_rev/sc/ENGINE_SPEC.md` —— 原版排布内核的**反汇编规格**（常量表 / 主循环 / 排斥模型 / 未决项 / 复刻计划）。
- `docs/_rev/sc/GATE.md` —— 形状门控 `FUN_00468a74` 的**完整规格**（`_gate.py` 24/24 对表）。
- `docs/_rev/sc/MASKGEOM.md` §6 —— 13/13 掩膜几何真值表。⚠️ **它只在「照片尺寸 = 自动」口径成立**。
- ✅ **「整盘塌成一摞」已结案（2026-10-12）**：根因 = **初值**。原版初始圆心 =
  **从掩膜墨点下标表里「有放回」随机抽 N 个点**（模型侧形状对象虚表 **slot5 = `FUN_0046bc1c`**，
  解算器 `FUN_0043f07c` 在调内核前填 `model+0x68`；规格 `_initpos.c`，对表 12/12）。
  我方已落地 ⇒ 心形 铺开度 0.074→**0.514**、覆盖率 0.248→**0.970**、重叠对 66→**2**
  （原版 `anim_frames/f069.png` 实测 0.476 / 重叠对 1）。
- ✅ **`shapeScale` 的 `C` = `spacingPct/100`，不是常量 0.4**（2026-10-12 夜结案）：
  历次标定跑全 spacing 40 ⇒ 0.4 是巧合。爪形同参旧值 A=185.95 vs 原版 90.8556（偏大 2.05×，
  用户看到的「定制形状轮廓糊」）。`_verify_c.py` PASS：C=0.83/n=77 ⇒ A=90.8698（误差 0.016%），
  二跳**精确 1.0**（原版 log1 自洽）。落地 = `shapeScale(...,C)` 形参 + `create()` 两跳
  不动点（A=A0,B=B0 起跳，每轮重建 box 掩膜：`H_box=H−2·ROUND(B/2)`、`W_box=ROUND(H_box·w/h)`，
  非方图 4 例精确）+ `maskRect` 改**呈现口径**（`mw·ms`）。方图 `W_box=H_box−31` 仍未解（~4%）。
- ✅ **形状缩放 `s` 只在「照片尺寸 = 自动」时才乘**（`s` 就是照片尺寸的解算器）：
  自动支 A0=312→A=554.3698→本体 533、掩膜 645×575 @(277,312)；
  手动 200 支本体 ≈ **203**（亚像素实测，不乘 s）。**别再无条件乘 s**。
- ✅ **自动支 A0 = 照片占位框均值**（2026-10-12 晚结案，`representativePhotoBox()`）：
  同尺寸 ⇒ 每张归一化到全体最大长边 Lmax + 2·round(Lmax·border%) 再取均值；
  `Sphoto = A0·s/(1+2·border%)`（自动支本体口径）；手动支保持 `S·s`。
  ⚠️ 旋转开时原版 A0 是 RNG 采样（每跑不同，实测 aspect 1.22~1.32），我方给确定性口径。
- ⚠️ **shapeGate 的 `lx/ly` 绝不能预夹取**（2026-10-12 晚修掉的门禁失败项）：
  `_gate.py` 里 `lx = ROUND(ROUND(...))` 是裸值，`lx<ec`/`f0<lx` 两条 need 分支靠它活；
  预夹取会让 x 向出界时 need=false、不写回 ⇒ 圆心留在掩膜矩形外（原版 24/24 全 MOVED，GATE.md §3）。
- 形状**从不裁照片**（2026-10-12 已闭合）；「锯齿边界」= 形状还起不起作用，不是裁切开关。
- ✅ **「外观」Tab 布局优化**（2026-10-13，用户诉求「这个 tab 内参数布局样式优化一下」）：
  · 背景卡改 **QGridLayout 三行两列**（左列单选、右列色块/拖放框）—— 从前三行各自 `addRowLayout`，
    附属控件紧跟各自单选的 sizeHint ⇒ 色块 x=94 vs 拖放框 x=82（**差 12px**）；
  · 三个单选去掉冒号（`颜色：`→`颜色`），与 `透明`/`照片` 平行；
  · 边界卡 `尺寸：` 标签与滑块**并成一行**（原来是孤立标签 + 下一行滑块）；
  · 预览小样 `220×74` → **`134×110`**：220×74 是「原版方框 331×109 物理 ÷ 1.5」，
    **只在 150% 缩放下成立**；100% 缩放下 `canvasH=qMin(h,109)` 把小画布压到 74 高（实测 91×74）。
    改成贴住小画布 ⇒ 任何 DPI 下画布都是 134×109 **设备**像素 = 原版物理尺寸；并**水平居中**（原左对齐，右侧空 61px）。
  · 修完实测：色块/拖放框左边缘差 **12→0px**；边界色块缩进 **247→53px**；预览中心偏移 **26→0px**。
  · 卡片行高由「背景卡」决定（145px，**D-2 已降到 135、地板换到 Tab1，见下条**）——
    **边界卡底部会留 ~75px 空**，这是「同一行卡片等高」的
    既定设计（`ParamCard` 末尾 `addStretch(1)`），不是缺陷；要填就得给边界卡加第三行或加提示行。
- ✅ **「外观」Tab 第二段**（2026-10-13，用户「颜色预览色块应该和项目其他一样，不要另类，
  调整第一个参数布局适当降低卡片高度」）：`ColorSwatchButton` 的**自绘 `paintEvent` 整个删掉**，
  改为对齐 `#EditColorSwatch`（外框 40×23 → **28×24**；描边/圆角走 QSS `#ShapeColorSwatch`，
  底色走 `setStyleSheet("background:…")` —— 与编辑页/马赛克/手写模拟**同一套写法**）；
  背景卡拖放框 `#ShapeBgDropZone` **60×60 方框 → 120×40 横条**（内容区 118×38，提示字排成一行）
  —— ⚠️ 同日晚又被用户改成正方形，见下条；
  预览小样 134×110 → **134×98**（本卡内容只有它 ⇒ 它是 Tab2 的行高下限）。卡片 **145 → 135**。
- ✅ **「外观 → 背景」第三段**（2026-10-13 晚，用户「第一行两列等分分布，第三个参数图片输入
  应该是正方形且矩形高度跨两行」）：
  · **两列 50/50**：`g->setColumnStretch(0, 1)` + `setColumnStretch(1, 1)`（从前第 0 列按单选
    sizeHint 定宽 44）⇒ 右列起点落到卡片**水平中点**（实测 x=620，卡片中点 616，偏 +4 =
    「两列等分 + 8px 间距」的必然结果）；
  · 拖放框 **120×40 横条 → 60×60 正方形**，靠 `g->addWidget(drop, 1, 1, 2, 1, …)` **跨第 1~2 行**，
    配 `setRowMinimumHeight(1, 24)` + `setRowMinimumHeight(2, 31)`；QSS 内容区 118×38 → **58×58**。
  · ⚠️⚠️ **跨两行是唯一能同时满足「方块够大」与「卡片不变高」的摆法**：方块 60 独占第 2 行
    ⇒ 行高 60 ⇒ 内容 118 ⇒ 卡片 **145**（当天白天刚被否掉的高度）；跨两行摊在 24+5+31 上
    ⇒ 内容 **89** ⇒ 卡片 116 < 全站地板 135 ⇒ **卡片高度一点没变**。
  · ⚠️ **第 1、2 行的单选必须 `Qt::AlignTop`**：第 2 行被撑到 31 > 单选 24，不顶对齐就会垂直居中、
    三个单选的 5px 节奏断掉（实测保住 5/5）。代价是方块底边比「照片」单选**低 7px**（= 31−24），
    **这是对的、不是错位** —— 写判据时别期望 0。
  · 三个尺寸常量在 `ShapePageCards.cpp` 匿名命名空间：`kBgRadioH=24 / kBgRowGap=5 / kDropSide=60`，
    **与 `style.qss` 的 `#ShapeBgDropZone`（内容区 = kDropSide − 2）必须同步**。
- ✅ **「外观 → 背景」第四段**（2026-10-13 晚，用户「颜色和透明放在一行且等分，矩形图片框
  应该靠近参数」）：**栅格整个拆掉，改成两行各管各的** ——
  · 行 0：`card->addHalfRow(0)` → 左半 `颜色 + 色块 + stretch`、右半 `透明 + stretch`；
  · 行 1：`card->addRowLayout(4)` → `照片 + 方块 + stretch`，两个都 `Qt::AlignTop`。
  ⚠️ **栅格与「靠近参数」不可兼得**：栅格的列宽是全列统一的，两列等分 ⇒ 方块必落在卡片中点、
    离「照片」97px；而用户要的是方块紧贴「照片」。列宽统一 vs 单个控件贴标签，只能二选一。
  ⚠️ **`addHalfRow(gap)` 的 gap 是两半之间的间距**：给 0 才是严格 50/50（「透明」正好落在
    卡片水平中点，判据可写「差 0px」）；给 8 两半各 133、「透明」右偏 4px。
  ⚠️ **半栏内部的间距是 `appendColumn()` 写死的 4**，所以第 2 行必须用 `addRowLayout(4)`
    —— 给 8 会让方块比上一行的色块**右偏 4px**（实测 527 vs 531），两者不再对齐。
    全项目「名称 + 控件」一律 4（`ParamCard::addRow` 同值）。
  · 实测：颜色/透明 top 都 86（同行）；透明 x=616 = 卡片中点 616；色块与方块都 x=527
    （各自距单选 4px）；方块 60×60 且 top 与「照片」对齐；卡片仍 **135**（内容 89 ⇒ 116 < 地板）。
- ⚠️⚠️ **卡片高度的「地板」是同一个 `QTabWidget` 里所有 Tab 中 sizeHint 最高的那张卡**
  （`QStackedWidget::sizeHint` 取所有页的 max ⇒ 9 张卡全等高），**所以「哪个 Tab 在撑高度」
  只能靠底边富余判**，不能看同 Tab 内哪张卡内容最多。`ParamCard` 的盒子账（记住这两个常数）：
  ```
  顶距 = QSS margin-top 7 + padding 4 + border 1 + box_ 上 margin 5 = 17
  底边富余最小值 = 底衬 5 + 末尾弹性项**之前的那 5px spacing**      = 10
  ⇒ 卡片 sizeHint = 5 + Σ(行高+间距) + 5 + 17 = 内容 + 27
  ```
  对表：形状卡内容 108 ⇒ 135（富余 10，零拉伸）；背景卡内容 98 ⇒ 125（被拉到 135，富余 20）。
  ⇒ 「外观」Tab 现在已顶到 **135 的地板**（地板 = Tab1「形状」卡左列 4 个单选 24×4+4×3 = 108），
  **再往下压必须动 Tab1**。取证脚本 `docs/_ap_height.ps1`（跨三 Tab 量 9 张卡 + 底边富余）。
- ⚠️ **`sh build.cmd.sh` 说「0 警告」不等于真验过** —— 它只 grep 关键行，增量构建「无改动 ⇒
  不重编」时输出为空，照样「0 警告」。**验警告要 `touch` 源文件 + 全量落盘自己 grep `warning`**。
- ⚠️ **PowerShell 里函数名别用单字母**（`R` / `L`）—— 别名优先级**高于**函数，`function R`
  会被内置别名 `r`（Invoke-History）盖掉，报「找不到接受实际参数的位置形式参数」。用 `RectOf` 这类名字。
- ✅ **生成改为「边算边播」**（2026-10-13，用户诉求「点击后便出现画面」）：`create()` 新增
  末位默认参 `const FrameSink &onFrame = {}`（**回调在工作线程**，界面侧自行队列切 UI 线程，
  pct 0..99）；界面侧 `streamBegin()`（点击那一下备底 + **立刻铺 `animBase_`**）/
  `onAnimFrame` / `onAnimProgress`（计算阶段占进度条前 `kAnimBarLoadMax=20` 段）/
  `stepAnimation()`（`for(;;)` 把该放的帧全放掉，别再写成「放一帧就 return」）。
  实测：12 张/1280×800 ⇒ 首帧 0.5s、全程 2.9s；96 张/count=600/4000×3000 ⇒ 首帧 2.1s、
  全程 4.2s（旧口径要先算完+渲染完成品再补放一遍）。取消两条分支都实测过（见 2026-10-13.md）。
- ⭐ **形状模块行为门禁 `docs/_shapegate.ps1`（2026-10-13 立，阶段 0 安全网）** ——
  重构/改形状模块的**唯一**机器验收线，一条命令给 PASS/FAIL（退出码 0/1），基线
  `docs/_shapegate_baseline.txt` **102 项**。**改一小步就跑一次**。
  · 用法：`& docs\_shapegate.ps1`（只比引擎层，约 12s，不碰 GUI）／`-Ui`（连 UI 几何层）／
    `-Ui -UiReuse`（沙箱里跑不了 GUI 时复用磁盘日志）／`-Freeze -Ui`（行为确认无误后重写基线）。
  · 三层：`engine/{default,norot}/*` = 六形状**成品 + 掩膜 PNG 的 md5** + 落位/动画帧/自动项行；
    `assert/动画不变量` = 默认成品须与 `IMTOOL_SHAPE_ANIM=0` 逐字节相同；
    `geom/*` = 掩膜几何对表；`ui/*`（35 项）= 外观 Tab 的**位置无关**几何（间距差/尺寸/卡高）。
  · ⚠️ **绝对 x/y 不进基线**（主窗口摆在 259,0，随位置变）—— 只收控件之间的差值与自身尺寸。
  · 「有牙」已验证三次：改 `renderCollage` 的 border 多半像素 ⇒ FAIL 21 项（12 个 md5 + 9 个画布覆盖，
    且掩膜/自动项/动画帧**正确不误报**）；篡改基线两个 UI 值 ⇒ FAIL 2 项；回滚 ⇒ PASS。
  · ⚠️ `src/features/shape/` **整个目录从未被 git 跟踪**（`?? src/features/shape/`）⇒
    形状模块没有版本回退兜底，误改只能手工改回 —— 这就是阶段 0 必须先做的理由。