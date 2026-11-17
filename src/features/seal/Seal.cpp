#include "features/seal/Seal.h"

#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <functional>
#include <QRandomGenerator>
#include <QStringList>
#include <QtMath>

namespace seal {

namespace {

constexpr qreal kDegPerRad = 180.0 / M_PI;

// 老化/斑点做旧在三个渲染里都要用（定义在下方），先声明。
void applyAging(QImage &img, const QColor &color, int level);
void applySpotAging(QImage &img, int level);
// 做旧边界采样器：t ∈ [0,1) → 边界点；出参 tangent = 该点切向角（弧度）。
// 圆/椭 = 外环椭圆参数式；方 = 边框矩形周长（上→右→下→左）。
using SealBoundaryFn = std::function<QPointF(qreal, qreal *)>;
void applyRoughEdge(QImage &img, const EdgeFx &fx, const SealBoundaryFn &boundary);
void applySecurityPattern(QImage &img, const EdgeFx &fx, const SealBoundaryFn &boundary);

// 字符间距（像素）折算成该半径处的角距（度）。
qreal extraGapDeg(qreal radiusPx, qreal spacingPx)
{
    return spacingPx / qMax<qreal>(1.0, radiusPx) * kDegPerRad;
}

// 一段弧文字：每个字符绕中心转到自己的位置角后落字。topOutward = 字头朝外（主文字），
// 否则字头朝圆心（下弧/内环文字，两者旋转公式不同见各自调用处）；charWidthPct = 字形横向拉伸（100 = 原样，复刻原版「字符宽度」）。
void drawArcText(QPainter &p, const QPointF &center, qreal radius,
                 const QVector<double> &angles, const QString &text, const QFont &font,
                 bool topOutward, int charWidthPct = 100)
{
    p.save();
    p.setFont(font);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    const QFontMetricsF fm(font);
    const qreal stretch = qBound(20, charWidthPct, 400) / 100.0;
    for (int i = 0; i < angles.size() && i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch.isSpace())
            continue;
        const qreal w = fm.horizontalAdvance(ch) * stretch;
        const QPointF pos = polarPoint(center, radius, angles.at(i));
        p.save();
        p.translate(pos);
        p.rotate(topOutward ? 90.0 - angles.at(i) : 270.0 - angles.at(i));
        p.scale(stretch, 1.0);
        // 字形垂直中心落在半径上（0.55 略偏外作光学平衡）——整块偏外的话字符会顶穿外环
        p.drawText(QRectF(-w / 2.0 / stretch, -fm.height() * 0.55, w / stretch, fm.height()),
                   Qt::AlignCenter, QString(ch));
        p.restore();
    }
    p.restore();
}

// 矢量五角星（资源贴图缺失时的兜底，正常路径走中心贴图染色）。
void drawStar(QPainter &p, const QPointF &center, qreal outerR)
{
    // 五角星：外接圆半径 outerR，内圆半径取黄金比 0.382（标准五角星形状）。
    QPolygonF star;
    for (int i = 0; i < 10; ++i) {
        const qreal r = (i % 2 == 0) ? outerR : outerR * 0.382;
        const qreal a = -90.0 + i * 36.0;
        star << QPointF(center.x() + r * qCos(qDegreesToRadians(a)),
                        center.y() + r * qSin(qDegreesToRadians(a)));
    }
    QPen pen = p.pen();
    pen.setWidthF(qMax<qreal>(2.0, outerR * 0.08));
    pen.setJoinStyle(Qt::MiterJoin);
    p.setPen(pen);
    p.setBrush(QBrush(p.pen().color(), Qt::SolidPattern));
    p.drawPolygon(star);
    p.setBrush(Qt::NoBrush);
}

QImage renderRound(const RoundParams &rp, const QFont &font, const QColor &color,
                   const QString &imagePath, const QString &patternDir, int width, int height)
{
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(color);
    pen.setCapStyle(Qt::FlatCap);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    const QPointF c(width / 2.0, height / 2.0);
    // 原版实测：环外径 ≈ 画布短边的 83%，按此定环半径
    const qreal R = qMin(width, height) / 2.0 * 0.86 - rp.ringWidth / 2.0;

    // R 已内缩 ringWidth/2：线宽向外扩的一半正好补回，外径恒定、变粗只向内长
    if (rp.ringWidth > 0) {
        QPen ring(pen);
        ring.setWidthF(rp.ringWidth);
        p.setPen(ring);
        p.drawEllipse(c, R, R);
        p.setPen(pen);
    }
    if (rp.doubleRing && rp.ringWidth > 0) {
        const qreal r2 = R - rp.ringWidth - qMax<qreal>(2.0, rp.ringWidth * 0.6);
        QPen inner(pen);
        inner.setWidthF(qMax<qreal>(1.0, rp.ringWidth / 2.0));
        p.setPen(inner);
        p.drawEllipse(c, r2, r2);
        p.setPen(pen);
    }

    // 内环圈半径 = 显式参数（原由主文字弧派生，跨卡耦合已拆除）；⚠️ 文字弧要给外环让够：字形外缘 ≈ textR + 0.55×行高，太贴边会顶穿双外环。
    // 边距 = 主文字到外环圈的距离（原版固定 4，2026-11-15 起为用户参数 rTextMargin）
    const qreal textR = R - rp.ringWidth / 2.0 - rp.fontSize * 0.75 - rp.textMargin;
    // ri 内缩线宽的一半：线宽向外扩的部分被补回，「半径」即内环外径、变厚只向内长（与外环同口径）
    const qreal ri = rp.innerRadius - rp.innerRingWidth / 2.0;
    if (rp.innerRing && rp.innerRingWidth > 0) {
        QPen ring(pen);
        ring.setWidthF(rp.innerRingWidth);
        p.setPen(ring);
        p.drawEllipse(c, ri, ri);
        p.setPen(pen);
    }

    const QFont mainFont = font;
    if (!rp.mainText.trimmed().isEmpty()) {
        const qreal extraGap = extraGapDeg(textR, rp.charSpacing);
        const QVector<double> angles =
            arcTopAngles(rp.mainText.size(), rp.arcAngle, 0.0, extraGap);
        drawArcText(p, c, textR, angles, rp.mainText, mainFont, true, rp.charWidth);
    }

    // 下弧附文/底部横排/内环文字的落位互相让路：附文占掉的位置，底部横排往下顺延。
    // 未启用的附文（附N ☐ 未勾）视同空串：弧形/平行两种排版都按跳过空附文的既有口径走
    const QString riderTexts[3] = {
        rp.rider1On ? rp.rider1 : QString(),
        rp.rider2On ? rp.rider2 : QString(),
        rp.rider3On ? rp.rider3 : QString(),
    };
    const int riderSizes[3] = {rp.rider1Size, rp.rider2Size, rp.rider3Size};
    const int riderSpacings[3] = {rp.rider1Spacing, rp.rider2Spacing, rp.rider3Spacing};
    const int riderCharWidths[3] = {rp.rider1CharWidth, rp.rider2CharWidth, rp.rider3CharWidth};
    const RiderLayout riderLayouts[3] = {rp.rider1Layout, rp.rider2Layout, rp.rider3Layout};
    const int riderDists[3] = {rp.rider1Dist, rp.rider2Dist, rp.rider3Dist};
    const QFont smallFont = font;

    // 中心图案：预设贴图按印章色染色缩放（复刻原工具 ImageList 四色版本=同图染色的行为）；贴图缺失时 0 号实心五角星退回矢量绘制；图片模式读不到图就留空（validate 已挡大部分）。
    const qreal centerR = R * rp.centerSize / 230.0;
    const QPointF centerC = c;
    qreal patternBottom = c.y();
    if (rp.center == CenterPattern::Image) {
        QImage pic(imagePath);
        if (!pic.isNull()) {
            const qreal side = centerR * 1.6;
            QImage scaled = pic.scaled(qRound(side), qRound(side), Qt::KeepAspectRatio,
                                       Qt::SmoothTransformation);
            p.drawImage(QPointF(centerC.x() - scaled.width() / 2.0,
                                centerC.y() - scaled.height() / 2.0),
                        scaled);
            patternBottom = centerC.y() + scaled.height() / 2.0;
        }
    } else if (rp.centerPreset >= 0 && rp.centerPreset < 24) {
        // 24 号贴图是空白（= 原工具下拉末项「无图案」），直接不画
        const QString file = QStringLiteral("%1/p%2.png")
                                 .arg(patternDir)
                                 .arg(rp.centerPreset, 2, 10, QLatin1Char('0'));
        QImage tile(file);
        if (!tile.isNull()) {
            // 贴图是灰度 ramp（线条=黑、内部=白），逐像素 lerp 到印章色：白色内部保持白色、细线条与过渡灰度随色变 —— 与原工具 ImageList 的染色行为一致
            const qreal side = centerR * 2.0;
            QImage scaled = tile.scaled(qRound(side), qRound(side), Qt::KeepAspectRatio,
                                        Qt::SmoothTransformation);
            QImage tinted = tintPatternTile(scaled, color);
            p.drawImage(QPointF(centerC.x() - tinted.width() / 2.0,
                                centerC.y() - tinted.height() / 2.0),
                        tinted);
            patternBottom = centerC.y() + tinted.height() / 2.0;
        } else if (rp.centerPreset == 0) {
            drawStar(p, centerC, centerR);   // 兜底：0 号 = 实心五角星，无资源环境/门禁仍可出图
            patternBottom = centerC.y() + centerR * 0.81;
        }
    }

    // 附文逐条独立渲染（用户版式）：排列 = 弧形（各自独立弧，半径 = 弧基准 + 中心位移）
    // 或水平（图案下缘起竖排堆叠 + 中心位移）；字距 = 弧走角距增量、水平走 QFont 字距；
    // 字宽 = 逐字横向拉伸；中心位移正 = 向外朝主文字方向、负 = 向中心方向
    // 弧形附文与主体/内环/图案卡解耦（卡片参数互不影响）：跨度按附文自身字宽推导、
    // 半径锚定外环 R 减固定内缩 —— 主体 正文尺寸/字距/夹角/边距、图案卡 印章厚度、
    // 内环卡 厚度都不再牵动附文弧（出厂 = 水平排列，不受本段影响）
    constexpr qreal kRiderArcInset = 3.0 + 44 * 2.3 + 4.0 + 2.0;   // 厚度6/2+正文44×2.3+边距4+内环2
    qreal parallelY = patternBottom + qMax<qreal>(6.0, R * 0.02);
    const qreal riderArcBase = R - kRiderArcInset;
    for (int i = 0; i < 3; ++i) {
        const QString text = riderTexts[i].trimmed();
        if (text.isEmpty())
            continue;
        // 字距统一口径 = 字间像素空隙（0 = 紧排，负 = 重叠收紧），弧形/水平两种排版一致；
        // 不用 Qt letterSpacing（按字计入且含末字后空距，与像素语义对不上）
        QFont f = smallFont;
        f.setPixelSize(qMax(8, riderSizes[i]));
        const QFontMetricsF fm(f);
        const qreal stretch = qBound(20, riderCharWidths[i], 400) / 100.0;
        if (riderLayouts[i] == RiderLayout::Arc) {
            const qreal riderR = riderArcBase + riderDists[i];
            // 弧形跨度按字形实际宽推导：首末字中心距 = (n-1)×字宽 + (n-1)×字距（像素转角距），
            // 字距才真正等于字间像素空隙（固定 144° 基础跨度会把字距淹没在 48°/字的稀排里）
            const qreal advDeg = fm.horizontalAdvance(text.at(0)) * stretch
                                 / qMax<qreal>(1.0, riderR) * kDegPerRad;
            const qreal gapDeg = extraGapDeg(riderR, qreal(riderSpacings[i]));
            drawArcText(p, c, riderR,
                        arcBottomAngles(text.size(),
                                        (text.size() - 1) * advDeg, 0.0, gapDeg),
                        text, f, false, riderCharWidths[i]);
        } else {
            qreal ink = 0.0;
            for (const QChar ch : text)
                ink += fm.horizontalAdvance(ch) * stretch;
            ink += qreal(text.size() - 1) * riderSpacings[i];
            qreal penX = (width - ink) / 2.0;
            const qreal y = parallelY + riderDists[i];
            for (const QChar ch : text) {
                p.save();
                p.translate(penX, y);
                p.scale(stretch, 1.0);
                p.drawText(QPointF(0, fm.ascent()), QString(ch));
                p.restore();
                penX += fm.horizontalAdvance(ch) * stretch + riderSpacings[i];
            }
            parallelY += fm.height() * 1.25;
        }
    }

    // 下弧文字独立小类：字号用自己的 bottomSize（原为 附文一字号×1.1 隐式派生）、
    // 中心位移 = 文字行中心到章心的距离（半径之内，只依赖自身参数与画布）——
    // 附文字号/中心位移、正文字号/边距都不再牵动它
    QFont bottomFont = smallFont;
    bottomFont.setPixelSize(qMax(8, rp.bottomSize));
    const QFontMetricsF bottomFm(bottomFont);
    const qreal bottomY = c.y() + rp.bottomDist - bottomFm.height() / 2.0;
    // 下弧文字与附文同口径：逐字步进（字距 = 字间像素空隙、字宽 = % 拉伸），
    // 中心位移 = 相对环底锚点的上下偏移（正 = 远离章心向环底下移）
    const QString bottomTrim = rp.bottomText.trimmed();
    const qreal bStretch = qBound(20, rp.bottomCharWidth, 400) / 100.0;
    qreal bottomInk = 0.0;
    if (!bottomTrim.isEmpty()) {
        for (const QChar ch : bottomTrim)
            bottomInk += bottomFm.horizontalAdvance(ch) * bStretch;
        bottomInk += qreal(bottomTrim.size() - 1) * rp.bottomSpacing;
        qreal penX = (width - bottomInk) / 2.0;
        const qreal y = bottomY;
        p.setFont(bottomFont);
        for (const QChar ch : bottomTrim) {
            p.save();
            p.translate(penX, y);
            p.scale(bStretch, 1.0);
            p.drawText(QPointF(0, bottomFm.ascent()), QString(ch));
            p.restore();
            penX += bottomFm.horizontalAdvance(ch) * bStretch + rp.bottomSpacing;
        }
    }
    // 对比线是独立开关：下弧文字为空时也要画，否则勾了却什么都没有；贴下弧文字行两侧随位移
    if (rp.guideLines && rp.guideLineLength > 0) {
        const qreal lineY = bottomY + bottomFm.height() / 2.0 + rp.guideShift;
        const qreal gap = bottomTrim.isEmpty()
                              ? qMax<qreal>(8.0, R * 0.06)
                              : bottomInk / 2.0 + 8.0;
        QPen guide(pen);
        guide.setWidthF(qMax<qreal>(1.0, rp.guideLineWidth));
        guide.setCapStyle(Qt::FlatCap);
        p.setPen(guide);
        p.drawLine(QPointF(c.x() - gap - rp.guideLineLength, lineY),
                   QPointF(c.x() - gap, lineY));
        p.drawLine(QPointF(c.x() + gap, lineY),
                   QPointF(c.x() + gap + rp.guideLineLength, lineY));
        p.setPen(pen);
    }

    // 内环文字独立小类：距离 = 文字中心到章心的距离（半径之内）、位置 = 内环内上弧/下弧
    // （出厂下弧，字头朝章心）、字距独立、跨度按字宽自动推导、字宽恒 100%；
    // 内环圈半径为显式参数（innerRadius），与文字位置互不影响
    if (rp.innerRing && !rp.innerText.trimmed().isEmpty()) {
        QFont f = smallFont;
        f.setPixelSize(qMax(8, rp.innerFontSize));
        f.setBold(rp.innerBold);
        const QFontMetricsF ifm(f);
        const qreal innerTextR = rp.innerDist;
        const qreal advDeg = ifm.horizontalAdvance(rp.innerText.at(0))
                             / qMax<qreal>(1.0, innerTextR) * kDegPerRad;
        const qreal extraGap = extraGapDeg(innerTextR, qreal(rp.innerSpacing));
        if (rp.innerPos == InnerPos::Top) {
            drawArcText(p, c, innerTextR,
                        arcTopAngles(rp.innerText.size(),
                                     (rp.innerText.size() - 1) * advDeg, 0.0, extraGap),
                        rp.innerText, f, true, 100);
        } else {
            drawArcText(p, c, innerTextR,
                        arcBottomAngles(rp.innerText.size(),
                                        (rp.innerText.size() - 1) * advDeg, 0.0, extraGap),
                        rp.innerText, f, false, 100);
        }
    }

    p.end();
    const auto roundBoundary = [c, R](qreal t, qreal *tangent) {
        const qreal a = t * 2 * M_PI;
        *tangent = qAtan2(qCos(a), -qSin(a));   // 圆切向 = 半径角 + 90°
        return QPointF(c.x() + R * qCos(a), c.y() + R * qSin(a));
    };
    applyRoughEdge(img, rp.edge, roundBoundary);
    applySecurityPattern(img, rp.edge, roundBoundary);
    if (rp.aging)
        applyAging(img, color, rp.agingLevel);
    if (rp.spotAging)
        applySpotAging(img, rp.spotLevel);
    return img;
}


// 站方方形章（raybyte /api/tools/stamp/square/render 口径，直调其接口同字重复标定）：
// 画布 = 印面边长 + 20（四周 10px 透明 padding，站方 SQUARE_LOGICAL_PADDING = 10）。
// 外边线 = 矩形 (10,10,size,size) 内侧描边；双线边框开时内边线再内缩「外线+间距」。
// 文字网格：槽位总跨 = size − 2·inset − 4（inset = 边线组相对印面边缘的内缩，含 2px/边余量，
// ⚠️ 不扣 10px padding —— 槽位可侵入 padding 区），以印面中心对称展开；
// 列距 = 跨 ÷ 列数、行距 = 跨 ÷ 行数；列数 = ceil(√n)、行数 = ceil(n/列数)；
// 自动字号 = 槽距 × 0.92（同字重复实测：180/槽距80→≈74、240/槽距110→≈101）；手动字号不钳制。
QImage renderSquare(const SquareParams &sp, const QFont &font, const QColor &color, int size)
{
    constexpr int kPad = 10;
    const int canvas = size + kPad * 2;
    QImage img(canvas, canvas, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    int inset = 0;   // 边线组相对印面边缘的总内缩
    if (sp.outerBorder > 0) {
        const qreal ow = qBound(1, sp.outerBorder, 10);
        const qreal half = ow / 2.0;
        p.setPen(QPen(color, ow));
        p.drawRect(QRectF(kPad + half, kPad + half, size - ow, size - ow));
        inset += qRound(ow);
    }
    if (sp.doubleBorder && sp.innerBorder > 0) {
        const qreal iw = qBound(1, sp.innerBorder, 5);
        const qreal gap = qMax(0, sp.borderGap);
        const qreal half = iw / 2.0;
        p.setPen(QPen(color, iw));
        p.drawRect(QRectF(kPad + inset + gap + half, kPad + inset + gap + half,
                          size - 2 * (inset + gap) - iw, size - 2 * (inset + gap) - iw));
        inset += qRound(gap + iw);
    }

    const QString text = sp.text;
    if (!text.trimmed().isEmpty()) {
        const int n = text.size();
        const int cols = n == 1 ? 1 : qCeil(qSqrt(n));
        const int rows = qCeil(n / qreal(cols));
        const qreal span = size - 2.0 * inset - 4.0;
        const qreal pitchH = span / cols;
        const qreal pitchV = span / rows;
        const qreal fs = sp.fontSize > 0 ? sp.fontSize : pitchH * 0.92;
        QFont f = font;
        f.setPixelSize(qMax(4, qRound(fs)));
        p.setFont(f);
        const QFontMetricsF fm(f);

        const qreal cx0 = kPad + size / 2.0;   // 印面中心 = 画布中心
        const qreal cy0 = kPad + size / 2.0;
        const QVector<QPoint> cells = squareGridCells(n);
        for (int i = 0; i < n; ++i) {
            const QPoint cell = cells.at(i);
            // col = 行内自右数列号：屏幕 x 从左往右增 ⇒ 用 (cols-1-col) 镜像；网格按中心对称展开
            const qreal cx = cx0 + ((cols - 1 - cell.x()) - (cols - 1) / 2.0) * pitchH;
            const qreal cy = cy0 + (cell.y() - (rows - 1) / 2.0) * pitchV;
            const QString ch = QString(text.at(i));
            const qreal w = fm.horizontalAdvance(ch);
            // 垂直按 em 盒居中（对齐站方 Skia textBaseline=middle）；按 -ascent/2 摆会把
            // 整格字抬高约 0.7 个字号，首行直接裁出画布顶
            p.drawText(QPointF(cx - w / 2.0, cy + (fm.ascent() - fm.descent()) / 2.0), ch);
        }
    }

    p.end();
    // 方章沿边框矩形外缘周长撒斑（站方原样传椭圆 ⇒ 咬环只擦到四边中点，方形章等于无效）
    const auto squareBoundary = [kPad, size](qreal t, qreal *tangent) {
        const qreal d = t * size * 4.0;   // 周长 = 4×size，顺时针 上→右→下→左
        if (d < size) {
            *tangent = 0.0;
            return QPointF(kPad + d, kPad);
        }
        if (d < size * 2) {
            *tangent = M_PI / 2.0;
            return QPointF(kPad + size, kPad + (d - size));
        }
        if (d < size * 3) {
            *tangent = M_PI;
            return QPointF(kPad + size - (d - size * 2), kPad + size);
        }
        *tangent = -M_PI / 2.0;
        return QPointF(kPad, kPad + size - (d - size * 3));
    };
    applyRoughEdge(img, sp.edge, squareBoundary);
    applySecurityPattern(img, sp.edge, squareBoundary);
    if (sp.aging)
        applyAging(img, color, sp.agingLevel);
    if (sp.spotAging)
        applySpotAging(img, sp.spotLevel);
    return img;
}

} // namespace

QVector<double> arcTopAngles(int count, double spanDeg, double offsetDeg, double extraGapDeg)
{
    QVector<double> angles;
    if (count <= 0)
        return angles;
    if (count == 1)   // 单字无弧可铺，停在弧心（否则 240° 夹角会把孤字甩到 -30°）
        return {90.0 + offsetDeg};
    // extraGap 允许为负（内环字距「负 = 收紧」），总跨度钳 ≥0 防字符序反转；主文字只传 ≥0
    const double eff = qMax(0.0, qMax(0.0, spanDeg) + qMax(0, count - 1) * extraGapDeg);
    const double step = eff / (count - 1);
    angles.reserve(count);
    for (int i = 0; i < count; ++i)
        angles << 90.0 + offsetDeg + eff / 2.0 - i * step;
    return angles;
}

QVector<double> arcBottomAngles(int count, double spanDeg, double offsetDeg, double extraGapDeg)
{
    QVector<double> angles;
    if (count <= 0)
        return angles;
    if (count == 1)
        return {270.0 - offsetDeg};
    // extraGap 允许为负（附文字距「负 = 收紧」）：负值把字符间角距压小，总跨度钳 ≥0
    // 防字符序反转；主文字/内环只传 ≥0（charSpacing 无负档），行为不变
    const double eff = qMax(0.0, qMax(0.0, spanDeg) + qMax(0, count - 1) * extraGapDeg);
    const double step = eff / (count - 1);
    angles.reserve(count);
    for (int i = 0; i < count; ++i)
        angles << 270.0 - offsetDeg - eff / 2.0 + i * step;
    return angles;
}

QPointF polarPoint(const QPointF &center, qreal radius, double angleDeg)
{
    const double rad = qDegreesToRadians(angleDeg);
    return QPointF(center.x() + radius * qCos(rad), center.y() - radius * qSin(rad));
}

// 站方网格：列数 = ceil(√n)；第 i 字 = (行内自右数列号, 行号)。行优先、每行右→左、行自上而下
// （站方注释「右上→左上→右下→左下」），末行不满时右侧照常占位、左侧留空（5 字 = 下行右 2 格）。
QVector<QPoint> squareGridCells(int charCount)
{
    QVector<QPoint> cells;
    if (charCount <= 0)
        return cells;
    const int cols = qCeil(qSqrt(charCount));
    cells.reserve(charCount);
    for (int i = 0; i < charCount; ++i)
        cells << QPoint(i % cols, i / cols);
    return cells;
}

QImage tintPatternTile(const QImage &grayTile, const QColor &color)
{
    QImage out(grayTile.size(), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    const int cr = color.red(), cg = color.green(), cb = color.blue();
    for (int y = 0; y < grayTile.height(); ++y) {
        const QRgb *src = reinterpret_cast<const QRgb *>(grayTile.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < grayTile.width(); ++x) {
            const QRgb s = src[x];
            const int a = qAlpha(s);
            if (a == 0)
                continue;
            const int t = qRed(s);   // 灰度 ramp：t=0 全色 … t=255 白
            const int r = cr + (255 - cr) * t / 255;
            const int g = cg + (255 - cg) * t / 255;
            const int b = cb + (255 - cb) * t / 255;
            dst[x] = qRgba(r, g, b, a);
        }
    }
    return out;
}

// ── 椭圆章 / 私章篆刻（复刻 raybyte.cn/tools/stamp，几何与其源码逐项对齐）──────────

QVector<EllipseGlyph> ellipseArcGlyphs(int charCount, qreal erx, qreal ery,
                                       double centerAngleRad, double fontSize,
                                       double letterSpacing, bool flip)
{
    QVector<EllipseGlyph> glyphs;
    if (charCount <= 0)
        return glyphs;
    // 中心角处的椭圆弧速 ds/dt = sqrt((rx·sin t)² + (ry·cos t)²)（站方只在中心角算一次）
    const qreal avgSpeed = qSqrt(qPow(erx * qSin(centerAngleRad), 2)
                                 + qPow(ery * qCos(centerAngleRad), 2));
    const double step = (fontSize + letterSpacing) / qMax<qreal>(0.01, avgSpeed);
    const double totalT = step * charCount;
    const double startT = centerAngleRad - totalT / 2.0 + step / 2.0;
    for (int i = 0; i < charCount; ++i) {
        const double t = startT + step * i;
        EllipseGlyph g;
        g.pos = QPointF(erx * qCos(t), ery * qSin(t));
        // 椭圆外法线角：(cos t/rx, sin t/ry) 归一化方向；字头朝外/朝心各加/减 90°
        const double normalAngle = qAtan2(qSin(t) / ery, qCos(t) / erx);
        g.rotateRad = flip ? normalAngle - M_PI / 2.0 : normalAngle + M_PI / 2.0;
        glyphs.append(g);
    }
    return glyphs;
}

QVector<QPointF> personalCells(int charCount)
{
    // 站方排布（/api/.../irregular/render 以楷体一二三四实证，005/010/001 三模板一致）：行优先、每行右→左、行自上而下；
    // 4 字 = 上行「一(右)二(左)」/ 下行「三(右)四(左)」；2 字 = 单行右→左（徐兴 显示为「兴徐」）；3 字 = 上行 2 字 + 下行 1 字居中；1 字居中；
    // >4 字站方 HTTP 400 拒绝（validate 拦截，此处 clamp 兜底）。
    const QPointF kR(1, 0), kL(-1, 0), kRT(1, -1), kLT(-1, -1), kRB(1, 1), kLB(-1, 1);
    QVector<QPointF> cells;
    if (charCount <= 0)
        return cells;
    if (charCount == 1) {
        cells << QPointF(0, 0);
    } else if (charCount == 2) {
        cells << kR << kL;
    } else if (charCount == 3) {
        cells << kRT << kLT << QPointF(0, 1);   // 上行右→左 + 下行居中
    } else if (charCount == 4) {
        cells << kRT << kLT << kRB << kLB;
    } else {
        cells << kRT << kLT << kRB << kLB;      // 超限兜底：只取前 4 字位
    }
    return cells;
}

namespace {

// 沿椭圆弧落字（glyphs = ellipseArcGlyphs 的结果）。chars 传**绘制顺序**的文字（底部弧由调用方先把字符顺序反转，站方口径）。
void drawEllipseArcText(QPainter &p, const QPointF &center, const QVector<EllipseGlyph> &glyphs,
                        const QString &chars, const QFont &font, const QColor &color)
{
    p.save();
    p.setFont(font);
    p.setPen(color);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    const QFontMetricsF fm(font);
    for (int i = 0; i < glyphs.size() && i < chars.size(); ++i) {
        const QChar ch = chars.at(i);
        if (ch.isSpace())
            continue;
        const qreal w = fm.horizontalAdvance(ch);
        p.save();
        p.translate(center + glyphs.at(i).pos);
        p.rotate(qRadiansToDegrees(glyphs.at(i).rotateRad));
        // 字形垂直中心落在弧上（站方 textBaseline = middle 口径）
        p.drawText(QRectF(-w / 2.0, -fm.height() / 2.0, w, fm.height()),
                   Qt::AlignHCenter | Qt::AlignVCenter, QString(ch));
        p.restore();
    }
    p.restore();
}

// 老化（站方 applyRoughEffect 移植）：已着墨区随机擦除/加深、空白区散噪渍，再叠 2~10 条贯穿画布的二次曲线「噪线」，
// 噪线只在与印章 alpha 重叠处擦除（蒙版裁剪）；⚠️ 随机数用固定种子 —— 同参数渲染结果必须稳定（预览防抖重渲不闪变、门禁可断言）。
void applyAging(QImage &img, const QColor &color, int level)
{
    const qreal t = qBound(0, level, 100) / 100.0;
    const qreal intensity = t * t;
    // 擦除概率 5%~45%、擦后 alpha 上限 0.6~0.1、加深概率 2%~15%、加深量 20~80、空白噪点概率 0.1%~1.5%、噪点 alpha 上限 30~120（逐项 = 站方曲线）
    const qreal eraseProb = 0.05 + 0.40 * intensity;
    const qreal eraseAlphaMax = 0.6 - 0.5 * intensity;
    const qreal darkenProb = 0.02 + 0.13 * intensity;
    const int darkenAmount = qRound(20 + 60 * intensity);
    const qreal noiseProb = 0.001 + 0.014 * intensity;
    const int noiseAlphaMax = qRound(30 + 90 * intensity);

    img = img.convertToFormat(QImage::Format_ARGB32);   // 退预乘：直接改 alpha 不破坏颜色
    QRandomGenerator rng(0x5EA12026);                   // 固定种子
    for (int y = 0; y < img.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            QRgb &px = line[x];
            const int a = qAlpha(px);
            if (a > 50) {
                qreal na = a;
                if (rng.generateDouble() < eraseProb)
                    na *= rng.generateDouble() * eraseAlphaMax;
                if (rng.generateDouble() < darkenProb)
                    na = qMin<qreal>(255, na + darkenAmount);
                px = qRgba(qRed(px), qGreen(px), qBlue(px), qRound(na));
            } else if (a == 0) {
                if (rng.generateDouble() < noiseProb) {
                    px = qRgba(color.red(), color.green(), color.blue(),
                               qRound(rng.generateDouble() * noiseAlphaMax));
                }
            }
        }
    }

    // 噪线：白线画在临时画布 → 只在与印章 alpha>30 重叠处按线 alpha 擦除
    const int lineCount = qRound(2 + 8 * intensity);
    const QVector<quint8> stampAlpha([&img] {
        QVector<quint8> a(img.width() * img.height());
        for (int y = 0; y < img.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x)
                a[y * img.width() + x] = quint8(qAlpha(line[x]));
        }
        return a;
    }());

    QImage lines(img.size(), QImage::Format_ARGB32);
    lines.fill(Qt::transparent);
    {
        QPainter lp(&lines);
        lp.setRenderHint(QPainter::Antialiasing, true);
        for (int li = 0; li < lineCount; ++li) {
            QPen pen(Qt::white);
            pen.setWidthF(1 + 2 * rng.generateDouble() * intensity);
            pen.setColor(QColor(255, 255, 255, qRound(255 * (0.5 + 0.5 * intensity))));
            lp.setPen(pen);
            const int side = rng.bounded(4);
            QPointF from, to;
            switch (side) {
            case 0: from = QPointF(rng.generateDouble() * img.width(), 0); break;
            case 1: from = QPointF(img.width(), rng.generateDouble() * img.height()); break;
            case 2: from = QPointF(rng.generateDouble() * img.width(), img.height()); break;
            default: from = QPointF(0, rng.generateDouble() * img.height()); break;
            }
            to = QPointF(img.width() - from.x() + (rng.generateDouble() - 0.5) * img.width() * 0.4,
                         img.height() - from.y() + (rng.generateDouble() - 0.5) * img.height() * 0.4);
            const QPointF mid(img.width() / 2.0 + (rng.generateDouble() - 0.5) * img.width() * 0.3,
                              img.height() / 2.0 + (rng.generateDouble() - 0.5) * img.height() * 0.3);
            QPainterPath path;
            path.moveTo(from);
            path.quadTo(mid, to);
            lp.strokePath(path, pen);
        }
    }
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *ll = reinterpret_cast<const QRgb *>(lines.constScanLine(y));
        QRgb *ol = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const int lineA = qAlpha(ll[x]);
            const quint8 baseA = stampAlpha[y * img.width() + x];
            if (baseA > 30 && lineA > 0) {
                const qreal eraseFactor = 1.0 - (lineA / 255.0) * (0.6 + 0.4 * intensity);
                ol[x] = qRgba(qRed(ol[x]), qGreen(ol[x]), qBlue(ol[x]),
                              qRound(qAlpha(ol[x]) * qMax(0.0, eraseFactor)));
            }
        }
    }
    img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

// 毛边（drawstamp addRoughEdge 移植 + 形状边界适配）：沿印章外边界等分 points 个采样位，
// 每位掷（1−概率）命中一枚 destination-out 全透擦除圆斑，斑心贴边界（半咬出缺口）——
// 斑径 = width×mmPx ×（1 + rand×(height−1)×rand）（height 放大随机深度；站方原式
// maxDepth = 线宽×height×0.01 使高度形同虚设，改挂到基础斑径上才真可控）。
// ⚠️ 边界回调按形状给：圆/椭 = 外环椭圆，方 = 边框矩形周长——椭圆咬环在矩形章上只会
// 擦到四边中点（站方原样），方章必须沿矩形周长撒斑才有效。固定种子免刷新。
void applyRoughEdge(QImage &img, const EdgeFx &fx, const SealBoundaryFn &boundary)
{
    if (!fx.roughEdge)
        return;
    const qreal mmPx = qMax(img.width(), img.height()) / 40.0;   // 40mm 印章口径：1mm ≈ 10px
    const qreal base = fx.roughEdgeWidth * mmPx;
    const qreal extra = base * qMax<qreal>(0.0, fx.roughEdgeHeight - 1.0);
    QRandomGenerator rng(0x8E0F7E1C);   // 固定种子（毛边）
    QPainter p(&img);
    p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    for (int u = 0; u < fx.roughEdgePoints; ++u) {
        qreal tangent = 0;
        QPointF pt = boundary(qreal(u) / fx.roughEdgePoints, &tangent);
        if (rng.generateDouble() <= fx.roughEdgeProbability)
            continue;                       // 站方：rand > 概率 才生斑（值越大缺口越少）
        // 偏移沿外法线（顺时针行走 ⇒ 外法向 = 切向 −90°）：正 = 向外、负 = 向内
        pt += QPointF(qSin(tangent), -qCos(tangent)) * fx.roughEdgeShift;
        const qreal r = base + rng.generateDouble() * extra * rng.generateDouble();
        p.drawEllipse(pt, r, r);
    }
    p.end();
}

// 防伪纹路（drawstamp drawSecurityPattern 移植 + 形状边界适配）：沿印章外边界随机取
// count 个点，各画一条「切向 ± 角度范围抖动」的 destination-out 擦除细线 —— 边线上的
// 刻痕断口（防伪特征）。切向由边界回调给出（圆/椭 = 椭圆切向导数，方 = 边向）。
void applySecurityPattern(QImage &img, const EdgeFx &fx, const SealBoundaryFn &boundary)
{
    if (!fx.securityPattern)
        return;
    const qreal mmPx = qMax(img.width(), img.height()) / 40.0;   // 40mm 印章口径
    QRandomGenerator rng(0x5EC9C17);    // 固定种子（防伪纹路）
    QPainter p(&img);
    p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(Qt::white);
    pen.setWidthF(qMax<qreal>(1.0, fx.securityPatternWidth * mmPx));
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    const qreal angleRange = fx.securityPatternAngleRange * M_PI / 180.0;
    for (int i = 0; i < fx.securityPatternCount; ++i) {
        qreal tangent = 0;
        const QPointF pt = boundary(rng.generateDouble(), &tangent);
        const qreal lineAngle = tangent + (rng.generateDouble() - 0.5) * angleRange;
        const qreal half = fx.securityPatternLength * mmPx / 2.0;
        p.drawLine(QPointF(pt.x() - half * qCos(lineAngle), pt.y() - half * qSin(lineAngle)),
                   QPointF(pt.x() + half * qCos(lineAngle), pt.y() + half * qSin(lineAngle)));
    }
    p.end();
}

// 斑点腐蚀（drawstamp.com/maker addAgingEffect + addCircularNoise 移植）：着墨区（画布中心
// 半径内 alpha>0 的像素）撒圆形擦除斑 —— 每个候选点按种子分档：40% 擦小斑（直径 1~4px，
// α 减 0~200×强度）、5% 擦强斑（直径 2~7px，α 减 5~250×强度）、20% 单点褪色（α 减
// 0~50×强度）；只擦不加深，与老化（applyAging）可叠加；⚠️ 固定种子 —— 同参数渲染必须稳定。
void applySpotAging(QImage &img, int level)
{
    const qreal t = qBound(0, level, 100) / 100.0;
    const int w = img.width(), h = img.height();
    const qreal cx = w / 2.0, cy = h / 2.0;
    const qreal maxR2 = (qMax(w, h) / 2.0) * (qMax(w, h) / 2.0);
    img = img.convertToFormat(QImage::Format_ARGB32);   // 退预乘：直接改 alpha 不破坏颜色
    struct Spot {
        int x, y;
        qreal size, noise;              // 小斑：直径与 α 减量
        qreal strongSize, strongNoise;  // 强斑：直径与 α 减量
        qreal fade;                     // 褪色 α 减量
        bool small, strong, fadeOn;
    };
    QList<Spot> spots;
    QRandomGenerator rng(0xD57A4E01);   // 固定种子（斑点腐蚀）
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            if (qAlpha(line[x]) <= 0)
                continue;
            const qreal dx = x + 0.5 - cx, dy = y + 0.5 - cy;
            if (dx * dx + dy * dy > maxR2)
                continue;
            // 站方每候选点固定顺序六次 roll：斑径/斑量/强斑径/强斑量/褪色量/档位种子
            const qreal size = rng.generateDouble() * 3 + 1;
            const qreal noise = rng.generateDouble() * 200 * t;
            const qreal strongSize = rng.generateDouble() * 5 + 2;
            const qreal strongNoise = rng.generateDouble() * 250 * t + 5;
            const qreal fade = rng.generateDouble() * 50 * t;
            const qreal seed = rng.generateDouble();
            spots.append({x, y, size, noise, strongSize, strongNoise, fade,
                          seed < 0.4, seed < 0.05, seed < 0.2});
        }
    }
    auto eraseDisc = [&img, w, h](qreal px, qreal py, qreal size, qreal amount) {
        const int half = qCeil(size / 2.0);
        const qreal r2 = size * size / 4.0;
        for (int dy = -half; dy <= half; ++dy) {
            for (int dx = -half; dx <= half; ++dx) {
                if (dx * dx + dy * dy > r2)
                    continue;
                const int ix = qRound(px) + dx, iy = qRound(py) + dy;
                if (ix < 0 || ix >= w || iy < 0 || iy >= h)
                    continue;
                QRgb &pxl = *reinterpret_cast<QRgb *>(img.scanLine(iy) + ix * 4);
                pxl = qRgba(qRed(pxl), qGreen(pxl), qBlue(pxl),
                            qMax(0, qAlpha(pxl) - qRound(amount)));
            }
        }
    };
    for (const Spot &s : spots) {
        if (s.small)
            eraseDisc(s.x, s.y, s.size, s.noise);
        if (s.strong)
            eraseDisc(s.x, s.y, s.strongSize, s.strongNoise);
        if (s.fadeOn) {
            QRgb &pxl = *reinterpret_cast<QRgb *>(img.scanLine(s.y) + s.x * 4);
            pxl = qRgba(qRed(pxl), qGreen(pxl), qBlue(pxl),
                        qMax(0, qAlpha(pxl) - qRound(s.fade)));
        }
    }
    img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

QImage renderEllipse(const EllipseParams &ep, const QFont &baseFont, const QColor &color,
                     int width, int height)
{
    constexpr int kPadding = 10;    // 站方：本体四周 10px 透明 padding
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    const qreal cw = width - 2.0 * kPadding;
    const qreal ch = height - 2.0 * kPadding;
    const QPointF center(width / 2.0, height / 2.0);
    const qreal rx = cw / 2.0 - ep.outerBorder / 2.0;
    const qreal ry = ch / 2.0 - ep.outerBorder / 2.0;

    // 外环 / 可选内环（内环半径 = 外环 - 间距，线宽独立）
    p.setPen(QPen(color, ep.outerBorder, Qt::SolidLine, Qt::FlatCap));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(center, rx, ry);
    if (ep.showInner && ep.innerBorder > 0) {
        p.setPen(QPen(color, ep.innerBorder, Qt::SolidLine, Qt::FlatCap));
        p.drawEllipse(center, rx - ep.borderGap, ry - ep.borderGap);
    }

    // 外圈公司名：顶部 -90° 对称展开，字头朝外
    if (!ep.company.trimmed().isEmpty()) {
        QFont font = baseFont;
        font.setPixelSize(ep.companySize);
        font.setBold(true);
        const qreal erx = rx - ep.companySize * 0.55 - ep.companyMargin;
        const qreal ery = ry - ep.companySize * 0.55 - ep.companyMargin;
        const auto glyphs = ellipseArcGlyphs(ep.company.size(), erx, ery, -M_PI / 2.0,
                                             ep.companySize, ep.companySpacing, false);
        drawEllipseArcText(p, center, glyphs, ep.company, font, color);
    }

    // 防伪码：底部 +90°，字符顺序反转正读（字头朝心）
    if (!ep.security.trimmed().isEmpty()) {
        QFont font = baseFont;
        font.setPixelSize(ep.securitySize);
        font.setBold(true);
        const qreal erx = rx - ep.securitySize * 0.55 - ep.securityMargin;
        const qreal ery = ry - ep.securitySize * 0.55 - ep.securityMargin;
        const auto glyphs = ellipseArcGlyphs(ep.security.size(), erx, ery, M_PI / 2.0,
                                             ep.securitySize, ep.securitySpacing, true);
        QString reversed;
        for (int i = ep.security.size() - 1; i >= 0; --i)
            reversed += ep.security.at(i);
        drawEllipseArcText(p, center, glyphs, reversed, font, color);
    }

    // 中心内容：五角星固定在几何中心（仅受手动偏移）；自定义文字同点位
    const QPointF cPos(center.x() + ep.centerOffsetX, center.y() + ep.centerOffsetY);
    if (ep.centerType == EllipseCenter::Star) {
        p.setPen(QPen(color, qMax<qreal>(2.0, ep.centerSize * 0.5 * 0.08)));
        drawStar(p, cPos, ep.centerSize * 0.5);
    } else if (ep.centerType == EllipseCenter::Text && !ep.centerText.isEmpty()) {
        QFont font = baseFont;
        font.setPixelSize(ep.centerSize);
        font.setBold(true);
        p.setFont(font);
        p.setPen(color);
        const QFontMetricsF fm(font);
        p.drawText(QRectF(cPos.x() - 500, cPos.y() - fm.height() / 2.0, 1000, fm.height()),
                   Qt::AlignHCenter | Qt::AlignVCenter, ep.centerText);
    }

    // 章名：独立于中心内容的水平文字（基于中心偏移，默认下移 40）
    if (!ep.stampName.trimmed().isEmpty()) {
        QFont font = baseFont;
        font.setPixelSize(ep.stampNameSize);
        font.setBold(true);
        p.setFont(font);
        p.setPen(color);
        const QFontMetricsF fm(font);
        const QPointF nPos(center.x() + ep.stampNameOffsetX, center.y() + ep.stampNameOffsetY);
        p.drawText(QRectF(nPos.x() - 500, nPos.y() - fm.height() / 2.0, 1000, fm.height()),
                   Qt::AlignHCenter | Qt::AlignVCenter, ep.stampName);
    }
    p.end();

    const auto ellipseBoundary = [center, rx, ry](qreal t, qreal *tangent) {
        const qreal a = t * 2 * M_PI;
        *tangent = qAtan2(ry * qCos(a), -rx * qSin(a));   // 椭圆切向 = 参数角导数
        return QPointF(center.x() + rx * qCos(a), center.y() + ry * qSin(a));
    };
    applyRoughEdge(img, ep.edge, ellipseBoundary);
    applySecurityPattern(img, ep.edge, ellipseBoundary);
    if (ep.aging)
        applyAging(img, color, ep.agingLevel);
    if (ep.spotAging)
        applySpotAging(img, ep.spotLevel);
    return img;
}

QImage renderPersonal(const PersonalParams &pp, const QFont &baseFont, const QColor &color,
                      const QString &shapesDir, int width, int height)
{
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 印蜕模板：站方 12 格 sprite 切片，存为红底 RGBA，渲染期按 alpha 蒙版上印章色（磨损/纹理都在 alpha 里，换色不丢质感）；
    // 缺文件退回整面矩形（005 整面白文口径）。
    const QString file = QStringLiteral("%1/s%2.png")
                             .arg(shapesDir)
                             .arg(pp.templateId, 2, 10, QLatin1Char('0'));
    QImage tile(file);
    if (!tile.isNull()) {
        const QImage scaled = tile.scaled(width, height,
                                          Qt::KeepAspectRatio, Qt::SmoothTransformation);
        // ⚠️ 逐像素写非预乘值 → 用 ARGB32 写完再转 Premultiplied，直接写 PM 格式会让半透明磨损像素 RGB>alpha 画出怪色（实测青斑）
        QImage tinted(scaled.size(), QImage::Format_ARGB32);
        const int cr = color.red(), cg = color.green(), cb = color.blue();
        for (int y = 0; y < scaled.height(); ++y) {
            const QRgb *src = reinterpret_cast<const QRgb *>(scaled.constScanLine(y));
            QRgb *dst = reinterpret_cast<QRgb *>(tinted.scanLine(y));
            for (int x = 0; x < scaled.width(); ++x) {
                const int a = qAlpha(src[x]);
                dst[x] = a == 0 ? 0 : qRgba(cr, cg, cb, a);
            }
        }
        tinted = tinted.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        p.drawImage((width - tinted.width()) / 2.0, (height - tinted.height()) / 2.0, tinted);
    } else {
        p.fillRect(QRect(12, 12, width - 24, height - 24), color);
    }

    // 文字：白文模板（红底）凿字镂空，朱文模板（框线）画红字；站方模板表 001..012。
    static constexpr bool kWhiteFace[12] = {true, false, false, true, true, true,
                                            false, false, true, true, true, false};
    const QString text = pp.text;
    const auto cells = personalCells(text.size());
    QFont font = baseFont;
    font.setPixelSize(pp.fontSize);
    p.setFont(font);
    const QFontMetricsF fm(font);
    // 格间距 = 画布 22% + 用户间距（220 尺寸出厂 ≈ ±53px，与站方渲染对照一致）
    const qreal baseDx = width * 0.22 + pp.spacingX;
    const qreal baseDy = height * 0.22 + pp.spacingY;
    const bool whiteFace = pp.templateId >= 1 && pp.templateId <= 12 && kWhiteFace[pp.templateId - 1];
    for (int i = 0; i < cells.size() && i < text.size(); ++i) {
        const QPointF cell = cells.at(i);
        const QPointF pos(width / 2.0 + cell.x() * baseDx, height / 2.0 + cell.y() * baseDy);
        p.save();
        if (whiteFace)
            p.setCompositionMode(QPainter::CompositionMode_DestinationOut);   // 凿字
        else
            p.setPen(color);
        p.drawText(QRectF(pos.x() - 500, pos.y() - fm.height() / 2.0, 1000, fm.height()),
                   Qt::AlignHCenter | Qt::AlignVCenter, text.at(i));
        p.restore();
    }
    p.end();
    return img;
}

} // namespace

QString validate(const Params &p)
{
    if (p.width < 50 || p.height < 50)
        return "印章尺寸太小（最小 50×50）。";
    if (p.width > 4096 || p.height > 4096)
        return "印章尺寸太大（最大 4096×4096）。";
    if (p.color.alpha() == 0)
        return "印章颜色是全透明的，导出会什么都看不到。";
    switch (p.shape) {
    case Shape::Round:
        if (p.round.center == CenterPattern::Image && !p.round.imagePath.isEmpty()
            && !QFileInfo::exists(p.round.imagePath))
            return QString::fromUtf8("中心图片读不到：\n%1").arg(p.round.imagePath);
        if (p.round.mainText.trimmed().isEmpty() && p.round.rider1.trimmed().isEmpty()
            && p.round.rider2.trimmed().isEmpty() && p.round.rider3.trimmed().isEmpty()
            && p.round.bottomText.trimmed().isEmpty() && p.round.innerText.trimmed().isEmpty()
            && !(p.round.center == CenterPattern::Preset && p.round.centerPreset < 24))
            return "没有任何文字或图案，至少填一个。";
        break;
    case Shape::Square:
        if (p.square.text.trimmed().isEmpty())
            return "方形章正文是空的。";
        break;
    case Shape::Ellipse:
        if (p.ellipse.company.trimmed().isEmpty() && p.ellipse.stampName.trimmed().isEmpty()
            && p.ellipse.security.trimmed().isEmpty()
            && (p.ellipse.centerType == EllipseCenter::None
                || (p.ellipse.centerType == EllipseCenter::Text
                    && p.ellipse.centerText.trimmed().isEmpty())))
            return "没有任何文字或图案，至少填一个。";
        break;
    case Shape::Personal:
        if (p.personal.text.trimmed().isEmpty())
            return "私章文字是空的。";
        if (p.personal.text.size() > 4)
            return "私章文字最多 4 个字（站方口径，超出会被拒）。";
        break;
    }
    return {};
}

Result render(const Params &p)
{
    const QString problem = validate(p);
    if (!problem.isEmpty())
        return {QImage(), problem};

    QFont font(p.fontFamily);
    // ⚠️ dispatch 必须先给 font 一个像素尺寸再传下去：QFont 无任何尺寸规格时，
    // 下游 copy + setPixelSize 在 Windows 字体引擎上会被忽略（实测 metrics 恒为默认字号，
    // 方形章字号因此曾经恒定 ~44px）。方形章的真实字号仍在 renderSquare 内按自动/手动覆盖。
    font.setPixelSize(p.shape == Shape::Round ? p.round.fontSize
                                              : qMax(4, p.square.fontSize));

    Result r;
    switch (p.shape) {
    case Shape::Round: {
        // 椭圆章（原版「印章宽度/印章高度」）：整章在正方形画布上按圆形作画，再非等比缩放到画布（S 取长边 ⇒ 只缩不放，缩略不糊）；100/100 = 正圆。
        const int side = qMax(p.width, p.height);
        QImage circ = renderRound(p.round, font, p.color, p.round.imagePath, p.patternDir,
                                  side, side);
        r.image = QImage(p.width, p.height, QImage::Format_ARGB32_Premultiplied);
        r.image.fill(Qt::transparent);
        const qreal fw = side * qBound(20, p.round.roundW, 100) / 100.0;
        const qreal fh = side * qBound(20, p.round.roundH, 100) / 100.0;
        QPainter pa(&r.image);
        pa.setRenderHint(QPainter::SmoothPixmapTransform, true);
        pa.translate((p.width - fw) / 2.0, (p.height - fh) / 2.0);
        pa.scale(fw / side, fh / side);
        pa.drawImage(0, 0, circ);
        pa.end();
        break;
    }
    case Shape::Square:
        // 画布 = 尺寸 + 20（四周 10px 透明 padding）；宽高不相等时取短边（历史 ini 兜底）
        r.image = renderSquare(p.square, font, p.color, qMin(p.width, p.height) - 20);
        break;
    case Shape::Ellipse:
        r.image = renderEllipse(p.ellipse, font, p.color, p.width, p.height);
        break;
    case Shape::Personal:
        r.image = renderPersonal(p.personal, font, p.color, p.shapesDir, p.width, p.height);
        break;
    }
    if (r.image.isNull()) {
        r.error = "渲染过程发生异常";
        return r;
    }
    // DPI 写进 PNG 的 pHYs 块：Word/WPS 里按物理尺寸插入时用得上（米/像素 = DPI/0.0254）。
    if (p.dpi > 0) {
        r.image.setDotsPerMeterX(qRound(p.dpi / 0.0254));
        r.image.setDotsPerMeterY(qRound(p.dpi / 0.0254));
    }
    return r;
}

} // namespace seal
