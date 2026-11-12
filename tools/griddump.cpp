// 网格诊断工具：把「花式」的格子规划结果直接打出来（不经界面/截图），用来对齐参考软件的画布尺寸、镶元尺寸、列/行数、以及竖线的实际间距分布。
// 用法：./build/griddump.exe [pattern下标] [--tile <px>] [--aspect <w/h>] [模式]：--rects 逐块打印格子矩形（对 docs/_layoutcmp.py）；--map...
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QElapsedTimer>
#include <QMap>
#include <QPainter>
#include <QRegion>
#include <QSet>
#include <QStringList>
#include <QTextStream>
#include <QVector>
#include <algorithm>
#include <map>

#include "core/io/ImageIO.h"
#include "features/mosaic/Mosaic.h"

using namespace algo;

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const QString gateCfgDir = QDir::tempPath() + "/imtool_gate_"
        + QString::number(QCoreApplication::applicationPid());
    qputenv("IMTOOL_CONFIG_DIR", gateCfgDir.toLocal8Bit());
    QDir().mkpath(gateCfgDir);
    QTextStream out(stdout);

    MosaicParams p;
    p.paper = MosaicPaper::A3;
    p.sizeUnit = LenUnit::Cm;
    p.sizeWidth = 42.0;
    p.sizeHeight = 29.0;
    p.resUnit = ResUnit::Ppi;
    p.resolution = 300;
    p.tileUnit = TileUnit::Tiles;
    p.tileSize = 2000;
    p.tileAspect = TileAspect::Ar4_3;
    p.sourceAspect = 2880.0 / 1620.0;

// 收集出来的位置参数按老口径解释： [pattern] [src out scale]。
    QStringList pos;
    for (int i = 1; i < argc; ++i) {
        const QString k = QString::fromLatin1(argv[i]);
// --tile <px>：把镶元尺寸钉成「宽 N 像素」，用来和参考软件逐像素对齐（100 块镶元 @A3/300ppi 量出来正好 429×321）。
// --aspect <w/h>：换源图宽高比（默认 16:9）—— 成品尺寸 / 镶元尺寸都跟它有关，对表时必须用同一张源图的宽高比。
        if (k == QLatin1String("--tile") && i + 1 < argc)
            p.tileUnit = TileUnit::Pixel,
            p.tileSize = QString::fromLatin1(argv[++i]).toDouble();
        else if (k == QLatin1String("--aspect") && i + 1 < argc)
            p.sourceAspect = QString::fromLatin1(argv[++i]).toDouble();
        else
            pos << k;
    }
    if (!pos.isEmpty())
        p.pattern = patternAt(pos[0].toInt());

    const QSize outSize = p.outputSize();
    const QSize tile = p.tilePixelSize();
    const MosaicInfo info = mosaicInfo(p, 0);

    // ./build/griddump.exe 6 --rects  → 每块格子一行「序号 x y 宽 高 横/竖」，
    // 交给 docs/_layoutcmp.py 和原版成品量出来的矩形表直接对结构。
    if (pos.size() > 1 && pos[1] == QLatin1String("--rects")) {
        const QVector<MosaicCell> cs = planCells(p, outSize, QImage());
        out << "# canvas " << outSize.width() << " x " << outSize.height()
            << "  tile " << tile.width() << " x " << tile.height()
            << "  pattern " << info.patternName << "\n";
        for (int i = 0; i < cs.size(); ++i)
            out << i << ' ' << cs[i].rect.left() << ' ' << cs[i].rect.top() << ' '
                << cs[i].rect.width() << ' ' << cs[i].rect.height() << ' '
                << (cs[i].portrait ? "V" : "H") << "\n";
        return 0;
    }

    // ./build/griddump.exe 6 --map  → 按「单位格」打印 H/V 字符图，
    // 用来跟参考软件截图逐行对排布（H 横版、V 竖版、. 漏铺）。
    if (pos.size() > 1 && pos[1] == QLatin1String("--map")) {
        const QVector<MosaicCell> cs = planCells(p, outSize, QImage());
        QVector<qint16> id(outSize.width() * outSize.height(), -1);
        for (int i = 0; i < cs.size(); ++i) {
            const QRect &r = cs[i].rect;
            for (int y = qMax(0, r.top()); y < qMin(outSize.height(), r.bottom() + 1); ++y)
                for (int x = qMax(0, r.left()); x < qMin(outSize.width(), r.right() + 1); ++x)
                    id[y * outSize.width() + x] = qint16(i);
        }
        const int sx = qMax(1, int(std::lround(tile.width() / 4.0)));
        const int sy = qMax(1, int(std::lround(tile.height() / 3.0)));
        const int cols = qMin(120, outSize.width() / sx);
        const int rows = qMin(24, outSize.height() / sy);
        out << "map            = " << cols << " x " << rows << " 单位格（" << sx << "x" << sy
            << " px/格）  镶元 " << tile.width() << "x" << tile.height() << "\n";
        for (int j = 0; j < rows; ++j) {
            const int y = j * sy + sy / 2;
            out << QString::number(j).rightJustified(2) << ' ';
            for (int i = 0; i < cols; ++i) {
                const int x = i * sx + sx / 2;
                const int k = y * outSize.width() + x;
                const int c = id[k];
                out << (c < 0 ? QChar('.') : (cs[c].portrait ? QChar('V') : QChar('H')));
            }
            out << "\n";
        }
        return 0;
    }

    // ./build/griddump.exe 9 --bands → 只打「带」：每个不同的 (顶边, 底边) 一行，
    // 给出带高、块数、朝向。混合族的带序 / 末带残高一眼就能和原版预览对。
    if (pos.size() > 1 && pos[1] == QLatin1String("--bands")) {
        const QVector<MosaicCell> cs = planCells(p, outSize, QImage());
        QMap<QPair<int, int>, QVector<int>> byBand;
        for (int i = 0; i < cs.size(); ++i)
            byBand[{cs[i].rect.top(), cs[i].rect.bottom()}] << i;
        out << "canvas " << outSize.width() << "x" << outSize.height() << "  tile "
            << tile.width() << "x" << tile.height() << "\n";
        int k = 0;
        for (auto it = byBand.constBegin(); it != byBand.constEnd(); ++it, ++k) {
            const QVector<int> &ids = it.value();
            int land = 0, port = 0, wMin = 1 << 30, wMax = 0;
            for (int id : ids) {
                (cs[id].portrait ? port : land)++;
                wMin = qMin(wMin, cs[id].rect.width());
                wMax = qMax(wMax, cs[id].rect.width());
            }
            out << "band " << QString::number(k).rightJustified(2) << "  y "
                << QString::number(it.key().first).rightJustified(4) << ".."
                << QString::number(it.key().second + 1).rightJustified(4) << "  h "
                << QString::number(it.key().second - it.key().first + 1).rightJustified(3)
                << "  n " << QString::number(ids.size()).rightJustified(3) << "  横 " << land
                << " 竖 " << port << "  块宽 " << wMin << ".." << wMax << "\n";
        }
        return 0;
    }

// ./build/griddump.exe 6 --bench [格线预算] → 只测「枚举格子 + 格线去重/抽稀」的耗时和产出，给预览叠加层定预算用。
// ⚠️ 别拿默认那段自检去跑密格：里面的 O(n²) 交叠检查在 15 万块下要跑几分钟，量不到算法本身的耗时。
    if (pos.size() > 1 && pos[1] == QLatin1String("--bench")) {
        const int budget = (pos.size() > 2) ? pos[2].toInt() : 12000;
        QElapsedTimer t;
        t.start();
        const QVector<MosaicCell> cs = planCells(p, outSize, QImage());
        const qint64 cellsMs = t.elapsed();
        t.restart();
        const QVector<QLineF> g = planGridLines(p, outSize, QImage(), budget);
        out << "bench          = cells " << cs.size() << " (" << cellsMs << " ms)  lines "
            << g.size() << " (" << t.elapsed() << " ms)  预算 " << budget << "  canvas "
            << outSize.width() << "x" << outSize.height() << "\n";
        return 0;
    }

    out << "pattern        = " << info.patternName << "\n";
    out << "outputSize     = " << outSize.width() << " x " << outSize.height() << "\n";
    out << "tilePixelSize  = " << tile.width() << " x " << tile.height() << "\n";
    out << "mosaicInfo     = cols " << info.cols << " rows " << info.rows
        << " base " << info.baseCells << " total " << info.totalCells << "\n";

    const QVector<QLineF> grid = planGridLines(p, outSize, QImage());
    out << "gridLines      = " << grid.size() << "\n";

    QSet<int> xs;
    QSet<int> ys;
    for (const QLineF &l : grid) {
        if (qFuzzyCompare(l.x1(), l.x2()))
            xs.insert(int(l.x1()));
        else
            ys.insert(int(l.y1()));
    }
    QVector<int> xv(xs.begin(), xs.end());
    QVector<int> yv(ys.begin(), ys.end());
    std::sort(xv.begin(), xv.end());
    std::sort(yv.begin(), yv.end());

    auto dump = [&](const QVector<int> &v, const char *label) {
        out << label << " count=" << v.size() << "  ";
        QVector<int> d;
        for (int i = 1; i < v.size(); ++i)
            d << v[i] - v[i - 1];
        std::sort(d.begin(), d.end());
        out << "pitch min=" << (d.isEmpty() ? 0 : d.first())
            << " median=" << (d.isEmpty() ? 0 : d[d.size() / 2])
            << " max=" << (d.isEmpty() ? 0 : d.last()) << "\n";
        out << "   first20:";
        for (int i = 0; i < qMin(20, v.size()); ++i)
            out << ' ' << v[i];
        out << "\n";
    };
    dump(xv, "vertical   ");
    dump(yv, "horizontal ");

    QVector<int> hl;
    QVector<int> vl;
    for (const QLineF &l : grid) {
        if (qFuzzyCompare(l.x1(), l.x2()))
            vl << int(l.y2() - l.y1());
        else
            hl << int(l.x2() - l.x1());
    }
    std::sort(hl.begin(), hl.end());
    std::sort(vl.begin(), vl.end());
    auto stats = [&](const QVector<int> &v, const char *label) {
        if (v.isEmpty()) { out << label << " 无\n"; return; }
        out << label << " n=" << v.size() << " min=" << v.first()
            << " 中位=" << v[v.size() / 2] << " max=" << v.last()
            << "  最短 12 条:";
        for (int i = 0; i < qMin(12, v.size()); ++i)
            out << ' ' << v[i];
        out << "\n";
    };
    stats(hl, "横线段长 ");
    stats(vl, "竖线段长 ");

    {
        const QVector<MosaicCell> cs = planCells(p, outSize, QImage());
        int land = 0, port = 0;
        int overlap = 0;
        int minW = 1 << 30, minH = 1 << 30;
        for (int i = 0; i < cs.size(); ++i) {
            (cs[i].portrait ? port : land)++;
            minW = qMin(minW, cs[i].rect.width());
            minH = qMin(minH, cs[i].rect.height());
            for (int j = i + 1; j < cs.size(); ++j)
                if (cs[i].rect.intersects(cs[j].rect))
                    ++overlap;
        }
        double want = patternAspect(p.pattern);
        QString how = QStringLiteral(" / ");
        if (patternKind(p.pattern) == 3) {
            const QPair<int, int> pc = parquetGroupCounts(p.pattern);
            want = double(pc.first) / double(qMax(1, pc.second));
            if (!parquetUsesDiagonal(p.pattern, p.tileAspect))
                want *= double(tile.width()) / double(tile.height());
            how = QStringLiteral(" 横竖 / %1块数比 ")
                      .arg(parquetUsesDiagonal(p.pattern, p.tileAspect) ? QStringLiteral("斜排")
                                                                        : QStringLiteral("条带"));
        } else if (patternKind(p.pattern) == 4 || patternKind(p.pattern) == 5) {
            const QPair<int, int> bc = mixedBandCounts(p.pattern);
            want = double(bc.first) / (double(qMax(1, bc.second)) * patternBaseAspect(p));
            how = QStringLiteral(" 横竖 / 带循环 %1:%2 ⇒ 块数比 ")
                      .arg(bc.first).arg(bc.second);
        }
        out << "cells          = " << cs.size() << "  横 " << land << " / 竖 " << port
            << "  实际比 " << (port > 0 ? double(land) / port : 0.0)
            << "（样式 " << patternAspect(p.pattern) << how << want << "）\n";
        out << "cell size      = 最窄 " << minW << " px  最矮 " << minH << " px\n";
        out << "overlap        = " << overlap << (overlap == 0 ? "  OK\n" : "  ⚠️ 有交叠！\n");

// 「分成无数大小一样的矩形框」—— 花式/混合的内部每块都必须是整块基准尺寸（横版 = 镶元尺寸、竖版 = 转 90°，两者面积相同），只有画布四边的收边块允许被裁小（混合2 左右两端的半格、末带补到底的那一条都算收边）；格线坐标走 l...
// ⚠️ 横版（N行）/竖版那两族不判：它们的格高按「格宽 ÷ 宽高比」算还要乘 rowSpan，拿镶元尺寸去卡会全是误报。
        if (patternKind(p.pattern) >= 3) {
            auto isBase = [&](const MosaicCell &c) {
                const QSize s = c.rect.size();
                return c.portrait
                    ? (qAbs(s.width() - tile.height()) <= 1 && qAbs(s.height() - tile.width()) <= 1)
                    : (qAbs(s.width() - tile.width()) <= 1 && qAbs(s.height() - tile.height()) <= 1);
            };
            int stdLand = 0, stdPort = 0, innerOdd = 0;
            std::map<std::pair<int, int>, int> oddSizes;
            for (const MosaicCell &c : cs) {
                if (isBase(c)) {
                    if (c.portrait) ++stdPort; else ++stdLand;
                    continue;
                }
                const QSize s = c.rect.size();
                ++oddSizes[{s.width(), s.height()}];
                const bool onBorder = c.rect.left() == 0 || c.rect.top() == 0
                    || c.rect.right() >= outSize.width() - 1
                    || c.rect.bottom() >= outSize.height() - 1;
                if (!onBorder)
                    ++innerOdd;
            }
            int nOdd = 0;
            for (const auto &kv : oddSizes)
                nOdd += kv.second;
            out << "整块尺寸       = 横 " << stdLand << " + 竖 " << stdPort << " = "
                << stdLand + stdPort << " / " << cs.size() << "  被裁小的收边块 " << nOdd
                << " (" << QString::number(100.0 * nOdd / cs.size(), 'f', 2) << "%)  内部非整块 "
                << innerOdd << (innerOdd == 0 ? "\n" : "  ⚠️ 画布中间有碎块！\n");
            QVector<std::pair<std::pair<int, int>, int>> os;
            for (const auto &kv : oddSizes)
                os << kv;
            std::sort(os.begin(), os.end(), [](const auto &a, const auto &b) {
                if (a.second != b.second)
                    return a.second > b.second;
                return a.first.first * a.first.second < b.first.first * b.first.second;
            });
            out << "  收边块尺寸:";
            for (int i = 0; i < qMin(6, os.size()); ++i)
                out << ' ' << os[i].first.first << 'x' << os[i].first.second
                    << "×" << os[i].second;
            out << "\n";
        }

// 未覆盖区 —— 斜排的横版块与竖版串是同一套整数格点的两层格点，条带兜底时两类区段各自贯通上下，理论上一个洞都不该有（早先按「行带」推进的斜排会留下 1u 的缝/缺口，靠补平通道糊）。
        QRegion cov;
        for (const MosaicCell &c : cs)
            cov += c.rect;
        const QRegion holes = QRegion(QRect(0, 0, outSize.width(), outSize.height())) - cov;
        qint64 holeArea = 0;
        int maxHW = 0, maxHH = 0, nHoles = 0;
        for (const QRect &hr : holes) {
            holeArea += qint64(hr.width()) * hr.height();
            maxHW = qMax(maxHW, hr.width());
            maxHH = qMax(maxHH, hr.height());
            ++nHoles;
        }
        const double total = double(outSize.width()) * double(outSize.height());
        const int uu = qMax(1, int(std::lround(tile.width() / 4.0)));
        out << "holes          = " << nHoles << " 处  面积 " << holeArea << " ("
            << QString::number(100.0 * holeArea / total, 'f', 2) << "%)  最大 "
            << maxHW << " x " << maxHH << " px\n";
        out << "                 (补平阈值 宽<=" << uu * 2
            << " 高<=" << uu * 4 << " px)\n";

// 直接打带序（H 横版带 / V 竖版带），跟原版白图量出来的 LLPLLPL…、LPPLPPL… 逐行对；混合2 另外打每条带的错缝标记（s = 该带整体左移半格），应严格奇偶交替。
        {
            const int cx = outSize.width() / 2;
            const int cy = outSize.height() / 2;
            const int kind = patternKind(p.pattern);
            if (kind == 4 || kind == 5) {
                QMap<int, QVector<MosaicCell>> byTop;
                for (const MosaicCell &c : cs)
                    byTop[c.rect.top()] << c;
                QString seq, stag;
                int i = 0;
                for (auto it = byTop.constBegin(); it != byTop.constEnd(); ++it, ++i) {
                    int wMin = 1 << 30, wMax = 0;
                    bool port = false;
                    for (const MosaicCell &c : it.value()) {
                        wMin = qMin(wMin, c.rect.width());
                        wMax = qMax(wMax, c.rect.width());
                        port = port || c.portrait;
                    }
                    seq += port ? QLatin1Char('V') : QLatin1Char('H');
                    stag += (wMin < wMax * 3 / 4) ? QLatin1Char('s') : QLatin1Char('.');
                }
                const QPair<int, int> bc = mixedBandCounts(p.pattern);
                out << "bands          = " << seq << "  （循环 " << bc.first << "横 "
                    << bc.second << "竖）\n";
                if (kind == 5)
                    out << "stagger        = " << stag << "  （s = 该带左移半格，应奇偶交替）\n";
            }
// 花式的「中心方框」= 一整个 N 块组：组沿长边方向铺开，所以只有横向那条中轴必须压在画布中心上（「1横M竖」是镜像，换成纵向中轴）。
            const QPair<int, int> pc = parquetGroupCounts(p.pattern);
            const bool transposed = (pc.first == 1 && pc.second > 1);
            int found = -1;
            int foundGap = 1 << 30;
            for (int i = 0; kind == 3 && i < cs.size(); ++i) {
                const QRect &r = cs[i].rect;
                const bool spansY = r.top() <= cy && cy <= r.bottom();
                const bool spansX = r.left() <= cx && cx <= r.right();
                const int gap3 = transposed ? qAbs(r.center().x() - cx) : qAbs(r.center().y() - cy);
                const bool hit = (transposed ? spansY : spansX) && gap3 <= 1;
                if (hit && gap3 < foundGap) {
                    foundGap = gap3;
                    found = i;
                }
            }
            if (kind == 3) {
                out << "center cell    = "
                    << (found < 0 ? QStringLiteral("⚠️ 中心没有起排的格子")
                                  : QStringLiteral("%1 (%2×%3 @ %4,%5)  OK")
                                        .arg(found)
                                        .arg(cs[found].rect.width())
                                        .arg(cs[found].rect.height())
                                        .arg(cs[found].rect.left())
                                        .arg(cs[found].rect.top()))
                    << "  [中心 " << cx << "," << cy << "]\n";
            }
            if (found >= 0) {
                QVector<int> row;
                for (int i = 0; i < cs.size(); ++i)
                    if (cs[i].rect.top() <= cy && cy <= cs[i].rect.bottom())
                        row << i;
                std::sort(row.begin(), row.end(), [&](int a, int b) {
                    return cs[a].rect.left() < cs[b].rect.left();
                });
                const int at = row.indexOf(found);
                out << "中心排序列     = 从中心向右:";
                for (int i = qMax(0, at); i < qMin(at + 8, row.size()); ++i)
                    out << (cs[row[i]].portrait ? " 竖" : " 横");
                out << "\n";
            }
            if (patternKind(p.pattern) == 3) {
                int port = 0, flush = 0;
                for (int i = 0; i < cs.size(); ++i) {
                    if (!cs[i].portrait)
                        continue;
                    ++port;
                    const QRect a = cs[i].rect;
                    for (int j = 0; j < cs.size(); ++j) {
                        if (cs[j].portrait)
                            continue;
                        const QRect b = cs[j].rect;
                        if (b.bottom() == a.bottom() && b.right() >= a.left() - 2
                            && b.left() <= a.right() + 2) {
                            ++flush;
                            break;
                        }
                    }
                }
                out << "底部持平       = 竖版块 " << port << " 块，与相邻横版块底边重合 " << flush
                    << " 块 (" << (port ? 100.0 * flush / port : 0.0) << "%)\n";
            }
        }
    }

    if (pos.size() > 3) {
        const QString srcPath = pos[2];
        const QString outPath = pos[3];
        const double scale = (pos.size() > 4) ? pos[4].toDouble() : 0.1753;
        const int W = qMax(16, int(std::lround(outSize.width() * scale)));
        const int H = qMax(16, int(std::lround(outSize.height() * scale)));
        QImage img(W, H, QImage::Format_RGB32);
        img.fill(QColor(0xE4, 0xE5, 0xE8));
        const QImage src = loadImageScaled(srcPath, QSize(W, H));
        QPainter pt(&img);
        if (!src.isNull())
            pt.drawImage(QPoint(0, 0), src);
        pt.setRenderHint(QPainter::Antialiasing, false);
        pt.setPen(QPen(QColor(16, 18, 22, 165), 1.0));
        for (const QLineF &l : grid)
            pt.drawLine(QPointF(l.x1() * scale, l.y1() * scale),
                        QPointF(l.x2() * scale, l.y2() * scale));
        pt.end();
        out << "render         = " << outPath << "  " << W << " x " << H
            << "  (scale " << scale << ")\n";
        img.save(outPath);
    }

    int shown = 0;
    for (const QLineF &l : grid) {
        if (qFuzzyCompare(l.x1(), l.x2()))
            continue;
        out << "  H y=" << int(l.y1()) << "  x " << int(l.x1()) << ".." << int(l.x2())
            << "  len " << int(l.x2() - l.x1()) << "\n";
        if (++shown >= 16)
            break;
    }
    return 0;
}
