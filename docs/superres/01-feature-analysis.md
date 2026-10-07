# SuperImage 功能拆解（复刻依据）

来源: [superimage.io](https://superimage.io)（官网，2023–2025 © Zhenxiang Chen）、
[Steam: SuperImage Pro](https://store.steampowered.com/app/3115390/SuperImage_Pro/)、
开源版 [Lucchetto/SuperImage](https://github.com/Lucchetto/SuperImage)（GPLv3，本仓库
`docs/superres/reference/SuperImage` 已克隆）。

## 1. 产品定位

纯本地运行的 AI 图像增强/超分应用，无订阅、无积分、不上云。技术路线:
**Real-ESRGAN 系列模型 + 端侧推理框架（MNN, Vulkan/OpenCL 后端）+ 图像切片推理**。

## 2. 功能清单

| # | 功能 | 说明 | 官网/Pro | 本仓库复刻状态 |
|---|------|------|----------|----------------|
| 1 | AI 超分放大 | Real-ESRGAN, 2x/4x，16x 通过多次 pass 叠加 | ✅ | ✅ `si_core.upscaler`（2x/4x；16x = 4x pass ×2，见 §4） |
| 2 | 通用/动漫模型切换 | x4plus（照片）、x4plus-anime（动漫）、x2plus、general-x4v3 | ✅ | ✅ 四个模型全部就绪（MNN + PTH + ONNX 三格式） |
| 3 | 自定义模型导入 | "一键导入 PyTorch/ONNX/MNN 格式模型" | Pro | ✅ PyTorch→ONNX 转换器 `tools/superres/convert_pth_to_onnx.py`；ONNX 直接可用 |
| 4 | 批量队列 | 免费版一次 25 张，Pro 无限 | ✅ | ✅ `si_core.queue_runner` + CLI `--input-dir` |
| 5 | 背景移除/抠图 | 主体隔离、透明 PNG | Pro | ✅ `si_core.matting`（u2net / u2netp） |
| 6 | 人像增强 | 五官细节锐化 | Pro | ✅ `si_core.face_enhance`（GFPGAN v1.4 + RetinaFace 检测对齐，支持背景同步超分） |
| 7 | 黑白照上色 | Colorization | Pro | ✅ `si_core.colorization`（DDColor 官方 large/tiny 权重） |
| 8 | 进度显示/取消 | tile 级进度回调，可中途取消 | ✅ | ✅ `upscale_pil(progress=...)` 回调；取消可直接终止循环 |
| 9 | 完全离线 | 不上传云端 | ✅ | ✅ 全流程本地推理 |
| 10 | GUI（选择模型/比例、拖拽导入、保存） | Compose Multiplatform (Android) / Pro 桌面 | ✅ | ⬜ 本仓库先交付核心引擎 + CLI，GUI 路线见架构文档 |

## 3. 开源版架构（参考实现，可直接照抄的工程细节）

代码位于 `docs/superres/reference/SuperImage`（Kotlin + C++/MNN）：

- **推理核心** `realesrgan/core/`:
  - `image_tile_interpreter.{h,cpp}`: MNN session 封装，Vulkan 后端、OpenCL 备选，
    输入张量 `[1,3,tile_w,tile_h]`（CAFFE/NCWH 布局），float 0~1。
  - `upscaling.cpp`: 切片主循环。
    - **tile=84px, padding=10px**（移动端省内存；桌面端可放大，见架构文档）。
    - 位置推进方式: `x += 有效输出宽度`（裁掉 padding 后），保证无缝。
    - padding 计算三段式: 首 tile 右侧补、尾 tile 左侧补、中间两侧补。
    - 进度按输出像素数百分比上报，并估算剩余时间。
- **模型** `realesrgan/android/.../UpscalingModel.kt`: 三个内置 MNN 模型
  （x2plus / x4plus / x4plus-anime），assets 内置。
- **UI/队列** `shared/`、`app/`: Compose Multiplatform，任务队列 + 设置页。

> MNN 模型文件未随源码提交，打包在其官方 release APK 的 `assets/` 中；
> 本仓库默认未保留（节省空间），`FULL=1 bash tools/superres/download_models.sh`
> 可自动下载 APK 并解包到 `models/mnn/`。

## 4. "最高 16x" 的实现方式

官网/Steam 宣传 16x 上限。开源版把 x4plus 模型的输出后缀标为 `_x16`，
对应做法是**同一 x4 模型连续推理两次**（4x → 再 4x = 16x），
第二次以第一次的输出为输入再跑一遍切片管线。`si_core` 中等价于:

```python
r1 = upscaler.upscale_pil(img)      # 4x
r2 = upscaler.upscale_pil(r1.image) # 再 4x -> 16x
```

注意 16x 是像素面积 256 倍，普通照片单张输出可达数亿像素，需要分块写盘才实用；
建议 GUI 复刻时按官方 Pro 的做法以 4x 为主、16x 作为可选档位。

## 5. SuperImage Pro 与开源版差异

- Pro 支持 Windows/macOS 桌面端（商业闭源），开源版仅 Android。
- Pro 增加抠图、人像增强、上色、自定义模型导入、无限队列。
- 两者共享同一套 Real-ESRGAN + 端侧推理 + 切片合并的技术内核，
  开源版的 `realesrgan/core` 就是其内核的 GPLv3 版本。
