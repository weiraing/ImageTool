# 模型清单与来源

**全部模型均为 FP16 半精度**（`tools/superres/optimize_models.py` 由官方 fp32 权重转换，
数值验证 fp32↔fp16 输出平均差异 0.02~0.15/255、p99=1/255，肉眼不可见；
DirectML GPU 推理还提速约 30%）。SHA-256 见 `models/checksums.sha256`。

换机重建: `bash tools/superres/download_models.sh`（只装运行必需，~0.8GB）；
`FULL=1 bash tools/superres/download_models.sh`（另加可选模型，+约 400MB）。
需要代理时: `export HTTP_PROXY=http://127.0.0.1:7890`。

**空间说明**: PTH 源权重、SuperImage 官方 MNN 模型、完整版抠图 u2net 等
"非运行必需"文件默认未保留，均可经 `FULL=1` 或本指南所列官方地址重新获取。

## 1. 超分模型（Real-ESRGAN，BSD-3-Clause）— 纯 FP16 ONNX（I/O float16）

| 文件（当前保留） | 大小 | 用途 |
|------|------|------|
| `onnx/RealESRGAN_x4plus.onnx` | 34MB | 照片 4x |
| `onnx/RealESRGAN_x2plus.onnx` | 34MB | 照片 2x |
| `onnx/RealESRGAN_x4plus_anime_6B.onnx` | 9MB | 动漫 4x |
| `onnx/realesr-general-x4v3.onnx` | 2MB | 通用小型 4x（速度快） |

I/O 约定: 输入 `input [1,3,H,W]` float16 RGB 0~1（H/W 动态），
输出 `[1,3,scale*H,scale*W]`（si_core 自动适配 dtype）。注意 SuperImage 的
MNN 模型输入是 **BGR** 序，自转的 ONNX 是 RGB。

官方 PTH 权重（fp32，转换/研究用，未保留）:
- RealESRGAN_x4plus.pth — github.com/xinntao/Real-ESRGAN v0.1.0（67,040,989 字节）
- RealESRGAN_x2plus.pth — v0.2.1（67,061,725）
- RealESRGAN_x4plus_anime_6B.pth — v0.2.2.4（17,938,799）
- realesr-general-x4v3.pth — v0.2.5.0（4,885,111）

SuperImage 官方 MNN 模型（可选，未保留）: 打包在其 GPLv3 客户端
[v1.3.4 APK](https://github.com/Lucchetto/SuperImage/releases/download/v1.3.4/app-free-release.apk)
的 `assets/` 内，`FULL=1` 下载脚本会自动解包到 `models/mnn/`。

## 2. 背景移除模型（rembg 发布，可商用）

| 文件 | 状态 | 大小 |
|------|------|------|
| `matting/u2netp.onnx` | ✅ 保留（默认，fp32） | 4,574,861 |
| `matting/u2net.onnx` | 可选，未保留（fp32） | 175,997,641 |

## 2b. 人像增强模型（GFPGAN v1.4 + facexlib，Apache-2.0）— FP16 ONNX，运行必需

| 文件 | 用途 | 来源 | FP16 ONNX |
|------|------|------|------|
| `face/GFPGANv1.4.onnx` | 人脸修复主模型（512×512 固定输入，[-1,1]） | 由官方 PTH 经 `tools/superres/export_face_models.py` 导出 | 170MB（原 PTH 349MB） |
| `face/detection_Resnet50_Final.onnx` | RetinaFace 检测（640×640 letterbox，BGR 减均值） | 由 facexlib PTH 导出 | 55MB |
| `face/parsing_parsenet.onnx` | 人脸解析 19 类（贴回软掩膜） | 由 facexlib PTH 导出 | 43MB |

导出细节与坑（导出器会把模型置回 train 模式、动态导出损坏 RetinaFace 图等）
见 `tools/superres/export_face_models.py` 注释与 §5。

## 2c. 上色模型（DDColor，Apache-2.0）— 纯 FP16 ONNX

| 文件 | 用途 | 来源 | FP16 大小 |
|------|------|------|------|
| `ddcolor/ddcolor_modelscope.onnx` | 默认（ConvNeXt-L） | 由 huggingface.co/piddnad/ddcolor_modelscope 的 fp32 权重导出 | 490MB（原 980MB） |
| `ddcolor/ddcolor_paper_tiny.bin` | 轻量（ConvNeXt-T），可选未保留 | huggingface.co/piddnad/ddcolor_paper_tiny | fp32 220MB |

推理: ONNX Runtime（无需 torch）；Lab 预处理/后处理在 `si_core.colorization`
中按官方 `ColorizationPipeline` 逐行复现。

## 3. 下载时的坑（已踩过，记录备查）

- 第三方镜像的 PTH/ONNX 可能被截断或转半精度——下载后务必
  `sha256sum -c models/checksums.sha256`。
- HuggingFace 上 `imgdesignart/realesrgan-x4-onnx` 的 model.onnx 实际损坏
  （Protobuf 解析失败），已弃用；本仓库一律从官方 PTH 自行转换。
- 下载脚本对临时 PTH 转换完即删，避免 ONNX 生成后占双份空间。

## 4. 后续可选模型（未下载，附来源）

- 更多社区超分模型: `huggingface.co/aigchacker/realesrgan-x4` 含
  ultrasharp/remacri/ultramix 的 NCNN bin/param。
- RestoreFormer（另一套人脸修复，gfpgan 包内自带 arch，可直接换用）。

## 5. 环境注意事项（Python 3.13 + Windows，已踩过的坑）

- **DirectML 不支持 keep_io_types 混合精度图**: onnxconverter-common 默认的
  `keep_io_types=True` 转出的 fp16 模型在 DML 上于特定 Conv 节点崩溃
  （错误信息乱码/MUI 文件缺失），CPU EP 却正常；改用**纯 fp16 图
  （I/O 也是 fp16）完全正常**，`si_core` 按模型声明自动适配 dtype。
- **basicsr 无法 pip 安装**（Python 3.13 禁止 exec 写 locals，setup.py 报
  KeyError `__version__`）→ 用 `reference/BasicSR` 源码路径，由
  `si_core/_vendor.py` 注入 sys.path。注意: 必须让完整版 BasicSR 的
  sys.path 优先级高于 DDColor 仓库内自带的精简版 basicsr（_vendor.py
  已处理顺序）。
- **cv2 必须先于 torchvision 导入**，否则 Windows 下 DLL 加载失败
  （`si_core/face_enhance.py` 顶部已处理）。
- gfpgan/facexlib 安装: `pip install --no-deps gfpgan facexlib`（其声明的
  依赖链含无法安装的 basicsr，实际运行仅需 torch/torchvision/cv2/scipy，
  本机均已具备）。
- facexlib 新版把逆仿射拆成 `get_inverse_affine()`，贴回原图前必须调用。
