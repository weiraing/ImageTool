# Windows 桌面复刻架构方案

## 1. 技术选型（已验证）

| 层 | 选择 | 理由 |
|----|------|------|
| 推理运行时 | **ONNX Runtime + DirectML EP**（备选 CUDA EP） | Windows 上任意 DX12 GPU（N/A/Intel）零配置可用；本机 RTX 5060 已跑通 |
| 模型格式 | **ONNX**（由官方 PTH 本地转换） | 与 Pro 版"导入 PyTorch 模型"能力对齐；比 MNN 生态在 Windows 上更省事 |
| 核心引擎 | **Python 包 `si_core`** | 快速落地、易嵌入 GUI；性能瓶颈在 GPU 推理而非 Python 胶水 |
| 参考内核 | GPLv3 `docs/superres/reference/SuperImage` 的 C++/MNN 切片内核 | 算法逐条对照：切片 84/10（移动端）、位置推进、padding 三段式 |
| GUI（后续） | Tauri/Electron（Web UI）或 Compose Multiplatform / Qt | 都能通过子进程/FFI 调 `si_core` CLI 或直接调 ONNX Runtime |

MNN 在 Windows 桌面没有官方 pip 包，若坚持与手机端完全同栈，可自行编译 MNN
（Vulkan 后端）并复用 `docs/superres/reference/SuperImage/realesrgan/core`——模型文件
`models/mnn/*.mnn` 已备好。这是"同栈复刻"与"快速复刻"两条路线的唯一分歧点。

## 2. 模块图

```
                      ┌─────────────────────────────────────────┐
                      │               superres/                 │
                      └─────────────────────────────────────────┘
  models/pth/*.pth ──► tools/superres/convert_pth_to_onnx.py ──► models/onnx/*.onnx
        (官方权重)         (PyTorch 模型导入能力)            (推理格式)
                                                    │
  任意 PyTorch 权重 ────────────────────────────────┘
  (BasicSR 命名风格)

  图片 ──► si_core.upscaler.TileUpscaler ──► 放大图
           │  切片(tile) + padding(32) + 推理 + 裁边 + 拼接
           │  执行后端: DML / CUDA / CPU (onnxruntime)
           │
           ├── si_core.matting.BackgroundRemover (u2net) ──► 透明 PNG
           ├── si_core.face_enhance.FaceEnhancer (GFPGAN v1.4) ──► 人像增强
           │     检测/对齐: facexlib RetinaFace；背景可接 TileUpscaler 同步放大
           ├── si_core.colorization.Colorizer (DDColor) ──► 黑白照上色
           └── si_core.queue_runner.QueueRunner ──► 批量队列

  CLI 入口: si.py / python -m si_core
```

## 3. 切片推理算法（核心，逐条对应参考实现）

参考实现 `realesrgan/core/upscaling.cpp` 在移动端用 tile=84、padding=10。
桌面端显存充裕，`si_core` 默认 **tile=256、padding=32**（经测试 padding=32
时切片结果与整图推理的 p99 误差为 0，肉眼无缝）：

1. 把 H×W 图转成 `[1,3,H,W]` float（RGB/255）。
2. 每个轴计算 tile 序列: 首块右补 P、尾块左补、中间两侧各补 P；
   **下一个 tile 的起点 = 上一个 tile 有效输出的终点**（参考实现
   `x += output_dest_block.cols() / scale`），保证无缝不重不漏。
3. 每个 tile（含上下文 padding）送 ONNX 模型推理，输出是 scale 倍尺寸。
4. 裁掉 `padding × scale` 的边缘，写回输出画布对应位置。
5. 进度回调 `(已完成 tile 数, 总 tile 数)`。

## 4. 模型管线

- 官方 PTH（BSD-3）→ 本仓库转换脚本 → ONNX（动态 H/W，opset 17），
  导出后自动做 torch/ONNX 数值对齐校验（误差 ~1e-7）。
- 网络结构自动识别: RRDBNet（含 x2 的 pixel-unshuffle 输入端）与
  SRVGGNetCompact（realesr-general）。
- 这条管线同时就是 Pro 版"一键导入 PyTorch 模型"的复刻入口；
  第三方 BasicSR 命名风格的权重理论上可直接转换。

## 5. 已验证性能（RTX 5060 Laptop 8GB, DirectML, tile=256, FP16 模型）

| 模型 | 输入 | 输出 | 耗时 |
|------|------|------|------|
| RealESRGAN_x4plus_anime_6B | 1583×1241 | 6332×4964 | ~5.7s |
| RealESRGAN_x4plus（照片） | 1583×1241 | 6332×4964 | ~13.7s |

全部模型已转 **FP16 半精度**（`tools/superres/optimize_models.py`）: 体积减半
（模型总体 ~807MB），数值上 fp32↔fp16 输出平均差异 0.02~0.15/255、
p99=1/255（肉眼不可见），GPU 推理反而提速约 30%。
注意: DirectML 只能跑"纯 fp16 图"（I/O 也为 fp16），
`keep_io_types` 混合精度图会在部分 Conv 节点崩溃（详见模型指南 §5）。

## 5b. C++ 引擎（现行实现）

v2 起引擎整体移植为 **C++，内嵌主程序**（`src/features/superres/`），不再依赖
Python 子进程：

| 文件 | 职责 |
|------|------|
| `Onnx.h/.cpp` | ONNX Runtime 装载（LoadLibrary + OrtGetApiBase，MinGW 免链 MSVC 库）、会话 RAII、FP16 I/O 转换、DML 失败回退 CPU |
| `SuperResImg.h/.cpp` | 图像数学：双线性重采样、高斯模糊（REFLECT_101）、Umeyama 相似变换估计、warpAffine、NMS、sRGB↔Lab（cv2 语义） |
| `Pipelines.h/.cpp` | 四条管线：切片超分、u2net 抠图、DDColor 上色（Lab 管线）、GFPGAN 人像增强（检测→对齐→修复→解析掩膜贴回） |
| `SuperResEngine.h/.cpp` | 逐文件 QtConcurrent 队列，tile 级进度回调，取消 |

移植期踩过的坑（都已修复并有注释）：
- `torch.onnx.export` 会把模型**置回 train 模式**（BN 变 batch 统计），导出后必须 `eval()`；
- RetinaFace 的 FPN 用 `size=[..]` 采样在动态导出下产出坏图，导出包装需展开
  resnet/FPN 并改 `scale_factor` 采样；
- ONNX Runtime 多输出名的 `c_str()` 指针在 `vector<std::string>` 增长时悬空（SSO），须 reserve；
- 人脸三件套在 DirectML 上会**静默**产出错误结果（不抛异常），强制 CPU；
- GFPGAN v1 Clean 的 forward 忽略 `weight` 参数（界面无修复强度滑杆的原因）。

## 6. 复刻路线图

- [x] 参考源码就位（GPLv3）
- [x] 全套模型（MNN/PTH/ONNX/u2net/GFPGAN/DDColor）+ 校验和 + 可复现下载脚本
- [x] 核心引擎: 切片超分（2x/4x）、批量队列、抠图、人像增强（GFPGAN）、上色（DDColor）、CLI、自测
- [x] PyTorch→ONNX 模型导入管线
- [x] GUI（主程序「图像超分与增强」页）
- [x] 引擎 C++ 化（ONNX Runtime C API + DirectML，内嵌主程序，coretest 回归）
- [ ] 16x 多 pass 档位（见 01 文档 §4，引擎已支持，只差 UI 选项与分块写盘）
- [ ] 人脸三件套 FP16 的 DirectML 执行（当前 transformer/图融合问题，走 CPU）
- [ ] （可选）MNN 桌面编译，与手机端同栈

## 7. 许可证须知（重要）

- `docs/superres/reference/SuperImage` 为 **GPLv3**。只要"复刻"作品分发时包含或链接其代码，
  整体必须以 GPLv3 开源；只参考其**算法思路**（切片/拼接策略，本文档已完整描述）
  而重新实现，则不构成衍生。商业闭源复刻请以 `si_core`（全新实现）为基础，
  不要直接搬运 `docs/superres/reference/SuperImage` 的代码。
- Real-ESRGAN 代码与权重: BSD-3-Clause（xinntao/Real-ESRGAN），可商用。
- u2net 权重/模型（rembg 发布）: Apache-2.0 / MIT 系，可商用。
- SuperImage 官方 MNN 模型是从其 GPLv3 客户端 APK 提取的产物，
  同样按 GPLv3 对待，勿用于闭源分发（仅作研究/对照）。
