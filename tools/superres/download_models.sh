#!/usr/bin/env bash
# 重建 models/ 下的模型文件（全部为 FP16 半精度，见 tools/optimize_models.py）。
#   bash tools/superres/download_models.sh          # 只下载运行必需（~0.8GB）
#   FULL=1 bash tools/superres/download_models.sh   # 额外下载可选模型（完整版抠图 u2net、
#                                          #   SuperImage 官方 MNN 等，+约 400MB）
# 下载后自动 sha256sum 校验。需要代理时: export HTTP_PROXY=http://127.0.0.1:7890
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODELS="$ROOT/superres/models"
FULL="${FULL:-0}"
mkdir -p "$MODELS/onnx" "$MODELS/matting" "$MODELS/face" "$MODELS/ddcolor"
PROXY="${HTTP_PROXY:-}"

fetch() { # fetch <url> <dest>
  if [ -n "$PROXY" ]; then curl -x "$PROXY" -sL --retry 3 -o "$2" "$1"; else curl -sL --retry 3 -o "$2" "$1"; fi
}

# ============ 运行必需 ============

# 背景移除-轻量 (danielgatis/rembg, Apache-2.0/MIT)
fetch https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2netp.onnx "$MODELS/matting/u2netp.onnx"

# 人像增强 (GFPGAN v1.4 + facexlib 检测/解析, Apache-2.0)：下载 fp32 -> 转 FP16 -> 删原件
fetch https://github.com/TencentARC/GFPGAN/releases/download/v1.3.0/GFPGANv1.4.pth              "$MODELS/face/GFPGANv1.4_fp32.pth"
fetch https://github.com/xinntao/facexlib/releases/download/v0.1.0/detection_Resnet50_Final.pth "$MODELS/face/detection_Resnet50_Final_fp32.pth"
fetch https://github.com/xinntao/facexlib/releases/download/v0.2.2/parsing_parsenet.pth         "$MODELS/face/parsing_parsenet_fp32.pth"
cd "$ROOT"
for m in GFPGANv1.4 detection_Resnet50_Final parsing_parsenet; do
  python tools/superres/optimize_models.py fp16-pth "models/face/${m}_fp32.pth" "models/face/${m}.pth"
  rm "models/face/${m}_fp32.pth"
done

# 黑白上色 (piddnad/DDColor, Apache-2.0)：下载 fp32 -> 导出 ONNX FP16 -> 删原件
fetch https://huggingface.co/piddnad/ddcolor_modelscope/resolve/main/pytorch_model.bin "$MODELS/ddcolor/ddcolor_modelscope.bin"
python tools/superres/optimize_models.py ddcolor-onnx models/ddcolor/ddcolor_modelscope.bin models/ddcolor/ddcolor_modelscope.onnx
rm models/ddcolor/ddcolor_modelscope.bin

# 超分 (Real-ESRGAN 官方 PTH, BSD-3)：下载 -> 转 ONNX FP16 -> 删原件
mkdir -p "$MODELS/pth"
fetch https://github.com/xinntao/Real-ESRGAN/releases/download/v0.1.0/RealESRGAN_x4plus.pth            "$MODELS/pth/RealESRGAN_x4plus.pth"
fetch https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.1/RealESRGAN_x2plus.pth            "$MODELS/pth/RealESRGAN_x2plus.pth"
fetch https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.2.4/RealESRGAN_x4plus_anime_6B.pth "$MODELS/pth/RealESRGAN_x4plus_anime_6B.pth"
fetch https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesr-general-x4v3.pth       "$MODELS/pth/realesr-general-x4v3.pth"
for m in RealESRGAN_x4plus RealESRGAN_x2plus RealESRGAN_x4plus_anime_6B realesr-general-x4v3; do
  python tools/superres/convert_pth_to_onnx.py "models/pth/$m.pth" "models/onnx/${m}_fp32.onnx"
  python tools/superres/optimize_models.py fp16-onnx "models/onnx/${m}_fp32.onnx" "models/onnx/${m}.onnx"
  rm "models/onnx/${m}_fp32.onnx"
done
rm -rf "$MODELS/pth"

# ============ 可选（FULL=1 才下载） ============
if [ "$FULL" = "1" ]; then
  # 高质量抠图 u2net（比默认 u2netp 大 40 倍）
  fetch https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2net.onnx "$MODELS/matting/u2net.onnx"
  # SuperImage 官方 MNN 模型（v1.3.4 APK assets 解包，GPLv3，仅研究对照用）
  fetch https://github.com/Lucchetto/SuperImage/releases/download/v1.3.4/app-free-release.apk "$ROOT/bin/SuperImage-v1.3.4.apk"
  python -c "
import zipfile, pathlib
root = pathlib.Path(r'$ROOT')
z = zipfile.ZipFile(root/'bin/SuperImage-v1.3.4.apk')
names = [n for n in z.namelist() if n.endswith('.mnn')]
z.extractall(root/'bin/apk_extracted', members=names)
(root/'models/mnn').mkdir(exist_ok=True)
for n in names:
    (root/'models/mnn'/pathlib.Path(n).name).write_bytes((root/'bin/apk_extracted'/n).read_bytes())
print('extracted:', names)
"
fi

cd "$MODELS" && sha256sum -c checksums.sha256
