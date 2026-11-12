#include "features/seal/Seal.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRandomGenerator>
#include <QStringList>
#include <QtMath>

namespace seal {

namespace {

constexpr qreal kDegPerRad = 180.0 / M_PI;

// 字符间距（像素）折算成该半径处的角距（度）。
qreal extraGapDeg(qreal radiusPx, qreal spacingPx)
{
    return spacingPx / qMax<qreal>(1.0, radiusPx) * kDegPerRad;
}

// 一段弧文字：每个字符绕中心转到自己的位置角后落字。topOutward = 字头朝外（主文字），
// 否则字头朝圆心（下弧/内环文字）—— 两者的旋转公式不同，见各自调用处。
// charWidthPct = 字形横向拉伸（100 = 原样，复刻原版「字符宽度」）。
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
    // 原版实测：环外径 ≈ 画布短边的 83%（留边比我们旧版的 96% 大），按此定环半径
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

    // 内环半径：落在主文字弧的内侧，随主字号一起缩放才不会压字。
    // ⚠️ 文字弧要给外环让够：字形外缘 ≈ textR + 0.55×行高，太贴边会顶穿双外环。
    const qreal textR = R - rp.ringWidth / 2.0 - rp.fontSize * 0.75 - 4.0;
    // ri 内缩线宽的一半：线宽向外扩的部分被补回，内环外径不随厚度变大
    const qreal ri = textR - rp.fontSize * 1.55 - rp.innerRingWidth / 2.0;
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
            arcTopAngles(rp.mainText.size(), rp.arcAngle, rp.arcOffset, extraGap);
        const QPointF tc(c.x() + rp.shiftX, c.y() + rp.shiftY);
        drawArcText(p, tc, textR, angles, rp.mainText, mainFont, true, rp.charWidth);
    }

    // 下弧附文/底部横排/内环文字的落位互相让路：附文占掉的位置，底部横排往下顺延。
    const QString riderTexts[3] = {rp.rider1, rp.rider2, rp.rider3};
    const int riderSizes[3] = {rp.rider1Size, rp.rider2Size, rp.rider3Size};
    const int riderShifts[3] = {rp.rider1Shift, rp.rider2Shift, rp.rider3Shift};
    const QFont smallFont = font;
    // 下弧跨度：每字最多摊 ~40°（字数少时 132° 会把两个字的弧拉到环的两侧去）。
    const auto bottomSpan = [](int count, double base) {
        return qBound(20.0, qMin(base, 40.0 * qMax(1, count)), 180.0);
    };

    if (rp.riderLayout == RiderLayout::Arc) {
        const QString joined = [&] {
            QStringList lines;
            for (const QString &t : riderTexts)
                if (!t.trimmed().isEmpty())
                    lines << t.trimmed();
            return lines.join(QChar(0x3000));   // 全角空格连接，弧上留出词距
        }();
        if (!joined.isEmpty()) {
            // 弧形附文共用一条弧：字号取三条附文里最大的（各自独立字号是平行排列的语义）
            int maxSize = 8;
            for (int i = 0; i < 3; ++i)
                if (!riderTexts[i].trimmed().isEmpty())
                    maxSize = qMax(maxSize, riderSizes[i]);
            QFont f = smallFont;
            f.setPixelSize(qMax(8, maxSize));
            const qreal riderR = textR - rp.fontSize * 1.55 - rp.innerRingWidth;
            const qreal extraGap = extraGapDeg(riderR, rp.charSpacing);
            drawArcText(p, c, riderR,
                        arcBottomAngles(joined.size(), bottomSpan(joined.size(), rp.arcAngle * 0.6),
                                        0.0, extraGap),
                        joined, f, false, rp.riderCharWidth);
        }
    }

    // 中心图案：预设贴图按印章色染色缩放（复刻原工具 ImageList 四色版本=同图染色的行为）；
    // 贴图缺失时 0 号实心五角星退回矢量绘制。图片模式读不到图就留空（validate 已挡大部分）。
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
            // 贴图是灰度 ramp（线条=黑、内部=白），逐像素 lerp 到印章色：
            // 白色内部保持白色、细线条与过渡灰度随色变 —— 与原工具 ImageList 的染色行为一致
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

    // 图案居中后附文必须从图案下缘起排；行距按各条自己的字号，否则三行会顶穿外环
    qreal riderEndY = -1.0;
    const qreal riderStretch = qBound(20, rp.riderCharWidth, 400) / 100.0;
    if (rp.riderLayout == RiderLayout::Parallel) {
        qreal y = patternBottom + qMax<qreal>(6.0, R * 0.02);
        bool drew = false;
        for (int i = 0; i < 3; ++i) {
            if (riderTexts[i].trimmed().isEmpty())
                continue;
            // 每条附文独立字号 + 上下移（复刻原版三条附文各自可调）
            QFont f = smallFont;
            f.setPixelSize(qMax(8, riderSizes[i]));
            p.setFont(f);
            const QFontMetricsF fm(f);
            // 附文字宽：逐字横向拉伸（QFont::setStretch 对多数中文字体无效）
            const qreal total = fm.horizontalAdvance(riderTexts[i].trimmed()) * riderStretch;
            p.save();
            p.translate((width - total) / 2.0, y + riderShifts[i]);
            p.scale(riderStretch, 1.0);
            p.drawText(QPointF(0, fm.ascent()), riderTexts[i].trimmed());
            p.restore();
            y += fm.height() * 1.25;
            drew = true;
        }
        if (drew)
            riderEndY = y;
    }

    QFont bottomFont = smallFont;
    bottomFont.setPixelSize(qMax(8, qRound(rp.rider1Size * 1.1)));
    const QFontMetricsF bottomFm(bottomFont);
    // 有平行附文时下弧文字与对比线都顺延到附文下面，否则会直接压在附文上
    const qreal bottomY = riderEndY > 0
                              ? qMin(riderEndY + 6.0, c.y() + textR - bottomFm.height())
                              : c.y() + textR * 0.68;
    if (!rp.bottomText.trimmed().isEmpty()) {
        p.setFont(bottomFont);
        p.drawText(QRectF(0, bottomY, width, bottomFm.height()), Qt::AlignHCenter,
                   rp.bottomText);
    }
    // 对比线是独立开关：下弧文字为空时也要画，否则勾了却什么都没有
    if (rp.guideLines && rp.guideLineLength > 0) {
        const qreal lineY = bottomY + bottomFm.height() / 2.0 + rp.guideShift;
        const qreal gap = rp.bottomText.trimmed().isEmpty()
                              ? qMax<qreal>(8.0, R * 0.06)
                              : bottomFm.horizontalAdvance(rp.bottomText) / 2.0 + 8.0;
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

    // 内环文字排上弧：下弧被中心图案与附文占满，排下方必然互相压字
    if (rp.innerRing && !rp.innerText.trimmed().isEmpty()) {
        QFont f = smallFont;
        f.setPixelSize(qMax(8, rp.innerFontSize));
        f.setBold(rp.innerBold);
        // 环带只有内环线与中心图案之间那点宽度：给图案留够，粗环时宁可贴线也别压图案
        const qreal innerTextR = qMax(centerR + rp.innerFontSize * 0.6,
                                      ri - rp.innerRingWidth / 2.0 - rp.innerFontSize * 0.5);
        const qreal extraGap = extraGapDeg(innerTextR, rp.charSpacing);
        // ⚠️ 内环夹角是用户显式参数，直接生效——不能套 bottomSpan 的「每字 40°」上限
        //    （那是给无参数、自动推算跨度用的，套上后字数少时夹角怎么调都不动）。
        const double innerSpan = qBound(20.0, rp.innerArcAngle, 350.0);
        drawArcText(p, c, innerTextR,
                    arcTopAngles(rp.innerText.size(), innerSpan,
                                 -rp.innerArcOffset, extraGap),
                    rp.innerText, f, true, rp.charWidth);
    }

    p.end();
    return img;
}

QImage renderSquare(const SquareParams &sp, const QFont &font, const QColor &color,
                    int width, int height)
{
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    QPen pen(color);
    p.setPen(pen);

    const qreal m = sp.frameWidth / 2.0 + 4.0;
    if (sp.frameWidth > 0) {
        pen.setWidthF(sp.frameWidth);
        p.setPen(pen);
        p.drawRect(QRectF(m, m, width - m * 2.0, height - m * 2.0));
    }

    const QString text = sp.text;
    QVector<QPoint> cells = squareGridCells(text.size(), qMax(1, sp.charsPerCol));
    const int cols = cells.isEmpty() ? 1 : (cells.last().x() + 1);

    QFont f = font;
    f.setPixelSize(qMax(8, sp.fontSize));
    f.setBold(sp.bold);
    p.setFont(f);
    const QFontMetricsF fm(f);
    // 字符宽度：逐字横向拉伸（⚠️ QFont::setStretch 对多数中文字体不生效，别用它）
    const qreal stretch = qBound(50, sp.charWidth, 200) / 100.0;

    // 四边微调：正 = 文字向内缩。基础内边距 = 框厚 + 一个字的呼吸空隙。
    const qreal padT = m + sp.frameWidth / 2.0 + sp.fontSize * 0.15 + sp.padTop;
    const qreal padB = m + sp.frameWidth / 2.0 + sp.fontSize * 0.15 + sp.padBottom;
    const qreal padL = m + sp.frameWidth / 2.0 + sp.fontSize * 0.15 + sp.padLeft;
    const qreal padR = m + sp.frameWidth / 2.0 + sp.fontSize * 0.15 + sp.padRight;

    // 网格步距由字号决定、居中成块；可用空间放不下时收缩步距防溢出（字本身不缩，允许轻微挤压）。
    const qreal availW = width - padL - padR;
    const qreal availH = height - padT - padB;
    const qreal pitch = qMin<qreal>(sp.fontSize + sp.charSpacing,
                                   qMin(availW / qMax(1, cols), availH / qMax(1, sp.charsPerCol)));
    const qreal gridW = pitch * cols - sp.charSpacing;
    const qreal gridH = pitch * qMax(1, sp.charsPerCol) - sp.charSpacing;

    for (int i = 0; i < cells.size() && i < text.size(); ++i) {
        const QPoint cell = cells.at(i);
        // col 0 = 最右列（右起竖排）：屏幕 x 从左往右增 ⇒ 用 (cols-1-col) 镜像
        const qreal cx = padL + (availW - gridW) / 2.0 + (cols - 1 - cell.x()) * pitch
                         + (pitch - sp.charSpacing) / 2.0;
        const qreal cy = padT + (availH - gridH) / 2.0 + cell.y() * pitch + (pitch - sp.charSpacing) / 2.0;
        const QString ch = QString(text.at(i));
        const qreal w = fm.horizontalAdvance(ch);
        p.save();
        p.translate(cx, cy);
        p.scale(stretch, 1.0);
        p.drawText(QPointF(-w / 2.0, -fm.ascent() / 2.0 + fm.height() * 0.06), ch);
        p.restore();
    }

    p.end();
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
    const double eff = qMax(0.0, spanDeg) + qMax(0, count - 1) * qMax(0.0, extraGapDeg);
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
    const double eff = qMax(0.0, spanDeg) + qMax(0, count - 1) * qMax(0.0, extraGapDeg);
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

QVector<QPoint> squareGridCells(int charCount, int charsPerCol)
{
    QVector<QPoint> cells;
    if (charCount <= 0 || charsPerCol <= 0)
        return cells;
    const int cols = (charCount + charsPerCol - 1) / charsPerCol;
    const int lastColCount = charCount - (cols - 1) * charsPerCol;
    const int lastOffset = (charsPerCol - lastColCount) / 2;   // 末列不满时垂直居中
    cells.reserve(charCount);
    for (int i = 0; i < charCount; ++i) {
        const int col = i / charsPerCol;
        const int row = i % charsPerCol + (col == cols - 1 ? lastOffset : 0);
        cells << QPoint(col, row);
    }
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
    // 站方排布（/api/.../irregular/render 以楷体一二三四实证，005/010/001 三模板一致）：
    // 行优先、每行右→左、行自上而下 —— 4 字 = 上行「一(右)二(左)」/ 下行「三(右)四(左)」；
    // 2 字 = 单行右→左（徐兴 显示为「兴徐」）；3 字 = 上行 2 字 + 下行 1 字居中；
    // 1 字居中；>4 字站方 HTTP 400 拒绝（validate 拦截，此处 clamp 兜底）。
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

// 沿椭圆弧落字（glyphs = ellipseArcGlyphs 的结果）。chars 传**绘制顺序**的文字
// （底部弧由调用方先把字符顺序反转，站方口径）。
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

// 老化（站方 applyRoughEffect 移植）：已着墨区随机擦除/加深、空白区散噪渍，再叠
// 2~10 条贯穿画布的二次曲线「噪线」，噪线只在与印章 alpha 重叠处擦除（蒙版裁剪）。
// ⚠️ 随机数用固定种子 —— 同参数渲染结果必须稳定（预览防抖重渲不闪变、门禁可断言）。
void applyAging(QImage &img, const QColor &color, int level)
{
    const qreal t = qBound(0, level, 100) / 100.0;
    const qreal intensity = t * t;
    // 擦除概率 5%~45%、擦后 alpha 上限 0.6~0.1、加深概率 2%~15%、加深量 20~80、
    // 空白噪点概率 0.1%~1.5%、噪点 alpha 上限 30~120（逐项 = 站方曲线）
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

    if (ep.aging)
        applyAging(img, color, ep.agingLevel);
    return img;
}

QImage renderPersonal(const PersonalParams &pp, const QFont &baseFont, const QColor &color,
                      const QString &shapesDir, int width, int height)
{
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 印蜕模板：站方 12 格 sprite 切片，存为红底 RGBA，渲染期按 alpha 蒙版上印章色
    // （磨损/纹理都在 alpha 里，换色不丢质感）。缺文件退回整面矩形（005 整面白文口径）。
    const QString file = QStringLiteral("%1/s%2.png")
                             .arg(shapesDir)
                             .arg(pp.templateId, 2, 10, QLatin1Char('0'));
    QImage tile(file);
    if (!tile.isNull()) {
        const QImage scaled = tile.scaled(width, height,
                                          Qt::KeepAspectRatio, Qt::SmoothTransformation);
        // ⚠️ 逐像素写非预乘值 → 用 ARGB32 写完再转 Premultiplied，直接写 PM 格式会让
        //    半透明磨损像素 RGB>alpha 画出怪色（实测青斑）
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
        return QCoreApplication::translate("Seal", "印章尺寸太小（最小 50×50）。");
    if (p.width > 4096 || p.height > 4096)
        return QCoreApplication::translate("Seal", "印章尺寸太大（最大 4096×4096）。");
    if (p.color.alpha() == 0)
        return QCoreApplication::translate("Seal", "印章颜色是全透明的，导出会什么都看不到。");
    switch (p.shape) {
    case Shape::Round:
        if (p.round.center == CenterPattern::Image && !p.round.imagePath.isEmpty()
            && !QFileInfo::exists(p.round.imagePath))
            return QCoreApplication::translate("Seal", "中心图片读不到：\n%1").arg(p.round.imagePath);
        if (p.round.mainText.trimmed().isEmpty() && p.round.rider1.trimmed().isEmpty()
            && p.round.rider2.trimmed().isEmpty() && p.round.rider3.trimmed().isEmpty()
            && p.round.bottomText.trimmed().isEmpty() && p.round.innerText.trimmed().isEmpty()
            && !(p.round.center == CenterPattern::Preset && p.round.centerPreset < 24))
            return QCoreApplication::translate("Seal", "没有任何文字或图案，至少填一个。");
        break;
    case Shape::Square:
        if (p.square.text.trimmed().isEmpty())
            return QCoreApplication::translate("Seal", "方形章正文是空的。");
        break;
    case Shape::Ellipse:
        if (p.ellipse.company.trimmed().isEmpty() && p.ellipse.stampName.trimmed().isEmpty()
            && p.ellipse.security.trimmed().isEmpty()
            && (p.ellipse.centerType == EllipseCenter::None
                || (p.ellipse.centerType == EllipseCenter::Text
                    && p.ellipse.centerText.trimmed().isEmpty())))
            return QCoreApplication::translate("Seal", "没有任何文字或图案，至少填一个。");
        break;
    case Shape::Personal:
        if (p.personal.text.trimmed().isEmpty())
            return QCoreApplication::translate("Seal", "私章文字是空的。");
        if (p.personal.text.size() > 4)
            return QCoreApplication::translate("Seal", "私章文字最多 4 个字（站方口径，超出会被拒）。");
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
    font.setPixelSize(p.shape == Shape::Round ? p.round.fontSize : p.square.fontSize);

    Result r;
    switch (p.shape) {
    case Shape::Round: {
        // 椭圆章（原版「印章宽度/印章高度」）：整章在正方形画布上按圆形作画，
        // 再非等比缩放到画布（S 取长边 ⇒ 只缩不放，缩略不糊）。100/100 = 正圆，观感与旧版一致。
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
        r.image = renderSquare(p.square, font, p.color, p.width, p.height);
        break;
    case Shape::Ellipse:
        r.image = renderEllipse(p.ellipse, font, p.color, p.width, p.height);
        break;
    case Shape::Personal:
        r.image = renderPersonal(p.personal, font, p.color, p.shapesDir, p.width, p.height);
        break;
    }
    if (r.image.isNull()) {
        r.error = QCoreApplication::translate("Seal", "渲染过程发生异常");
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
