#include "features/edit/Sam.h"

#include "infer/OnnxSession.h"
#include "onnxruntime_c_api.h"

#include <QCoreApplication>
#include <QFileInfo>

#include <cstring>
#include <vector>


namespace edit {

namespace {

constexpr int kEmbedChannels = 256;    // 编码器输出通道数
constexpr int kEmbedSpatial = 64;
constexpr int kLowRes = 256;

// ---- SAM2（SAM 2.1 Hiera-tiny）专用常量 ----
constexpr int kSam2High0C = 32;        // high_res_0 [1,32,256,256]
constexpr int kSam2High1C = 64;        // high_res_1 [1,64,128,128]
constexpr int kSam2High1Spatial = 128;
constexpr int kSam2In = 1024;          // 编码器输入边长（= SamEngine::kSam2Size，匿名空间取不到类成员）
// ImageNet 归一化（SAM2 训练口径），(x/255 - mean) / std
constexpr float kSam2Mean[3] = {0.485f, 0.456f, 0.406f};
constexpr float kSam2Std[3] = {0.229f, 0.224f, 0.225f};

// SAM2 编码器输入：拉伸（非 letterbox）到 1024×1024，逐轴选择缩放核——
// 缩小走 area/box 抗锯齿、放大走双线性（两维可以混用，横幅图一缩一放不退化），
// 归一化后直接输出 float CHW（不落 8 位中间层，避免取整损失）。
// ⚠️ 与官方 predictor 的 PIL antialiased bilinear 同口径；box 核是它的标准近似。
void buildSam2Input(const QImage &rgb, std::vector<float> &chw)
{
    const int sw = rgb.width(), sh = rgb.height(), dw = kSam2In, dh = kSam2In;
    const bool downX = (sw > dw);
    const bool downY = (sh > dh);
    std::vector<float> hbuf(size_t(sh) * size_t(dw) * 3);

    // 横向：每个目标像素对源采样（缩小 = 源区间均值，放大 = 半像素中心双线性）
    const float fx = float(sw) / float(dw);
    for (int y = 0; y < sh; ++y) {
        const uchar *srow = rgb.constBits() + size_t(y) * size_t(rgb.bytesPerLine());
        float *hrow = hbuf.data() + size_t(y) * size_t(dw) * 3;
        for (int x = 0; x < dw; ++x) {
            if (downX) {
                int x0 = int(float(x) * fx);
                int x1 = int((float(x) + 1.0f) * fx);
                if (x1 <= x0) x1 = x0 + 1;
                if (x1 > sw) x1 = sw;
                const float wsum = float(x1 - x0);
                float acc[3] = {0.f, 0.f, 0.f};
                for (int sx = x0; sx < x1; ++sx) {
                    const uchar *p = srow + size_t(sx) * 3;
                    acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2];
                }
                hrow[size_t(x) * 3 + 0] = acc[0] / wsum;
                hrow[size_t(x) * 3 + 1] = acc[1] / wsum;
                hrow[size_t(x) * 3 + 2] = acc[2] / wsum;
            } else {
                float sx = (float(x) + 0.5f) * fx - 0.5f;
                if (sx < 0.0f) sx = 0.0f;
                int x0 = int(sx);
                if (x0 > sw - 1) x0 = sw - 1;
                const int x1 = (x0 + 1 < sw) ? x0 + 1 : x0;
                const float wx = sx - float(x0);
                const uchar *p0 = srow + size_t(x0) * 3;
                const uchar *p1 = srow + size_t(x1) * 3;
                float *h = hrow + size_t(x) * 3;
                for (int c = 0; c < 3; ++c) {
                    const float v0 = float(p0[c]);
                    h[c] = v0 + (float(p1[c]) - v0) * wx;
                }
            }
        }
    }

    // 纵向：同上逐轴选核，并就地做 ImageNet 归一化写入 CHW
    const float fy = float(sh) / float(dh);
    for (int y = 0; y < dh; ++y) {
        float *outs[3] = {
            chw.data() + size_t(0) * dw * dh + size_t(y) * dw,
            chw.data() + size_t(1) * dw * dh + size_t(y) * dw,
            chw.data() + size_t(2) * dw * dh + size_t(y) * dw};
        for (int c = 0; c < 3; ++c) {
            for (int x = 0; x < dw; ++x) {
                float v;
                if (downY) {
                    int y0 = int(float(y) * fy);
                    int y1 = int((float(y) + 1.0f) * fy);
                    if (y1 <= y0) y1 = y0 + 1;
                    if (y1 > sh) y1 = sh;
                    float acc = 0.0f;
                    for (int sy = y0; sy < y1; ++sy)
                        acc += hbuf[size_t(sy) * size_t(dw) * 3 + size_t(x) * 3 + size_t(c)];
                    v = acc / float(y1 - y0);
                } else {
                    float sy = (float(y) + 0.5f) * fy - 0.5f;
                    if (sy < 0.0f) sy = 0.0f;
                    int y0 = int(sy);
                    if (y0 > sh - 1) y0 = sh - 1;
                    const int y1 = (y0 + 1 < sh) ? y0 + 1 : y0;
                    const float wy = sy - float(y0);
                    const float v0 = hbuf[size_t(y0) * size_t(dw) * 3 + size_t(x) * 3 + size_t(c)];
                    const float v1 = hbuf[size_t(y1) * size_t(dw) * 3 + size_t(x) * 3 + size_t(c)];
                    v = v0 + (v1 - v0) * wy;
                }
                outs[c][x] = (v / 255.0f - kSam2Mean[c]) / kSam2Std[c];
            }
        }
    }
}

// 8U 多通道双线性缩放（HWC 交错），与 OpenCV cv::resize(INTER_LINEAR) 同一套半像素中心映射。
// ⚠️ 不能换 QImage::scaled：缩小是 area/box、放二值掩码会糊边，与原版对不上，掩码会跑偏。
void resizeBilinearU8(const uchar *src, int sstride, int sw, int sh, int sc,
                      std::vector<uchar> &dst, int dw, int dh)
{
    dst.clear();
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || sc <= 0)
        return;
    dst.resize(size_t(dw) * size_t(dh) * size_t(sc));

    std::vector<float> hbuf(size_t(sh) * size_t(dw) * size_t(sc));
    const float fx = float(sw) / float(dw);
    for (int y = 0; y < sh; ++y) {
        const uchar *srow = src + size_t(y) * size_t(sstride);
        float *hrow = hbuf.data() + size_t(y) * size_t(dw) * size_t(sc);
        for (int x = 0; x < dw; ++x) {
            float sx = (float(x) + 0.5f) * fx - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            int x0 = int(sx);
            if (x0 > sw - 1) x0 = sw - 1;
            const int x1 = (x0 + 1 < sw) ? x0 + 1 : x0;
            const float wx = sx - float(x0);
            const uchar *p0 = srow + size_t(x0) * size_t(sc);
            const uchar *p1 = srow + size_t(x1) * size_t(sc);
            float *h = hrow + size_t(x) * size_t(sc);
            for (int c = 0; c < sc; ++c) {
                const float v0 = float(p0[c]);
                h[c] = v0 + (float(p1[c]) - v0) * wx;
            }
        }
    }

    // 纵向：插值后四舍五入回 8 位（OpenCV 走 11 位定点，逐字节差异最大 1，可忽略）
    const float fy = float(sh) / float(dh);
    const int rowLen = dw * sc;
    for (int y = 0; y < dh; ++y) {
        float sy = (float(y) + 0.5f) * fy - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        int y0 = int(sy);
        if (y0 > sh - 1) y0 = sh - 1;
        const int y1 = (y0 + 1 < sh) ? y0 + 1 : y0;
        const float wy = sy - float(y0);
        const float *r0 = hbuf.data() + size_t(y0) * size_t(rowLen);
        const float *r1 = hbuf.data() + size_t(y1) * size_t(rowLen);
        uchar *out = dst.data() + size_t(y) * size_t(rowLen);
        for (int i = 0; i < rowLen; ++i) {
            const float v = r0[i] + (r1[i] - r0[i]) * wy;
            int iv = int(v + 0.5f);
            if (iv < 0) iv = 0;
            else if (iv > 255) iv = 255;
            out[i] = uchar(iv);
        }
    }
}

// 双线性放大浮点掩码 —— 与 OpenCV cv::resize 放大路径同映射（原版 GetMaskEx 就是 cv::resize）。
void resizeFloatBilinear(const float *src, int sw, int sh,
                         std::vector<float> &dst, int dw, int dh)
{
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) {
        dst.clear();
        return;
    }
    dst.resize(size_t(dw) * size_t(dh));
    const float fx = float(sw) / float(dw);
    const float fy = float(sh) / float(dh);
    for (int y = 0; y < dh; ++y) {
        float sy = (float(y) + 0.5f) * fy - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        int y0 = int(sy);
        if (y0 > sh - 1) y0 = sh - 1;
        const int y1 = (y0 + 1 < sh) ? y0 + 1 : y0;
        const float wy = sy - float(y0);
        const float *r0 = src + size_t(y0) * size_t(sw);
        const float *r1 = src + size_t(y1) * size_t(sw);
        float *out = dst.data() + size_t(y) * size_t(dw);
        for (int x = 0; x < dw; ++x) {
            float sx = (float(x) + 0.5f) * fx - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            int x0 = int(sx);
            if (x0 > sw - 1) x0 = sw - 1;
            const int x1 = (x0 + 1 < sw) ? x0 + 1 : x0;
            const float wx = sx - float(x0);
            const float v0 = r0[x0] + (r0[x1] - r0[x0]) * wx;
            const float v1 = r1[x0] + (r1[x1] - r1[x0]) * wx;
            out[x] = v0 + (v1 - v0) * wy;
        }
    }
}

} // namespace

SamEngine::SamEngine() = default;
SamEngine::~SamEngine() = default;

bool SamEngine::ready() const
{
    return enc_ && enc_->ok() && dec_ && dec_->ok();
}

void SamEngine::releaseCache()
{
    std::vector<float>().swap(embedding_);
    std::vector<float>().swap(highRes0_);
    std::vector<float>().swap(highRes1_);
    srcKey_ = 0;
    srcSize_ = QSize();
}

void SamEngine::releaseSessions()
{
    enc_.reset();
    dec_.reset();
    encFp16_ = false;
    decFp16_ = false;
    releaseCache();
}

bool SamEngine::load(const QString &modelDir)
{
    error_.clear();
    enc_.reset();
    dec_.reset();
    encFp16_ = false;
    decFp16_ = false;
    releaseCache();

    // SAM2 优先（精度更好），MobileSAM 回落保底；文件对不齐就往后备走。
    const QString enc2Path = modelDir + QStringLiteral("/sam2_encoder.onnx");
    const QString dec2Path = modelDir + QStringLiteral("/sam2_decoder.onnx");
    QString prePath = enc2Path;
    QString decPath = dec2Path;
    if (QFileInfo::exists(enc2Path) && QFileInfo::exists(dec2Path)) {
        backend_ = Backend::Sam2;
    } else {
        prePath = modelDir + QStringLiteral("/mobile_sam_preprocess.onnx");
        decPath = modelDir + QStringLiteral("/mobile_sam.onnx");
        if (!QFileInfo::exists(prePath) || !QFileInfo::exists(decPath)) {
            error_ = QString::fromUtf8(
                "缺少智能笔模型 sam2_encoder.onnx / sam2_decoder.onnx"
                "（或 mobile_sam_preprocess.onnx / mobile_sam.onnx）");
            return false;
        }
        backend_ = Backend::MobileSam;
    }

    enc_ = std::make_unique<infer::OnnxSession>();
    dec_ = std::make_unique<infer::OnnxSession>();
    if (!infer::OnnxSession::loadRuntime(QCoreApplication::applicationDirPath())) {
        error_ = infer::OnnxSession::lastError();
        enc_.reset();
        dec_.reset();
        return false;
    }
    // ⚠️ 强制 CPU：DML 上有 layout 转换与算子数值差异，「与原版对齐」会失去基准；
    // 设备优先级（用户口径）：独显/核显（DML）优先，不可用回退纯 CPU。
    // SAM2 两段图 DML/CPU 数值一致（python 实测 diff 1e-5，fp32 噪声级）→ 可安全上 GPU。
    //    IMTOOL_FILLMODEL_DEVICE 可强制指定（排查用）。
    QString device;
    if (const QString env = qEnvironmentVariable("IMTOOL_FILLMODEL_DEVICE"); !env.isEmpty())
        device = env;
    else
        device = QStringLiteral("dml");
    if (!enc_->create(prePath, device)) {
        error_ = enc_->error();
        enc_.reset();
        return false;
    }
    if (!dec_->create(decPath, device)) {
        error_ = dec_->error();
        dec_.reset();
        return false;
    }
    encFp16_ = enc_->inputFp16();
    decFp16_ = dec_->inputFp16();
    return true;
}

bool SamEngine::setImage(const QImage &img)
{
    error_.clear();
    if (img.isNull()) {
        error_ = QString::fromUtf8("图像为空");
        return false;
    }
    if (!ready()) {
        error_ = QString::fromUtf8("智能笔模型未加载");
        return false;
    }

    const QImage rgb = img.convertToFormat(QImage::Format_RGB888);
    // 同一张图重复调用（例如连点几下）直接复用 embedding —— 编码器才是慢的那一步。
    if (!embedding_.empty() && srcKey_ == rgb.cacheKey() && srcSize_ == rgb.size())
        return true;

    const QSize sz = rgb.size();

    std::vector<std::vector<float>> outs;
    if (backend_ == Backend::Sam2) {
        // SAM2：拉伸到 1024×1024（缩小 area 抗锯齿 / 放大双线性）+ ImageNet 归一化，float CHW。
        std::vector<float> chw(size_t(3) * kSam2Size * kSam2Size);
        buildSam2Input(rgb, chw);
        std::vector<uint16_t> chw16;
        const void *encData = chw.data();
        if (encFp16_) {
            chw16 = infer::OnnxSession::halfEncode(chw);
            encData = chw16.data();
        }
        infer::OnnxSession::TensorDesc in;
        in.name = "image";
        in.shape = {1, 3, kSam2Size, kSam2Size};
        in.dtype = encFp16_ ? ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16
                            : ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
        in.data = encData;
        if (!enc_->runGeneric({in}, {"image_embed", "high_res_0", "high_res_1"}, outs)
            || outs.size() < 3) {
            error_ = enc_->error();
            return false;
        }
        const size_t want0 = size_t(kEmbedChannels) * kEmbedSpatial * kEmbedSpatial;
        const size_t want1 = size_t(kSam2High0C) * kLowRes * kLowRes;
        const size_t want2 = size_t(kSam2High1C) * kSam2High1Spatial * kSam2High1Spatial;
        if (outs[0].size() < want0 || outs[1].size() < want1 || outs[2].size() < want2) {
            error_ = QString::fromUtf8("SAM2 编码器输出尺寸异常");
            return false;
        }
        embedding_ = std::move(outs[0]);
        highRes0_ = std::move(outs[1]);
        highRes1_ = std::move(outs[2]);
    } else {
        // MobileSAM：⚠️ 原版是拉伸（cv::resize 到 1024×720），不是 letterbox。
        // ⚠️ 缩放核必须跟 cv::resize(INTER_LINEAR) 对齐，见 resizeBilinearU8() 顶部说明。
        std::vector<uchar> small;
        resizeBilinearU8(rgb.constBits(), int(rgb.bytesPerLine()), rgb.width(), rgb.height(), 3,
                         small, kModelW, kModelH);
        if (small.size() < size_t(3) * kModelW * kModelH) {
            error_ = QString::fromUtf8("图像缩放失败");
            return false;
        }

        std::vector<uint8_t> chw(size_t(3) * kModelW * kModelH);
        for (int c = 0; c < 3; ++c) {
            uint8_t *dst = chw.data() + size_t(c) * kModelW * kModelH;
            for (int y = 0; y < kModelH; ++y) {
                const uchar *line = small.data() + size_t(y) * size_t(kModelW) * 3;
                uint8_t *drow = dst + size_t(y) * kModelW;
                for (int x = 0; x < kModelW; ++x)
                    drow[x] = line[size_t(x) * 3 + size_t(c)];
            }
        }

        infer::OnnxSession::TensorDesc in;
        in.name = "input";
        in.shape = {1, 3, kModelH, kModelW};
        in.dtype = ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8;
        in.data = chw.data();
        if (!enc_->runGeneric({in}, {"output"}, outs) || outs.empty()) {
            error_ = enc_->error();
            return false;
        }
        const size_t want = size_t(kEmbedChannels) * kEmbedSpatial * kEmbedSpatial;
        if (outs[0].size() < want) {
            error_ = QString::fromUtf8("编码器输出尺寸异常（%1，期望 %2）")
                         .arg(outs[0].size()).arg(want);
            return false;
        }
        embedding_ = std::move(outs[0]);
    }

    srcSize_ = sz;
    srcKey_ = rgb.cacheKey();
    // 与原版 ctx->0xc0 / 0xc4 同义：原图坐标 → 模型坐标的比例
    scaleX_ = float(backend_ == Backend::Sam2 ? kSam2Size : kModelW) / float(sz.width());
    scaleY_ = float(backend_ == Backend::Sam2 ? kSam2Size : kModelH) / float(sz.height());
    return true;
}

QImage SamEngine::segment(const QVector<QPoint> &pts, const QVector<int> &labels)
{
    error_.clear();
    if (embedding_.empty() || srcSize_.isEmpty()) {
        error_ = QString::fromUtf8("还没有为当前图像建立特征");
        return QImage();
    }
    if (pts.isEmpty() || pts.size() != labels.size()) {
        error_ = QString::fromUtf8("至少需要一个提示点");
        return QImage();
    }

    const int n = pts.size();
    const size_t nPts = size_t(n);
    std::vector<infer::OnnxSession::TensorDesc> feeds;
    const int kFloat = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
    const int kInt64 = ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64;

    std::vector<float> masks;
    if (backend_ == Backend::Sam2) {
        // SAM2：坐标直接给缩放后的浮点值（不取整），标签是 int64；解码器自带补位点，无需 padding。
        std::vector<float> coords(nPts * 2);
        std::vector<int64_t> labs(nPts);
        for (int i = 0; i < n; ++i) {
            coords[size_t(i) * 2] = float(pts[i].x()) * scaleX_;
            coords[size_t(i) * 2 + 1] = float(pts[i].y()) * scaleY_;
            labs[size_t(i)] = labels[i] ? 1 : 0;
        }
        const int embedDtype = decFp16_ ? ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 : kFloat;
        std::vector<uint16_t> e16, h016, h116, c16;
        if (decFp16_) {
            e16 = infer::OnnxSession::halfEncode(embedding_);
            h016 = infer::OnnxSession::halfEncode(highRes0_);
            h116 = infer::OnnxSession::halfEncode(highRes1_);
            c16 = infer::OnnxSession::halfEncode(coords);
        }
        const void *pEmbed = decFp16_ ? static_cast<const void *>(e16.data()) : embedding_.data();
        const void *pH00 = decFp16_ ? static_cast<const void *>(h016.data()) : highRes0_.data();
        const void *pH11 = decFp16_ ? static_cast<const void *>(h116.data()) : highRes1_.data();
        const void *pCoords = decFp16_ ? static_cast<const void *>(c16.data()) : coords.data();
        feeds.push_back({"image_embed", {1, kEmbedChannels, kEmbedSpatial, kEmbedSpatial},
                         embedDtype, pEmbed});
        feeds.push_back({"high_res_0", {1, kSam2High0C, kLowRes, kLowRes}, embedDtype,
                         pH00});
        feeds.push_back({"high_res_1", {1, kSam2High1C, kSam2High1Spatial, kSam2High1Spatial},
                         embedDtype, pH11});
        feeds.push_back({"point_coords", {1, n, 2}, embedDtype, pCoords});
        feeds.push_back({"point_labels", {1, n}, kInt64, labs.data()});

        std::vector<std::vector<float>> outs;
        // ⚠️ 只取 mask_logits：iou 分数对单掩码路径没用。
        if (!dec_->runGeneric(feeds, {"mask_logits"}, outs) || outs.empty()) {
            error_ = dec_->error();
            return QImage();
        }
        const size_t chan = size_t(kLowRes) * kLowRes;
        if (outs[0].size() < chan * 4) {
            error_ = QString::fromUtf8("SAM2 解码器输出尺寸异常");
            return QImage();
        }
        // ⚠️⚠️ 只取第 0 通道（single-mask 输出），1–3 是 multimask 提案；不是 argmax(iou)。
        masks.assign(outs[0].begin(), outs[0].begin() + std::ptrdiff_t(chan));
    } else {
        std::vector<float> coords(nPts * 2);
        std::vector<float> labs(nPts);
        for (int i = 0; i < n; ++i) {
            // ⚠️ 截断取整（原版是 cvttss2si），不要四舍五入 —— 实测这样与原版掩码最贴。
            coords[size_t(i) * 2] = float(int(float(pts[i].x()) * scaleX_));
            coords[size_t(i) * 2 + 1] = float(int(float(pts[i].y()) * scaleY_));
            labs[size_t(i)] = labels[i] ? 1.0f : 0.0f;
        }
        std::vector<float> zeroMask(size_t(kLowRes) * kLowRes, 0.0f);
        float hasMask = 0.0f;
        // orig_im_size = (H, W) 的模型空间尺寸（原版从 ONNX 元信息读出来就是 [720, 1024]）
        std::vector<float> origSize = {float(kModelH), float(kModelW)};

        feeds.push_back({"image_embeddings", {1, kEmbedChannels, kEmbedSpatial, kEmbedSpatial},
                         kFloat, embedding_.data()});
        feeds.push_back({"point_coords", {1, n, 2}, kFloat, coords.data()});
        feeds.push_back({"point_labels", {1, n}, kFloat, labs.data()});
        feeds.push_back({"mask_input", {1, 1, kLowRes, kLowRes}, kFloat, zeroMask.data()});
        feeds.push_back({"has_mask_input", {1}, kFloat, &hasMask});
        feeds.push_back({"orig_im_size", {2}, kFloat, origSize.data()});

        std::vector<std::vector<float>> outs;
        // ⚠️ 只取 masks：low_res_masks 还有 1 MB，白拷没意义。
        if (!dec_->runGeneric(feeds, {"masks"}, outs) || outs.empty()) {
            error_ = dec_->error();
            return QImage();
        }
        masks = std::move(outs[0]);
    }

    // 两个后端统一语义：只取第 0 片（见 Sam.h 顶部说明），双线性放大浮点掩码到原图尺寸再 >0 二值化。
    // 掩码面尺寸不同：MobileSAM 导出图已上采样到 1024×720，SAM2 是 256×256 低分辨率 logits。
    const int maskW = (backend_ == Backend::Sam2) ? kLowRes : kModelW;
    const int maskH = (backend_ == Backend::Sam2) ? kLowRes : kModelH;
    if (masks.size() < size_t(maskW) * size_t(maskH)) {
        error_ = QString::fromUtf8("解码器输出尺寸异常");
        return QImage();
    }
    std::vector<float> up;
    resizeFloatBilinear(masks.data(), maskW, maskH, up,
                        srcSize_.width(), srcSize_.height());
    if (up.size() < size_t(srcSize_.width()) * size_t(srcSize_.height())) {
        error_ = QString::fromUtf8("掩码放大失败");
        return QImage();
    }
    QImage out(srcSize_, QImage::Format_Grayscale8);
    for (int y = 0; y < out.height(); ++y) {
        uchar *line = out.scanLine(y);
        const float *row = up.data() + size_t(y) * size_t(out.width());
        for (int x = 0; x < out.width(); ++x)
            line[x] = (row[x] > 0.0f) ? uchar(255) : uchar(0);
    }
    return out;
}

} // namespace edit
