"""把 Real-ESRGAN 官方 .pth 权重导出为 ONNX（动态 H/W 输入）。

用法:
    python tools/superres/convert_pth_to_onnx.py models/pth/RealESRGAN_x4plus.pth models/onnx/RealESRGAN_x4plus.onnx

也支持把任意第三方 PyTorch 超分权重（BasicSR 命名风格）转成 ONNX，
对应 SuperImage Pro「一键导入 PyTorch 模型」的能力。
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "superres" / "engine" / "src"))

import torch

from si_core.archs import build_model_from_state, load_pth_state_dict


def convert(pth_path: str, onnx_path: str, check: bool = True) -> None:
    state = load_pth_state_dict(pth_path)
    model = build_model_from_state(state)
    model.eval()

    dummy = torch.rand(1, 3, 64, 64)
    Path(onnx_path).parent.mkdir(parents=True, exist_ok=True)
    with torch.no_grad():
        torch.onnx.export(
            model,
            dummy,
            onnx_path,
            opset_version=17,
            dynamo=False, dynamo=False,
            input_names=["input"],
            output_names=["output"],
            dynamic_axes={"input": {2: "height", 3: "width"}, "output": {2: "height", 3: "width"}},
        )
    print(f"saved: {onnx_path}")

    if check:
        import numpy as np
        import onnxruntime as ort

        sess = ort.InferenceSession(onnx_path, providers=["CPUExecutionProvider"])
        x = np.random.rand(1, 3, 96, 64).astype(np.float32)
        with torch.no_grad():
            ref = model(torch.from_numpy(x)).numpy()
        got = sess.run(None, {"input": x})[0]
        err = float(np.abs(ref - got).max())
        print(f"  io shape: {x.shape} -> {got.shape}, max abs diff vs torch: {err:.2e}")
        if err > 1e-3:
            raise SystemExit("ONNX output does not match PyTorch reference")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("pth", help="输入 .pth 权重路径")
    ap.add_argument("onnx", help="输出 .onnx 路径")
    ap.add_argument("--no-check", action="store_true", help="跳过导出后的 torch/onnx 对齐校验")
    args = ap.parse_args()
    convert(args.pth, args.onnx, check=not args.no_check)
