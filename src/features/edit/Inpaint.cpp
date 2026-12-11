
#include "features/edit/Inpaint.h"
#include "features/edit/InpaintInternal.h"

#include <QImage>

#include <algorithm>
#include <cmath>
#include <vector>

namespace algo {
namespace {

std::vector<quint8> maskToBits(const QImage &mask, int w, int h)
{
    std::vector<quint8> bits(size_t(w) * h, 0);
    if (mask.isNull())
        return bits;
    const QImage m = mask.convertToFormat(QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        const uchar *line = m.constScanLine(y);
        quint8 *dst = bits.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x)
            dst[x] = line[x] > 127 ? 1 : 0;
    }
    return bits;
}

void dilateBits(std::vector<quint8> &bits, int w, int h, int radius)
{
    if (radius <= 0)
        return;
    std::vector<quint8> tmp = bits;
    for (int y = 0; y < h; ++y) {
        quint8 *row = tmp.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            if (bits[size_t(y) * w + x])
                continue;
            const int x0 = std::max(0, x - radius), x1 = std::min(w - 1, x + radius);
            for (int xx = x0; xx <= x1; ++xx) {
                if (bits[size_t(y) * w + xx]) { row[x] = 1; break; }
            }
        }
    }
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            if (tmp[size_t(y) * w + x])
                continue;
            const int y0 = std::max(0, y - radius), y1 = std::min(h - 1, y + radius);
            for (int yy = y0; yy <= y1; ++yy) {
                if (tmp[size_t(yy) * w + x]) { bits[size_t(y) * w + x] = 1; break; }
            }
        }
    }
}

QRect holeBounds(const std::vector<quint8> &bits, int w, int h, int margin)
{
    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        const quint8 *row = bits.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            if (!row[x])
                continue;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    if (maxX < 0)
        return {};
    return QRect(QPoint(std::max(0, minX - margin), std::max(0, minY - margin)),
                 QPoint(std::min(w - 1, maxX + margin), std::min(h - 1, maxY + margin)));
}

} // namespace

QImage removeRegion(const QImage &img, const QImage &mask, const RemoveOptions &opt)
{
    if (img.isNull() || mask.isNull())
        return img;
    const int w = img.width(), h = img.height();
    if (mask.width() != w || mask.height() != h)
        return img;

    QImage work = img.convertToFormat(QImage::Format_ARGB32);
    detail::resetInpaintModelError();   // 防上一轮模型失败的错误串残留误报
    std::vector<quint8> bits = maskToBits(mask, w, h);
    if (opt.dilate > 0)
        dilateBits(bits, w, h, opt.dilate);

    const bool empty = std::none_of(bits.begin(), bits.end(), [](quint8 v) { return v != 0; });
    if (empty)
        return work;

    const int F = std::max(0, opt.feather);
    std::vector<quint8> fillBits = bits;
    std::vector<quint8> alpha;
    QImage orig;                      // 只有开羽化时才留一份原始像素（大图上省一次整幅拷贝）
    if (F > 0) {
        orig = work;
        alpha.assign(bits.size(), 0);
        for (size_t i = 0; i < bits.size(); ++i)
            if (bits[i])
                alpha[i] = 255;
        std::vector<quint8> prev = bits;
        for (int k = 1; k <= F; ++k) {
            std::vector<quint8> cur = prev;
            dilateBits(cur, w, h, 1);
            const int a = std::clamp(int(std::lround(255.0 * (1.0 - double(k) / double(F + 1)))),
                                     0, 255);
            for (size_t i = 0; i < cur.size(); ++i)
                if (cur[i] && !prev[i])
                    alpha[i] = quint8(a);
            prev.swap(cur);
        }
        fillBits.swap(prev);
    }

    // 包围盒外扩 16 像素：扩散/匹配都要读到边界外的已知像素
    const QRect bounds = holeBounds(fillBits, w, h, 16);
    if (bounds.isEmpty())
        return work;

    // 各分支都只读掩码（「原本哪些像素是洞」的不变事实），const 引用、顺序无关；
    // ⚠️ 新增分支保持掩码只读。传 fillBits 而不是 bits：开羽化时洞要往外多填 F 像素（见上）。
    switch (opt.mode) {
    case RemoveMode::Smooth:
        detail::fillSmooth(work, fillBits, w, bounds);
        break;
    case RemoveMode::Edge:
        detail::fillEdge(work, fillBits, w, bounds);
        break;
    case RemoveMode::Texture:
        detail::fillTexture(work, fillBits, w, h);
        break;
    case RemoveMode::Texture2:
        // ⚠️ 与 Texture 不同，这一档**洞外一个像素都不动**（写回处都带「是洞」判据）。
        detail::fillTextureHitpaw(work, fillBits, w, h);
        break;
    case RemoveMode::Sample:
        // ⚠️ 取样修补不用 bounds —— 它从掩码自己重算 job 矩形，洞的包围盒与它无关。
        detail::fillSample(work, fillBits, w, h);
        break;
    case RemoveMode::AiLama:
    case RemoveMode::AiMigan:
    case RemoveMode::AiAnime:
    case RemoveMode::AiAot:
    case RemoveMode::AiMat:
    case RemoveMode::AiBigLama:
        // ⚠️ 模型修补也不用 bounds（自己裁洞+邻域框）；失败时错误串留在 lastInpaintModelError，
        //    work 保持原样，由调用方决定是否提示用户。
        detail::fillModel(work, fillBits, w, h, opt.mode, opt.auxHole);
        break;
    case RemoveMode::PhotoRetouch:
        // ⚠️ 目标软件默认档不认辅助洞（原版管线没有这个概念），失败原因同走模型错误串。
        detail::fillPhotoRetouch(work, fillBits, w, h);
        break;
    case RemoveMode::Count:
        Q_UNREACHABLE();   // 哨兵（见 Inpaint.h），非真实模式；保证 switch 对枚举穷尽（-Wswitch，C2）
    }

    if (F > 0) {
        for (int y = bounds.top(); y <= bounds.bottom(); ++y) {
            QRgb *dst = reinterpret_cast<QRgb *>(work.scanLine(y));
            const QRgb *src = reinterpret_cast<const QRgb *>(orig.constScanLine(y));
            const quint8 *al = alpha.data() + size_t(y) * w;
            for (int x = bounds.left(); x <= bounds.right(); ++x) {
                const int a = al[x];
                if (a == 0 || a == 255)
                    continue;
                const QRgb o = src[x], f = dst[x];
                const int ia = 255 - a;
                dst[x] = qRgba((qRed(o) * ia + qRed(f) * a + 127) / 255,
                               (qGreen(o) * ia + qGreen(f) * a + 127) / 255,
                               (qBlue(o) * ia + qBlue(f) * a + 127) / 255,
                               (qAlpha(o) * ia + qAlpha(f) * a + 127) / 255);
            }
        }
    }
    return work;
}

void releaseInpaintSessions()
{
    detail::releaseModelSessions();
    detail::releasePhotoRetouchSession();
}

int inpaintSessionCountForGate()
{
    return detail::modelSessionCount() + detail::photoRetouchSessionCount();
}

} // namespace algo
