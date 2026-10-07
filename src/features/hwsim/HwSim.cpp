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

// ------------------------------------------------------------------ 随机数

// 等价于 handright._util.gauss()：σ == 0 时**直接返回 mu、不消耗随机数**。
// 这一点必须保留 —— 否则 σ 全 0 时随机序列也会被推进，输出不再可复现。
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

// Python 的 round()：四舍六入五取偶（std::nearbyint 默认就是 FE_TONEAREST）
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

// ------------------------------------------------------------------ 排版

// 抽一个字号：以 base 的字号为均值做高斯抖动，负数夹到 0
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
// ⚠️ PIL 的 draw.text((x, y), ...) 默认锚点是 "la"（左上角 = 上升线），
//    而 Qt 的 drawText(QPointF) 锚点是**基线**，所以 y 要再加一个 ascent。
double drawChar(QPainter &pr, QChar ch, double x, double y, const QFont &font)
{
    const QString s(ch);
    pr.setFont(font);
    const QFontMetricsF fm(font);
    pr.drawText(QPointF(x, y + fm.ascent()), s);
    return fm.horizontalAdvance(s);
}

// 流式排版：字距按「字距 + 本字宽度」推进，逐字抖动
double flowLayout(QPainter &pr, double x, int y, QChar ch, const QFont &base,
                  const Params &p, Rand &rand)
{
    const double px = pyRound(x);
    const double py = pyRound(rand.gauss(y, p.lineGapSigma));
    const QFont font = pickFont(base, p, rand);
    const double offset = drawChar(pr, ch, px, py, font);
    return x + rand.gauss(p.wordSpacing + offset, p.wordSpacingSigma);
}

// 网格排版（作文格）：步进固定 = 字距 + 基础字号，x/y 都带抖动
double gridLayout(QPainter &pr, double x, int y, QChar ch, const QFont &base,
                  const Params &p, Rand &rand)
{
    const double px = pyRound(rand.gauss(x, p.wordSpacingSigma));
    const double py = pyRound(rand.gauss(y, p.lineGapSigma));
    drawChar(pr, ch, px, py, pickFont(base, p, rand));
    return x + p.wordSpacing + p.fontSize;
}

// 整页排版。返回 true 表示整段文字已排完（next 为文字长度），
// false 表示本页装不下（next 为下一页的起始下标）。
bool layoutPage(const QString &text, int start, const QSize &pageSize, const QFont &base,
                const Params &p, Rand &rand, QImage &mask, int &next)
{
    const int w = pageSize.width();
    const int h = pageSize.height();
    const int lineSpacing = p.lineGap + p.fontSize;
    const int rightMargin = p.marginRight - p.wordSpacing * 2;   // 与参考软件一致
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

    // 首行基线所在的"字顶"：上边距 + 一整行行距 - 字号
    int y = p.marginUp + lineSpacing - fs;
    while (!finished && y <= h - p.marginDown - fs) {
        double x = p.marginLeft;
        while (!finished) {
            const QChar ch = text.at(i);
            if (ch == QLatin1Char('\n')) {          // 硬换行
                ++i;
                if (i == n)
                    finished = true;
                break;
            }
            // 压到右边距就换行；只有行尾标点（，。）例外 —— 允许它「悬挂」在本行末尾，
            // 免得被挤到下一行行首（中文避头尾规则）；但挂出纸张之外也必须换行。
            // ⚠️ 这里原来写的是 `&& p.endChars.contains(ch)`，即**只有标点才检查右边界** ——
            //    汉字永远不换行，整段文字一路排出纸外被裁掉，右边距形同虚设
            //    （2026-10-07 用户报「右边距调节好像没什么变化」）。判断必须取反。
            //    `x > w - fs` 是兜底：wordSpacing 很大时 rightMargin 会变成负数（见上一行），
            //    光靠右边距判断会永远不换行。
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
    pr.end();
    next = i;
    return finished;
}

// ------------------------------------------------------------------ 笔画

struct Stroke {
    QVector<QPoint> pts;
};

// 前景包围盒（相当于 PIL 的 image.getbbox()）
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

// 4 连通域洪泛切「笔画」。扫描顺序（y 外层、x 内层）决定笔画的先后，
// 而笔画先后决定各自抽到哪一组扰动 —— 必须与 handright 一致。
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
                // 顺序固定为 上/下/左/右（与 handright 的压栈顺序一致）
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

// 每根笔画：绕自身包围盒中心旋转 θ，再整体平移 (dx, dy)，以墨色落到背景上
void drawStrokes(QImage &canvas, const QVector<Stroke> &strokes, const Params &p, Rand &rand)
{
    const int w = canvas.width();
    const int h = canvas.height();
    const QRgb ink = p.ink.rgb();

    for (const Stroke &s : strokes) {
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
            reinterpret_cast<QRgb *>(canvas.scanLine(py))[px] = ink;
        }
    }
}

} // namespace

// ------------------------------------------------------------------ 对外接口

QString validate(const QImage &background, const QFont &font, const Params &p)
{
    if (background.isNull())
        return QCoreApplication::translate("HwSim", "背景图无效或读取失败");
    if (background.width() > kMaxInt16 || background.height() > kMaxInt16)
        return QCoreApplication::translate("HwSim", "背景图尺寸超过 %1 像素，无法处理").arg(kMaxInt16);
    if (font.family().isEmpty())
        return QCoreApplication::translate("HwSim", "字体无效或加载失败");

    const int lineSpacing = p.lineGap + p.fontSize;
    if (background.height() < p.marginUp + lineSpacing + p.marginDown)
        return QCoreApplication::translate("HwSim", "纸张高度不够：需要 ≥ 上边距 + 行距 + 下边距 = %1 像素")
            .arg(p.marginUp + lineSpacing + p.marginDown);
    if (p.fontSize > lineSpacing)
        return QCoreApplication::translate("HwSim", "字号不能大于行距（行距 = 字竖直间距 + 字号）");
    if (background.width() < p.marginLeft + p.fontSize + p.marginRight)
        return QCoreApplication::translate("HwSim", "纸张宽度不够：需要 ≥ 左边距 + 字号 + 右边距 = %1 像素")
            .arg(p.marginLeft + p.fontSize + p.marginRight);
    if (p.wordSpacing <= pyFloorDiv(-p.fontSize, 2))
        return QCoreApplication::translate("HwSim", "字水平间距过小（不能 ≤ 负半个字号）");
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

    // 换行统一成 \n（对应 handright 的 _preprocess_text）
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    t.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QSize pageSize = background.size();
    Rand rng(p.seed != 0 ? p.seed : (quint64(std::random_device{}()) << 32)
                                        ^ quint64(std::random_device{}()));

    int start = 0;
    while (start < t.size()) {
        QImage mask;
        int next = start;
        layoutPage(t, start, pageSize, font, p, rng, mask, next);

        QImage canvas = background.convertToFormat(QImage::Format_ARGB32);
        const QRect bbox = foregroundBounds(mask);
        if (!bbox.isEmpty())
            drawStrokes(canvas, extractStrokes(mask, bbox), p, rng);
        res.pages.append(canvas);

        if (next <= start) {   // 本页一个字都排不下 → 防死循环
            res.error = QCoreApplication::translate("HwSim", "这一页排不下任何文字，请调小字号/边距或换更大的纸张");
            return res;
        }
        start = next;
    }
    return res;
}

} // namespace hwsim
