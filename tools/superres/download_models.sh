#!/usr/bin/env bash
# 重建 models/ 下的模型文件（最终产物全部为 FP16 ONNX，转换器见 tools/superres/optimize_models.py）。
#   bash tools/superres/download_models.sh          # 运行必需：抠图 + 人像增强三件 + 上色 large/DeOldify + 超分四档
#   FULL=1 bash tools/superres/download_models.sh   # 额外导出上色 tiny（DDColor-T，+220MB 下载；
#                                                   #   导出会按需浅克隆 DDColor 源码到 third_party/DDColor）
# 幂等：最终产物已在 checksums.sha256 且校验通过的段整段跳过，可反复重跑只补缺。
# 需要代理时: export HTTP_PROXY=http://127.0.0.1:7890
#
# ⚠️ models/sam/（编辑页智能笔）SAM2 两件已自动化（见下方 sam/ 段）；缺失时回落
#    MobileSAM 自行导出的两件（不在自动化范围），都没有才提示「找不到智能笔模型」。
# ⚠️ face/ 三件是两段转换：fp32 下载 →（检测/解析转 fp16 pth）→ export_face_models.py 出 ONNX。
#    GFPGAN 分支直接吃 fp32 pth（见 export_face_models.py），所以 fp32 要留到导出之后才删。
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
MODELS="$ROOT/models"
FULL="${FULL:-0}"
mkdir -p "$MODELS/upscale" "$MODELS/rembg" "$MODELS/face" "$MODELS/colorize"
cd "$ROOT"
PROXY="${HTTP_PROXY:-}"
# 国内默认走 hf-mirror；用户可自行覆盖为 https://huggingface.co
export HF_ENDPOINT="${HF_ENDPOINT:-https://hf-mirror.com}"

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
if have ./rembg/u2netp.onnx; then
  echo "✔ rembg/u2netp.onnx 已就绪"
else
  fetch https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2netp.onnx "$MODELS/rembg/u2netp.onnx"
fi
# 抠图主模型（超分页默认档）：isnet-anime（skytnt/anime-seg 经 rembg 托管，176MB，MIT/Apache-2.0）
# —— 二次元特化：白底白色头发线稿不丢主体（通用模型 u2netp/isnet-general 会把白发当背景）。
if have ./rembg/isnet-anime.onnx; then
  echo "✔ rembg/isnet-anime.onnx 已就绪"
else
  fetch https://github.com/danielgatis/rembg/releases/download/v0.0.0/isnet-anime.onnx "$MODELS/rembg/isnet-anime.onnx"
fi
# 抠图通用照片档：isnet-general-use（rembg 托管，176MB）—— 照片/实物抠图精度更高。
if have ./rembg/isnet-general-use.onnx; then
  echo "✔ rembg/isnet-general-use.onnx 已就绪"
else
  fetch https://github.com/danielgatis/rembg/releases/download/v0.0.0/isnet-general-use.onnx "$MODELS/rembg/isnet-general-use.onnx"
fi
# BiRefNet 两档（rembg 托管，第三代 SOTA，人像发丝最佳）：FP32 下载 → 转 FP16 → 删原件。
# 常驻产物只留 FP16 —— FP32 原件在 8GB 级 GPU 上 DirectML 必 OOM（0x8007000E）。
for m in BiRefNet-general-epoch_244 BiRefNet-general-bb_swin_v1_tiny-epoch_232; do
  if have "./rembg/${m}_fp16.onnx"; then
    echo "✔ rembg/${m}_fp16.onnx 已就绪"
  else
    fetch "https://github.com/danielgatis/rembg/releases/download/v0.0.0/${m}.onnx" "$MODELS/rembg/${m}_fp32.onnx"
    python tools/superres/optimize_models.py fp16-onnx "models/rembg/${m}_fp32.onnx" "models/rembg/${m}_fp16.onnx"
    rm "models/rembg/${m}_fp32.onnx"
  fi
done
# 官方 matting 微调档（ZhengPeng7/BiRefNet_lite-matting，MIT）：仓库只给 safetensors + 架构代码，
# 本地导出 ONNX（1024² raw logit，外部 sigmoid 口径与 BiRefNet 全族一致）后转 FP16 常驻。
if have ./rembg/birefnet-lite-matting-fp16.onnx; then
  echo "✔ rembg/birefnet-lite-matting-fp16.onnx 已就绪"
else
  TMP_BIREFNET="$ROOT/tmp/birefnet_lite_matting_download"
  mkdir -p "$TMP_BIREFNET"
  BASE="https://hf-mirror.com/ZhengPeng7/BiRefNet_lite-matting/resolve/main"
  for f in model.safetensors birefnet.py BiRefNet_config.py; do
    fetch "$BASE/$f" "$TMP_BIREFNET/$f" \
      || fetch "https://huggingface.co/ZhengPeng7/BiRefNet_lite-matting/resolve/main/$f" "$TMP_BIREFNET/$f"
  done
  python tools/superres/export_birefnet_matting_onnx.py "$TMP_BIREFNET" "$TMP_BIREFNET/model.safetensors" "$TMP_BIREFNET/birefnet-lite-matting-fp32.onnx"
  python tools/superres/optimize_models.py fp16-onnx --keep-io "$TMP_BIREFNET/birefnet-lite-matting-fp32.onnx" "$TMP_BIREFNET/birefnet-lite-matting-fp16.onnx"
  python tools/superres/fix_onnx_cast_types.py "$TMP_BIREFNET/birefnet-lite-matting-fp16.onnx" "$MODELS/rembg/birefnet-lite-matting-fp16.onnx"
  rm -rf "$TMP_BIREFNET"
fi
# 商用抠图档（briaai/RMBG-2.0 onnx/model_fp16.onnx，514MB，权重 fp16、I/O 仍是 fp32，
# CC BY-NC 4.0 非商用）：只保留官方 FP16 导出。
# 官方仓库 gated、直连常 502/403， ModelScope 上有同一文件
# （sha256 9dc47db4…），国内速度最快；再退 hf-mirror 的 NoerC 镜像与官方原址。
if have ./rembg/bria-rmbg-2.0_fp16.onnx; then
  echo "✔ rembg/bria-rmbg-2.0_fp16.onnx 已就绪"
else
  fetch "https://www.modelscope.cn/models/AI-ModelScope/RMBG-2.0/resolve/master/onnx/model_fp16.onnx" "$MODELS/rembg/bria-rmbg-2.0_fp16.onnx" \
    || fetch "https://hf-mirror.com/NoerC/RMBG-2.0/resolve/main/onnx/model_fp16.onnx" "$MODELS/rembg/bria-rmbg-2.0_fp16.onnx" \
    || fetch "https://huggingface.co/briaai/RMBG-2.0/resolve/main/onnx/model_fp16.onnx" "$MODELS/rembg/bria-rmbg-2.0_fp16.onnx"
fi
# 动画背景去除档（sprited/birefnet-toonout-onnx，470MB，MIT；上游 joelseytre/toonout =
# BiRefNet 动画微调）：仓库直接提供 fp16 权重 + fp32 输入输出的成品导出，无需本地转换。
# 末节点已 Sigmoid（MattingKind::Toonout 不再外挂）。
if have ./rembg/birefnet-toonout-fp16.onnx; then
  echo "✔ rembg/birefnet-toonout-fp16.onnx 已就绪"
else
  fetch "https://hf-mirror.com/sprited/birefnet-toonout-onnx/resolve/main/birefnet-toonout-fp16.onnx" "$MODELS/rembg/birefnet-toonout-fp16.onnx" \
    || fetch "https://huggingface.co/sprited/birefnet-toonout-onnx/resolve/main/birefnet-toonout-fp16.onnx" "$MODELS/rembg/birefnet-toonout-fp16.onnx"
fi
# MODNet 人像照片抠图（DavG25/modnet-pretrained-models，原 ZHKKKe/MODNet，Apache-2.0）：
#   直接取官方 ONNX，动态 NCHW 输入，无需本地转换。
if have ./rembg/modnet_photographic_portrait_matting.onnx; then
  echo "✔ rembg/modnet_photographic_portrait_matting.onnx 已就绪"
else
  fetch "https://hf-mirror.com/DavG25/modnet-pretrained-models/resolve/main/models/modnet_photographic_portrait_matting.onnx" "$MODELS/rembg/modnet_photographic_portrait_matting.onnx" \
    || fetch "https://huggingface.co/DavG25/modnet-pretrained-models/resolve/main/models/modnet_photographic_portrait_matting.onnx" "$MODELS/rembg/modnet_photographic_portrait_matting.onnx"
fi
# 万物抠图档（PramaLLC/BEN2 官方 ONNX 导出 BEN2_Base.onnx，213MB，MIT；DIS5K + 自有分割集训练）：
#   fp16 权重混合精度图、fp32 输入、fp16 输出，末节点已 Sigmoid（MattingKind::Ben2 不再外挂），无需本地转换。
#   预处理须按官方 BEN2.py 做 ImageNet 归一 —— 仓库附带的 onnx_run.py 漏了这一步（仅 /255），
#   人像差异很小，但非人像图上背景会整片压不干净。
if have ./rembg/BEN2_Base.onnx; then
  echo "✔ rembg/BEN2_Base.onnx 已就绪"
else
  fetch "https://hf-mirror.com/PramaLLC/BEN2/resolve/main/BEN2_Base.onnx" "$MODELS/rembg/BEN2_Base.onnx" \
    || fetch "https://huggingface.co/PramaLLC/BEN2/resolve/main/BEN2_Base.onnx" "$MODELS/rembg/BEN2_Base.onnx"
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
if have ./colorize/ddcolor_modelscope.onnx; then
  echo "✔ colorize/ddcolor_modelscope.onnx 已就绪"
else
  fetch https://huggingface.co/piddnad/ddcolor_modelscope/resolve/main/pytorch_model.bin "$MODELS/colorize/ddcolor_modelscope.bin"
  python tools/superres/optimize_models.py ddcolor-onnx models/colorize/ddcolor_modelscope.bin models/colorize/ddcolor_modelscope.onnx
  rm models/colorize/ddcolor_modelscope.bin
fi

# 黑白上色轻量档（Makistos/colorize models-v1 release 重导出，归一化烘焙进图）：
#   DeOldify artistic（Apache-2.0，ResNet34 UNet）：老照片色彩浓郁，255MB fp32 → 128MB fp16
# 上色模型的 FP32 原件在 DirectML 上同样只留 FP16 常驻产物，口径见 SuperRes.h 的 ColorizeKind。
for m in deoldify_artistic; do
  if have "./colorize/${m}_fp16.onnx"; then
    echo "✔ colorize/${m}_fp16.onnx 已就绪"
  else
    fetch "https://github.com/Makistos/colorize/releases/download/models-v1/${m}.onnx" "$MODELS/colorize/${m}_fp32.onnx"
    python tools/superres/optimize_models.py fp16-onnx "models/colorize/${m}_fp32.onnx" "models/colorize/${m}_fp16.onnx"
    rm "models/colorize/${m}_fp32.onnx"
  fi
done

# 黑白上色官方导出档（Qualcomm AI Hub DDColor ONNX，wavespeed/image-colorizer 转载单文件版，
# Apache-2.0）：216MB 常驻。⚠️ 不能直接用上游 fp16 图 —— fp16 体在 DML 上系统性绿移、CPU 上
# 踩 ORT(1.24) LayerNorm 融合 bug（rank-0 fp16 标量触发 InsertedPrecisionFreeCast 断言），
# 须先 dequant-onnx 去.fp16 化为纯 fp32 再常驻（双 EP 数值一致，见 SuperRes.cpp 表注释）。
if have ./colorize/ddcolor_qcom_fp32.onnx; then
  echo "✔ colorize/ddcolor_qcom_fp32.onnx 已就绪"
else
  fetch https://huggingface.co/wavespeed/image-colorizer/resolve/main/ddcolor-fp16.onnx "$MODELS/colorize/ddcolor_qcom_fp16.onnx"
  python tools/superres/optimize_models.py dequant-onnx "models/colorize/ddcolor_qcom_fp16.onnx" "models/colorize/ddcolor_qcom_fp32.onnx"
  rm models/colorize/ddcolor_qcom_fp16.onnx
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

# 超分细节增强档（MahoCommerce/Real_HAT_GAN_sharper-ONNX，Apache-2.0，160MB）：
#   XPixelGroup/HAT 的 Real_HAT_GAN_SRx4_sharper 现成导出，**固定 192² 输入**、只能 fp32（fp16 出 NaN），
#   无需转换。可选档：缺文件不影响其它档位，只有选中它时才提示下载。
if have ./upscale/Real_HAT_GAN_sharper_x4.onnx; then
  echo "✔ upscale/Real_HAT_GAN_sharper_x4.onnx 已就绪"
else
  fetch "$HF_ENDPOINT/MahoCommerce/Real_HAT_GAN_sharper-ONNX/resolve/main/onnx/model.onnx" "$MODELS/upscale/Real_HAT_GAN_sharper_x4.onnx" \
    || fetch "https://huggingface.co/MahoCommerce/Real_HAT_GAN_sharper-ONNX/resolve/main/onnx/model.onnx" "$MODELS/upscale/Real_HAT_GAN_sharper_x4.onnx"
fi

# ============ 可选（FULL=1） ============
if [ "$FULL" = "1" ]; then
  # 上色 tiny（piddnad/ddcolor_paper_tiny，ConvNeXt-T）：效果略逊 large、速度快得多。
  # 超分页「tiny（速度优先）」档消费它；缺失时引擎按行报错并提示本命令。
  if have ./colorize/ddcolor_tiny.onnx; then
    echo "✔ colorize/ddcolor_tiny.onnx 已就绪"
  else
    fetch https://huggingface.co/piddnad/ddcolor_paper_tiny/resolve/main/pytorch_model.bin "$MODELS/colorize/ddcolor_paper_tiny.bin"
    python tools/superres/optimize_models.py ddcolor-onnx models/colorize/ddcolor_paper_tiny.bin models/colorize/ddcolor_tiny.onnx
    rm models/colorize/ddcolor_paper_tiny.bin
  fi
fi

# 编辑页智能笔（SAM 2.1 Hiera-tiny, cstr/sam2.1-hiera-tiny-ONNX, Apache-2.0）：
#   sam2_encoder.onnx + sam2_decoder.onnx 两件（编码器/解码器分离导出）。
#   MobileSAM 两件（mobile_sam.onnx / mobile_sam_preprocess.onnx）为 SAM2 缺失时的回落，
#   量小且来源未自动化——缺失时智能笔仍可用（优先走 SAM2），不在此补。
if have ./sam/sam2_encoder.onnx && have ./sam/sam2_decoder.onnx; then
  echo "✔ sam/ 两件已就绪"
else
  mkdir -p "$MODELS/sam"
  have ./sam/sam2_encoder.onnx ||     fetch "https://hf-mirror.com/cstr/sam2.1-hiera-tiny-ONNX/resolve/main/encoder.onnx" "$MODELS/sam/sam2_encoder.onnx"
  have ./sam/sam2_decoder.onnx ||     fetch "https://hf-mirror.com/cstr/sam2.1-hiera-tiny-ONNX/resolve/main/decoder.onnx" "$MODELS/sam/sam2_decoder.onnx"
fi

# AI 模型修补（编辑页抹除「AI 抹除」各档）：
#   LaMa (Carve/LaMa-ONNX 移植 big-lama, Apache-2.0)：定死 512×512 输入，质量优先。
#     常驻的是 rank-5 MatMul 改写版：DirectML 的 GEMM 只吃 rank 2-4，原版 FFC 图在
#     DML Run 阶段报 E_INVALIDARG；改写数值一致，脚本见 tools/superres/lama_dml_fix.py。
#     优先取现成改写版；GitHub 不可达时下原版本地改写（依赖 python onnx，同 AOT 导出段）。
#   MI-GAN (imagingforgood/mi-gan-512-onnx, Apache-2.0)：UINT8 进出、尺寸任意，速度优先。
#   AOT-GAN (researchmm/AOT-GAN-for-Inpainting, Apache-2.0)：轻量均衡，定死 512×512 输入。
#     常驻的是 Places2 权重版：原 Qualcomm 发布用的是 CelebAHQ 权重，大洞会补出人脸。
#     HF NimaBoscarino/aot-gan-places2 的 pytorch_model.bin → tools/superres/export_aot_places2.py
#     导出 opset18 单文件（依赖 torch，与人脸档导出同环境）；归一化/合成路径对齐旧发布。
#   LaMa 漫画 (ogkalu/lama-manga-onnx-dynamic, Apache-2.0，基于 dreMaz/AnimeMangaInpainting)：
#     动漫/线稿特化，动态尺寸（宽高需 8 的倍数，引擎内部补齐）。
#   MAT (HF Acly/MAT 镜像官方 fenglinglwb/MAT Places512 权重, ⚠️ CC BY-NC-4.0 非商用许可)：
#     Transformer 大洞修补，定死 512×512 输入；DML init 实测 E_INVALIDARG，先试 DML 再落 CPU。
#     没有可直接 fetch 的现成 ONNX 发布：取 MAT_Places512_G_fp16.safetensors 后用
#     tools/superres/export_mat_onnx.py 本地转换（依赖 torch/timm/safetensors +
#     fenglinglwb/MAT 架构代码，脚本头有完整步骤）。
#   big-lama (HF smile-forge/big-lama-onnx 固定副本 Craftimon/big-lama-onnx, Apache-2.0)：
#     inpainter/inpainter.onnx 原样常驻（209MB，不做 dequant）；动态 H/W（8 倍数），
#     float 进出，输入 rgb/mask、输出 inpainted（0..1，图内已合成洞外像素），mask 1=洞。
#     Fourier 的 FFT 改写成 matmul ⇒ CPU / GPU 都能跑；引擎仍按 512² 窗口喂图。
#   三件大模型常驻为 weight-fp16 dequant 版（tools/superres/inpaint_dequant.py：权重存
#     fp16 + Cast 回 fp32 计算不变）：体积约减半，洞内 PSNR manga 116dB / lama 62dB /
#     mat 168dB（权重本为 fp16 训练=无损往返），CPU 速度不变，DML 与 CPU 输出一致。
#   ⚠️ 走 hf-mirror.com（国内直连 huggingface.co 不通；有代理想走原站可自行改 URL）。
if have ./inpaint/lama_fp32.onnx && have ./inpaint/migan512.onnx \
   && have ./inpaint/aotgan.onnx \
   && have ./inpaint/lama_manga.onnx && have ./inpaint/biglama_sf.onnx; then
  echo "✔ inpaint/ 五件已就绪"
else
  mkdir -p "$MODELS/inpaint"
  have ./inpaint/lama_fp32.onnx || \
  {
    if ! fetch "https://github.com/mschneider85/silberkorn/releases/download/lama-dml-1/lama_dml.onnx" "$MODELS/inpaint/lama_fp32.onnx"; then
      fetch "https://hf-mirror.com/Carve/LaMa-ONNX/resolve/main/lama_fp32.onnx" "$MODELS/inpaint/lama_fp32_orig.onnx"
      python tools/superres/lama_dml_fix.py models/inpaint/lama_fp32_orig.onnx models/inpaint/lama_fp32.onnx
      rm "$MODELS/inpaint/lama_fp32_orig.onnx"
    fi
    python tools/superres/inpaint_dequant.py "$MODELS/inpaint/lama_fp32.onnx" "$MODELS/inpaint/lama_fp32.onnx"
  }
  have ./inpaint/migan512.onnx || \
    fetch "https://hf-mirror.com/imagingforgood/mi-gan-512-onnx/resolve/main/migan.onnx" "$MODELS/inpaint/migan512.onnx"
  have ./inpaint/aotgan.onnx || \
  {
    fetch "https://hf-mirror.com/NimaBoscarino/aot-gan-places2/resolve/main/pytorch_model.bin" "$MODELS/inpaint/aotgan_places2.pth"
    python tools/superres/export_aot_places2.py models/inpaint/aotgan_places2.pth models/inpaint/aotgan.onnx
    rm "$MODELS/inpaint/aotgan_places2.pth"
  }
  have ./inpaint/lama_manga.onnx || \
    fetch "https://hf-mirror.com/ogkalu/lama-manga-onnx-dynamic/resolve/main/lama-manga-dynamic.onnx" "$MODELS/inpaint/lama_manga.onnx"
  have ./inpaint/biglama_sf.onnx || \
    fetch "$HF_ENDPOINT/Craftimon/big-lama-onnx/resolve/cd817993b5c4d70358a0ce1062e78fa7f4f482d6/inpainter/inpainter.onnx" "$MODELS/inpaint/biglama_sf.onnx" \
      || fetch "https://huggingface.co/Craftimon/big-lama-onnx/resolve/cd817993b5c4d70358a0ce1062e78fa7f4f482d6/inpainter/inpainter.onnx" "$MODELS/inpaint/biglama_sf.onnx"
fi

# 三件大模型常驻 dequant（幂等）：weight-fp16 存储 + Cast 回 fp32 计算不变，体积约减半
have ./inpaint/lama_fp32.onnx && \
  python tools/superres/inpaint_dequant.py "$MODELS/inpaint/lama_fp32.onnx" "$MODELS/inpaint/lama_fp32.onnx"
have ./inpaint/lama_manga.onnx && \
  python tools/superres/inpaint_dequant.py "$MODELS/inpaint/lama_manga.onnx" "$MODELS/inpaint/lama_manga.onnx"
have ./inpaint/mat_places512_single.onnx && \
  python tools/superres/inpaint_dequant.py "$MODELS/inpaint/mat_places512_single.onnx" "$MODELS/inpaint/mat_places512_single.onnx"

# MAT 单独提示（无现成 ONNX 发布，不阻塞其余四件的就绪判定）
have ./inpaint/mat_places512_single.onnx || \
  echo "⚠ 缺 inpaint/mat_places512_single.onnx：按 tools/superres/export_mat_onnx.py 头注释本地转换（产出后再被下方 dequant 步骤减半）"

# 校验现有产物（--ignore-missing：没导 tiny 的环境不算失败）
cd "$MODELS" && sha256sum -c --ignore-missing checksums.sha256
