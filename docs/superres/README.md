# SuperImage 复刻套件（=「图像超分与增强」模块的引擎与资料）

复刻 [SuperImage](https://superimage.io)（AI 本地图像超分/增强，Steam 上的
SuperImage Pro）核心功能的全部材料：参考源码、全套模型、功能分析与架构文档。

> **本套件是主程序（ImageTool）「图像超分与增强」模块的组成部分**。
> **推理引擎已全部用 C++ 实现并内嵌进主程序**（`../src/features/superres/`，
> ONNX Runtime C API + DirectML，MinGW 直接加载官方 DLL）——本目录现在
> 只承载**模型**（`superres/models/`，全部 FP16，约 0.8GB）：
> - `onnx/` 超分四模型（照片 4x/2x、动漫 4x、通用 4x）
> - `matting/` u2netp 抠图
> - `face/` GFPGAN 人脸修复 + RetinaFace 检测 + ParseNet 人脸解析（全 FP16 ONNX）
> - `ddcolor/` DDColor 上色（FP16 ONNX）
>
> 历史：本套件最初是 Python 引擎（si_core），后整体移植为 C++；Python 版已删除。

## 目录结构

```
superres/
└── models/                  （~0.8GB，全部 FP16；SHA-256 见 checksums.sha256）
    ├── onnx/                Real-ESRGAN 超分四模型（照片/动漫/通用）
    ├── matting/             u2netp 抠图
    ├── face/                GFPGANv1.4 + RetinaFace + ParseNet（FP16 ONNX）
    ├── ddcolor/             DDColor FP16 ONNX
    └── checksums.sha256

docs/superres/
├── 01-feature-analysis.md         SuperImage 功能拆解 + 复刻对照表
├── 02-replication-architecture.md 复刻架构、切片算法、许可证须知
├── 03-model-guide.md              模型清单、来源、校验、转换方法、环境坑
├── reference/SuperImage/          官方开源版完整源码（GPLv3, Kotlin+MNN，仅研究对照）
└── testdata/                      coretest / 人工验收用的测试图

tools/superres/
├── convert_pth_to_onnx.py   PyTorch 权重 → ONNX（"导入 PyTorch 模型"能力）
├── export_face_models.py    人脸三件套 PTH → ONNX（一次性转换，需 torch）
├── optimize_models.py       FP16 半精度转换（体积减半、GPU 提速）
└── download_models.sh       一键重建 models/（含校验；缺失引用库会自动克隆）
```

## 模块运行（主程序内）

「图像超分与增强」页面四种模式，全部本地推理：
AI 超分放大（照片 4x/2x、动漫 4x、通用 4x）、背景移除（抠图）、
人像增强（GFPGAN，可选背景同步 2x 超分）、黑白照上色（DDColor）。

换机重建模型：`bash tools/superres/download_models.sh`
（需要 torch 的转换步骤会自动处理；代理 `export HTTP_PROXY=http://127.0.0.1:7890`）。

## 本机实测（RTX 5060 Laptop）

- 超分（DirectML, FP16）：1583×1241 → 6332×4964，动漫 ~5.7s / 照片 ~13.7s；
  切片与整图推理 p99 误差 0。
- 人像增强（CPU，FP16）：512×512 单脸约数秒；输出与 Python 参考管线一致。
- 上色：DDColor 在 DML 上图融合失败（transformer 段），自动回退 CPU。
- FP32↔FP16 输出平均差异 0.02~0.15/255，肉眼不可见。

## 复刻状态对照

见 [01-feature-analysis.md](01-feature-analysis.md)：超分/模型切换/模型导入/
批量队列/抠图/人像增强/上色/进度回调已就绪（C++）；16x 档位 UI 为后续项。

## 许可证

- `src/features/superres/`（C++ 引擎）为全新实现，不含参考仓库代码。
- `docs/superres/reference/SuperImage` 为 GPLv3——只按文档描述的算法重新实现
  则不受约束（详见架构文档 §7）。
- Real-ESRGAN 权重/代码 BSD-3、u2net Apache-2.0/MIT、GFPGAN/DDColor Apache-2.0、
  BasicSR Apache-2.0，均可商用。
