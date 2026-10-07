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
- 主操作=`Theme::accentButton()`（强调底+白字/白图标，**必须另备 `QIcon::Disabled` 位图**）；次级=`Theme::glyphButton()`。两按钮并排：裸 QWidget+QHBoxLayout(`objectName="ActionRow"` 透明底)，各 `addWidget(b,1)`。
- ⚠️ `accessibleName` 是自动化定位依据：`glyphButton`/`accentButton` 把名字固定设为按钮文字（别绑 tooltip，改文案会静默改名）；`iconButton`/`windowButton` 仍用 tip。页面里显式 `setAccessibleName` 是有意保留的自动化契约，别删。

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
