# ImageTool

本地图像处理桌面工具集（Qt 6.9 Widgets / C++17）。全部在本机处理，不上传。

## 功能模块

| 导航名 | 页面 | 说明 |
| --- | --- | --- |
| 证件照制作 | `src/features/idphoto` | 证照之星复刻：23 条规格模板、锁比例裁剪+头顶/眼线辅助线、纯色背景一键抠图换底、色彩优化、六寸/A4 排版打印 |
| 文档漂白矫正 | `src/features/docclean` | 扫描/拍照文档的漂白、矫正、去底噪 |
| 批量压缩 | `src/features/compress` | 批量重编码与尺寸压缩（Qt 没带 WebP / TIFF / PSD 插件，libwebp 静态编入、TIFF 与 PSD 走 `core/io/TiffPsdCodec` 自研编码器，都由 `core/io/ImageIO` 分派） |
| 马赛克拼图 | `src/features/mosaic` | 对齐原版 AndreaMosaic 的马赛克拼图：样式下拉、布局框架叠加、蒙板模式、预设 |
| 手写模拟 | `src/features/hwsim` | 手写字体渲染到纸张底图（`resources/hwsim` 提供字体与底图） |
| 图像超分与增强 | `src/features/superres` | SuperImage 复刻：AI 超分（照片/动漫/通用，2x/4x）、背景移除、人像增强（GFPGAN）、黑白照上色（DDColor）。**纯 C++ 引擎**（ONNX Runtime C API 加载官方 DLL 走 DirectML，模型 FP16 约 0.8GB 在 [`models/`](docs/superres/README.md)），切片推理/人脸检测对齐/贴回全在算法层（coretest 有回归），复刻资料文档在 [`docs/superres/`](docs/superres/) |

## 构建

```sh
sh build.cmd.sh          # 关掉占用 exe 的进程后增量构建，只输出关键行
```

- 工具链：Qt 6.9.0（`C:/Qt/6.9.0/mingw_64`）+ MinGW 13.1 + CMake/Ninja，Windows 目标。
- 警告标准：本项目自己的 target 开 `-Wall -Wextra`，**验收要求 0 warning**（第三方 libwebp 不受影响）。
- `resources/` 是仓库里所有资源的根，一级只放目录，分两类：
  · **运行时素材**（`resources/hwsim`、`resources/mosaic`…）在链接后按子目录整目录同步到
    `<exe>/data/<模块>/` —— 与用户自己写的东西同在 data 树里，靠目录名分开：出厂预设放
    `presets/system`（只读，删除被拦）、「另存为…」的放 `presets/user`（目录名一律用英文）。
    同步只新增/覆盖同名素材，不碰 `config/`、`cache/`、`output/`，也不删 data 里已有的文件。
  · **构建期输入**（`resources/icons` 的 SVG 与 `resources/theme/style.qss` 编进 exe、
    `resources/strings` 的 `.ts` 编成 `.qm`）只服务于构建，不会被拷进可执行目录 ——
    名单在 CMakeLists 的 `IMTOOL_RESOURCE_BUILD_ONLY`。

## 架构分层

四个 target，依赖只允许从下往上指 —— 写反了会直接编译/链接失败，不需要靠自觉：

| target | 范围 | 允许依赖 |
| --- | --- | --- |
| `imtool_core` | `src/core/**`：图片读写（含 WebP / TIFF / PSD 的自研编解码）、目录扫描、体积/时间格式化、`core/config/AppConfig`（落盘目录） | Qt Core/Gui + libwebp |
| `imtool_algo` | `src/features/<模块>/`（`ui/` 除外）：漂白、压缩、拼图排布、证件照管线 | `imtool_core` + Qt Concurrent |
| `imtool_ui` | `src/ui/**`：画布、主题、目录树、文件列表、参数面板等通用控件 | `imtool_core` + Qt Widgets/Svg |
| `ImageTool` | `src/app/**`（外壳、`ParamBinder`）+ `src/features/<模块>/ui/**`（各模块页面）+ `main.cpp` | 以上全部 |

- **功能模块的界面代码一律放 `<模块>/ui/`**，该目录之外就是纯算法层。CMake 按这个目录判层，
  所以 `coretest` / `griddump` 只链 `core + algo` 就能跑；算法层哪天 `#include <QWidget>`，
  这两个工具会立刻编译失败 —— 比 code review 管用。
- 每个源文件只属于一个 target：exe 的源码是「全集减去前三层」算出来的，不是再匹配一次路径，
  避免同一个 `.cpp` 编进两个静态库（重复符号要到链接才炸，报错还难看懂）。
- `AppConfig` 放在 **core** 而不是 app：控件层（主题箭头缓存、文件对话框默认目录）也要用它，
  留在 app 就成了 ui → app 的逆向依赖。
- 跨层复用的公共服务：`algo::scanImages / findImages / expandImagePaths`（`core/io/FileScan`，
  目录树、文件列表、批量压缩工作集、马赛克素材库共用同一份后缀表与排序规则）、
  `ui::requestThumbnail`（`src/ui/UiUtils`，三处异步缩略图共用的「线程池解码 → 回主线程 →
  owner 已销毁不回调」）。
- 大文件按**职责**切，不按行数切：马赛克页的 9 张参数卡片（纯声明式排版）在
  `mosaic/ui/MosaicPageCards.cpp`，与主干共用的小控件套件在 `MosaicPageKit.h`；
  而 `mosaic/Mosaic.cpp`（约 2200 行）保持单文件 —— 那是一份从头到尾互相引用的排布/渲染算法，
  拆成多个 TU 只会把内部函数逼成头文件里的 `inline`，解不了耦反而多一层间接。

## 诊断工具（不经过界面）

| 命令 | 用途 |
| --- | --- |
| `./build/coretest.exe` | 算法回归：四个模块跑一遍并写结果到 `docs/algotest/`，含三条马赛克排布守门用例：「全部样式严丝合缝」（31 样式 × 4 镶元宽高比 = 124 组，断言漏铺 / 内部碎块 / 交叠全为 0）、「混合/混合2 带循环与错缝」（16 样式）、「横版/竖版（N行）错缝相位」（8 样式），外加「马赛克输出格式档位」—— 列进下拉的每一档真写一遍再读回来逐像素比（合成 RGB / RGBA 探针 + 一张真照片） |
| `python tools/fmtcheck.py` | TIFF / PSD 的**第三方**验收：拿 Pillow 把 `docs/algotest/fmt_*` 逐像素对着 PNG 基准比一遍，再用 libtiff 的 `tiffinfo` 读一遍目录标签。自研编码器「自己写自己读」是测不出规范错的，这一层是那道关（设 `TIFFINFO` 指向 `tiffinfo.exe` 才跑 libtiff 那项） |
| `./build/griddump.exe <样式下标>` | 打印马赛克格子规划结果：列宽行高分布、线段长、块数比、中心方框自检 |
| `./build/griddump.exe <样式下标> --map` | 按「单位格」打印 H/V 字符图，用来跟参考软件截图逐行对排布 |
| `./build/griddump.exe <样式下标> <源图> <out.png> <倍率>` | 直接渲染格子为 PNG（可复现，不受预览窗格尺寸影响） |
| `./build/thumb.exe` | 缩略图工具 |
| `docs/uishot.ps1` | 用 UI Automation 驱动界面做验收 + PrintWindow 截图（本会话合成鼠标键盘输入不可用，必须走 UIA；导航名含中文时写进 `docs/_nav.txt`，别走命令行）。同类还有 `docs/_combos.ps1`（打每个下拉的条目）、`docs/_dump.ps1`（连 ValuePattern 一起打）、`docs/_extras.ps1` / `docs/_fmtsave.ps1`（预置 ini → 生成 → 保存结果的端到端模板，后者用 `-Fmt <枚举值>` 换输出格式） |

## 多语言

界面文案**以中文为源语言**：代码里直接写 `MosaicPage::tr("…")`，中文界面不需要翻译文件（没有
translator 时 `tr()` 原样返回）。算法/核心层没有 QObject 类，用
`QCoreApplication::translate("Mosaic", "…")`，上下文取文件名。

- **`resources/strings/` 是文案的唯一清单，一门语言一个 Qt 翻译源文件**（`resources/strings/imtool_en.ts`，
  965 条全在里面）。它就是 XML：`<source>` 是界面上的中文原文、`<translation>` 是译文、
  **`<location filename line>` 指向源码行** —— 用 Qt Linguist（或 CLion / IDEA 的
  Qt Language Support）打开，双击词条就跳到写它的那一行。书写规则、`&` 助记符坑、
  `type="unfinished"` 的语义都写在 **[`resources/strings/README.md`](resources/strings/README.md)**。
- **`.ts` 就是真源，没有中间层**：`lrelease` 直接编它成 `<exe>/i18n/imtool_<语言>.qm`。
  不再有 `<语言>.ini` 中间层，也不再有「构建时从清单生成 .ts」那一步（见更新日志）。
  也不用 lupdate —— 它靠解析 C++ 抽词条，相邻字面量拼接、宏里的 `QT_TRANSLATE_NOOP`
  容易漏或拆错，还会把人排好的顺序重排；`tools/strings.py` 用同一套词法自己扫，
  只动该动的（旧词条的顺序和译文原样保留，`<location>` 每次刷新）。
- 日常流程：
  ```
  # 改了界面文字（加了新 tr()）：
  python tools/strings.py sync     # 新词条入位、<location> 刷新、源码里消失的删掉
  # 填译文：Linguist 打开 resources/strings/imtool_en.ts，或直接改 <translation> 里的文字
  cmake --build build              # 自动重编 .qm 并同步到 <exe>/i18n/
  python tools/strings.py check    # 门禁：清单与源码不一致 → 退出码 1
  python tools/strings.py report   # 分区统计 + 未译 + 「没走 tr() 的中文字面量」明细
  python tools/strings.py new-locale ja   # 按当前源码扫一份 imtool_ja.ts（全部待译）
  ```
- 加新语言：跑 `new-locale`，把 `resources/strings/imtool_<代号>.ts` 提交进仓库即可 —— 侧栏「语言」
  下拉按**有非空译文的 `.qm`** 列出，**全空的不会出现在下拉里**（避免给出一个切了没反应的
  假选项）。没译完的条目显示中文原文，所以**没译完也能用**。
  切换记在 `config/app.ini`，重启生效。
- **文件名里的中文分两类**，别混：
  · **用户会改的**（默认后缀 `_马赛克` / `_漂白`、保存对话框里的默认名 `证件照排版_%1.png`）
    是**文案**，走 `tr()` —— 它们原样显示在「后缀」输入框里，换语言就该跟着换；
    出厂值与「控件还没建好」的兜底取同一个 `tr()` 调用，别写两份。
  · **程序自己认的**（子目录 `镶元`、清单 `镶元列表.txt`、蒙板产物 `_蒙板.png`、
    素材资源 `华阳手写体.ttf` / `A4本子.jpg`、出厂预设名 `缺省设置/横版/…`）是**数据/标识符**，
    保持 `QStringLiteral` —— 翻了就找不到文件，用户找得到的名字也不该变。
- 下拉框存进 `config/*.ini` 的是 ASCII 键或索引，不存显示文字（证件照「分类」= `common`/`visa`…）。
- 静态表里的显示名（马赛克 31 个样式名、证件照 23 条规格名 + 5 个分类名 + 底色名）写成
  `QT_TRANSLATE_NOOP("上下文", "中文")`：编译期就是原字符串，只让 `tools/strings.py` 收词条；
  真正翻译发生在取名字的函数里（`algo::patternName()`、`algo::specDisplayName()`）。
  恢复老设置时按**原文**比对再换成键查，别按界面当前语言的文字查。

## 代码约定

- 注释与界面文案默认中文；英文只放在 tooltip 里（切到 English 才显示原文）。
- 往 ini 里写列表（分栏比例之类）只走 `AppConfig::commaInts()` / `joinCommaInts()`：
  QSettings 读带引号的值是 QString、读用户手改过的不带引号值是 QStringList，
  两边各写一套 `.toString()` / `.toStringList()` 迟早有一种静默失效。
- 窗口几何不用 `QWidget::normalGeometry()`（Windows 下它含边框，比 `geometry()` 每边大 16px），
  由 `MainWindow::normalGeom_` 自己在 resize/move 里记。
- `docs/*.ps1`：UTF-8 **带 BOM** + CRLF，否则 PowerShell 5.1 读中文提示词乱码。
- `resources/mosaic/presets/system/*.ini`：UTF-8 无 BOM。
- 排布算法只有一份真源：`planCellList()` 同时供 `buildMosaic`、`planGridLines`（布局框架叠加层）与
  `mosaicInfo()` 使用，改排布只改这一处，否则预览与成品迟早对不上。
- 模块笔记与阶段记录在 `.workbuddy-ai/memory/`（`MODULES.md` 是按模块整理的长文，`2026-10-*.md` 是按天的过程记录）。
- **tooltip 只写界面上看不到的东西**：生效条件、取值范围、默认值、后果，最多 3 行。
  **页面本身不设 tooltip**（模块说明在侧栏与状态栏都看得到，跟着鼠标在全页面乱飘的
  大提示框纯属干扰）——`WorkbenchPage` 的 subtitle 参数因此删除。
  标签复述（给「降噪强度」再提示一遍「降噪强度」）、原版字段名（「原版 DuplicateSpacing」）、
  内部类名（ClipFilter/LeaveBlank）都不要。`Theme::glyphButton/accentButton` 没传 tip 就**不设**
  tooltip（只给文字的按钮不需要自我复述）；`iconButton`/`windowButton` 相反 —— 它们没有可见文字，
  tip 就是名字，必须给。

## 更新日志

### 2026-10-07（图像超分输出卡：删「跳过已存在的产物」）

- 「输出」卡删掉「跳过已存在的产物」复选框（断点续跑入口）—— 卡片与批量压缩「输出」卡
  完全同构（输出方式 / 后缀 / 输出目录 / 一行示例）。`collectWorkSet` 的产物存在性过滤
  整段移除：重新点「开始处理」一律重新处理（产物后缀过滤仍保留，防文件名滚雪球）。
- 验收：0 warning；`coretest` rc=0；`strings.py check` = 1107/1107 缺 0 失效 0；
  超分页 UIA 冒烟：卡片只剩四行。

### 2026-10-07（文档漂白文件输出卡：删前缀，后缀 | 自动保存两列一行）

- 「文件输出」卡删掉**前缀**参数：文件名一律「原名 + 后缀」，少一个要理解的字段
  （`buildOutputPath` 的 prefix 形参、绑定与批量捕获同步移除；旧 ini 的 prefix 键
  读进来被忽略）。「后缀」（命名）与「处理后自动保存」（落盘时机）同类相邻，
  改成**一行两列**各占一半 —— 卡片少一行。
- 验收：0 warning；`coretest` rc=0；`strings.py check` = 1109/1109 缺 0 失效 0；
  「后处理与输出」UIA 冒烟：两列行落位、示例行照常实时刷新。

### 2026-10-07（马赛克输出卡补「输出方式」：与批量压缩输出卡完全同构）

- 「输出位置与格式」卡加回**输出方式**两档：「原路径重命名」（出厂，结果落在源图旁
  a.jpg → a_马赛克.jpg）/「指定路径」（写到所选目录，未选时按「源图旁/马赛克输出」）
  —— 行序与批量压缩「输出」卡逐行对齐：方式 → 后缀 → 格式 → 目录按钮 → 示例行；
  目录按钮只有「指定路径」可用（禁用态显示「源目录」），示例行按方式实时切换。
- `outputDir()` 按方式分派；旧配置迁移同文档漂白 / 超分：ini 无 `outMode` 键且
  outDir_ 已选过的老用户自动迁到「指定路径」。同名自动加 _2/_3、预设文件格式不变。
- 至此六个模块的输出卡全部同构（压缩 / 漂白 / 马赛克 / 超分四页带方式下拉，
  证件照按逐张流程适配为「每次询问 / 直接写入」，手写模拟为固定目录按页导出）。
- 验收：0 warning；`coretest` rc=0；`strings.py check` = 1112/1112 缺 0 失效 0；
  马赛克 Tab1 UIA 冒烟：与压缩输出卡逐行同构。

### 2026-10-07（证件照输出卡对齐模板：输出方式 + 后缀 + 格式|质量两列 + 目录按钮 + 示例行）

- 「输出」卡重排为与批量压缩「输出」卡同构的行序，并按证件照「逐张保存」的流程适配：
  · **输出方式**：「每次询问（对话框）」（出厂，= 原行为）/「直接写入」—— 后者不弹
    对话框，直接写进输出目录，同名自动加 _2、_3（连拍多套规格时不再一按一弹）；
  · **后缀**（可空）：追加在规格名之后 —— 文件主干 = 原名_规格名 + 后缀，规格名保留在
    文件名里，冲印/归档一眼可辨；示例行随之实时变化（直接写入档追加「同名自动加 _2、_3」）；
  · **格式 | 质量**：一行两列（左右各占 50%，`addHalfRow` + `appendSlider`）；
  · **输出目录按钮**（新增）：「保存成品」对话框的默认位置 / 直接写入的落点，出厂 =
    源图旁「证件照」子目录（`outputDir()` 走 `defaultOutputDir` 统一回退规则）；
  · 实时示例行 + 原静态说明（dpi 元数据 / 排版打印）保留。
- 验收：0 warning；`coretest` rc=0；`strings.py check` = 1108/1108 缺 0 失效 0；
  证件照「色彩与输出」UIA 冒烟：新行序、两列格式|质量、目录按钮、示例行全部落位。

### 2026-10-07（马赛克输出卡精简：只留 后缀 / 格式 / 输出目录 / 示例行）

- 「输出位置与格式」卡删掉「子目录」「文件名」「结束动作」三个下拉，与批量压缩的
  「输出」卡完全同构（后缀 → 格式 → 目录按钮 → 一行示例，外加格式一行）。
  行为固定为出厂默认：直接写进输出目录、同名自动加 _2/_3 不覆盖旧成品、保存完询问
  —— 算法参数与预设文件的键**都没有动**，只是不再 bind：旧 ini 里的对应键读进来被
  忽略，「另存为预设」写出的文件依旧带这三个键（老版本还能读）。
- 顺带清掉上一轮两次补丁叠加出的重复 outputHint_ 块。
- 验收：0 warning；`coretest` rc=0；`strings.py check` = 1094/1094 缺 0 失效 0；
  马赛克 Tab1 UIA 冒烟：卡片只剩四行，与同排两张卡等高。

### 2026-10-07（马赛克输出卡瘦身：对齐批量压缩输出卡的结构）

- 「输出位置与格式」卡改成与批量压缩「输出」卡同构的行序：方式（子目录 / 文件名）→
  命名（后缀 | 结束动作）→ 格式 → **目录按钮挪到卡底**（原来在最顶上，与
  「控件在前、按钮随后、示例收尾」的整项目口径相反）→ 一行实时示例收尾。
- 两条静态 hint 撤掉：「只预览 vs 落盘」本来就在「生成马赛克 / 保存结果」按钮的提示里
  说清了；「大批量建议用 JPEG」并进「格式」下拉的提示。实时示例不再拼「同名文件自动加
  _2、_3」（那是「文件名」下拉自己的 tooltip 的事），保证示例在卡宽内**单行**放下。
- 验收：0 warning；`strings.py check` = 1104/1104 缺 0 失效 0；马赛克 Tab1 UIA 冒烟：
  卡片高度明显收窄，示例行单行显示。

### 2026-10-07（输出卡收尾：马赛克 / 证件照补实时示例，输出卡统一放 Tab 最后）

- **「输出方式」三件套的说明行补齐到全部六页**：
  · 马赛克「输出位置与格式」卡新增实时示例（子目录 × 文件名模式 × 后缀 三者任一变化
    都跟着变）：不建立 = 「写在源图旁：a.jpg → a_马赛克.jpg」、按源图建 = 「… → a/a_马赛克.jpg」、
    每次新建 = 「… → a_2/…（同名目录自动加序号）」，选了输出目录则写「写入所选目录」，
    「新建文件」档追加「同名文件自动加 _2、_3」。说明行直接读控件当前值（不读 params_，
    避免控件信号触发时 params_ 还没刷新的顺序问题）；
  · 证件照「输出」卡新增实时示例：「保存成品」对话框预填的建议名提前写在卡片上
    （「a.jpg → 证件照/a_标准一寸.jpg」），换规格 / 换格式立即跟随（updateSpecUi 尾部刷新）。
- **输出卡统一放到所在 Tab 的最后一个卡位**：六个模块里只有超分页（输出原在第 2 位）
  违反 —— 移到「引擎与性能」之后，口径统一为「先决定做什么，再决定写到哪」；
  其余五页本就末位，未动（马赛克不把输出卡挪去 Tab3：4 卡/行会把卡压到 ~215px，
  「后缀 | 结束动作」并排的 112px 会被静默裁字，ParamTabs 是单行均分布局）。
- 验收：0 warning；`coretest` rc=0；`strings.py check` = 1106/1106 缺 0 失效 0；
  马赛克 Tab1 / 证件照「色彩与输出」/ 超分页三处 UIA 冒烟：示例说明行全部落位。

### 2026-10-07（「输出方式」三件套推广：以批量压缩的输出卡为模板）

- **模板**（批量压缩「输出」卡）：输出方式下拉 + 目录按钮跟随方式启用/改名 +
  **实时示例说明行** —— 结果写到哪里，用**具体文件名**写在卡片上（如
  「写在源图旁：a.jpg → a_min.jpg」），不让用户背「前缀 + 原名 + 后缀」的公式。
- **文档漂白**（此前只有固定「漂白输出」子目录 + 静态公式说明）新增输出方式三档：
  「子目录」（出厂，= 原行为）/「原路径重命名」（写在源图旁，批量时按后缀剔除上一轮
  产物，判据共用 `algo::filterOutSuffixedProducts`）/「指定路径」。「原路径重命名」
  **后缀为空 = 覆盖源文件**，说明行直接写出危险，单张保存与批量入口都过
  `ensureRenameSuffix()` 闸。目录按钮只有「指定路径」可用（禁用态显示「源目录」，
  免得灰按钮上写着目录名让人以为结果真会落到那儿）。
- **图像超分**（此前是「后缀 + 输出目录」隐式二态：outDir_ 空 = 源目录）把隐式变显式：
  输出方式「源目录重命名」（出厂，= 原行为）/「指定路径」；`Params.outputMode` 进算法层，
  `outputPathFor` 与「跳过已存在」的产物推算都按它走；说明行同样落位
  （16x 时示例自动变成 `a_x16.png`）。
- **旧配置迁移**：两页都在载入时检查 ini 里有没有 `outMode` 键 —— 没有且 outDir_ 已选过
  的老用户，自动迁到「指定路径」（= 他们升级前的实际行为），不会被悄悄改到默认档。
- **不硬套的两页**：马赛克已有「子目录 × 文件名」双模式 + 结束动作，比模板更细；
  证件照「保存成品」走保存对话框逐张确认（建议文件名已预填），没有静默批量写盘，
  不存在「写到哪里」的歧义。
- 验收：0 warning；`coretest` rc=0；`strings.py check` = 1099/1099 缺 0 失效 0；
  文档漂白「后处理与输出」Tab 与超分页 UIA 冒烟：方式下拉、禁用态目录按钮、
  实时说明行（`写在源图旁子目录：a.jpg → 漂白输出/a_漂白.jpg` / `a.png → a_x16.png`）全部到位。

### 2026-10-07（删掉整页乱飘的悬停提示）

- **页面不再设 tooltip**：`WorkbenchPage` 构造函数的 subtitle 参数（如证件照页的
  「规格裁剪 · 一键换底 · 排版打印」）唯一用途就是 `setToolTip` 到整页 —— 鼠标停在
  页面任何空白处都会弹出一个复述模块简介的大提示框，与「tooltip 只写界面上看不到的东西」
  的口径自相矛盾。参数删除（六页构造函数同步瘦身），六条 subtitle 词条从翻译清单退役
  （1086 → 1080）；控件级的提示（生效条件 / 取值 / 后果）不受影响，逐类复核过均非复述。
- 验收：0 warning；`strings.py check` = 1080/1080 缺 0 失效 0；证件照页 UIA 冒烟正常。

### 2026-10-07（QSS 出走：样式表真源换成 resources/theme/style.qss）

- **全局样式表不再内嵌在 Theme.cpp 里**：约 460 行的 `kStyleTemplate` 原始字符串
  整体搬到 **`resources/theme/style.qss`**，与图标同链路经 qrc 编进 exe
  （CMakeLists 新增 `apptheme` 资源块，`theme` 加入 `IMTOOL_RESOURCE_BUILD_ONLY`），
  `Theme::buildStyleSheet()` 启动时从 `:/theme/style.qss` 读取，再替换 `{{token}}`
  —— 换色 / 调规则从此只改 `.qss` 文件，C++ 里没有任何 CSS 文本。
- `.qss` 文件头注释写清了全部占位符（调色板 token 与 `{{arrowDown}}/{{arrowUp}}`
  两个现画箭头 token）与「新增颜色语义 = Theme.h 加常量 + token 表加一行」的口径。
- 验收：0 warning；`coretest` rc=0；UIA 截图确认样式从资源加载完整生效
  （强调按钮 / chip / Tab / 目录树 / 空态拖放框）。

### 2026-10-07（样式收敛：界面颜色只住在 Theme）

- **「指定位置」= `src/ui/Theme`**：调色板 / QSS 样式表 / 图标工厂之外，页面与控件里
  不再出现任何界面色值。逐处清理：
  · `ImageCanvas` 自绘色（透明图棋盘格 `#F2F2F2/#D8D8D8`、叠加格线 `rgba(16,18,22,165)`、
    裁剪框外压暗 `rgba(20,23,28,96)`）→ `Theme::kCheckerLight/kCheckerDark/kOverlayGrid/kCropShade`
    （QColor 不是字面常量，用 C++17 `inline` 变量）；
  · 目录树「路径不存在」的橙色边框：原来是页面里拼 `setStyleSheet("...#D97706...")`
    再整段清空，改成 Theme QSS 的 `QLineEdit#TreePath[warn="true"]` 规则 + 控件只切
    **语义属性开关**（unpolish/polish 刷新）—— 样式与颜色都归主题，控件只说「我要警示态」；
    QSS token 表随之补上 `{{warning}}` / `{{success}}`；
  · 单位后缀标签、证件照图例与色板回退、马赛克信息栏「块数过少」警示 —— 全部改引
    `Theme::kTextMuted` / `Theme::kWarning`；后两处的色值原本**写死在 tr() 的 HTML 字符串里**，
    拆出来 arg 进去（msgid 随之瘦身，马赛克那条与「%1 块」现有条目合并）；
  · **有意不搬**：马赛克镶元边框色、证件照排版裁切线、手写模拟墨色与阴影 ——
    那些是算法输出里的**产品数据**颜色，不归 UI 主题管（Theme.h 里留了注释划清界线）。
- 验收：0 warning；`strings.py check` = 1086/1086 缺 0 失效 0；马赛克 / 证件照两页
  UIA 冒烟（网格叠加线、裁剪框外压暗、规格信息淡化色均正常）。

### 2026-10-07（响应性重构：主线程零阻塞 + 六页重复收敛）

- **文档漂白页整条编辑链搬离主线程**（该页此前是全项目卡顿最集中的一页）：
  · 点图时的全分辨率同步解码（0.5~2s）改后台，画布先给「正在读取 …」，解完回主线程摆图；
  · 预览链「四点校正/自动检测 → 漂白流水线」整条进后台（原来 `buildBase` 的全分辨率
    透视重采样在 UI 线程，12MP 原图每次调参数冻结几百毫秒）；同一时刻只允许一个预览任务，
    跑批期间参数又变的记一笔 `previewPending_`，跑完用**最新参数**补跑一次 —— 不排队跑中间态
    （`QtConcurrent::run` 不可取消，全排上去就是 nCores 个全图流水线抢 CPU）；
  · 「保存」单张落盘也改后台（原来在主线程同步跑完整流水线 + 编码写盘），复用跑批的冻结基建，
    进度条给 (0,0) 忙碌指示；
  · 自动检测橡皮筋复用 `srcCanvas_` 已装着的显示图 —— 原来同一次点击里全图旋转/反色要做两次。
- **马赛克 / 证件照点图同步解码改后台**（大 JPEG 0.3~1s 的点击冻结），按路径判「期间已换图」丢弃过期回调。
- **批量压缩「预计大小」按路径缓存解码结果**：同一张图反复调参数只有第一次真解码
  （watcher 结果从 `qint64` 换成 `{图片, 字节}`，图片回填缓存）。
- **`Filters::sharpen` 单遍化**：原来三通道各扫一遍、每个邻居重新 `constScanLine`（约 3 倍冗余），
  改成一次循环三通道同算 + 行指针提前取好；数值逐位一致。
- **六页重复收敛进基类/公共层**（`WorkbenchPage` 已有 `makeCanvasPane` 先例，同款收法）：
  · `loadInitialFiles` 虚函数化 + 基类接管 `filesDropped` 接线：五个页面各删一份实现 + 一条连接
    （手写模拟保留覆盖：拖入 = 当纸张底图）；目录树经 `setFilePanel()` 登记；
  · `addOpenOutDirAction(tip, dirProvider)`：四个模块的「打开输出目录」收成一处
    （目录为空时不再盲目 mkpath + openUrl）；
  · `algo::filterOutSuffixedProducts()`（`core/io/FileScan`）：批量压缩「原路径重命名」与
    超分「输出到源目录」的产物后缀过滤同款判据，一份实现；
  · `ui::printImageCentered()`：文档漂白「打印」与证件照排版对话框「打印」的居中打印几何，
    一份实现（`imtool_ui` 因此补链 `Qt6::PrintSupport`）；
  · `util::sanitizeFileName()`：马赛克与手写模拟「另存为预设」的文件名清洗（原来两份手抄）。
- **死代码与漂移清理**：删马赛克页三个只写不读的成员（`lastCells_/lastUsedTiles_/lastMs_`）、
  证件照页对 `pathsDropped → navigateTo` 的冗余连接（`FolderTreePanel::handleDrop` 发信号前
  已经 navigateTo 过，同目录被导航两次）、`DocCleanPage::buildBase`（编辑链进后台后已无调用方）；
  文档漂白的状态点三色（未处理/已处理/已保存）从页内写死的三个色值改走 `Theme` 调色板
  （图例 HTML 与 `setStatusColor` 同源，已保存绿从 `#16A34A` 归一到 `kSuccess`）。
- **`DocCleanPage::buildParamPages`（约 400 行）按马赛克页 `buildXxxCard()` 范本拆成六个
  卡片构建方法**：图像调整 / 漂白 / 矫正与裁切 / 图像后处理 / 输出规格 / 文件输出，纯搬运零行为变化。
- 验收：`-Wall -Wextra` 0 warning；`coretest` rc=0（马赛克 124 组排布守门、格式档位、超分回归全 ✓）；
  `strings.py check` = `en：源码 1087 / 清单 1087 / 缺 0 / 失效 0`；六模块 UIA 冒烟截图
  （`docs/_rf_*.png`）：图片加载、自动检测橡皮筋、预览/成品管线、工作清单、空态提示均正常。

### 2026-10-05（TIFF / PSD 补回格式下拉：自研编码器 + 两层验收）

- 上一条把 TIFF / PSD 当「本机写不出」删掉了，用户追问「能支持吗，能就加入不能就不勉强」
  —— 实测**能做**，而且不用引第三方库：新增 `core/io/TiffPsdCodec`，手写
  baseline TIFF（单 strip / chunky）与扁平 PSD（不分层），两个都用 **PackBits** 行程压缩
  （TIFF 里编号 32773、PSD 里叫 RLE(1)，字节级同一套代码，所以共用一个编码器）。
  范围卡在「导出一张成品图」：8 bit/通道、RGB 或 RGBA；**不做** 16bit、分平面、LZW、
  分层 PSD、PSB，也不写分辨率标签（PNG / JPG 输出本来也不带 DPI，单给 TIFF 开小灶只会
  让各格式不一致）。读取只认自己写得出的那个子集，PSD **不提供读取**。
- 格式下拉从 9 档回到 **11 档**（`无损 (.TIFF)`、`Photoshop (.PSD)`）。
  ⚠️ 两个枚举值是**追加在末尾**的，没插进中间：`config/mosaic.ini` 里存的 `fileFormat`
  就是枚举值，中间插一项会把老设置静默串到别的档位上（5 = 高品质 JPG 会变形）。
  「给人看的先后」是另一回事，新增 `algo::outFormatOrder()` 单独管（无损在前、有损按品质降序）。
- `ImageIO` 的分派跟着补齐：`isTiff / isPsd`、`loadImage` 走自研解码、`saveImage` 走自研编码、
  `canSaveSuffix` 把 `tif / tiff / psd` 放行（和 WebP 一样属于「不在 Qt 插件表里但真写得出去」）。
- **验收分两层，因为「自己写自己读」只能证明自洽**。`coretest` 那条从「11 档各写一遍」扩成
  合成探针 RGB + RGBA 两遍（22 行）外加**真照片**跑 TIFF / PSD 各一遍；
  新增 `tools/fmtcheck.py` 再拿两个**独立实现**判：Pillow 逐像素比 `docs/algotest/fmt_*`
  与 PNG 基准，libtiff 的 `tiffinfo` 读目录标签。六个用例全部 0 差异像素。
- 第三方那一层当场抓到**三个**自洽测试永远抓不到的 bug：
  ① TIFF 的 `PhotometricInterpretation` 给 RGB 写成了 1（min-is-black，应为 2），libtiff 直接告警；
  ② PSD 的行长度表前多写了一个「表长」字段，而 PSD 根本没有这个字段，Pillow 报
  `image file is truncated`；③ 带 alpha 时 IFD 的 `ExtraSamples` 是**越界写栈**补进去的
  （数组只开 10 项却写第 11 项），libtiff 把栈上的垃圾当标签读 —— 报「custom tag 18912」，
  每次数字还不一样；而且值本身也错：1 = 预乘 alpha，我们那份是直 alpha，Pillow 照着反预乘，
  5141 个像素里 5100 个不对。⚠️ 顺带记牢：**PSD 的行长度表是 u16、PSB 才是 u32**，
  中途按记忆改成 32 位过一次，结果每个像素都错。三个都是「自己写、自己读回来」测不出来的，
  所以 `fmtcheck.py` 里额外钉了两条断言：tiffinfo 一张都不许带告警、带 alpha 的那张必须
  看到 `unassoc-alpha`。
- 界面端到端也走了一遍：`fileFormat=9 / 10` 预置进 ini，UIA 点「生成马赛克 → 保存结果」，
  4567×3425 的成品落成 45.1 MB 的 `.tiff` 与 40.1 MB 的 `.psd`，Pillow 都读得出
  （`docs/_ovtest/马赛克输出/`）。无损档就是这么大，要小还得用 JPG / WebP。
- 验收：0 warning；`coretest` rc=0 且格式段 24 行全 ✓；`fmtcheck.py` rc=0；
  `griddump` 与基线逐字节一致；`strings.py check` = `en：源码 965 / 清单 965 / 缺 0 / 失效 0`。

### 2026-10-05（文案真源换成 Qt 翻译源文件 `.ts`：XML、带源码位置、可点击跳转）

- **`strings/<语言>.ini` 退役，换成 `strings/imtool_<语言>.ts`** —— 用的就是 Qt 自己的
  翻译源格式（XML）。用户的要求是「应该使用 xml 类的文件，开发中可以用 IDEA 等工具
  点击便可以跳转对应位置」，能同时满足这两点的只有 `.ts`：
  · 每条词条带 **`<location filename="../src/…" line="…"/>`**，Qt Linguist
    （`<Qt>/6.9.0/mingw_64/bin/linguist.exe`）和 CLion / IDEA 的 Qt Language Support
    插件里双击词条就跳到写它的那一行；
    · 它本来就是 `lrelease` 的唯一输入格式，换 XLIFF 之类就得常驻一层转换器。
- **链路短了一截**：`.ts` 进仓库当真源，`lrelease` 直接编它。
  删掉 `tools/strings.py build`、`i18n_ts` 目标和配置期的 `execute_process`，
  CMake 里多语言一节从 66 行降到 36 行，`find_package(Python3)` 整个不需要了
  （`sync` 是开发期动作，不该是构建步骤）。
- **`sync` 改成「只动该动的」**：旧词条的**顺序和已填译文原样保留**（译文表是人一条条填的，
  重排一次就得从头核对），新词条追加在所属上下文末尾，`<location>` 每次全量刷新，
  源码里消失的删掉。仍不用 lupdate —— 它解析 C++ 抽词条会漏相邻字面量拼接和宏里的
  `QT_TRANSLATE_NOOP`，而且会把整份文件重排。
- 用 23 条演示译文跑通整条链路并截图核对（侧栏 / 分页 / 格式下拉全变英文，
  未译的照常显示中文），验完已退回未译状态：`docs/_r4_english.png`。
  顺手记下两个坑到 `strings/README.md`：**译文里的 `&` 会被 Qt 当助记符吃掉**；
  **空译文必须带 `type="unfinished"`**，否则 `lrelease` 编出真空串、界面显示空白而不是回落中文。
- 验收：0 warning；`strings.py check` = `en：源码 963 / 清单 963 / 缺 0 / 失效 0 / 未译 963`；
  `lrelease` 报 `Generated 23 translation(s) (23 finished)` → 清回 0。

### 2026-10-05（文案清单并成「一门语言一个文件」；马赛克输出格式只留真能写的）

- **`strings/` 不再按区域拆文件**：30 个 `strings/<语言>/<模块>/<区域>.ini` 合成
  **`strings/<语言>.ini`** 一个文件（963 条），内部只用注释行分模块块、`[Qt 上下文]` 分段。
  区域（参数区/操作区/工作区…）那套分类**整个去掉**，连带删了 `strings/_layout.ini` ——
  它是靠「外围方法名」猜的，同一个构造函数里既建标题也建控件，猜错就落错文件，
  而译文跟窗口区域本来没有任何关系。留下的「模块 + 上下文」两层跟 Qt 查译文的机制完全对齐。
  `sync` 现在按 `上下文` 找段落、按模块块尾插新段，段名与手工加的注释都不会被冲掉。
- **马赛克「格式」下拉砍掉 15 个假选项**：原版的 TIFF / PSD / PSB / RAW 一族在本机
  **一个都写不出**（实测 `QImageWriter::supportedImageFormats()` =
  bmp cur ico jfif jpeg jpg pbm pgm png ppm xbm xpm，这套 Qt 没装 TIFF 插件）。
  原来只是给它们标「（本机不支持）」并留着，用户要求：要么支持要么删 —— 支持不了，删。
  （TIFF / PSD 后来靠自研编码器补回来了，见上一条；PSB / RAW / 16bit 变体仍不支持。）
- **补两条原版没有、我们确实能写的**：`无损 (.PNG)` 与 `网页 (.WebP 80%)`
  （libwebp 早就静态编进 `core/io/ImageIO`，此前只有批量压缩在用）。
  默认值仍是原版的「高品质 (.JPG 95%)」。
- 「这个后缀到底写不写得出」收到 **`algo::canSaveSuffix()`**（`core/io/ImageIO`）一处，
  WebP 走 libwebp、其余问 `QImageWriter`；下拉构建与保存前校验都读它，不再各写一份。
  档位按枚举值存设置，删掉的档位 `findData` 找不到就落回默认，不会串位。
- `coretest` 加了一条**逐个档位真写一遍再读回来**的回归（`=== 马赛克输出格式档位`）：
  列进下拉的每一项都要 `canSaveSuffix` + `saveImage` + 尺寸回读全过，
  以后再往枚举里加一个本机写不出的格式，测试里就会指名道姓地打 ✗。
- 验收：0 warning；`coretest` rc=0；`griddump` 与基线逐字节一致；`strings.py check` 963/963。

### 2026-10-05（R3：文案真源迁到 `strings/`，按「模块 × 窗口区域」分区）

- **真源换了**：`strings/<语言>/<模块>/<区域>.ini` 成为唯一清单（977 条，30 个文件）。
  `build/i18n/imtool_<语言>.ts` 由 `tools/strings.py build` 从它合成，`.ts` 不再是仓库内容；
  `i18n/imtool_en.ts`、`i18n/zh-CN.csv`、`tools/i18n_csv.py`、`tools/i18n_gap.py` 与
  `i18n_update` 目标一并退役（旧文件收进 `_bak/i18n_legacy/`）。
- **为什么不用 lupdate**：它把清单和译文都塞进一个 XML，位置信息（`<location>`）还会随重构
  天天变，diff 完全没法看。现在 `.ts` 是派生物、`.ini` 是人改的，`check` 当代替 lupdate 的门禁。
- **自写抽取器**（`tools/strings.py`，约 790 行）：词法遮罩掉注释与字符串体后再定位调用，
  所以 `tr("A" "B")` 跨行拼接、`u8"…"` 前缀、`QT_TRANSLATE_NOOP` 的带引号上下文都不会漏；
  外围方法由「成员函数 + namespace 级自由函数」两套 span 合并判定，这是区域分类的依据。
  迁移前拿 lupdate 的 989 条当基准比对过，差集每一条都对应 R2 的文案合并 —— 覆盖率没丢；
  旧 `.ts` 里已填的译文是 0 条（当初只做过两条回灌实测、验完还原），所以迁清单不丢任何译文。
- **分区规则可改**：`strings/_layout.ini` 用正则把 `上下文::外围方法` 映射到
  `shell`/`param`/`action`/`work`/`message`；`sync` 只给新键判区域，**手工搬家的键不会被冲回**
  （已经实测：把 4 条证件照信息栏文案移到 `idphoto/work.ini` 后 sync 报「新增 0 / 失效 0」）。
- **ini 写回读回的两个坑**（都是真坏过才发现的）：文案里有 `=`（`切除 = 输出尺寸变小…`）
  会把键值从中间切开；键首尾的空格有意义（`"增大 "`）。改成 `\=` 转义 + 第一个未转义 `=` 分栏
  + 不 trim，`sync` 连跑两次自反一致才算通过。
- CMake 侧：`i18n_ts` 自定义目标依赖 `strings/*.ini`（`CONFIGURE_DEPENDS`）与生成器本身，
  改文案不用重新 configure；没装 Python 或 `strings/` 里没有语言目录时整段跳过，
  源码里的中文照常工作。
- 验收：0 warning；`coretest` 全 ✓；`griddump` 与基线逐字节一致；`strings.py check` 退出码 0。

### 2026-10-05（R1+R2：窗口固定四区 + 五页共性收到基类）

- **四区骨架**（`src/ui/WorkbenchPage`）：① 左侧功能区 = 主窗口的功能模块侧栏（页面内不再摆
  同级导航）；② 上方参数控制区 = `ParamTabs` 顶部分页条 + 每页若干 `ParamCard`；
  ③ 右上操作区 = `addAction()` 的竖列，挂在卡片行最右、与卡片等高；④ 下方工作区 = `workArea()`。
  子类只能通过这套 API 放东西，**加一个新功能分区 = 一个 `addParamPage()`**，骨架不动。
- **五页重复的实现收进基类/控件**（R2）：参数防抖（`setupParamDebounce`/`touchParams`）、
  跑批冻结（`setBatchTargets`/`setBatchRunning`）、「参数重置」按钮与确认框（`addResetAction`）、
  分栏比例记忆（`makeSplitter` + `setShellModule` → `config/<模块>.ini` 的 `[shell]`）、
  卡片与控件构造（`ParamCard`/`ParamTabs`/`CanvasPane`/`CanvasInfoBar`）。
  五个页面原来各写五份 `if (running) {...} else {...}`，现在各写一份登记。
- 命名规范：区域构建统一 `build*Page` / `build*Card` / `buildWorkArea` / `buildActions`，
  回调统一 `on*`，设置读写走 `ParamBinder` —— 这套名字同时是 `strings/_layout.ini`
  的分区依据，命名规范落地后文案分类才能自动化。

### 2026-10-05（全部界面文案汇成单文件词条表 `i18n/zh-CN.csv`）

> 已被上面的 `strings/` 分区清单取代，`i18n/zh-CN.csv` 与 `tools/i18n_csv.py` 退役。

- **交付**：`i18n/zh-CN.csv` —— 989 条界面中文，一行一条，列为
  `上下文, 中文原文, 英文译文, 位置`，UTF-8 带 BOM（Excel 双击就能开、填完就能存）。
  「上下文 + 中文原文」是主键，翻译只动第三列。
- **双向打通**：`tools/i18n_csv.py` 的 `export / import / check` 把 CSV 与 Qt 的 `.ts` 互转，
  填完译文 `import` + 重新构建即得 `<exe>/i18n/imtool_en.qm`。用「适应窗口 / 原始比例」
  两条做过回灌实测：`lrelease` 报 `2 finished`，验完还原。
- **先核对完整性再谈导出**：新写 `tools/i18n_gap.py`，把源码里**所有**含中文的相邻字面量组
  （先剥 `//` 与 `/* */` 注释、先把 `tr("A" "B")` 的跨行拼接合并）与 `.ts` 的 `<source>` 比对，
  避免「看起来抽全了其实漏一半」。查出 8 处漏网的界面文字并补进翻译表：
  目录按钮的 `%1：%2` 格式、手写模拟信息栏的 `　⚠ %1`、马赛克附加产物的 `、` 分隔符、
  默认后缀 `_漂白` / `_马赛克`、证件照默认保存名 `证件照排版_%1.png`，
  以及参数重置确认框的**标点胶水**（原来靠 `；\n`「。」拼接，英文语序根本不成立 ——
  改成两个各自带句号的完整从句）。词条数 983 → 989。
- **剩下的差集是故意的**：语言名 `中文`（各语言用自己的名字）、算法数据 `，。`（避头尾字符集）、
  素材与产物文件名、出厂预设名、CSS 里的中文注释 —— 口径与理由写进「多语言」一节，
  明细用 `python tools/i18n_gap.py` 重新生成。
- 验收：0 warning；`coretest` 14 ✓；`griddump` 与基线逐字节一致；`i18n_csv.py check` 989/989 同步。

### 2026-10-05（悬停提示全量重写：只留界面上看不到的信息）

- **口径**：一条提示最多 3 行，只写「界面上看不到的东西」—— 生效条件、取值范围、默认值、后果。
  标签复述、原版字段名（`原版 DuplicateSpacing` / `原版 TileListLoad`…）、内部类名
  （`ClipFilter` / `LeaveBlank`）全部删掉；文档式的 6~8 行长篇压到 1~3 行。
  改前逐条对着算法核过语义，保证没有一条提示在说假话。
- **量**：全项目 142 处 `setToolTip` 过了一遍 —— 批量重写 60 处（马赛克 39、文档漂白 15、
  手写模拟 4、主窗口 2），整条删除 1 处（`borderUnit_`：提示就是三个下拉项的名字），
  手写模拟 R/G/B 三个数字框的「红/绿/蓝」不再设提示（右边已有 R/G/B 标签、下面已有说明行）。
- **根因在工厂里**：`Theme::glyphButton/accentButton` 原来 `setToolTip(tip.isEmpty() ? text : tip)`，
  等于给每个带文字的按钮都挂一条自我复述的提示 —— 改成没传就不设。因此给文档漂白的
  「四角检测 / 四点校正 / 清除选区」补上真提示（这些原来只靠兜底显示按钮名）。
- **顺带修掉的错话**：`参数重置` 的提示与确认框改成按 **Tab 名**点明范围（原来写「压缩设置」
  这种根本不存在的分组，证件照则完全没说哪些会保留）；一批「把标签换个说法再念一遍」的提示
  （灰度增强强度 / 降噪强度 / 字迹加黑深度 / 判定为背景的容差 / JPEG 输出质量）改成说明
  **生效条件**或**调大调小的后果**；`开始处理` 与 `保存` 的分工重新写清（谁刷新预览、谁落盘）。
- **联动文案收进 `MosaicPageKit.h`**：`dupSpacingTip()` / `dupSpacingDisabledTip()`，
  造控件（Cards）与「复用次数=不复用」时的禁用刷新（主干）共用一份，避免两处迟早对不上。
- 验收：0 warning；`coretest` 14 ✓；`griddump` 与基线逐字节一致；`i18n_update` 983 条
  （77 新 / 74 作废 —— 重写文案必然换 msgid）；文档漂白页截图与 P5 基线同布局。
  142 处提示逐条核对过（`原版` 命中 0 处，每条 ≤3 行），口径见「代码约定」。

### 2026-10-05（窗口/分栏状态记忆 · 打开图片入口 · 压缩工作清单）

- **状态记忆**：关程序时记下主窗口矩形、是否最大化、上次停留的模块，以及每个模块里
  用户拖过的分栏比例，下次启动原样恢复。全部写进 `config/<模块>.ini` 的 `[shell]` 组
  （窗口级进 `config/app.ini`，模块分栏进各自模块的 ini），仍然不出程序目录。
  恢复的矩形会按**当前**屏幕可用区夹一次：换过显示器、改过分辨率、把窗口拖到副屏再拔线
  都不会出现「窗口跑到屏幕外面点不到」。栏数变了（模块改版、分栏增删）旧比例作废，
  不会拿两栏的数值去套三栏。分栏存的是绝对宽度，但 Qt 会按可用宽度等比缩放，所以
  换窗口大小恢复的是**比例**：手写模拟页种 `workspace=200,900` 后启动，分隔条落在
  201/905（`docs/_p5_hwsim_seed.png`），窗口 1320 宽时 2:1 的比例存成 423,211 也照样
  回到 2:1。
  实现上：`ToolPage::setShellModule()` 必须在子类构造**第一句**调用（`makeSplitter` 要提前
  知道模块键），`makeSplitter(…, key)` 注册待保存的分栏，`~ToolPage()` 统一写盘。
- **两个坑**（都留了注释）：① Windows 上 `QWidget::normalGeometry()` 返回的是**含边框**的
  矩形，比 Qt 的 `geometry()` 每边大 16px，直接存下来会让窗口每次重启往上左跑 16px ——
  改成用 `resizeEvent`/`moveEvent` 自己记一份 `normalGeom_`；② QSettings 会把
  `QString("270,910")` 加引号存盘、读回来是 QString，但用户手改 ini 去掉引号后读回来是
  **QStringList**，`.toString()` 直接变空串 —— 收敛成 `AppConfig::commaInts()` /
  `joinCommaInts()`，两种写法都认。
- **打开图片入口**：侧栏底部新增「打开图片…」按钮，`Ctrl+O` 选多张、`Ctrl+Q` 退出；
  打开后各模块直接收到同一批图（状态栏会说明）。对话框起始目录记在 `shell/openDir`，
  默认回落到程序目录。
- **批量压缩工作清单**：选完目录就把待处理的每一行列出来（文件 / 原始大小，输出与节省先
  占位），跑完在同一行填结果 —— 原来是点完「开始压缩」才凭空长出表格，用户事前不知道
  要压多少张、总共多大。页脚同步显示「待处理 N 张 · 共 X」。
- 验收：`-Wall -Wextra` 0 warning；`coretest` 14 项全过；`griddump` 与上一阶段逐字节相同；
  词条 973 → 983。窗口矩形连续三轮「开 → 拖大 → 关 → 开」位置大小不漂移，最大化后重启
  仍是最大化、退出最大化回到恢复出来的矩形；UIA 触发「打开图片…」确认对话框标题正常、
  关掉后进程仍活。五个模块各截图一张回归（`docs/_p5_idphoto.png` 等），布局无回退。

### 2026-10-05（架构分层 · 公共服务 · 静态表进翻译表）

- **CMake 拆成四个 target**（core / algo / ui / 主程序），依赖方向交给链接器把关：算法层一旦误
  include `QWidget`，`coretest` / `griddump` 当场编译失败。功能模块的界面代码统一搬进
  `<模块>/ui/`；`AppConfig` 从 `app/` 移到 `core/config/`（控件层也要用它取落盘目录，留在 app
  就是 ui → app 的逆向依赖）。
- **静态表进翻译表**：马赛克 31 个样式名、证件照 23 条规格名 + 5 个分类名 + 5 个底色名改成
  `QT_TRANSLATE_NOOP` + 取名字时 `translate()`，词条 911 → 975。导出文件名继续用中文原文
  （那是用户到硬盘上找的东西，属于数据）。顺带修掉一个恢复隐患：老设置里的中文分类名按**原文**
  比对再换成键查，切了语言也不会恢复不上。
- **公共服务收敛**：图片后缀表与目录扫描进 `core/io/FileScan`（目录树 / 文件列表 / 批量压缩
  工作集 / 马赛克素材库共用），三处异步缩略图进 `ui::requestThumbnail`，`humanSize`、
  `formatOfSuffix` 的重复实现删掉。
- **马赛克页拆分**：9 张参数卡片（约 900 行声明式排版）分去 `MosaicPageCards.cpp`，共用的小控件
  套件进 `MosaicPageKit.h`。
- 验收：`-Wall -Wextra` 0 warning；`coretest` 14 项全过；`griddump` 输出与重构前逐字节相同；
  马赛克页 / 证件照页的 UIA 文本 dump 与重构前逐行相同。

### 2026-10-05（无效参数清理 · 资源占用 · 全量 tr()）

- **清理**：删掉算法根本不读的原版开关（内存块上限、尺寸优先级、快速预览、处理模式）与
  三项附加产物（文字报告 / Deep Zoom 工程 / 网页宽度）；马赛克视频相关项全部移除。
- **资源占用**：素材库按**字节上限**而非张数封顶（`MosaicLibrary`），缩略图 LRU；解码并发夹
  一道 `QSemaphore` 闸门（JPEG 能边解边缩，PNG/WebP 一张 4000×3000 就是 45 MB，十几条线程
  一起上峰值几 GB）；透明图棋盘格从逐格 `fillRect` 换成一张 20×20 贴图刷；图片读写收敛到
  `core/io/ImageIO` 唯一入口（不再有裸 `QImage(path)`）。
- **落盘**：配置 `config/<模块>.ini`、预设 `data/<模块>/presets`、缓存 `cache/<模块>`、
  翻译 `i18n/`，全部在程序目录下，不写注册表 / QStandardPaths / 用户目录。
- **多语言**：911 条界面文案进 `tr()`（详见上面「多语言」节），中文仍是默认与源语言；
  证件照「分类」改为持久化 ASCII 键（老 ini 里的中文名继续认，`specsInCategory` 两条路径都测）。
- 验证：`coretest` 全绿（124 组排布严丝合缝、放置顺序四路、蒙板、证件照、手写模拟）；
  UIA 逐模块（5 个）核对下拉与复选框文案，与改前一致，截图 `docs/_p3_mosaic.png`。

### 2026-10-04（目录区域改直角）

- 目录树面板（border-radius 9→0）、树条目高亮（5→0）、路径输入框（5→0）改直角；
  树头部的三个图标按钮（向上一级/刷新/此电脑）与其它模块的画布头部按钮同款式，保持圆角不动。

### 2026-10-04（图标轻量化 + 目录树功能/显示优化）

- **图标从 fill 重黑换 regular 圆角描边**（用户反馈「全是重黑色不好看」）：语义名映射表
  里绝大多数改指 regular 风格（Phosphor regular 无风格后缀），仅 chevronDown/chevronUp
  （~10px 小箭头描边会糊）与 play/stop（强调色按钮上的白色实心形状）保留 fill。
  语义修正：「批量压缩」从压缩包换成 compress 双箭头，「载入」从对勾换成 download-simple
  （新语义名 load），新增 upLevel（arrow-bend-up-left，目录树「向上一级」）。
- **导航图标随选中态变色**：默认浅灰、选中强调色（原来勾选态只有字变色、图标一直黑）。
- **目录树**：
  - 行高密度：条目图标 34×26 → 22×20、缩进 16 → 14、缩略图重取尺寸减半；
  - 新功能：「向上一级」按钮 + Backspace 快捷键；路径栏从只读标签改为**可输入跳转**
    （回车跳目录，不存在时橙框提示）；上一轮的自然排序 / 大小提示 / 右键菜单保留。
- ⚠️ 事故记录：改图标映射时的一次区间替换把 `kStyleTemplate`（整个 QSS 样式表）从
  Theme.cpp 里删掉了（项目无 git）。**从 ImageTool.exe 二进制里完整救回** ——
  QSS 是编译期字符串字面量，最后一次成功链接发生在截断之前，exe 的 .rdata 段里
  原样躺着整段样式表（17KB），按 `QWidget {
    color: {{text}}` 定位、NUL 截尾提取。
  教训：无版本控制的项目做大段替换前先留备份；`file(...).read()` 型字面量损坏可从
  编译产物反向提取。

### 2026-10-04（图标系统重构 + 目录树/画布头部优化）

- **图标全面换用 [Phosphor Icons](https://phosphoricons.com) v2.1.1（MIT，`src/ui/icons/LICENSE`）**：
  fill 圆角饱满风格（36 个，含新增语义），窗口标题栏按钮用 regular 细描边贴近系统窗口按钮。
  - 渲染链路：`Theme::icon` API（语义名/尺寸/颜色）不变，`glyphPixmap` 改为读取 `:/icons` 里
    的 SVG → 注入目标色（替换根节点 `fill="currentColor"`）→ `QSvgRenderer` 2x 超采样 → 位图；
    语义名映射表集中在 `Theme.cpp` 的 `iconResource()`，新增图标 = 下载 SVG + 登记一行。
  - 资源经 `qt_add_resources` 编进 exe（GLOB `src/ui/icons/*.svg`，BASE 指到 icons 目录，
    资源路径即 `:/icons/<style>/<语义名>.svg`）；QSS 的下拉框/数字框箭头（`arrowUrl`）同链路。
- **目录树功能与 UI**：自然数字排序（QCollator numericMode，img2 排在 img10 前，文件夹在前）；
  图片条目 tooltip 增加文件大小；新增右键菜单「在资源管理器中打开/显示（explorer /select）」
  与「复制完整路径」。
- **画布窗格标题行按键统一「边框 + 底色」**：马赛克的「实时预览/网格」开关去掉 flat（勾选态
  仍是强调色底），「1:1」按钮去掉 flat —— 与「适应窗口」图标按钮同款。CanvasPane::addHeadWidget
  给进入标题行的控件统一打 `inHead` 标记（QCheckBox 的 chip 样式规则已就位，后续复用）。

### 2026-10-04（证件照制作模块 · 布局精简）

- **Tab 4→2**：「规格与抠图」（规格模板/抠图/背景三卡）与「色彩与输出」（色彩优化/排版/输出三卡），
  原「裁剪定位」卡只剩两句提示，并进规格模板卡。
- **操作区与其他模块同宽**（156 单列），只留 4 个全流程动作（一键完成/保存成品/排版打印/参数重置）；
  「裁剪框显示开关 + 智能裁剪」移入规格模板卡（同 docclean 把「四角检测」放卡里的思路）——
  6 行收成 4 行，宽度不再为两列布局加宽。
- **参数双列排版**：抠图卡「容差」独占一行 +「边缘羽化|收缩」成对；背景卡「类型|渐变至」
  「方向|背景图」成对；排版卡「纸张|方向」「排满|裁切线」成对；说明文字收进 tooltip。
  参数区总高较初版约省 1/4。ToolPage 保持原样未动（曾试过两列网格方案，因 156 宽放不下
  4 字按钮放弃，代码已还原）。

### 2026-10-04（证件照制作模块 · 重构与优化）

- **算法**：抠图边缘**去色晕** —— 羽化带半透明像素按 `fg = (px − (1−α)·bg)/α` 反解前景
  （背景色取 3×3 邻域内不透明背景像素均值，渐变背景也贴得上），换白底后发丝一圈蓝边消失
  （coretest 断言 120 个边界采样点 0 蓝边）；智能裁剪**头发感知** —— 肤色框顶是发际线，
  往上扫成片深色行把头顶锚点移到发顶，头顶留白恢复正确。
- **功能**：`runIdPipeline` 增加 `mattingApplied` 出参，泛洪兜底触发时成品窗格提示
  「背景未抠净」；排版新增**自动排满**（按纸面能力铺到最多，手动行列也钳到装得下的范围，
  号码行高度计入行距）；「保存成品」写入规格 **dpi 元数据**（PS/冲印按物理尺寸打开即正确）。
- **UI**：底色**快捷色板**（白/蓝/红/深蓝/灰 + 自定义，当前色强调色描边）；裁剪**框外压暗**
  取代原框内浅蓝 tint（共享 ImageCanvas，docclean 同步受益）；裁剪框支持**方向键微调**
  （Shift = 10px）；ImageCanvas 新增「非手动缩放则跟随容器尺寸自适应」（滚轮缩放过则不打扰），
  成品窗格不再出现初始布局后图像出框；规格信息里的常用底色渲染成色块。
- **重构**：`IdPhotoPage` 拆成 `buildSpecTab / buildMattingTab / buildColorTab / buildSheetTab /
  buildActions` 五个构建方法 + `bindParams` 统一登记；修掉两个顺序 bug ——
  `applyCurrentToCanvas` 先 `updateSpecUi`（设比例）再摆默认裁剪框（顺序反了首图无框）、
  `buildSheetTab` 里过早调用 `syncRowColLimits`（gap_ 尚未创建 → 空指针崩溃，gdb 定位）；
  ini 恢复加一致性兜底（存储的规格 id 解析不了时以下拉当前项为准，防止「显示 A 出图 B」）。
- 顺带清理 Mosaic.cpp 一个未使用变量（并行改动遗留，0 warning 门禁）。

### 2026-10-04（证件照制作模块）

- **新增「证件照制作」模块**（`src/features/idphoto/`，复刻证照之星的经典工作流：
  选规格 → 裁剪定位 → 抠图换底 → 色彩优化 → 排版打印），未来作为整个证件照项目的功能模块。
  - `IdSpecs`：23 条规格 / 5 分类（常用·证件·签证·考试与职业·生活），含 mm 尺寸、行业 dpi、
    头顶/眼线模板位置、默认底色；考试报名类（四六级 144×192 等）用像素覆盖换算值。
  - `IdMatting`：纯色背景抠图（四边种子泛洪 + 邻接容差 + 1.6× 漂移上限 + 占比兜底 +
    形态学收缩/羽化）；`estimateHeadCrop` 肤色启发式智能裁剪（最大连通域 + 盒宽×1.35 压肩膀）。
  - `IdPipeline::runIdPipeline` 唯一真源（预览=保存=排版=coretest）：缩放 → 白平衡/磨皮 →
    抠图 → LUT 调色（只染人像，纯底不染色）→ 锐化按 alpha 回贴 → 铺底（纯色/渐变/图片）。
  - `IdLayout`：六寸（102×152 竖基准）/A4/A5 排版，居中网格 + 裁切虚线 + 每格证件号码。
  - UI：规格下拉与裁剪框联动锁比例（`ImageCanvas::setCropAspect` 新增），头顶/眼线用
    `setOverlayLines` 随裁剪框重算；「一键完成」= 智能裁剪 + 白平衡 + 默认容差 + 规格默认底色；
    参数持久化走 `ParamBinder`（`config/idphoto.ini`）。
  - `coretest` 新增证件照段：规格表自检、抠图四角/中心/羽化断言、容差单调、极端容差兜底、
    流水线尺寸与底色不染色断言、智能裁剪定位偏差、排版尺寸（六寸横放 1795×1205）。
  - 验收截图：`docs/idphoto_final.png`（主界面）、`docs/idphoto_sheetdlg.png`（排版对话框）。

### 2026-10-04（马赛克拼图）

- **马赛克拼图：新增「实时预览」开关**（预览窗格标题行右侧，默认关闭）。
  - 关闭时：改任何参数都**不会**自动生成，只有点「生成马赛克」才跑一次；预览区参数与画面不一致时给出提示。
  - 打开时：恢复原来的「停手 700ms 自动跑一次缩略预览」。
  - 「保存结果」保留原行为：没跑过完整尺寸就先自动跑一次再落盘。
- **马赛克「花式（N横 M竖）」全部 7 个样式改回参考软件同款的 45° 斜排**（此前只有 3横1竖 是斜排，
  其余样式排成竖直条带，外观与原版不符）。
  - 竖版沿对角线成串走位、横版挤在串间空隙，横竖**块数**比就是样式说明的 N:M
    （实测 1:1→0.995、2:1→1.994、3:1→3.017、1:2→0.499、1:3→0.332、5:1→4.975、1:5→0.199），
    且 7 个样式全部零漏铺、零交叠、内部无碎块，中心方框照样压在画布中心。
  - 竖版格点从「45° 对角线 (qu,qu) + 纵向周期 Py」改成**与横版块同步推进**：
    `α = (Px−qu) − march·k + Px·m, β = k`（`march = N·pu + qu`）。旧式子只在 N == qu 时与真实格点重合，
    所以只有 3横1竖 碰巧对；新式子对**任意 N:M** 都闭合，与原版成品逐格量到的竖版格点一致
    （4:3 的 1横1竖 = (21,0)+Z(−7,1)+Z(24,0)、2横1竖 = (33,0)+…、3横1竖 = (45,0)+…）。
  - 斜排仍不是所有**镶元宽高比**都有解：竖版要在间隙槽位集合里走一条公差为 march 的路链，
    这条链只在「相邻整数比」pu == qu + 1 时存在 ⇒ 4:3、3:2 走斜排，16:9、1:1 退回竖版条带兜底
    （判据 `algo::parquetUsesDiagonal(pattern, aspect)`）。
  - 随之删除 `buildMosaic` 里的「缺口补平」通道（新排布不留缺口）。
  - 用户此前要求的「每组竖版块底边与旁边横版块持平」按原版口径放弃（原版自己也做不到）。
- **布局框架叠加层的格线不再粗细不一**：`planGridLines()` 原来按「整段相等才去重」画边线，
  花式/混合里竖版块的长边正好压在横版块一串边的延长线上，同一条线被画两遍 → 半透明笔下深一截。
  现在按「方向 + 固定坐标」分组后对区间求并集，共线段只画一遍（31 个样式共线重叠 0）。
- **混合 / 混合2（16 个样式）与 横版 / 竖版 / （N行）（8 个样式）按原版白图重排**。
  参考软件在 A3 预览里逐缝量出来的是**横向条带**模型，不是「整幅一张网格」：
  - 竖版带 = 基准矩形**真 90° 转置**（格宽 = 实数 `tw/A`、带高 = 格宽 × A），列数是横版带的 A 倍。
    此前把竖版当成「把横版格拉高」，4:3 时格高 17 → 22.7，列数、块形、块数比三样都不对。
  - 混合的带序 = **k 条横版带 + m 条竖版带**循环，从画布**顶部**起、一条横版带打头（`mixedBandCycle()`
    抄实测表：1.5→2:1、2.3→3:1、3.8→5:1、6.0→8:1、1.3→1:1、2.7→1:2、4.0→1:3、6.7→1:5）；
    横竖**块数**比因此是 `k : m·A`（例：「1.5横 1竖」实测 1.50）。
  - 混合2 与混合只差一条：**奇数号带整体左移半格**错缝。
  - 「（N行）」是**错缝循环长度**，不是一格竖着叠 N 块：0 号带与画布左边缘对齐，往后每条带
    格线右移 `cw/N`，走满 N 条回到对齐。实测首缝横版（cw≈16.8）2行 17/8.4、3行 17/5.6/11.2、
    5行 17/3.4/6.7/10.1/13.4，竖版（cw≈12.6）同口径，8 个样式全对上。
  - 横版 / 竖版族整幅**均匀分带**（原版底部没有残行），混合族按固定带高走、末带补到下边缘，
    且余量不足半条带时不再起新带（此前会在画布底部留一行 3 px 的「刀片镶元」）。
- **信息面板口径跟随修正**：竖版的 `cols/rows` 改成转置网格，块数一律取 `planCellList()` 实数
  （错缝带会多出裁边镶元，`cols × rows` 会少报）；每行上千块的极端密度下退回解析式，避免卡界面线程。
- 删掉随之外壳化的 `algo::cellIsPortrait()` / `algo::patternRowSpan()`；`PatternDef::rowSpan`
  的含义改成「错缝循环长度」。
- 顺带修 `src/features/idphoto/IdMatting.cpp`：Qt 6.9 移除了 `QImage::scaled(QSize, TransformationMode)`
  重载，补上 `Qt::IgnoreAspectRatio` 参数（否则整个 app target 链接不过）。
- `coretest` 守门用例扩容：严丝合缝从「7 样式 × 4 宽高比」变成**全部 31 样式 × 4 = 124 组**
  （格形判据改成对比实数基准矩形并允许 4% 的均匀拉伸，否则会把正常拉伸误报成碎块）；
  新增「混合/混合2 带循环与错缝（16 样式）」和「横版/竖版（N行）错缝相位（8 样式）」两条，
  三项计数目前全部为 0。
- 新增 `tools/griddump.exe --map` 单位格字符图模式；`coretest` 的「花式严丝合缝」用例改成按
  「样式 × 镶元宽高比」逐组报出漏铺面积、交叠对数和碎块样例。
