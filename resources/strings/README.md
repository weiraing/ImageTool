# resources/strings/ —— 界面文案清单

这里放着**所有会显示给用户的中文**以及它们的译文。**一门语言一个文件**，965 条全在里面，
用的就是 Qt 自己的翻译源格式 `.ts`（XML）：

```
resources/strings/
  README.md            这个文件
  imtool_en.ts         English 译文（<source> = 界面上的中文原文，<translation> = 译文）
  imtool_ja.ts         加一门语言就再加一个同名文件，用 new-locale 生成
```

`resources/` 是仓库里所有资源的根，但这一类是**构建期输入**：lrelease 编完就不需要了，
所以它不会被拷进可执行目录（只有 `resources/` 下的运行时素材子目录会，且落到 `<exe>/data/<模块>/`）。

`<exe>/i18n/*.qm` 是这里的派生物（lrelease 编的），删掉能重新生成，**不要手改**。
仓库里**没有**第二份清单 —— 不再有 ini 中间层，也不再有「构建时生成 .ts」那一步，
`.ts` 自己就是真源，`lrelease` 直接吃它。

## 为什么是 .ts

- 它是 XML，而且每条带 **`<location filename="../../src/…" line="…"/>`** ——
  用 **Qt Linguist**（`C:\Qt\6.9.0\mingw_64\bin\linguist.exe`）或 CLion / IDEA 的
  **Qt Language Support** 插件打开，双击词条就**跳到写它的那一行源码**。
  自造清单格式给不了这个，而这正是改文案时最需要的信息。
- 它是 `lrelease` 的唯一输入格式。选别的 XML（比如通用的 XLIFF）就得自己写一层转换，
  而转换出来的那份又不是人能直接编辑的。
- 清单、译文、位置三样东西在同一个文件里，一次 `sync` 全部对齐，不存在两边同步漏一边。

## 一条词条长什么样

```xml
<context>
    <name>MosaicPage</name>
    <message>
        <location filename="../../src/features/mosaic/ui/MosaicPage.cpp" line="187"/>
        <source>画布与镶元</source>
        <translation type="unfinished"></translation>
    </message>
</context>
```

- `<name>` 是 **Qt 上下文**（就是类名：`MosaicPage` 是马赛克页，`Mosaic` 是它的算法层）。
  Qt 按「上下文 + 原文」查译文，所以**不能改也不能删**。
- 一个 `<context>` 段 = 一个模块的文案，段与段之间按功能模块排：
  公共控件与外壳（`MainWindow` / `CanvasPane` / `FolderTreePanel` / `UiUtils`…）、
  核心（`ImageIO`）、然后 `src/features/` 下五个功能页各自成段。
- 同一句原文出现多次 → **一条** `<message>`，下面挂多个 `<location>`（最多记 6 个，
  再多只是撑肥文件）。

## 改文案的流程

```sh
# 1) 代码里照常写 tr("中文")，然后刷新清单：
python tools/strings.py sync     # 新词条入位、<location> 全部刷新、源码里消失的删掉
# 2) 填译文：Linguist 打开 resources/strings/imtool_en.ts 翻，或者直接改 <translation> 里的文字
cmake --build build              # lrelease 自动重编并同步到 <exe>/i18n/*.qm
# 门禁：清单与源码不一致（缺条目 / 死条目）就退出码 1
python tools/strings.py check
```

其他命令：`report` 把分区统计与漏网中文写到 `docs/_strings_report.txt`；
`new-locale ja` 按当前源码扫一份 `resources/strings/imtool_ja.ts` 出来（全部待译）。

`sync` **不动顺序、不动已填的译文**：旧文件里词条怎么排，sync 后还怎么排，新词条追加在
所属上下文末尾。译文表是人一条条填出来的，重排一次就得从头核对一遍。

## 书写规则（会踩的坑都在这里）

- **只改 `<translation>` 里的文字，别改 `<source>`**。`<source>` 必须和代码里
  `tr("…")` 的原文逐字相同，改了就是「删一条 + 加一条」，那条译文作废。
  含 `%1` 占位符、首尾空格、HTML 标签的原文都原样保留 —— 读取时不 trim。
- **没译的条目保持 `<translation type="unfinished"></translation>`**。填完译文要把
  `type="unfinished"` 去掉，否则 Linguist 里它永远算「未译完」；
  但**空译文绝对不能没有 `type="unfinished"`** —— 那样 `lrelease` 会真编出一个空字符串，
  界面上就是一块空白，而不是回落到中文原文。
- 译文里的 **`&` 会被 Qt 当成助记符**（`Canvas & Tiles` 显示成 `Canvas  Tiles`）。
  要显示 `&` 就写 `&&`；不需要助记符就别在译文里用 `&`。
- XML 转义：`&` → `&amp;`、`<` → `&lt;`、`>` → `&gt;`。换行直接敲真换行，不用转义。
- 文件里唯一的注释是 `<TS>` 下面那一行说明，sync 会重写它；除此之外别加手写注释，
  Linguist 存盘时会把整个文件重排，注释留不住。

## 为什么键用中文原文，而不是自造 id

中文是源语言，代码里写的 `tr("中文")` 原文就是它 —— 事实上 `<source>` **必须**是它，
Qt 就靠这个字符串查表。自造 id 会多出一层「id ↔ 原文」映射，改文案要两边同步，
漏一边就显示旧词；而现在这套，漏同步会被 `check` 直接拦下。
代价是中文界面不加载任何 `.qm`（没有 translator 时 `tr()` 原样返回），这是有意的。

## 为什么不做更细的分区

试过按「功能模块 × 窗口区域（参数区/操作区/工作区…）」拆成 30 个文件，结论是**不划算**：
区域要靠猜（同一个构造函数里既建标题也建控件），猜错了词条就落错文件，
而译文本身跟区域没有任何关系。`.ts` 的结构本来就只有「上下文 → 词条」两层，
它跟 Qt 的查找机制完全对齐，二次开发时改一个模块只看一个 `<context>` 段。

## 哪些中文**不**该进这里

程序自己认的标识符，翻了就找不到文件，保持 `QStringLiteral`：
子目录 `镶元`、清单 `镶元列表.txt`、蒙板产物 `_蒙板.png`、素材 `华阳手写体.ttf` / `A4本子.jpg`、
出厂预设名。判断口径：**用户会在界面上读到 → `tr()`；只被代码读回 → 不翻**。
例外是出厂默认后缀（`_马赛克`、`_漂白`）和保存对话框默认名 —— 它们显示在输入框里，
属于文案，走 `tr()`。
