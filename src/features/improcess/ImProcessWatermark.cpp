#include "features/improcess/ImProcess.h"

#include "features/improcess/ImProcessInternal.h"

#include "core/image/Resample.h"
#include "core/io/ImageIO.h"

#include <QColor>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QTransform>

namespace algo {
namespace detail {

// 水印：图片或文字，九宫格定位 + 透明度 + 旋转 + 偏移 + 缩放（原版「水印...」对话框）。
QImage applyWatermark(const QImage &src, const ImProcessParams &p,
                      const QString &srcPath, int seq, int total)
{
    if (!p.watermarkEnabled)
        return src;
    QImage mark;
    bool tiled = false;
    if (p.watermarkMode == ImWatermarkMode::Image) {
        if (p.watermarkFile.isEmpty())
            return src;
        mark = loadImage(p.watermarkFile);
        if (mark.isNull())
            return src;
        if (p.watermarkResize == ImWmResize::Tile && p.watermarkScale > 0) {
            const QSize tileSize(
                qMax(1, mark.width() * p.watermarkScale / 100),
                qMax(1, mark.height() * p.watermarkScale / 100));
            const QImage tile = resampleImage(mark, tileSize, ScaleAlgo::Lanczos);
            QImage tiledImage(src.size(), QImage::Format_ARGB32);
            tiledImage.fill(Qt::transparent);
            QPainter tp(&tiledImage);
            for (int y = 0; y < src.height(); y += tile.height())
                for (int x = 0; x < src.width(); x += tile.width())
                    tp.drawImage(x, y, tile);
            tp.end();
            mark = tiledImage;
            tiled = true;
        } else if (p.watermarkResize != ImWmResize::None && p.watermarkScale > 0) {
            const QSize box(qMax(1, src.width() * p.watermarkScale / 100),
                            qMax(1, src.height() * p.watermarkScale / 100));
            const QSize sz = p.watermarkResize == ImWmResize::Stretch
                                 ? box
                                 : mark.size().scaled(box, Qt::KeepAspectRatio);
            if (sz.isValid() && sz != mark.size())
                mark = resampleImage(mark, sz, ScaleAlgo::Lanczos);
        }
    } else {
        if (p.watermarkText.isEmpty())
            return src;
        QString wmText = p.watermarkText;
        if (!srcPath.isEmpty()) {
            QString outName;
            if (wmText.contains(QStringLiteral("%OUTF"), Qt::CaseInsensitive))
                outName = QFileInfo(outputPathFor(srcPath, p, seq, total)).fileName();
            wmText = expandMask(wmText, QFileInfo(srcPath), src.size(), seq, total,
                                outName, false);
        }
        QFont font(p.watermarkFontFamily.isEmpty() ? QStringLiteral("Arial")
                                                   : p.watermarkFontFamily);
        if (p.watermarkFontScale > 0)
            font.setPixelSize(qMax(6, qMin(src.width(), src.height())
                                        * p.watermarkFontScale / 100));
        else
            font.setPointSize(qMax(6, p.watermarkFontSize));
        font.setBold(p.watermarkBold);
        font.setItalic(p.watermarkItalic);
        font.setUnderline(p.watermarkUnderline);
        const int flags = p.watermarkWordWrap
                              ? (Qt::AlignCenter | Qt::TextWordWrap)
                              : Qt::AlignCenter;
        const QSize limit(qMax(1, src.width() - 16), qMax(1, src.height() - 16));
        QFontMetrics fm(font);
        QRect textRect = fm.boundingRect(QRect(QPoint(0, 0), limit), flags, wmText);
        if (p.watermarkReduceFont) {
            int guard = 16;
            // 关掉自动换行时行高永远够，得靠宽度判断要不要缩 —— 否则长句直接被裁掉两头。
            const auto tooBig = [&] {
                return textRect.height() > limit.height()
                       || (!p.watermarkWordWrap && textRect.width() > limit.width());
            };
            while (guard-- > 0 && tooBig()) {
                if (p.watermarkFontScale > 0)
                    font.setPixelSize(qMax(6, font.pixelSize() - 2));
                else
                    font.setPointSize(qMax(6, font.pointSize() - 2));
                fm = QFontMetrics(font);
                textRect = fm.boundingRect(QRect(QPoint(0, 0), limit), flags, wmText);
            }
        }
        mark = QImage(qMax(1, textRect.width() + 16),
                      qMax(1, textRect.height() + 16), QImage::Format_ARGB32);
        mark.fill(Qt::transparent);
        QPainter mp(&mark);
        if (p.watermarkBackground.isValid() && p.watermarkBackground.alpha() > 0)
            mp.fillRect(mark.rect(), p.watermarkBackground);
        mp.setFont(font);
        const QColor textColor = p.watermarkTextColor.isValid()
                                     ? p.watermarkTextColor
                                     : QColor(Qt::white);
        if (p.watermarkShadow) {
            mp.setPen(p.watermarkShadowColor.isValid()
                          ? p.watermarkShadowColor
                          : textColor.darker(300));
            mp.drawText(mark.rect().translated(2, 2), flags, wmText);
        }
        if (p.watermarkGlow) {
            mp.setPen(p.watermarkGlowColor.isValid()
                          ? p.watermarkGlowColor
                          : QColor(0xff, 0xff, 0xcc));
            for (int dx = -1; dx <= 1; ++dx) {
                for (int dy = -1; dy <= 1; ++dy) {
                    if (dx || dy)
                        mp.drawText(mark.rect().translated(dx, dy), flags, wmText);
                }
            }
        }
        mp.setPen(textColor);
        mp.drawText(mark.rect(), flags, wmText);
        mp.end();
    }

    if (qAbs(p.watermarkAngle) > 0.001) {
        QTransform t;
        t.rotate(p.watermarkAngle);
        mark = mark.transformed(t, Qt::SmoothTransformation);
    }
    const int alpha = clampInt(p.watermarkAlpha, 0, 255);
    if (alpha < 255) {
        QImage faded = mark.convertToFormat(QImage::Format_ARGB32);
        uchar *bits = faded.bits();
        for (int i = 0; i < faded.sizeInBytes(); i += 4) {
            bits[i + 3] = quint8(quint16(bits[i + 3]) * alpha / 255);
        }
        mark = faded;
    }

    const int margin = 4;
    int x = 0, y = 0;
    if (!tiled)
        switch (p.watermarkPosition) {
    case ImWmPosition::TopLeft:     x = margin; y = margin; break;
    case ImWmPosition::TopCenter:   x = (src.width() - mark.width()) / 2; y = margin; break;
    case ImWmPosition::TopRight:    x = src.width() - mark.width() - margin; y = margin; break;
    case ImWmPosition::BottomLeft:  x = margin; y = src.height() - mark.height() - margin; break;
    case ImWmPosition::BottomCenter:x = (src.width() - mark.width()) / 2; y = src.height() - mark.height() - margin; break;
    case ImWmPosition::BottomRight: x = src.width() - mark.width() - margin; y = src.height() - mark.height() - margin; break;
    case ImWmPosition::LeftCenter:  x = margin; y = (src.height() - mark.height()) / 2; break;
    case ImWmPosition::RightCenter: x = src.width() - mark.width() - margin; y = (src.height() - mark.height()) / 2; break;
    case ImWmPosition::Center:
    default:                        x = (src.width() - mark.width()) / 2; y = (src.height() - mark.height()) / 2; break;
    }
    if (!tiled) {
        x += p.watermarkOffsetX;
        y += p.watermarkOffsetY;
    }

    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    QPainter painter(&out);
    painter.drawImage(x, y, mark);
    painter.end();
    return out;
}

} // namespace detail
} // namespace algo
