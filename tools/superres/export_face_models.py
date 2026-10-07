"""把人像增强三件套从 PyTorch 导出为 ONNX（一次性转换，供 C++ 引擎使用）。

产出（写入 superres/models/face/）:
  detection_Resnet50_Final.onnx  RetinaFace 人脸检测（动态 H/W，输入 BGR float 已减 mean 104/117/123）
  parsing_parsenet.onnx          人脸解析（512x512，输入 RGB/255 归一化 [-1,1]）
  GFPGANv1.4.onnx                人脸修复（512x512，输入 RGB 归一化 [-1,1]，输出 [-1,1]）

用法:
  python tools/superres/export_face_models.py --models-dir superres/models
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F


def export_retinaface(models_dir: Path) -> None:
    from facexlib.detection import init_detection_model

    model = init_detection_model("retinaface_resnet50", half=False,
                                 device=torch.device("cpu"),
                                 model_rootpath=str(models_dir / "face"))
    model.eval()

    # 固定 640x640（动态导出会被 ONNX 导出器弄坏，已验证；C++ 端 letterbox 到 640）
    class Wrapper(nn.Module):
        def __init__(self, m):
            super().__init__()
            self.m = m

        def forward(self, x):
            bbox_regressions, classifications, ldm_regressions = self.m.forward(x)
            return bbox_regressions, classifications, ldm_regressions

    w = Wrapper(model)
    dummy = torch.rand(1, 3, 640, 640)
    out_path = models_dir / "face" / "detection_Resnet50_Final.onnx"
    torch.onnx.export(
        w, dummy, out_path, opset_version=17, dynamo=False,
        input_names=["input"],
        output_names=["bbox", "cls", "landm"])
    print("saved", out_path)
    model.eval()   # ⚠️ torch.onnx.export 会把模型置回 train 模式（BN 变 batch 统计），必须恢复

    # 数值校验: 随机输入过 torch 与 onnx
    check_onnx(out_path, w, dummy, tol=2e-3)


def export_parsenet(models_dir: Path) -> None:
    from facexlib.parsing import init_parsing_model

    model = init_parsing_model("parsenet", device=torch.device("cpu"),
                               model_rootpath=str(models_dir / "face"))
    model.eval()
    dummy = torch.rand(1, 3, 512, 512)
    out_path = models_dir / "face" / "parsing_parsenet.onnx"
    with torch.no_grad():
        torch.onnx.export(model, dummy, out_path, opset_version=17, dynamo=False,
                          input_names=["input"], output_names=["output"])
    print("saved", out_path)
    model.eval()   # ⚠️ 同上
    check_onnx(out_path, model, dummy, tol=2e-3)


def export_gfpgan(models_dir: Path) -> None:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "superres" / "engine" / "src"))
    ensure_basicsr()
    from gfpgan.archs.gfpganv1_clean_arch import GFPGANv1Clean

    pth = models_dir / "face" / "GFPGANv1.4_fp32.pth"
    model = GFPGANv1Clean(out_size=512, num_style_feat=512, channel_multiplier=2,
                          decoder_load_path=None, fix_decoder=False, num_mlp=8,
                          input_is_latent=True, different_w=True, narrow=1, sft_half=True)
    loadnet = torch.load(pth, map_location="cpu", weights_only=True)
    model.load_state_dict(loadnet.get("params_ema", loadnet.get("params")), strict=True)
    model.eval()

    class Wrapper(nn.Module):
        """与 GFPGANer 调用一致: forward(x, return_rgb=False)[0]，randomize_noise=False
        （走模型内置噪声 buffer，保证 C++ 推理与 Python 结果一致且确定）。"""

        def __init__(self, m):
            super().__init__()
            self.m = m

        def forward(self, x):
            image, _ = self.m(x, return_latents=False, return_rgb=False, randomize_noise=False)
            return image

    w = Wrapper(model)
    dummy = torch.rand(1, 3, 512, 512)
    out_path = models_dir / "face" / "GFPGANv1.4.onnx"
    with torch.no_grad():
        torch.onnx.export(w, dummy, out_path, opset_version=17, dynamo=False,
                          input_names=["input"], output_names=["output"])
    print("saved", out_path)
    model.eval()   # ⚠️ 同上
    check_onnx(out_path, w, dummy, tol=2e-3)


def check_onnx(out_path: Path, model: nn.Module, dummy: torch.Tensor, tol: float) -> None:
    import onnxruntime as ort
    sess = ort.InferenceSession(str(out_path), providers=["CPUExecutionProvider"])
    name = sess.get_inputs()[0].name
    with torch.no_grad():
        ref = model(dummy)
    if isinstance(ref, (tuple, list)):
        ref = ref[0]
    got = sess.run(None, {name: dummy.numpy()})
    if isinstance(got, list) and len(got) > 1:
        errs = [float(np.abs(r.detach().numpy() - g).max()) for r, g in zip(ref, got)]
        print("  max abs diff per output:", ["%.2e" % e for e in errs])
        if max(errs) > tol:
            raise SystemExit("ONNX does not match PyTorch")
    else:
        err = float(np.abs(ref.detach().numpy() - got[0]).max())
        print("  max abs diff: %.2e" % err)
        if err > tol:
            raise SystemExit("ONNX does not match PyTorch")


def ensure_basicsr() -> None:
    # BasicSR 源码引用（仅转换期依赖；Python 3.13 下 pip 装 basicsr 会失败）。
    # 目录不存在时重新克隆: git clone --depth 1 https://github.com/XPixelGroup/BasicSR
    basicSR = Path(__file__).resolve().parents[2] / "tools" / "superres" / "reference" / "BasicSR"
    if not basicSR.exists():
        import subprocess
        basicSR.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["git", "clone", "--depth", "1",
                        "https://github.com/XPixelGroup/BasicSR", str(basicSR)], check=True)
    if str(basicSR) not in sys.path:
        sys.path.insert(0, str(basicSR))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--models-dir", default=None, help="superres/models 目录（默认按仓库布局推断）")
    ap.add_argument("--only", choices=("det", "parse", "gfpgan"), default=None)
    args = ap.parse_args()
    models_dir = Path(args.models_dir) if args.models_dir else \
        Path(__file__).resolve().parents[2] / "superres" / "models"
    # facexlib load_file_from_url 会往 models_dir/face 找现成文件
    (models_dir / "face").mkdir(parents=True, exist_ok=True)

    if args.only in (None, "det"):
        export_retinaface(models_dir)
    if args.only in (None, "parse"):
        export_parsenet(models_dir)
    if args.only in (None, "gfpgan"):
        export_gfpgan(models_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
