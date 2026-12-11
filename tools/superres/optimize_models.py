"""模型体积优化（FP16 半精度，质量影响在数值误差级别）。

三个能力:
1. fp16-onnx: 把现有 .onnx 转成纯 FP16 图（I/O 也是 fp16；DirectML 对
   keep_io_types 混合精度图有边界 bug，纯 fp16 图 GPU 执行正常）。
   si_core 的 TileUpscaler / Colorizer 会按模型声明自动适配 fp16 I/O。
2. ddcolor-onnx: 把 DDColor 权重导出为 ONNX 并转 FP16（同时摆脱推理时对
   torch 的依赖）。预处理/后处理（Lab 管线）由 si_core.colorization 复现。
3. fp16-pth: 把 .pth 权重存成 FP16（torch.load + load_state_dict 会自动
   转回 fp32，face_enhance 无需改动）。

用法:
  python tools/superres/optimize_models.py fp16-onnx   in.onnx out.onnx
  python tools/optimize_models.py ddcolor-onnx models/ddcolor/ddcolor_modelscope.bin models/ddcolor/ddcolor_modelscope.onnx
  python tools/optimize_models.py fp16-pth    in.pth out.pth
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]          # 仓库根


def ensure_ddcolor_src() -> None:
    """DDColor 模型定义来源（替代已随 Python 引擎删除的 si_core._vendor.ensure_ddcolor）。

    源码放 third_party/DDColor（gitignore 的本地资源，仓库自带精简版 basicsr，
    导入无训练依赖）；缺失时浅克隆官方仓库。basicsr / ddcolor 都从仓库根导入。
    """
    src = ROOT / "third_party" / "DDColor"
    if not (src / "ddcolor" / "pipeline.py").exists():
        src.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["git", "clone", "--depth", "1",
                        "https://github.com/piddnad/DDColor", str(src)], check=True)
    sys.path.insert(0, str(src))


def convert_fp16_onnx(input_path: str, output_path: str, keep_io_types: bool = False) -> None:
    import onnx
    from onnxconverter_common import float16

    model = onnx.load(input_path)
    model = float16.convert_float_to_float16(model, keep_io_types=keep_io_types)
    onnx.save(model, output_path)
    print(f"saved: {output_path} ({Path(input_path).stat().st_size/1e6:.0f}MB -> "
          f"{Path(output_path).stat().st_size/1e6:.0f}MB)")


def export_ddcolor_onnx(input_path: str, output_path: str, input_size: int = 512) -> None:
    import numpy as np
    import torch

    ensure_ddcolor_src()
    from ddcolor.pipeline import build_ddcolor_model
    from ddcolor import DDColor

    model = build_ddcolor_model(
        DDColor, model_path=input_path, input_size=input_size,
        model_size="large" if "tiny" not in Path(input_path).name else "tiny",
        device=torch.device("cpu"))
    dummy = torch.rand(1, 3, input_size, input_size)
    tmp = output_path + ".fp32.onnx"
    with torch.no_grad():
        torch.onnx.export(
            model, dummy, tmp, opset_version=17, dynamo=False,
            input_names=["input"], output_names=["output"])
    print(f"exported fp32: {tmp}")

    # 数值对齐校验后再做 fp16（fp16 输入）
    import onnxruntime as ort
    sess = ort.InferenceSession(tmp, providers=["CPUExecutionProvider"])
    x = np.random.rand(1, 3, input_size, input_size).astype(np.float32)
    with torch.no_grad():
        ref = model(torch.from_numpy(x)).numpy()
    got = sess.run(None, {"input": x})[0]
    err = float(np.abs(ref - got).max())
    rel = err / max(1.0, float(np.abs(ref).max()))
    print(f"  io shape: {x.shape} -> {got.shape}, max abs diff: {err:.2e}, relative: {rel:.2e}")
    if rel > 1e-4:
        raise SystemExit("ONNX output does not match PyTorch reference")
    convert_fp16_onnx(tmp, output_path)
    Path(tmp).unlink()


def dequant_onnx(input_path: str, output_path: str) -> None:
    """混合精度 ONNX 图整体去 fp16 化为纯 FP32（Qualcomm DDColor 官方导出专用）。

    该导出是「fp32 I/O + fp16 体 + 边界 Cast」的混合图：fp16 体在 DML 上系统性绿移、
    在 CPU 上踩 ORT(1.24) SimplifiedLayerNorm 融合 bug（rank-0 fp16 标量权重触发
    InsertedPrecisionFreeCast 断言）。全部权重/类型声明改 fp32、边界 Cast 改 fp32 直通后
    双 EP 数值一致（均为 CPU fp32 基准）。实测 wavespeed/image-colorizer 的 ddcolor-fp16.onnx。
    """
    import numpy as np
    import onnx
    from onnx import TensorProto, numpy_helper

    model = onnx.load(input_path, load_external_data=True)
    graph = model.graph

    def cast_node_outputs(node):
        """Cast 节点的 to 目标统一改 FLOAT：fp32 输入的 to=FLOAT16 是边界上行，to=FLOAT
        是边界下行，权重全 fp32 后两者都成了直通。"""
        if node.op_type != "Cast":
            return False
        changed = False
        for attr in node.attribute:
            if attr.name == "to" and attr.i in (TensorProto.FLOAT16, TensorProto.FLOAT):
                attr.i = TensorProto.FLOAT
                changed = True
        return changed

    n_init = n_attr = n_cast = n_vi = 0
    for init in graph.initializer:
        if init.data_type == TensorProto.FLOAT16:
            arr = numpy_helper.to_array(init).astype(np.float32)
            init.CopyFrom(numpy_helper.from_array(arr, init.name))
            n_init += 1
    for node in graph.node:
        for attr in node.attribute:
            if attr.HasField("t") and attr.t.data_type == TensorProto.FLOAT16:
                arr = numpy_helper.to_array(attr.t).astype(np.float32)
                attr.t.CopyFrom(numpy_helper.from_array(arr, attr.t.name))
                n_attr += 1
        n_cast += int(cast_node_outputs(node))

    def fix_vi(vi):
        t = vi.type.tensor_type
        if t.elem_type == TensorProto.FLOAT16:
            t.elem_type = TensorProto.FLOAT
            return 1
        return 0
    n_vi = sum(fix_vi(vi) for vi in
               list(graph.value_info) + list(graph.input) + list(graph.output))

    onnx.save(model, output_path)
    print(f"dequant fp16->fp32: {Path(input_path).stat().st_size/1e6:.0f}MB -> "
          f"{Path(output_path).stat().st_size/1e6:.0f}MB "
          f"(init={n_init} attrT={n_attr} cast={n_cast} vi={n_vi})")


def convert_fp16_pth(input_path: str, output_path: str) -> None:
    import torch

    state = torch.load(input_path, map_location="cpu", weights_only=True)
    if isinstance(state, dict) and "params_ema" in state:
        state["params_ema"] = {k: v.half() if v.is_floating_point() else v for k, v in state["params_ema"].items()}
    elif isinstance(state, dict) and "params" in state:
        state["params"] = {k: v.half() if v.is_floating_point() else v for k, v in state["params"].items()}
    else:
        state = {k: v.half() if v.is_floating_point() else v for k, v in state.items()}
    torch.save(state, output_path)
    print(f"saved: {output_path} ({Path(input_path).stat().st_size/1e6:.0f}MB -> "
          f"{Path(output_path).stat().st_size/1e6:.0f}MB)")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p1 = sub.add_parser("fp16-onnx", help="ONNX 权重转 FP16（默认纯 fp16 图，--keep-io 可保 fp32 I/O）")
    p1.add_argument("input"); p1.add_argument("output")
    p1.add_argument("--keep-io", action="store_true",
                    help="输入输出保持 fp32（权重仍 fp16），CPU 推理更快")
    p2 = sub.add_parser("ddcolor-onnx", help="DDColor 权重 -> ONNX FP16")
    p2.add_argument("input"); p2.add_argument("output")
    p2.add_argument("--input-size", type=int, default=512)
    p3 = sub.add_parser("fp16-pth", help="PTH 权重转 FP16 存储")
    p3.add_argument("input"); p3.add_argument("output")
    p4 = sub.add_parser("dequant-onnx", help="混合/纯 FP16 ONNX 图整体去 fp16 化为纯 FP32"
                                            "（Qualcomm DDColor 导出专用，见函数注释）")
    p4.add_argument("input"); p4.add_argument("output")
    args = ap.parse_args()
    if args.cmd == "fp16-onnx":
        convert_fp16_onnx(args.input, args.output, keep_io_types=args.keep_io)
    elif args.cmd == "ddcolor-onnx":
        export_ddcolor_onnx(args.input, args.output, args.input_size)
    elif args.cmd == "dequant-onnx":
        dequant_onnx(args.input, args.output)
    else:
        convert_fp16_pth(args.input, args.output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
