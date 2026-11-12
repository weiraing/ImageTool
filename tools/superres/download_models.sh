#!/usr/bin/env bash
# 重建 models/ 下的模型文件（最终产物全部为 FP16 ONNX，转换器见 tools/superres/optimize_models.py）。
#   bash tools/superres/download_models.sh          # 运行必需：抠图 + 人像增强三件 + 上色 large + 超分四档
#   FULL=1 bash tools/superres/download_models.sh   # 额外导出上色 tiny（DDColor-T，+220MB 下载；
#                                                   #   导出会按需浅克隆 DDColor 源码到 third_party/DDColor）
# 幂等：最终产物已在 checksums.sha256 且校验通过的段整段跳过，可反复重跑只补缺。
# 需要代理时: export HTTP_PROXY=http://127.0.0.1:7890
#
# ⚠️ models/sam/（编辑页智能笔，MobileSAM 自行导出的两件）不在本脚本自动化范围——
#    缺失时编辑页会提示「找不到智能笔模型」。
# ⚠️ face/ 三件是两段转换：fp32 下载 →（检测/解析转 fp16 pth）→ export_face_models.py 出 ONNX。
#    GFPGAN 分支直接吃 fp32 pth（见 export_face_models.py），所以 fp32 要留到导出之后才删。
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
MODELS="$ROOT/models"
FULL="${FULL:-0}"
mkdir -p "$MODELS/upscale" "$MODELS/matting" "$MODELS/face" "$MODELS/ddcolor"
cd "$ROOT"
PROXY="${HTTP_PROXY:-}"

# -f：HTTP 404/5xx 直接失败，不把错误页写成模型文件
fetch() { # fetch <url> <dest>
  if [ -n "$PROXY" ]; then curl -x "$PROXY" -fsSL --retry 3 -o "$2" "$1"; else curl -fsSL --retry 3 -o "$2" "$1"; fi
}

# 幂等闸：路径在 checksums.sha256 里有条目且校验通过 → 返回 0（该段可跳过）
have() { # have <models 相对路径，如 ./face/GFPGANv1.4.onnx>
  local entry
  entry=$(grep -F -- "$1" "$MODELS/checksums.sha256" 2>/dev/null | head -1)
  [ -n "$entry" ] || return 1
  (cd "$MODELS" && printf '%s\n' "$entry" | sha256sum -c --status -)
}

# ============ 运行必需 ============

# 背景移除-轻量 (danielgatis/rembg, Apache-2.0/MIT)
if have ./matting/u2netp.onnx; then
  echo "✔ matting/u2netp.onnx 已就绪"
else
  fetch https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2netp.onnx "$MODELS/matting/u2netp.onnx"
fi
# AI 复杂背景（证件照）：u2net_human_seg（人像分割特化，168MB）—— 实测比 u2netp 贴近
# 原版 ComBack 效果（复杂背景主体完整、深色衣物保留），见 docs/_rev/idphoto/GAP.md G26。
if have ./matting/u2net_human_seg.onnx; then
  echo "✔ matting/u2net_human_seg.onnx 已就绪"
else
  fetch https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2net_human_seg.onnx "$MODELS/matting/u2net_human_seg.onnx"
fi

# 人像增强 (GFPGAN v1.4 + facexlib 检测/解析, Apache-2.0)
if have ./face/GFPGANv1.4.onnx && have ./face/detection_Resnet50_Final.onnx && have ./face/parsing_parsenet.onnx; then
  echo "✔ face/ 三件已就绪"
else
  fetch https://github.com/TencentARC/GFPGAN/releases/download/v1.3.0/GFPGANv1.4.pth              "$MODELS/face/GFPGANv1.4_fp32.pth"
  fetch https://github.com/xinntao/facexlib/releases/download/v0.1.0/detection_Resnet50_Final.pth "$MODELS/face/detection_Resnet50_Final_fp32.pth"
  fetch https://github.com/xinntao/facexlib/releases/download/v0.2.2/parsing_parsenet.pth         "$MODELS/face/parsing_parsenet_fp32.pth"
  # 检测/解析：facexlib 按 <名字>.pth 加载 → 转 fp16 省一半磁盘；GFPGAN 保持 fp32（导出器直接吃它）
  python tools/superres/optimize_models.py fp16-pth "models/face/detection_Resnet50_Final_fp32.pth" "models/face/detection_Resnet50_Final.pth"
  python tools/superres/optimize_models.py fp16-pth "models/face/parsing_parsenet_fp32.pth"         "models/face/parsing_parsenet.pth"
  rm "models/face/detection_Resnet50_Final_fp32.pth" "models/face/parsing_parsenet_fp32.pth"
  # fp16 pth / fp32 pth → ONNX（C++ 引擎消费的是 onnx，pth 只是导出中间件）
  python tools/superres/export_face_models.py --models-dir models
  rm -f "models/face/GFPGANv1.4_fp32.pth" "models/face/detection_Resnet50_Final.pth" "models/face/parsing_parsenet.pth"
fi

# 黑白上色 large (piddnad/DDColor, Apache-2.0)：下载 fp32 → 导出 ONNX FP16 → 删原件
if have ./ddcolor/ddcolor_modelscope.onnx; then
  echo "✔ ddcolor/ddcolor_modelscope.onnx 已就绪"
else
  fetch https://huggingface.co/piddnad/ddcolor_modelscope/resolve/main/pytorch_model.bin "$MODELS/ddcolor/ddcolor_modelscope.bin"
  python tools/superres/optimize_models.py ddcolor-onnx models/ddcolor/ddcolor_modelscope.bin models/ddcolor/ddcolor_modelscope.onnx
  rm models/ddcolor/ddcolor_modelscope.bin
fi

# 超分 (Real-ESRGAN 官方 PTH, BSD-3)：下载 → 转 ONNX FP16 → 删原件
if have ./upscale/RealESRGAN_x4plus.onnx && have ./upscale/RealESRGAN_x2plus.onnx \
   && have ./upscale/RealESRGAN_x4plus_anime_6B.onnx && have ./upscale/realesr-general-x4v3.onnx; then
  echo "✔ upscale/ 四件已就绪"
else
  mkdir -p "$MODELS/pth"
  fetch https://github.com/xinntao/Real-ESRGAN/releases/download/v0.1.0/RealESRGAN_x4plus.pth            "$MODELS/pth/RealESRGAN_x4plus.pth"
  fetch https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.1/RealESRGAN_x2plus.pth            "$MODELS/pth/RealESRGAN_x2plus.pth"
  fetch https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.2.4/RealESRGAN_x4plus_anime_6B.pth "$MODELS/pth/RealESRGAN_x4plus_anime_6B.pth"
  fetch https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesr-general-x4v3.pth       "$MODELS/pth/realesr-general-x4v3.pth"
  for m in RealESRGAN_x4plus RealESRGAN_x2plus RealESRGAN_x4plus_anime_6B realesr-general-x4v3; do
    python tools/superres/convert_pth_to_onnx.py "models/pth/$m.pth" "models/upscale/${m}_fp32.onnx"
    python tools/superres/optimize_models.py fp16-onnx "models/upscale/${m}_fp32.onnx" "models/upscale/${m}.onnx"
    rm "models/upscale/${m}_fp32.onnx"
  done
  rm -rf "$MODELS/pth"
fi

# ============ 可选（FULL=1） ============
if [ "$FULL" = "1" ]; then
  # 上色 tiny（piddnad/ddcolor_paper_tiny，ConvNeXt-T）：效果略逊 large、速度快得多。
  # 超分页「tiny（速度优先）」档消费它；缺失时引擎按行报错并提示本命令。
  if have ./ddcolor/ddcolor_tiny.onnx; then
    echo "✔ ddcolor/ddcolor_tiny.onnx 已就绪"
  else
    fetch https://huggingface.co/piddnad/ddcolor_paper_tiny/resolve/main/pytorch_model.bin "$MODELS/ddcolor/ddcolor_paper_tiny.bin"
    python tools/superres/optimize_models.py ddcolor-onnx models/ddcolor/ddcolor_paper_tiny.bin models/ddcolor/ddcolor_tiny.onnx
    rm models/ddcolor/ddcolor_paper_tiny.bin
  fi
fi

# 校验现有产物（--ignore-missing：没导 tiny 的环境不算失败）
cd "$MODELS" && sha256sum -c --ignore-missing checksums.sha256
