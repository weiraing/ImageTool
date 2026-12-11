<div align="center">

# ImageTool

**Windows 本地图像处理工具箱 · 11 个模块 · AI 推理全部在本机完成**

图片不上传、不联网，装好模型即可离线使用

[![Release](https://img.shields.io/github/v/release/weiraing/ImageTool?style=flat-square&color=4c8bf5)](https://github.com/weiraing/ImageTool/releases)
[![Build](https://img.shields.io/github/actions/workflow/status/weiraing/ImageTool/build-release.yml?branch=main&style=flat-square&label=build)](https://github.com/weiraing/ImageTool/actions/workflows/build-release.yml)
[![Platform](https://img.shields.io/badge/platform-Windows%2010%201809%2B-0078D6?style=flat-square)](#系统要求)
[![Qt](https://img.shields.io/badge/Qt-6.10-41CD52?style=flat-square&logo=qt&logoColor=white)](#技术栈)
[![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square&logo=cplusplus&logoColor=white)](#技术栈)
[![Models](https://img.shields.io/badge/models-Hugging%20Face-FFD21E?style=flat-square&logo=huggingface&logoColor=black)](https://huggingface.co/weiraing/imagetool)

[下载便携版](https://github.com/weiraing/ImageTool/releases/latest) · [模型分卷](#模型) · [从源码构建](#从源码构建) · [常见问题](#常见问题)

</div>

---

## 简介

ImageTool 是一个纯本地的 Windows 桌面图像工具，把日常零散的图片处理需求收进一个窗口：批量改尺寸压体积、AI 抠图换背景、超分放大、老照片上色与修复、抹掉不想要的东西、拼图、证件照、扫描件漂白、手写稿模拟、电子印章。

所有 AI 推理都通过 ONNX Runtime 在本地执行，不上传图片、不依赖任何在线接口；有独显时走 DirectML，没有也能回退 CPU。发布形态是解压即用的便携包，不写注册表、不需要安装。

## 功能一览

| 模块 | 主要能力 | 用到的模型 |
| --- | --- | --- |
| **图像编辑** | 画笔 / 矩形选区、裁剪与 90° 旋转、添加文字、滤镜、AI 抹除 11 档、智能笔点选分割、撤销重做 | LaMa、big-lama、MAT、MI-GAN、AOT-GAN、SAM2 |
| **图像处理** | 批量改尺寸与压缩、定位裁切、水印、边框、圆角、灰度 / 棕褐 / 反色、自动色阶、亮度对比度、PNG / JPEG 无损优化、输出 ZIP / PDF | — |
| **图像超分与增强** | 超分放大、抠图（10 档）、人像增强、黑白上色、抠图后手动精修 | Real-ESRGAN、HAT、BiRefNet / BEN2 / RMBG-2.0、GFPGAN、DDColor、DeOldify |
| **马赛克拼图** | 用一批小图拼成整幅马赛克大图、分割输出、块数与颜色匹配、参数预设 | — |
| **形状拼图** | 按形状或文字轮廓拼贴照片，拖动手柄旋转缩放 | — |
| **内容感知缩放** | seam carving 改宽高比，可标注人脸 / 文字做保护或优先移除，逐帧预览 | liblqr |
| **图像风格化** | 线稿图（Sobel / Scharr / Prewitt / Roberts / Canny / LoG / XDoG）、低多边形三角画 | — |
| **证件照制作** | AI 抠图换背景、磨皮、按规格裁切、排版打印 | MODNet |
| **文档漂白矫正** | 扫描件漂白、去麻点、保留红蓝笔迹与公章、A4 / B5 规格化、切除与旋转 | — |
| **手写模拟** | 把文字渲染成手写稿，可换字体、纸张底图，多页导出 | — |
| **电子印章制作** | 圆形章生成、中心图片、自定义颜色、导出透明 PNG | — |

### 几个设计取舍

- **设备自动降档**：`自动 → 独显 → 核显 → CPU` 逐档建会话，某一档建不起来或跑到一半失败就自动落到下一档，不会让用户对着报错框发呆。设备偏好可全局覆盖，也能点名某一块显卡。
- **模型用完即放**：编辑页空闲 15 秒、超分页空闲 60 秒后释放 ONNX 会话，避免显存长期占着不放。
- **图片列表是共享组件**：11 个模块同一套缩略图列表，懒加载解码，上千张图也不卡；图像处理页额外支持拖拽排序。
- **只做能验证的事**：算法层不依赖 Qt Widgets，方便命令行门禁直接跑；界面几何、配色、图标都有像素级断言。

## 界面预览

按左侧边栏顺序，一个模块一张实机截图；都是真实运行、本地模型推理的窗口，没有做示意图。

<table>
  <tr>
    <td width="50%" valign="top"><img src="assets/screenshots/01-edit.jpg" alt="图像编辑"><br><b>图像编辑</b>：选区框住要去的飞鸟，抹除模式列出 11 档（平铺 / 边缘 / 纹理 / 取样 / MAT / big-lama / LaMa / 动漫 / AOT-GAN / MI-GAN）</td>
    <td width="50%" valign="top"><img src="assets/screenshots/02-improcess.jpg" alt="图像处理"><br><b>图像处理</b>：一次拖进多张图，右侧改尺寸、压缩、定位、水印、边框，底部缩略图列表可拖拽排序</td>
  </tr>
  <tr>
    <td valign="top"><img src="assets/screenshots/03-superres.jpg" alt="图像超分与增强"><br><b>图像超分与增强</b>：超分放大、抠图、人像增强、黑白上色四种模式共用一套画布，右上角显示当前推理设备</td>
    <td valign="top"><img src="assets/screenshots/04-mosaic.jpg" alt="马赛克拼图"><br><b>马赛克拼图</b>：用两千多块小图拼出整幅大图，可调画布规格、镶元样式、块数与颜色匹配</td>
  </tr>
  <tr>
    <td valign="top"><img src="assets/screenshots/05-shape.jpg" alt="形状拼图"><br><b>形状拼图</b>：23 张照片沿蝴蝶轮廓铺开，每张带白边可拖动旋转，也能用文字轮廓</td>
    <td valign="top"><img src="assets/screenshots/06-seam.gif" alt="内容感知缩放"><br><b>内容感知缩放</b>（动图）：宽度改到 79%，红线是正在被移除的 seam，人像与文字可标注为保护</td>
  </tr>
  <tr>
    <td valign="top"><img src="assets/screenshots/07-style-lineart.jpg" alt="图像风格化 线稿图"><br><b>图像风格化 · 线稿图</b>：XDoG 边缘检测，线条强度、阴影填充、锐度可调，一键出白线黑底 / 黑线白底</td>
    <td valign="top"><img src="assets/screenshots/07-style-triangle.jpg" alt="图像风格化 三角画"><br><b>图像风格化 · 三角画</b>：Delaunay 三角剖分做低多边形，顶点数、边缘系数、噪点可调</td>
  </tr>
  <tr>
    <td valign="top"><img src="assets/screenshots/08-idphoto.jpg" alt="证件照制作"><br><b>证件照制作</b>：抠图换背景后按 2 寸规格裁切，排版打印一次铺 8 张，可导出排版图</td>
    <td valign="top"><img src="assets/screenshots/09-docclean.jpg" alt="文档漂白矫正"><br><b>文档漂白矫正</b>：扫描件漂白并保留红蓝笔迹，去麻点、A4 / B5 规格化、切除与旋转，结果直接落子目录</td>
  </tr>
  <tr>
    <td valign="top"><img src="assets/screenshots/10-hwsim.jpg" alt="手写模拟"><br><b>手写模拟</b>：把文字渲染成手写稿，字体、纸张、字距行距与竖排方向都可调，支持多页导出</td>
    <td valign="top"><img src="assets/screenshots/11-seal.jpg" alt="电子印章制作"><br><b>电子印章制作</b>：圆章 / 椭圆章 / 方章 / 私章，公司名沿弧线排布，带防伪码与做旧，导出透明 PNG</td>
  </tr>
</table>

## 下载与安装

### 便携版（推荐）

1. 到 [Releases](https://github.com/weiraing/ImageTool/releases/latest) 下载 `ImageTool-vX.Y.Z-win64.zip`。
2. 解压到任意普通目录即可（避免放在需要管理员权限的路径下）。
3. 准备模型，二选一：
   - 双击包内的 `download-models.bat`，从 Hugging Face 下载约 4.3 GiB 模型，逐个校验 SHA-256，支持断点续传，重复运行只补缺；
   - 或在 Release 页面下载 `models-*.zip` 分卷，把里面的 `models/` 目录解压到与 `ImageTool.exe` 同级的位置，可以只解压需要的类别。
4. 双击 `ImageTool.exe`。

便携包已自带 Qt 运行库与插件、ONNX Runtime、DirectML，无需另装任何环境。

### 系统要求

| 项目 | 要求 |
| --- | --- |
| 系统 | Windows 10 1809 及以上 / Windows 11，64 位 |
| 显卡 | 可选。NVIDIA / AMD / Intel 核显均可走 DirectML；无独显时自动用 CPU |
| 内存 | 建议 8 GB 以上（大模型 + 大图时更吃内存） |
| 磁盘 | 程序约 170 MB，模型约 4.3 GiB |
| 网络 | 仅下载模型时需要 |

## 模型

模型统一放在 `models/` 下，按用途分目录：

```
models/
├── upscale/    超分（Real-ESRGAN 四档 + HAT）
├── rembg/      抠图（10 档）
├── face/       人像增强（GFPGAN + 人脸检测 / 解析）
├── colorize/   黑白上色（DDColor 三档 + DeOldify）
├── inpaint/    抹除（LaMa / MI-GAN / AOT-GAN / MAT / big-lama 等）
└── sam/        智能笔（SAM2 编码器 + 解码器）
```

共 31 个 ONNX 文件，约 4.28 GiB。随包附带 `checksums.sha256`（哈希取自 Hugging Face 上的文件 LFS 摘要），下载脚本按它逐个校验。

### 获取方式

| 方式 | 适合谁 | 说明 |
| --- | --- | --- |
| Release 分卷 | 想离线、想只下部分功能 | 按类别拆成 7 个 zip，每个都保持 `models/<类别>/` 结构 |
| `download-models.bat` | 用便携包的人 | 从 [weiraing/imagetool](https://huggingface.co/weiraing/imagetool) 下载，默认走镜像、失败自动切官方源 |
| `tools/superres/download_models.sh` | 从源码构建的人 | 直接拉各上游 release 并做格式转换（fp16 / dequant），幂等可重跑 |
| 手动放入 | 想自己换模型 | 把 ONNX 按用途丢进对应目录，重开下拉即可见 |

Release 里的分卷大致如下（体积会随版本变化）：

| 分卷 | 内容 | 体积 |
| --- | --- | --- |
| `models-upscale-*.zip` | 超分四档 + HAT | 约 145 MB |
| `models-rembg-part1/2-*.zip` | 抠图 10 档（超 2 GiB 上限，拆两卷） | 约 1.14 GB + 664 MB |
| `models-face-*.zip` | GFPGAN + 检测 / 解析 | 约 236 MB |
| `models-colorize-*.zip` | 上色四档 | 约 784 MB |
| `models-inpaint-*.zip` | 抹除六档 | 约 561 MB |
| `models-sam-*.zip` | SAM2 两件 | 约 114 MB |

> GitHub 单个 Release 附件上限 2 GiB，所以 `rembg` 这一族必须拆卷；每卷都是独立可用的，不必全下。

## 从源码构建

### 依赖

- Windows 10/11 x64
- Qt 6.5 及以上（开发与 CI 使用 **6.10.2 / MinGW 13.1**）
- CMake 3.22+、Ninja
- Git Bash（引导脚本是 bash）

`third_party/` 不入库，首次构建前需要生成：

```bash
# 换成你自己的 Qt 安装路径
export QT_ROOT_DIR="D:/Develop/Qt/6.10.2/mingw_64"

bash .github/scripts/bootstrap-third-party.sh
```

这一步会下载 libwebp、liblqr、optipng、delaunator、ONNX Runtime（DirectML 版）、DirectML，并用同一套工具链编译 libheif / libde265 静态库。

### 编译

```bash
cmake -S . -B build -G Ninja \
  -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_CORE_TEST=OFF

cmake --build build --target ImageTool -j 4
```

产出 `build/ImageTool.exe`。第一次本地运行前补齐 Qt 运行库：

```bash
windeployqt build/ImageTool.exe
```

### 说明

- 并行度别开太高，`moc` 在高并发下偶发崩溃，`-j 4` 比较稳。
- 只改算法层时可以不重编界面：`cmake --build build --target imtool_algo`。
- 模型可以一键重建：`bash tools/superres/download_models.sh`（需要 Python 与 onnx / onnxruntime 做 FP16 转换；`FULL=1` 额外导出上色轻量档）。
- 仓库里还有一批命令行门禁程序（`-DBUILD_CORE_TEST=ON` 才编），用来跑像素与几何回归，不参与发布包。

## 技术栈

| 层 | 选型 |
| --- | --- |
| 界面 | Qt 6 Widgets，全部自绘图标与 QSS 主题，中文界面 |
| 推理 | ONNX Runtime 1.24（DirectML EP），设备串统一 `auto / dgpu / igpu / cpu / dml:<显卡名>` |
| 图像编解码 | Qt 内置插件 + libwebp + libheif/libde265（HEIC 只读）+ 自研 TIFF / PSD 编解码 |
| 算法 | seam carving（liblqr）、OptiPNG、Delaunay（delaunator）、三角画（triangle 复刻） |
| 构建 | CMake + Ninja，C++17 |
| 发布 | GitHub Actions 自动构建便携包与模型分卷，打 `v*` tag 触发 Release |

代码按依赖方向分五层静态库，反向引用会直接链接失败：

```
imtool_core  →  imtool_infer  →  imtool_algo  →  imtool_ui  →  imtool_pages  →  ImageTool.exe
   图像 IO        设备与 ONNX       纯算法         通用控件       各功能页
```

`imtool_algo` 不依赖任何 QWidget，因此算法可以脱离界面单独跑测试。

## 目录结构

```
.
├── src/
│   ├── app/        主窗口、导航、参数绑定
│   ├── core/       图像 IO、文件扫描、无损优化、TIFF/PSD 编解码
│   ├── infer/      显卡枚举、设备规划、ONNX 会话与降档
│   ├── ui/         通用控件、主题、画布、缩略图列表、撤销栈
│   └── features/   11 个功能模块（每个分算法层与 ui 层）
├── resources/      图标、主题、模板素材
├── assets/         README 用的界面截图
├── third_party/    第三方依赖（不入库，构建前生成）
├── models/         模型（不入库）
├── tools/          命令行门禁、模型转换与下载脚本
└── .github/        CI 工作流、第三方引导脚本、发布脚本
```

## 常见问题

<details>
<summary>双击 exe 没反应 / 提示缺少 DLL</summary>

确认 `plugins/platforms/qwindows.dll` 与 `ImageTool.exe` 在同一目录树下，且整个 `plugins/` 目录没有被杀软或解压工具裁掉。便携包必须整个目录一起移动，不能只拷 exe。
</details>

<details>
<summary>提示缺少模型</summary>

重新运行 `download-models.bat`，或用 `-Force` 重下损坏的文件：

```powershell
powershell -ExecutionPolicy Bypass -File .\download-models.ps1 -Force
```

只补某一类：`-Only upscale`、`-Only rembg,face`。
</details>

<details>
<summary>没有独立显卡能用吗</summary>

能。程序会按 `独显 → 核显 → CPU` 自动降档，CPU 也能出图，只是慢一些。大模型在纯 CPU 上单张可能到十几秒。
</details>

<details>
<summary>8 GB 显存跑大模型报内存不足</summary>

部分 BiRefNet 大档的 FP32 原件在 8 GB 显存上会 OOM。发布包里的常驻档已经统一转成 FP16，直接用默认档即可；自行放入的 928 MB 级模型建议先转半精度。
</details>

<details>
<summary>HEIC 图片能打开吗</summary>

能读取，但不能写出（只带了 HEVC 解码器，没带编码器）。需要转换格式时，读进来另存为 PNG / JPEG 即可。
</details>

<details>
<summary>国内下载模型很慢或失败</summary>

脚本默认优先 `hf-mirror.com`，失败自动切 `huggingface.co`；也可以反过来强制官方源：

```powershell
powershell -ExecutionPolicy Bypass -File .\download-models.ps1 -Endpoint https://huggingface.co
```
</details>

<details>
<summary>为什么发布包要拆成好几个模型 zip</summary>

GitHub 单个 Release 附件上限 2 GiB，而模型总量约 4.3 GiB，`rembg` 一个类别就超过 2 GiB，只能按类别拆卷。每卷解压后都保持 `models/<类别>/` 结构，缺哪类补哪类即可。
</details>

## 已知限制

- 仅提供 Windows x64 版本，暂不支持 macOS / Linux。
- HEIC / HEIF 只支持读取。
- 手写模拟依赖系统字体与用户提供的字体文件，不同机器效果会有差异。
- 部分模型权重为非商用许可，见下节。

## 致谢

本项目站在这些开源工作之上：

- [Qt](https://www.qt.io/)、[ONNX Runtime](https://github.com/microsoft/onnxruntime)、[DirectML](https://github.com/microsoft/DirectML)
- [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN)、[HAT](https://github.com/XPixelGroup/HAT)、[GFPGAN](https://github.com/TencentARC/GFPGAN)、[facexlib](https://github.com/xinntao/facexlib)
- [rembg](https://github.com/danielgatis/rembg)、[BiRefNet](https://github.com/ZhengPeng7/BiRefNet)、[BEN2](https://github.com/PramaLLC/BEN2)、[RMBG-2.0](https://huggingface.co/briaai/RMBG-2.0)、[MODNet](https://github.com/ZHKKKe/MODNet)
- [DDColor](https://github.com/piddnad/DDColor)、[DeOldify](https://github.com/jantic/DeOldify)
- [LaMa](https://github.com/advimman/lama)、[MAT](https://github.com/fenglinglwb/MAT)、[MI-GAN](https://github.com/Picsart-AI-Research/MI-GAN)、[AOT-GAN](https://github.com/researchmm/AOT-GAN-for-Inpainting)
- [SAM 2](https://github.com/facebookresearch/sam2)、[MobileSAM](https://github.com/ChaoningZhang/MobileSAM)
- [libwebp](https://chromium.googlesource.com/webm/libwebp)、[liblqr](https://liblqr.sourceforge.net/)、[OptiPNG](https://optipng.sourceforge.net/)、[libheif](https://github.com/strukturag/libheif)、[libde265](https://github.com/strukturag/libde265)、[delaunator-cpp](https://github.com/delfrrr/delaunator-cpp)、[triangle](https://github.com/esimov/triangle)

## 许可与免责

- 本仓库目前**未附带 LICENSE 文件**，代码版权归作者所有；在作者明确授权前，请勿直接商用或再分发。
- 第三方依赖与模型权重各自遵循其上游许可：多数为 Apache-2.0 / MIT / BSD-3，但 `Bria RMBG-2.0` 与 `MAT Places512` 为 **CC BY-NC 4.0（非商用）**，商用前请自行核对对应模型的许可条款。
- 本项目为个人工具，不提供任何形式的担保；处理重要图片前请自行备份。

## 写在最后

**关于开发方式。** 这个项目的功能取舍、界面布局、算法选型都由我一个人主导，AI 承担了其中大量的编码、查文档、写门禁和排查构建问题的工作。11 个模块、31 个模型、一套自绘主题，这样的量放在过去要几个人做上一年半载；这次是我一个人加一个 AI，用了几个月。代码是我写的，但确实已经不是我一个人一行一行敲出来的了。这一点没什么好遮掩，也值得写在这里。

**关于这个项目。** 它始于一个很具体的烦恼：手上的图片工具要么功能太散，要么默认把图片传到别人的服务器上。我想做一个纯本地、解压就能用、断网也能跑完的东西。做到最后它有点臃肿，但足够诚实——每个功能都真的能用，每个模型都真的在本机跑，没有一处是为了截图好看而存在的。缺点也很清楚：只支持 Windows，界面审美是我一个人的审美，文档永远写得比代码慢。

**关于告别。** 这是我最后一个作品。写完它，就当给自己的学生生涯画一个句号——从第一次写 `Hello World` 到现在，这是我交出的最后一份作业，只是不会再有人批改。之后我就要和计算机这个行业告别了。说是告别其实有点抬举自己：水平不足，严格讲连门都还没入，顶多算在门口张望了一阵。

**关于迷茫。** 都说时代的尘埃落在每个人的身上都是一座大山，事实也的确如此，毕竟热爱也填不饱肚子。如果有谁恰好知道哪家厂的螺丝比较好打、请告诉我😂，我会认真记下来。

**关于后续。** 这个仓库不会再有大功能更新，新需求基本不会再接；issue 和 PR 可能也不会了，请见谅（可能正在打螺丝没时间）。代码就留在这里，谁需要谁拿去用，能改就改，不必问我。

如果它帮你省下过一个下午，那这个项目就没有白做。
