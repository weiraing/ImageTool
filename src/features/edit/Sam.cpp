#include "features/edit/Sam.h"

#include "features/superres/Onnx.h"

#include <QCoreApplication>
#include <QFileInfo>

#include <cstring>

#include "onnxruntime_c_api.h"

namespace edit {

namespace {

constexpr int kEmbedChannels = 256;    // 编码器输出通道数
constexpr int kEmbedSpatial = 64;
constexpr int kLowRes = 256;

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

bool SamEngine::load(const QString &modelDir)
{
    error_.clear();
    enc_.reset();
    dec_.reset();
    embedding_.clear();
    srcKey_ = 0;
    srcSize_ = QSize();

    const QString prePath = modelDir + QStringLiteral("/mobile_sam_preprocess.onnx");
    const QString decPath = modelDir + QStringLiteral("/mobile_sam.onnx");
    if (!QFileInfo::exists(prePath) || !QFileInfo::exists(decPath)) {
        error_ = QString::fromUtf8("缺少智能笔模型 mobile_sam_preprocess.onnx / mobile_sam.onnx");
        return false;
    }

    enc_ = std::make_unique<superres::OnnxSession>();
    dec_ = std::make_unique<superres::OnnxSession>();
    if (!superres::OnnxSession::loadRuntime(QCoreApplication::applicationDirPath())) {
        error_ = superres::OnnxSession::lastError();
        enc_.reset();
        dec_.reset();
        return false;
    }
    // ⚠️ 强制 CPU：DML 上有 layout 转换与算子数值差异，「与原版对齐」会失去基准；
    if (!enc_->create(prePath, QStringLiteral("cpu"))) {
        error_ = enc_->error();
        enc_.reset();
        return false;
    }
    if (!dec_->create(decPath, QStringLiteral("cpu"))) {
        error_ = dec_->error();
        dec_.reset();
        return false;
    }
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
    // ⚠️ 原版是拉伸（cv::resize 到 1024×720），不是 letterbox。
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

    superres::OnnxSession::TensorDesc in;
    in.name = "input";
    in.shape = {1, 3, kModelH, kModelW};
    in.dtype = ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8;
    in.data = chw.data();

    std::vector<std::vector<float>> outs;
    if (!enc_->runGeneric({in}, {"output"}, outs) || outs.empty()) {
        error_ = enc_->error();
        return false;
    }
    embedding_ = std::move(outs[0]);
    const size_t want = size_t(kEmbedChannels) * kEmbedSpatial * kEmbedSpatial;
    if (embedding_.size() < want) {
        error_ = QString::fromUtf8("编码器输出尺寸异常（%1，期望 %2）")
                     .arg(embedding_.size()).arg(want);
        embedding_.clear();
        return false;
    }

    srcSize_ = sz;
    srcKey_ = rgb.cacheKey();
    // 与原版 ctx->0xc0 / 0xc4 同义：原图坐标 → 模型坐标的比例
    scaleX_ = float(kModelW) / float(sz.width());
    scaleY_ = float(kModelH) / float(sz.height());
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

    std::vector<superres::OnnxSession::TensorDesc> feeds;
    const int kFloat = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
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
    const std::vector<float> &masks = outs[0];
    const size_t plane = size_t(kModelH) * kModelW;
    if (masks.size() < plane) {
        error_ = QString::fromUtf8("解码器输出尺寸异常");
        return QImage();
    }

    // ⚠️⚠️ 原版**只取第 0 片**（不是 argmax(iou)）。见 Sam.h 顶部说明。
    // 先用双线性把**浮点**掩码放到原图尺寸，再按 >0 二值化（与原版同序）。
    std::vector<float> up;
    resizeFloatBilinear(masks.data(), kModelW, kModelH, up,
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
