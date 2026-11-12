#include <QCoreApplication>

#include "features/hwsim/HwSim.h"

#include <QPainter>
#include <QPoint>
#include <QRect>

#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace hwsim {
namespace {

// handright 用 (x << 16) | y 把坐标压成一个整数，因此背景两维都不能超过 16 位
constexpr int kMaxInt16 = 65535;


// 等价于 handright._util.gauss()：σ == 0 时**直接返回 mu、不消耗随机数**。
class Rand
{
public:
    explicit Rand(quint64 seed) : eng_(seed) {}

    double gauss(double mu, double sigma)
    {
        if (sigma == 0.0)
            return mu;
        std::normal_distribution<double> dist(mu, sigma);
        return dist(eng_);
    }

private:
    std::mt19937_64 eng_;
};

inline double pyRound(double v)
{
    return std::nearbyint(v);
}

// Python 的 // （向下取整除法）
inline int pyFloorDiv(int a, int b)
{
    int q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0)))
        --q;
    return q;
}

// 站点 rfloat(seed,i,s)：哈希式均匀 [0,1)，不消耗 gauss 的随机流。
double hashUnit(quint64 seed, quint64 i, quint64 salt)
{
    uint32_t x = uint32_t(seed) ^ uint32_t((i + 1) * quint64(0x9e3779b1u))
                 ^ uint32_t((salt + 3) * quint64(0x85ebca6bu));
    x ^= x >> 16;
    x = uint32_t(x * quint64(0x7feb352du));
    x ^= x >> 15;
    x = uint32_t(x * quint64(0x846ca68bu));
    x ^= x >> 16;
    return double(x) / 4294967296.0;
}

// 站点 alpha = max(.51, 1 - inkVar/100 * .42 * randG)；本模块掩膜按连通域切成笔画，深浅落在笔画粒度。
double inkAlpha(const Params &p, quint64 seed, quint64 stroke)
{
    const int j = qBound(0, p.inkJitter, 100);
    if (j == 0)
        return 1.0;
    return qMax(0.51, 1.0 - (double(j) / 100.0) * 0.42 * hashUnit(seed, stroke, 7));
}

// source-over 把墨色按 alpha 盖到纸底；ARGB32 非预乘，dst 自带 alpha（透明纸必须一起算）。
QRgb blendInk(QRgb dst, QRgb ink, double alpha)
{
    const int sa = int(pyRound(alpha * 255.0));
    if (sa >= 255)
        return ink;
    const int w = qAlpha(dst) * (255 - sa) / 255;
    const int oa = sa + w;
    return qRgba((qRed(ink) * sa + qRed(dst) * w) / oa,
                 (qGreen(ink) * sa + qGreen(dst) * w) / oa,
                 (qBlue(ink) * sa + qBlue(dst) * w) / oa,
                 oa);
}


QFont pickFont(const QFont &base, const Params &p, Rand &rand)
{
    const int baseSize = base.pixelSize();
    const int size = qMax(0, int(pyRound(rand.gauss(baseSize, p.fontSizeSigma))));
    if (size == baseSize)
        return base;
    QFont f = base;
    f.setPixelSize(size);
    return f;
}

// 落一个字，返回它的前进宽度。
// ⚠️ PIL 的 draw.text 默认锚点是左上角（上升线），Qt 的 drawText(QPointF) 锚点是基线 ⇒ y 要再加一个 ascent。
double drawChar(QPainter &pr, QChar ch, double x, double y, const QFont &font)
{
    const QString s(ch);
    pr.setFont(font);
    const QFontMetricsF fm(font);
    pr.drawText(QPointF(x, y + fm.ascent()), s);
    return fm.horizontalAdvance(s);
}

double flowLayout(QPainter &pr, double x, int y, QChar ch, const QFont &base,
                  const Params &p, Rand &rand)
{
    const double px = pyRound(x);
    const double py = pyRound(rand.gauss(y, p.lineGapSigma));
    const QFont font = pickFont(base, p, rand);
    const double offset = drawChar(pr, ch, px, py, font);
    return x + rand.gauss(p.wordSpacing + offset, p.wordSpacingSigma);
}

double gridLayout(QPainter &pr, double x, int y, QChar ch, const QFont &base,
                  const Params &p, Rand &rand)
{
    const double px = pyRound(rand.gauss(x, p.wordSpacingSigma));
    const double py = pyRound(rand.gauss(y, p.lineGapSigma));
    drawChar(pr, ch, px, py, pickFont(base, p, rand));
    return x + p.wordSpacing + p.fontSize;
}

// lineGapSigma 抖列位置、wordSpacingSigma 抖字竖直步进。⚠️ 抽随机数的顺序必须与横版逐字一致（列位置 → 字号 → 步进），否则同一种子的输出与横版对不上。

double flowLayoutV(QPainter &pr, double x, int y, QChar ch, const QFont &base,
                   const Params &p, Rand &rand)
{
    const double px = pyRound(rand.gauss(x, p.lineGapSigma));
    const double py = pyRound(y);
    const QFont font = pickFont(base, p, rand);
    drawChar(pr, ch, px, py, font);
    return y + rand.gauss(p.wordSpacing + QFontMetricsF(font).height(), p.wordSpacingSigma);
}

// 竖版网格：列内步进固定 = 字距 + 基础字号（与横版同口径）
double gridLayoutV(QPainter &pr, double x, int y, QChar ch, const QFont &base,
                   const Params &p, Rand &rand)
{
    const double px = pyRound(rand.gauss(x, p.lineGapSigma));
    const double py = pyRound(rand.gauss(y, p.wordSpacingSigma));
    drawChar(pr, ch, px, py, pickFont(base, p, rand));
    return y + p.wordSpacing + p.fontSize;
}

bool layoutPage(const QString &text, int start, const QSize &pageSize, const QFont &base,
                const Params &p, Rand &rand, QImage &mask, int &next)
{
    const int w = pageSize.width();
    const int h = pageSize.height();
    const int lineSpacing = p.lineGap + p.fontSize;
    const int rightMargin = p.marginRight - p.wordSpacing * 2;
    const int fs = p.fontSize;

    mask = QImage(w, h, QImage::Format_Grayscale8);
    mask.fill(0);

    QPainter pr(&mask);
    pr.setRenderHint(QPainter::Antialiasing, false);
    pr.setRenderHint(QPainter::TextAntialiasing, false);
    pr.setRenderHint(QPainter::SmoothPixmapTransform, false);
    pr.setPen(Qt::white);

    const int n = text.size();
    int i = start;
    bool finished = false;

    // 本页第一个字算不算「段落开头」：整段的开头（start == 0），或上一页刚好在一个硬换行
    // 之后收尾（start - 1 是 \n）。续页接着排同一段时不能再缩进一次。
    bool paragraphStart = (start == 0) || text.at(start - 1) == QLatin1Char('\n');

    if (p.layout == TextLayout::Horizontal) {
        // 首行基线所在的"字顶"：上边距 + 一整行行距 - 字号
        int y = p.marginUp + lineSpacing - fs;
        while (!finished && y <= h - p.marginDown - fs) {
            // 段落缩进：只有段落的首行才让出 paragraphIndent；因右边距自动折行出来的
            // 新行**不缩进**（paragraphStart 只在遇到 \n 时置回 true）。
            double x = p.marginLeft + (paragraphStart ? p.paragraphIndent : 0);
            paragraphStart = false;
            while (!finished) {
                const QChar ch = text.at(i);
                if (ch == QLatin1Char('\n')) {
                    ++i;
                    paragraphStart = true;
                    if (i == n)
                        finished = true;
                    break;
                }
                // 压到右边距就换行；行尾标点允许悬挂在本行末尾（中文避头尾），挂出纸外必须换行。
                // ⚠️ 边界判断必须取反（原先只有标点才检查右边界，汉字一路排出纸外）；`x > w - fs` 兜底 wordSpacing 很大时 rightMargin 变负的情况。
                if (x > w - rightMargin - fs && (!p.endChars.contains(ch) || x > w - fs))
                    break;
                x = p.gridLayout ? gridLayout(pr, x, y, ch, base, p, rand)
                                 : flowLayout(pr, x, y, ch, base, p, rand);
                ++i;
                if (i == n)
                    finished = true;
            }
            if (!finished)
                y += lineSpacing;
        }
    } else {
        const int bottomMargin = p.marginDown - p.wordSpacing * 2;   // 与横版的 rightMargin 同口径
        const bool rightToLeft = (p.layout == TextLayout::VerticalRight);
        for (int col = 0; !finished; ++col) {
            const int x = rightToLeft ? (w - p.marginRight - fs - col * lineSpacing)
                                      : (p.marginLeft + col * lineSpacing);
            if (rightToLeft ? (x < p.marginLeft) : (x + fs > w - p.marginRight))
                break;
            // 段落缩进（竖版对称口径）：每段的**首列**向下缩进，自动折列出来的新列不缩进。
            double y = p.marginUp + (paragraphStart ? p.paragraphIndent : 0);
            paragraphStart = false;
            while (!finished) {
                const QChar ch = text.at(i);
                if (ch == QLatin1Char('\n')) {
                    ++i;
                    paragraphStart = true;
                    if (i == n)
                        finished = true;
                    break;
                }
                // 与横版「压到右边距就换行」完全对称：压到下边距就换列。
                // 行尾标点同样允许悬挂在本列末尾（中文避头尾），但挂出纸张之外必须换列。
                if (y > h - bottomMargin - fs && (!p.endChars.contains(ch) || y > h - fs))
                    break;
                y = p.gridLayout ? gridLayoutV(pr, x, y, ch, base, p, rand)
                                 : flowLayoutV(pr, x, y, ch, base, p, rand);
                ++i;
                if (i == n)
                    finished = true;
            }
        }
    }
    pr.end();
    next = i;
    return finished;
}


struct Stroke {
    QVector<QPoint> pts;
};

QRect foregroundBounds(const QImage &mask)
{
    int minX = mask.width(), minY = mask.height(), maxX = -1, maxY = -1;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *line = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            if (line[x] == 0)
                continue;
            if (x < minX) minX = x;
            if (x > maxX) maxX = x;
            if (y < minY) minY = y;
            if (y > maxY) maxY = y;
        }
    }
    if (maxX < 0)
        return QRect();
    return QRect(minX, minY, maxX - minX + 1, maxY - minY + 1);
}

QVector<Stroke> extractStrokes(const QImage &mask, const QRect &bbox)
{
    const int left = bbox.left();
    const int upper = bbox.top();
    const int right = bbox.right() + 1;
    const int lower = bbox.bottom() + 1;
    const int bw = right - left;
    const int bh = lower - upper;

    std::vector<uint8_t> seen(size_t(bw) * size_t(bh), 0);
    auto fg = [&mask](int x, int y) { return mask.constScanLine(y)[x] != 0; };
    auto at = [&seen, bw, left, upper](int x, int y) -> uint8_t & {
        return seen[size_t(x - left) + size_t(y - upper) * size_t(bw)];
    };

    QVector<Stroke> strokes;
    QVector<QPoint> stack;
    for (int y = upper; y < lower; ++y) {
        for (int x = left; x < right; ++x) {
            if (!fg(x, y) || at(x, y))
                continue;

            Stroke s;
            at(x, y) = 1;
            s.pts.append(QPoint(x, y));
            stack.clear();
            stack.append(QPoint(x, y));

            while (!stack.isEmpty()) {
                const QPoint pt = stack.takeLast();
                const int cx = pt.x();
                const int cy = pt.y();
                if (cy - 1 >= upper && fg(cx, cy - 1) && !at(cx, cy - 1)) {
                    at(cx, cy - 1) = 1;
                    s.pts.append(QPoint(cx, cy - 1));
                    stack.append(QPoint(cx, cy - 1));
                }
                if (cy + 1 < lower && fg(cx, cy + 1) && !at(cx, cy + 1)) {
                    at(cx, cy + 1) = 1;
                    s.pts.append(QPoint(cx, cy + 1));
                    stack.append(QPoint(cx, cy + 1));
                }
                if (cx - 1 >= left && fg(cx - 1, cy) && !at(cx - 1, cy)) {
                    at(cx - 1, cy) = 1;
                    s.pts.append(QPoint(cx - 1, cy));
                    stack.append(QPoint(cx - 1, cy));
                }
                if (cx + 1 < right && fg(cx + 1, cy) && !at(cx + 1, cy)) {
                    at(cx + 1, cy) = 1;
                    s.pts.append(QPoint(cx + 1, cy));
                    stack.append(QPoint(cx + 1, cy));
                }
            }
            strokes.append(s);
        }
    }
    return strokes;
}

void drawStrokes(QImage &canvas, const QVector<Stroke> &strokes, const Params &p, Rand &rand,
                 quint64 seed)
{
    const int w = canvas.width();
    const int h = canvas.height();
    const QRgb ink = p.ink.rgb();

    for (qsizetype si = 0; si < strokes.size(); ++si) {
        const Stroke &s = strokes.at(si);
        if (s.pts.isEmpty())
            continue;

        int minX = s.pts.first().x(), maxX = minX;
        int minY = s.pts.first().y(), maxY = minY;
        for (const QPoint &pt : s.pts) {
            if (pt.x() < minX) minX = pt.x();
            if (pt.x() > maxX) maxX = pt.x();
            if (pt.y() < minY) minY = pt.y();
            if (pt.y() > maxY) maxY = pt.y();
        }
        const double cx = (minX + maxX) / 2.0;
        const double cy = (minY + maxY) / 2.0;

        const double dx = rand.gauss(0.0, p.perturbXSigma);
        const double dy = rand.gauss(0.0, p.perturbYSigma);
        const double theta = rand.gauss(0.0, p.perturbThetaSigma);
        const double cosT = theta == 0.0 ? 0.0 : std::cos(theta);
        const double sinT = theta == 0.0 ? 0.0 : std::sin(theta);
        const double alpha = inkAlpha(p, seed, quint64(si));

        for (const QPoint &pt : s.pts) {
            double nx = pt.x();
            double ny = pt.y();
            if (theta != 0.0) {
                const double vx = pt.x() - cx;
                const double vy = pt.y() - cy;
                nx = vx * cosT + vy * sinT + cx;
                ny = vy * cosT - vx * sinT + cy;
            }
            const int px = int(pyRound(nx + dx));
            const int py = int(pyRound(ny + dy));
            if (px < 0 || px >= w || py < 0 || py >= h)
                continue;
            QRgb *line = reinterpret_cast<QRgb *>(canvas.scanLine(py));
            line[px] = alpha >= 1.0 ? ink : blendInk(line[px], ink, alpha);
        }
    }
}

} // namespace


QString validate(const QImage &background, const QFont &font, const Params &p)
{
    if (background.isNull())
        return QCoreApplication::translate("HwSim", "背景图无效或读取失败");
    if (background.width() > kMaxInt16 || background.height() > kMaxInt16)
        return QCoreApplication::translate("HwSim", "背景图尺寸超过 %1 像素，无法处理").arg(kMaxInt16);
    if (font.family().isEmpty())
        return QCoreApplication::translate("HwSim", "字体无效或加载失败");

    const int lineSpacing = p.lineGap + p.fontSize;
    // ⚠️ 竖版把两个轴对调了，检查的边也必须跟着换：「装不下一行」→「装不下一列」。
    if (p.layout == TextLayout::Horizontal) {
        if (background.height() < p.marginUp + lineSpacing + p.marginDown)
            return QCoreApplication::translate("HwSim", "纸张高度不够：需要 ≥ 上边距 + 行距 + 下边距 = %1 像素")
                .arg(p.marginUp + lineSpacing + p.marginDown);
        if (p.fontSize > lineSpacing)
            return QCoreApplication::translate("HwSim", "字号不能大于行距（行距 = 字竖直间距 + 字号）");
        if (background.width() < p.marginLeft + p.fontSize + p.marginRight)
            return QCoreApplication::translate("HwSim", "纸张宽度不够：需要 ≥ 左边距 + 字号 + 右边距 = %1 像素")
                .arg(p.marginLeft + p.fontSize + p.marginRight);
    } else {
        if (background.width() < p.marginLeft + lineSpacing + p.marginRight)
            return QCoreApplication::translate("HwSim", "纸张宽度不够：竖版需要 ≥ 左边距 + 列距 + 右边距 = %1 像素")
                .arg(p.marginLeft + lineSpacing + p.marginRight);
        if (p.fontSize > lineSpacing)
            return QCoreApplication::translate("HwSim", "字号不能大于列距（列距 = 行距设置 + 字号）");
        if (background.height() < p.marginUp + p.fontSize + p.marginDown)
            return QCoreApplication::translate("HwSim", "纸张高度不够：竖版每列至少要放下一个字（≥ 上边距 + 字号 + 下边距 = %1 像素）")
                .arg(p.marginUp + p.fontSize + p.marginDown);
    }
    if (p.wordSpacing <= pyFloorDiv(-p.fontSize, 2))
        return QCoreApplication::translate("HwSim", "字水平间距过小（不能 ≤ 负半个字号）");

    // 段落缩进把每段首行整体推后，缩进大到首行放不下一个字时整行被跳过（不报错、首行凭空消失）—— 提前拦下。
    // 缩进为 0 时这两条不参与，出厂默认行为与参考软件完全一致。
    if (p.paragraphIndent > 0) {
        if (p.layout == TextLayout::Horizontal) {
            if (background.width() < p.marginLeft + p.paragraphIndent + p.fontSize + p.marginRight)
                return QCoreApplication::translate(
                           "HwSim", "段落缩进太大：纸张宽度需要 ≥ 左边距 + 缩进 + 字号 + 右边距 = %1 像素")
                    .arg(p.marginLeft + p.paragraphIndent + p.fontSize + p.marginRight);
        } else {
            if (background.height() < p.marginUp + p.paragraphIndent + p.fontSize + p.marginDown)
                return QCoreApplication::translate(
                           "HwSim", "段落缩进太大：纸张高度需要 ≥ 上边距 + 缩进 + 字号 + 下边距 = %1 像素")
                    .arg(p.marginUp + p.paragraphIndent + p.fontSize + p.marginDown);
        }
    }
    return QString();
}

Result render(const QString &text, const QImage &background, const QFont &font,
              const Params &p)
{
    Result res;

    const QString problem = validate(background, font, p);
    if (!problem.isEmpty()) {
        res.error = problem;
        return res;
    }
    if (text.isEmpty()) {
        res.error = QCoreApplication::translate("HwSim", "还没有输入文字");
        return res;
    }

    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    t.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QSize pageSize = background.size();
    const quint64 effSeed = p.seed != 0 ? p.seed
                                        : (quint64(std::random_device{}()) << 32)
                                              ^ quint64(std::random_device{}());
    Rand rng(effSeed);

    int start = 0;
    while (start < t.size()) {
        QImage mask;
        int next = start;
        layoutPage(t, start, pageSize, font, p, rng, mask, next);

        QImage canvas = background.convertToFormat(QImage::Format_ARGB32);
        const QRect bbox = foregroundBounds(mask);
        if (!bbox.isEmpty())
            drawStrokes(canvas, extractStrokes(mask, bbox), p, rng, effSeed);
        res.pages.append(canvas);

        if (next <= start) {
            res.error = QCoreApplication::translate("HwSim", "这一页排不下任何文字，请调小字号/边距或换更大的纸张");
            return res;
        }
        start = next;
    }
    return res;
}

} // namespace hwsim
