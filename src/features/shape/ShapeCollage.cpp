// 形状拼图的算法实现：① buildShapeMask（形状 → 二值掩膜）② resolveAuto（反解自动参数）
// ⚠️ 原版排布是「patent pending」私有算法，本实现是**行为级复刻** —— 口径/形状/输出结构一致，落点不保证逐像素相同。

#include "features/shape/ShapeAuto.h"
#include "features/shape/ShapeCollage.h"
#include "features/shape/ShapeLayout.h"
#include "features/shape/ShapeMask.h"
#include "features/shape/ShapeMaskGeom.h"
#include "features/shape/ShapeMath.h"
#include "features/shape/ShapeRender.h"

#include "core/image/Resample.h"
#include "core/io/ImageIO.h"

#include <QRandomGenerator>
#include <QVector>
#include <utility>

namespace shapecollage {

// ⚠️ 各族已逐字拆出（用它们的 TU 自己 include 对应头）：


Result create(const QStringList &paths, const Params &p, const std::atomic_bool *cancel,
              const std::function<void(int)> &progress, const FrameSink &onFrame)
{
    Result r;
    if (paths.isEmpty()) {
        r.error = QStringLiteral("请先添加照片");
        return r;
    }

    auto report = [&progress](int v) {
        if (progress)
            progress(v);
    };

    const double repAspect = representativePhotoAspect(paths);
    const double repLongEdge = representativePhotoLongEdge(paths);
    // ⚠️ 必须把**原图长边**一起传进去：原版从照片原始像素出发解缩放（FUN_0043f07c）。
    const Params q = resolveAuto(p, paths.size(), repAspect, repLongEdge);

    const int W = clampi(unitToPx(q.collageW, q.collageUnit), 16, 20000);
    const int H = clampi(unitToPx(q.collageH, q.collageUnit), 16, 20000);
    const int S = clampi(unitToPx(q.photoSize, q.photoUnit), 6, 8000);
    if (double(qint64(W) * qint64(H)) > 2.4e8) {
        r.error = QStringLiteral("拼贴尺寸过大（%1 × %2），请调小一些").arg(W).arg(H);
        return r;
    }

    int want = q.countAll ? paths.size() : q.count;
    want = clampi(want, 1, 20000);

    // ⚠️ 掩膜形状下照片的**画布尺寸** = A0·s，而 s ∝ 1/√(A0·B0) ⇒ 与用户设的「照片尺寸」
    //    **量级无关**（实测 A0 从 208 翻到 832，A 只在 478…580 之间晃）—— 原版真实行为，不是 bug。
    double A0 = 0.0;
    double B0 = 0.0;
    if (q.autoParam == AutoParam::PhotoSize) {
        representativePhotoBox(paths, want, q.sameSize, q.borderPct, A0, B0);
        if (!(A0 > 0.0 && B0 > 0.0))
            photoBox(double(S), repAspect, q.borderPct, A0, B0);   // 读不到图头时兜底
    } else {
        photoBox(double(S), repAspect, q.borderPct, A0, B0);
    }
    double photoScale = 1.0;
    bool maskScaled = false;   // 走了「乘 s」那一支（渲染尺寸要按本体口径算）
    MaskImg geom;
    QImage mask;
    if (q.shape == ShapeKind::Rect || q.shape == ShapeKind::Grid) {
        mask = buildShapeMask(q, QSize(W, H));
    } else {
        // ⚠️ base 的 **QImage** 要留着：§4 的缩放缩的是这张**带反锯齿的原图**（缩完再二值化），见 scaleMaskImg。
        const QImage baseImg = baseShapeImage(q, QSize(W, H));
        MaskImg base;
        buildMaskImg(baseImg, base);
        if (base.valid()) {
            // ⚠️⚠️ 形状缩放 `s`（原版 FUN_0046bf60，模型侧形状对象虚表 slot0）**只在「照片尺寸 =
            const bool autoScale = (q.autoParam == AutoParam::PhotoSize);
            double A = A0;
            double B = B0;
            MaskImg cur = base;
            if (autoScale) {
                const double C = q.spacingPct / 100.0;
                for (int it = 0; it < 4; ++it) {
                    const double s = shapeScale(cur, double(W), double(H), A, B, double(want), C);
                    A *= s;
                    B *= s;
                    if (qAbs(s - 1.0) < 1e-9)
                        break;   // 收敛：原版第二次调用就落在这里（返回 1.0）
                    const int hBox = clampi(H - 2 * roundHalfUp(0.5 * B), 16, H);
                    const int wBox = clampi(int(qint64(hBox) * qint64(base.w) / qint64(base.h)), 16, W);
                    // 源图（带反锯齿）缩到照片框尺寸再二值化，与原生掩膜同口径
                    cur = scaleMaskImg(baseImg, wBox, hBox);
                    if (!cur.valid())
                        cur = base;
                }
            }
            photoScale = (A0 > 0.0) ? A / A0 : 1.0;
            if (autoScale)
                maskScaled = true;   // 只有自动支按「本体 = A_mask/(1+2b)」口径渲染
            double sc = 1.0;
            double ox = 0.0;
            double oy = 0.0;
            int mw = 0;
            int mh = 0;
            double ms = 1.0;
            shapePlace(cur, double(W), double(H), A, B, sc, ox, oy, mw, mh, ms);
            geom = scaleMaskImg(baseImg, mw, mh);
            geom.scale = ms;
            geom.ox = ox;
            geom.oy = oy;
            mask = maskToCanvas(geom, QSize(W, H));
            // ⚠️ maskRect 取**画布呈现尺寸**（= 分配尺寸 × 映射系数；心形 @1200 = 645×575）。
            r.maskRect = QRect(int(ox), int(oy), int(double(mw) * ms), int(double(mh) * ms));
            if (qEnvironmentVariableIsSet("IMTOOL_SHAPE_DBG"))
                fprintf(stderr, "[dbg] create: shape=%d W=%d H=%d want=%d A0=%f B0=%f s=%f A=%f B=%f "
                                "ox=%f oy=%f mw=%d mh=%d ms=%f rect=%dx%d@(%d,%d)\n",
                        int(q.shape), W, H, want, A0, B0, photoScale, A, B, ox, oy, mw, mh, ms,
                        r.maskRect.width(), r.maskRect.height(), r.maskRect.x(), r.maskRect.y());
        } else {
            mask = buildShapeMask(q, QSize(W, H));
            r.maskRect = QRect(0, 0, W, H);
        }
    }
    if (mask.isNull()) {
        r.error = q.shape == ShapeKind::Custom ? QStringLiteral("定制形状读取失败，请重新选择形状图片")
                                               : QStringLiteral("形状参数不合法（文字不能为空）");
        return r;
    }
    report(5);
    if (cancel && cancel->load(std::memory_order_relaxed))
        return r;

    // 照片在画布上的**有效长边**（= 照片本体长边；边框 / 阴影画在本体之外）。
    // ⚠️ 自动支：本体 = A_mask / (1 + 2·border%)（实测 533 = 554.3698/1.04）；**不能**再用 S·s ——
    //    S 是解算值与 A0 不同源，混乘会把照片放大到塞不进掩膜（整盘堆叠的根因之一）。
    const double Sphoto = maskScaled
                              ? A0 * photoScale / (1.0 + 2.0 * q.borderPct / 100.0)
                              : double(S) * photoScale;
    if (qEnvironmentVariableIsSet("IMTOOL_SHAPE_DBG"))
        fprintf(stderr, "[dbg] create: Sphoto=%f (maskScaled=%d S=%f photoScale=%f)\n",
                Sphoto, int(maskScaled), double(S), photoScale);

    struct Src {
        QSize size;
        double maxDim = 1.0;
    };
    QVector<Src> srcs(paths.size());
    for (int i = 0; i < paths.size(); ++i) {
        const QImage probe = algo::loadThumbnail(paths[i], QSize(1024, 1024));
        Src s;
        if (!probe.isNull()) {
            s.size = probe.size();
            s.maxDim = qMax(1.0, double(qMax(probe.width(), probe.height())));
        } else {
            s.size = QSize(1, 1);
        }
        srcs[i] = s;
    }
    report(12);
    if (cancel && cancel->load(std::memory_order_relaxed))
        return r;

    // 等尺寸：每张的长边 = Sphoto；否则：所有照片按同一个系数缩，使平均长边 = Sphoto
    QVector<double> scale(paths.size(), 1.0);
    if (q.sameSize) {
        for (int i = 0; i < paths.size(); ++i)
            scale[i] = Sphoto / srcs[i].maxDim;
    } else {
        double sum = 0.0;
        for (const Src &s : srcs)
            sum += s.maxDim;
        const double mean = sum / qMax(1, int(srcs.size()));
        const double k = Sphoto / qMax(1.0, mean);
        for (int i = 0; i < paths.size(); ++i)
            scale[i] = k;
    }

    QVector<Placement> items;
    items.reserve(want);
    QVector<QImage> thumbs;
    thumbs.resize(paths.size());
    QVector<int> failed;
    for (int i = 0; i < want; ++i) {
        if (cancel && cancel->load(std::memory_order_relaxed))
            return r;
        const int src = i % paths.size();
        QSizeF target(srcs[src].size.width() * scale[src], srcs[src].size.height() * scale[src]);
        if (target.width() < 2.0 || target.height() < 2.0)
            target = QSizeF(qMax(2.0, target.width()), qMax(2.0, target.height()));
        const QSize px(qMax(2, qRound(target.width())), qMax(2, qRound(target.height())));

        const QImage loaded = algo::loadImageScaled(paths[src], QSize(px.width() * 2, px.height() * 2));
        if (loaded.isNull()) {
            if (!failed.contains(src))
                failed.append(src);
            continue;
        }
        thumbs[src] = algo::resampleImage(loaded, px, algo::ScaleAlgo::Auto);
        Placement pl;
        pl.imageIndex = src;
        pl.size = QSizeF(px);
        items.append(pl);
        if (want > 0 && (i % 8 == 0))
            report(12 + int(38.0 * i / want));
    }
    if (items.isEmpty()) {
        r.error = QStringLiteral("照片都无法读取");
        return r;
    }

    {
        QRandomGenerator rng(quint32((q.seed ? q.seed : QRandomGenerator::global()->generate())
                                     ^ 0x2545f4914f6cdd1dull));
        const double rand = clampd(q.randomness / 100.0, 0.0, 1.0);
        for (Placement &it : items) {
            double a = double(q.avgAngle);
            if (q.maxAngle > 0 && rand > 0.0)
                a += (rng.generateDouble() * 2.0 - 1.0) * q.maxAngle * rand;
            it.angle = a;
        }
    }

    // ⚠️ 「图片间距」**不参与**排布：原版内核从不读 C —— 它只影响「图片数目自动」的张数解算。
    QVector<QVector<QPointF>> posFrames;
    QVector<QVector<double>> angFrames;
    QVector<int> pctFrames;
    layoutItems(items, geom, q, QSize(W, H),
                q.seed ? q.seed : QRandomGenerator::global()->generate(),
                q.animate ? &posFrames : nullptr,
                q.animate ? &angFrames : nullptr,
                q.animate ? &pctFrames : nullptr, cancel,
                q.animate ? &onFrame : nullptr);
    if (cancel && cancel->load(std::memory_order_relaxed))
        return r;
    report(80);

    r.image = renderCollage(items, thumbs, q, QSize(W, H), qMax(1, qRound(Sphoto)));
    r.mask = mask;
    r.placements = items;   // 排布内核直接产出的就是公开落位明细，不再另起一趟转换
    // 「逐子图编辑」配套：渲染口径三件套 + 小图随 Result 交出（页面重渲染不复算掩膜缩放推导）。
    r.resolved = q;
    r.canvas = QSize(W, H);
    r.photoPx = qMax(1, qRound(Sphoto));
    r.thumbs = std::move(thumbs);

    // 中间帧：尺寸不变，位置与朝向按记下来的插值结果换掉。末尾补一帧终态。
    if (q.animate && !posFrames.isEmpty()) {
        r.frames.reserve(posFrames.size() + 1);
        for (int f = 0; f < posFrames.size(); ++f) {
            const QVector<QPointF> &pos = posFrames[f];
            const QVector<double> &ang = angFrames.value(f);
            QVector<Placement> fr;
            fr.reserve(r.placements.size());
            for (int i = 0; i < r.placements.size(); ++i) {
                Placement pl = r.placements[i];
                if (i < pos.size())
                    pl.center = pos[i];
                if (i < ang.size())
                    pl.angle = ang[i];
                fr.append(pl);
            }
            r.frames.append(fr);
        }
        r.frames.append(r.placements);
        // 百分比与帧一一对应（末尾终态那一帧 = 100）。
        r.framePct = pctFrames;
        r.framePct.resize(r.frames.size());
        r.framePct[r.frames.size() - 1] = 100;
    }
    if (!failed.isEmpty()) {
        QStringList names;
        for (int idx : failed)
            names << paths[idx];
        r.error = QStringLiteral("有 %1 个文件读取失败，已跳过").arg(names.size());
    }
    report(100);
    return r;
}

} // namespace shapecollage
