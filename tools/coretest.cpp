// 核心算法离线验证工具：对测试图跑漂白/检测/校正，输出结果供人工检查
#include "core/image/Filters.h"
#include "core/io/ImageIO.h"
#include "features/compress/Compress.h"
#include "features/docclean/Bleach.h"
#include "features/docclean/DocDetect.h"
#include "features/docclean/PaperOutput.h"
#include "features/hwsim/HwSim.h"
#include "features/idphoto/IdLayout.h"
#include "features/idphoto/IdMatting.h"
#include "features/idphoto/IdPipeline.h"
#include "features/idphoto/IdSpecs.h"
#include "features/mosaic/Mosaic.h"
#include "features/superres/Onnx.h"
#include "features/superres/Pipelines.h"
#include "features/superres/SuperRes.h"
#include "features/superres/SuperResImg.h"
#include "features/superres/Onnx.h"
#include "features/superres/Pipelines.h"
#include "features/superres/SuperRes.h"
#include "features/superres/SuperResImg.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>   // QFontDatabase 需要 QGuiApplication（手写模拟的字体加载）
#include <QImage>
#include <QMap>
#include <QPainter>
#include <QSet>
#include <QTextStream>

#include <cmath>

using namespace algo;

// 「还是基准矩形（或它的转置）」判据：条带模型要把整幅均匀摊到画布下边缘，
// 行高会被拉伸（原版同样如此：27 行摊 1712 px ⇒ 每行 63.4 而非理想的 62.4），
// 所以按**比例**放行 4%，再给 1.5 px 的取整余量。
// 早先那个「竖版 = 把横版格拉高到 tw·A（17 → 22.7，差 33%）」的错误照样拦得住。
static bool nearCell(double v, double want)
{
    return qAbs(v - want) <= qMax(1.5, want * 0.04);
}

int main(int argc, char *argv[])
{
    // QGuiApplication：手写模拟要 QFontDatabase 从 TTF 动态加载字体
    QGuiApplication app(argc, argv);
    QTextStream out(stdout);

    const QString inDir = argc > 1 ? QString::fromLocal8Bit(argv[1])
                                   : QStringLiteral("F:/WinTools/T-图像处理/PictureCleaner-v1.1.5.0607-免费版/PictureCleaner/测试图");
    const QString outDir = argc > 2 ? QString::fromLocal8Bit(argv[2])
                                    : QStringLiteral("C:/Users/rain/Documents/ImageTool/docs/algotest");
    QDir().mkpath(outDir);

    // 缩放（重采样）自检：核函数、逐行归一化、预乘 alpha 都是纯数学，不需要外部测试图。
    {
        out << "=== 缩放算法（algo::resampleImage）\n";
        const auto nameOf = [](ScaleAlgo a) {
            switch (a) {
            case ScaleAlgo::Auto: return QStringLiteral("自动");
            case ScaleAlgo::Area: return QStringLiteral("面积平均");
            case ScaleAlgo::Bicubic: return QStringLiteral("双三次");
            case ScaleAlgo::Lanczos: return QStringLiteral("Lanczos");
            case ScaleAlgo::Nearest: return QStringLiteral("最近邻");
            }
            return QString();
        };
        const ScaleAlgo algs[] = {ScaleAlgo::Auto, ScaleAlgo::Area, ScaleAlgo::Bicubic,
                                  ScaleAlgo::Lanczos, ScaleAlgo::Nearest};

        // 平场：权重没归一化的话缩放后亮度会漂（边界塌 / 整体变暗）
        QImage flat(37, 23, QImage::Format_ARGB32);
        flat.fill(QColor(70, 130, 200, 255));
        // 1px 棋盘格按 2:1 缩小：面积平均 / 双三次 / Lanczos 都该得到中灰 128，最近邻只会是 0 或 255
        QImage checker(64, 64, QImage::Format_ARGB32);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                checker.setPixelColor(x, y, ((x + y) % 2) ? Qt::black : Qt::white);
        // 硬边放大：最近邻只有 0/255 两级，插值核会造出中间灰
        QImage edge(8, 8, QImage::Format_ARGB32);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                edge.setPixelColor(x, y, x < 4 ? Qt::black : Qt::white);
        // 半透明红 + 全透明：预乘处理正确时「红分量 ≤ alpha」恒成立，透明区不会渗色
        QImage alphaImg(2, 2, QImage::Format_ARGB32);
        alphaImg.fill(Qt::transparent);
        alphaImg.setPixelColor(0, 0, QColor(255, 0, 0, 128));

        for (ScaleAlgo a : algs) {
            const QImage f = resampleImage(flat, QSize(11, 7), a);
            const bool flatOk = f.size() == QSize(11, 7)
                                && f.pixelColor(5, 3) == QColor(70, 130, 200, 255);

            const QImage ch = resampleImage(checker, QSize(32, 32), a);
            const int mid = ch.isNull() ? -1 : ch.pixelColor(16, 16).red();
            // 面积平均系（自动/面积平均/双三次/Lanczos）缩小时核按比例展宽 → 抗混叠；最近邻不抗
            const bool aliasOk = (a == ScaleAlgo::Nearest) ? (mid == 0 || mid == 255)
                                                           : (qAbs(mid - 128) <= 2);

            const QImage e = resampleImage(edge, QSize(64, 64), a);
            QSet<int> levels;
            if (!e.isNull())
                for (int x = 0; x < e.width(); ++x)   // 沿 x 扫过竖边；列方向是常数，扫列只会得到 1 级
                    levels.insert(e.pixelColor(x, 31).red());
            // 插值核在硬边处必然造出中间灰；最近邻只有 2 级，面积平均放大时退化成最近邻（同样 2 级）
            const bool boxLike = (a == ScaleAlgo::Nearest || a == ScaleAlgo::Area);
            const bool smoothOk = boxLike ? (levels.size() <= 2) : (levels.size() >= 8);

            // 预乘的意义：透明区域不能渗出颜色。返回值是**非预乘**的 ARGB32，
            // 所以判据是「alpha = 0 的像素 RGB 必须也是 0」，而不是 r ≤ a
            //（非预乘空间里 r > a 完全合法：半透明红就是 (255,0,0,128)）。
            const QImage al = resampleImage(alphaImg, QSize(8, 8), ScaleAlgo::Area);
            bool premulOk = !al.isNull();
            int opaqueRed = 0;
            if (premulOk)
                for (int y = 0; y < al.height() && premulOk; ++y)
                    for (int x = 0; x < al.width(); ++x) {
                        const QColor c = al.pixelColor(x, y);
                        if (c.alpha() == 0) {
                            if (c.red() || c.green() || c.blue()) {
                                premulOk = false;
                                break;
                            }
                        } else if (c.alpha() == 128) {
                            ++opaqueRed;   // 半透明红原样保留
                        }
                    }
            premulOk = premulOk && opaqueRed == 16;   // 2×2 的那个红点放大到 4×4

            out << QString("  %1 平场 %2 | 缩到 1/2 中心 %3 (%4) | 硬边放大灰阶 %5 (%6) | 预乘 %7\n")
                       .arg(nameOf(a), -8)
                       .arg(flatOk ? "✓" : "✗")
                       .arg(mid, 3)
                       .arg(aliasOk ? "✓" : "✗")
                       .arg(levels.size(), 3)
                       .arg(smoothOk ? "✓" : "✗")
                       .arg(premulOk ? "✓" : "✗");
        }
        // 落一张图供肉眼比较：同一个源图 × 5 种算法缩小到 1/4
        QImage src = loadImage(inDir + "/校正图片.jpg");
        if (!src.isNull()) {
            const QSize t(qMax(1, src.width() / 4), qMax(1, src.height() / 4));
            for (ScaleAlgo a : algs)
                resampleImage(src, t, a).save(outDir + QString("/scale_%1.png").arg(int(a)));
            out << "  已写出 scale_0..4.png（同一源图 × 5 种算法缩到 1/4）\n";
        }
        out << "\n";
    }

    // 压缩/转格式收益估算（Imagine 复刻核心）
    {
        out << "=== 压缩对比\n";
        const QStringList names{"校正图片.jpg", "彩色分级保留.jpg", "webp格式.webp"};
        for (const QString &name : names) {
            const QString path = inDir + "/" + name;
            QImage img = loadImage(path);
            if (img.isNull()) { out << "  SKIP " << name << "\n"; continue; }
            const qint64 orig = QFileInfo(path).size();
            CompressParams p;
            p.quality = 80;
            out << "  " << name << "  " << img.width() << "x" << img.height()
                << "  原始 " << orig << " B\n";
            struct Case { OutFormat fmt; bool quant; int colors; const char *label; };
            const Case cases[] = {
                {OutFormat::Jpeg, false, 0, "jpg"},
                {OutFormat::Webp, false, 0, "webp"},
                {OutFormat::Png, false, 0, "png(不量化)"},
                {OutFormat::Png, true, 256, "png(256色)"},
                {OutFormat::Png, true, 128, "png(128色)"},
                {OutFormat::Png, true, 64, "png(64色)"},
            };
            for (const Case &c : cases) {
                p.format = c.fmt;
                p.pngQuantize = c.quant;
                p.pngColors = c.colors ? c.colors : 256;
                const qint64 est = estimateSize(img, c.fmt,
                                                QFileInfo(name).suffix().toLower(), p);
                out << QString("      %1 -> %2 B (%3%)")
                           .arg(c.label, -14)
                           .arg(est)
                           .arg(orig > 0 ? est * 100.0 / orig : 0.0, 0, 'f', 1) << "\n";
            }
            // 落地一张量化 PNG 供肉眼检查
            p.format = OutFormat::Png;
            p.pngQuantize = true;
            p.pngColors = 128;
            const QString qpath = outDir + "/" + QFileInfo(name).completeBaseName()
                                  + "_q128.png";
            prepareForFormat(img, OutFormat::Png, p).save(qpath);
            out << "      写出 " << qpath << " (" << QFileInfo(qpath).size() << " B)\n";

            // 走 UI 同一入口 compressFile：转 WebP
            CompressParams wp;
            wp.format = OutFormat::Webp;
            wp.quality = 80;
            wp.suffix = QStringLiteral("_webp");
            // ⚠️ 必须显式指定「指定路径」：默认档是 RenameInPlace，它**忽略 outDir 参数**、
            //    把产物写到源图旁边 —— 而这里的源图在厂商原目录（F:\WinTools\...\测试图），
            //    会污染外部测试素材目录（实测确实往那儿写了 3 个 _webp.webp）。
            wp.outputMode = OutputMode::PickDir;
            const CompressResult r = compressFile(path, outDir + "/压缩输出", wp);
            out << "      compressFile->webp: " << (r.ok ? "OK" : r.error)
                << "  " << r.outPath << "  " << r.before << " -> " << r.after << " B\n";
        }
        out << "\n";
    }

    // WebP 读写（libwebp 静态集成）往返验证
    {
        const QString wp = inDir + "/webp格式.webp";
        QImage img = loadImage(wp);
        out << "=== WebP 读取: " << (img.isNull() ? "失败" : "成功")
            << "  " << img.width() << "x" << img.height() << "\n";
        if (!img.isNull()) {
            out << "  原文件: " << QFileInfo(wp).size() << " B\n";
            for (int q : {90, 75, 50}) {
                const QString p = outDir + QString("/webp_q%1.webp").arg(q);
                if (saveImage(img, p, q))
                    out << "  q=" << q << " -> " << QFileInfo(p).size() << " B\n";
                else
                    out << "  q=" << q << " 保存失败\n";
            }
            const QString lossless = outDir + "/webp_lossless.webp";
            if (saveImage(img, lossless, -1, true))
                out << "  lossless -> " << QFileInfo(lossless).size() << " B\n";
            QImage back = loadImage(outDir + "/webp_q75.webp");
            out << "  回读 q75: " << back.width() << "x" << back.height()
                << (back.size() == img.size() ? " 尺寸一致" : " 尺寸不一致") << "\n";
            img.save(outDir + "/webp_from_png.png");
            out << "  转 PNG -> " << QFileInfo(outDir + "/webp_from_png.png").size() << " B\n";
        }
        out << "\n";
    }

    // 马赛克「格式」下拉：outFormatOrder 里每一项都必须真写得出去，无损档还要读得回来
    // 且逐像素一致。这一条防的是「列了个本机写不出的档位」—— 原版的 PSB / RAW 一族
    // 就是这样被排除的。TIFF / PSD 走自研编码器（core/io/TiffPsdCodec），所以这里同时
    // 是那两个编码器的回归测试；PSD 只写不读，字节层面的对错交给 tools/fmtcheck.py。
    {
        QImage rgb(97, 53, QImage::Format_RGB32);
        for (int y = 0; y < rgb.height(); ++y)
            for (int x = 0; x < rgb.width(); ++x)
                rgb.setPixelColor(x, y, QColor((x * 2) & 0xFF, (y * 4) & 0xFF, ((x + y) * 2) & 0xFF));
        // 带 alpha 的探针走的是编码器的另一条分支（TIFF 要写 ExtraSamples、PSD 要 4 通道）。
        // 文档漂白把带 alpha 的图另存成 .tif 时真会走到，不是摆设分支。
        QImage argb = rgb.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < argb.height(); ++y)
            for (int x = 0; x < argb.width(); ++x)
                argb.setPixelColor(x, y, QColor(rgb.pixelColor(x, y).red(),
                                                rgb.pixelColor(x, y).green(),
                                                rgb.pixelColor(x, y).blue(),
                                                (x * 3 + y * 5) & 0xFF));
        // 无损档逐像素比对的基准；fmtcheck.py 也拿这两张对照 TIFF / PSD 的内容
        rgb.save(outDir + QStringLiteral("/fmt_ref.png"));
        argb.save(outDir + QStringLiteral("/fmt_ref_argb.png"));

        int fmtCount = 0;
        const OutFileFormat *order = outFormatOrder(&fmtCount);
        int bad = 0;

        // 一档跑一遍：写出去 → 读回来 → 逐像素比。返回这一档的异常数（0 或 1）。
        // tag 只影响文件名（A = 带 alpha，P = 真图），基准 PNG 由调用方写；
        // label 是打在行末的说明，探针带 alpha 时自动追加 α / α→丢。
        auto runOne = [&out, &outDir](OutFileFormat f, const QImage &probe, const QString &tag,
                                      const QString &label) -> int {
            const QString sfx = outFormatSuffix(f);
            const QString p = outDir + QStringLiteral("/fmt_%1%2.%3").arg(int(f)).arg(tag).arg(sfx);
            QFile::remove(p);
            const bool lossless = outFormatQuality(f) < 0;
            const bool hasReader = f != OutFileFormat::Psd;   // PSD 只写不读，见 TiffPsdCodec.h
            // BMP / PPM 的写入端就是 24 位，alpha 必掉，所以那两档只比 RGB；
            // 能带 alpha 出去的那几档（PNG / WebP / TIFF / PSD）连 alpha 一起比。
            const bool alphaKept = sfx == QLatin1String("png") || sfx == QLatin1String("webp")
                                   || sfx == QLatin1String("tiff") || sfx == QLatin1String("psd");
            const bool writable = canSaveSuffix(sfx);
            const bool saved = writable && saveImage(probe, p, outFormatQuality(f));
            QImage back;
            if (saved && hasReader)
                back = loadImage(p);
            const bool ok = writable && saved && QFileInfo::exists(p)
                            && QFileInfo(p).size() > 0
                            && (!hasReader || back.size() == probe.size());
            int diff = 0;
            if (ok && lossless && hasReader) {
                for (int y = 0; y < probe.height(); ++y)
                    for (int x = 0; x < probe.width(); ++x) {
                        const QColor a = probe.pixelColor(x, y);
                        const QColor b = back.pixelColor(x, y);
                        if (a.red() != b.red() || a.green() != b.green() || a.blue() != b.blue()
                            || (alphaKept && a.alpha() != b.alpha()))
                            ++diff;
                    }
            }
            out << "  " << (ok ? "✓ " : "✗ ") << outFormatName(f) << label
                << (probe.hasAlphaChannel()
                        ? (alphaKept ? QStringLiteral("  α") : QStringLiteral("  α→丢"))
                        : QString())
                << "  ." << sfx
                << "  q=" << outFormatQuality(f)
                << (saved ? QStringLiteral("  %1 B").arg(QFileInfo(p).size())
                          : QStringLiteral("  写不出"))
                << (lossless ? (hasReader ? QStringLiteral("  像素差 %1").arg(diff)
                                          : QStringLiteral("  不回读"))
                             : QString())
                << "\n";
            return (!ok || (lossless && diff != 0)) ? 1 : 0;
        };

        out << "=== 马赛克输出格式档位（合成探针：不带 alpha / 带 alpha 各一遍）\n";
        const QString noTag;
        for (int i = 0; i < fmtCount; ++i)
            bad += runOne(order[i], rgb, noTag, QString());
        for (int i = 0; i < fmtCount; ++i)
            bad += runOne(order[i], argb, QStringLiteral("A"), QString());

        // 真图再走一遍自研的那两档：合成探针图案太规整、行又只有 97 像素，
        // PackBits 的字面分支和「一行上千字节」的长度都没压到。
        const QImage photo = loadImageScaled(inDir + QStringLiteral("/较暗的图片.jpg"),
                                             QSize(720, 720));
        if (!photo.isNull()) {
            photo.save(outDir + QStringLiteral("/fmt_photo_ref.png"));
            out << "=== 真图 " << photo.width() << "x" << photo.height()
                << "（只跑自研编码器那两档，其余是 Qt 的编码器）\n";
            const QString pTag = QStringLiteral("P");
            const QString pLabel = QStringLiteral("  真图");
            bad += runOne(OutFileFormat::Tiff, photo, pTag, pLabel);
            bad += runOne(OutFileFormat::Psd, photo, pTag, pLabel);
        }
        out << "  异常 " << bad << (bad == 0 ? "  ✓" : "  ✗") << "\n\n";
    }

    const QStringList files{"webp格式.webp", "复杂背景检测四角.jpg", "彩色分级保留.jpg",
                            "校正图片.jpg", "试卷带阴影.jpg", "较暗的图片.jpg"};
    for (const QString &name : files) {
        const QString path = inDir + "/" + name;
        QImage img = loadImage(path);
        if (img.isNull()) {
            out << "SKIP (无法读取): " << name << "  [需要 WebP 插件?]\n";
            continue;
        }
        out << "=== " << name << "  " << img.width() << "x" << img.height() << "\n";
        const QString base = QFileInfo(name).completeBaseName();

        QElapsedTimer t;
        // 四角检测 + 透视校正
        t.start();
        QPolygonF quad = detectCorners(img);
        out << "  detectCorners: " << (quad.isEmpty() ? "失败" : "OK")
            << "  用时 " << t.elapsed() << "ms";
        if (!quad.isEmpty()) {
            out << "  角点: ";
            for (const QPointF &p : quad)
                out << QString("(%1,%2) ").arg(p.x(), 0, 'F', 0).arg(p.y(), 0, 'F', 0);
            QImage corrected = perspectiveCorrect(img, quad);
            corrected.save(outDir + "/" + base + "_corrected.png");
            out << "\n  校正尺寸: " << corrected.width() << "x" << corrected.height();
        }
        out << "\n";

        // 漂白三种算法（黑白）
        for (auto a : {BleachAlgo::Realtime, BleachAlgo::Fast, BleachAlgo::Adaptive}) {
            t.start();
            QImage r = bleach(img, BleachMode::BlackWhite, a, 60, 60);
            out << "  漂白[" << int(a) << "] 用时 " << t.elapsed() << "ms\n";
            r.save(outDir + "/" + base + "_bleach" + QString::number(int(a)) + ".png");
        }
        // 彩色漂白（保留红蓝笔）
        QImage rc = bleach(img, BleachMode::Color, BleachAlgo::Realtime, 60, 60);
        rc.save(outDir + "/" + base + "_bleach_color.png");

        // 预处理抽查
        sharpen(img, 1.0).save(outDir + "/" + base + "_sharpen.png");
        autoQuantize(img).save(outDir + "/" + base + "_autolevel.png");

        // 规格化 A4 300dpi + DPI 写入验证
        QImage a4 = normalizeToPaper(img.scaled(1000, 1000, Qt::KeepAspectRatio),
                                     PaperSize::A4, false, 300);
        saveWithDpi(a4, outDir + "/" + base + "_a4.png", 300);
        QImage reloaded(outDir + "/" + base + "_a4.png");
        out << "  A4 规格化: " << a4.width() << "x" << a4.height()
            << "  重载DPI: " << reloaded.devicePixelRatio() << "\n";
    }
    // 马赛克拼图（AndreaMosaic 复刻）离线验证：
    // 用 algotest 目录里已有的缩略图当素材库，把一张测试图拼成马赛克。
    {
        out << "=== 马赛克拼图\n";
        MosaicParams p;
        p.sizeUnit = LenUnit::Cm;
        p.sizeWidth = 42.0;
        p.sizeHeight = 29.0;
        p.resolution = 150;   // 离线验证用小分辨率，跑得快
        p.tileUnit = TileUnit::TilesPerRow;
        p.tileSize = 40.0;
        p.pattern = MosaicPattern::Landscape;
        p.colorChange = 30;

        const QSize tileSize = p.tilePixelSize();
        const QSize canvasSize = p.outputSize();
        out << "  画布 " << canvasSize.width() << "x" << canvasSize.height()
            << "  镶元 " << tileSize.width() << "x" << tileSize.height()
            << "  行数 " << mosaicRows(canvasSize, tileSize) << "\n";

        QElapsedTimer t;
        t.start();
        MosaicLibrary lib;
        const bool libOk = lib.loadFromFolder(outDir, tileSize);
        out << "  素材库: " << (libOk ? "OK" : "失败") << "  张数 " << lib.count()
            << "  跳过 " << lib.skipped().size() << "  用时 " << t.elapsed() << "ms\n";

        const QImage src = loadImage(inDir + "/复杂背景检测四角.jpg");

        if (libOk) {
            for (int cc : {0, 50}) {
                MosaicParams q = p;
                q.colorChange = cc;
                q.halfTilePercent = (cc == 0) ? 0 : 15;
                t.restart();
                const MosaicResult r = buildMosaic(src, lib, q);
                out << "  colorChange=" << cc << "% ½镶元=" << q.halfTilePercent << "% -> "
                    << (r.image.isNull() ? ("失败: " + r.error) : "OK")
                    << "  块数 " << r.cells << "  用到素材 " << r.usedTiles
                    << "  用时 " << t.elapsed() << "ms\n";
                if (!r.image.isNull()) {
                    const QString op = outDir + QString("/mosaic_cc%1.jpg").arg(cc);
                    r.image.save(op, "JPG", 90);
                    out << "      写出 " << op << " (" << QFileInfo(op).size() << " B)\n";
                }
            }
        }

        // ---- 花式（N横 M竖）：整幅必须被「基准矩形 + 它转 90°」严丝合缝地分割 ----
        // 用户口径两条：
        //   ① 每行水平方向 N 横后 M 竖，以中心方框为起点向四周铺开；
        //   ② **非边缘区域只有一种矩形框**（基准矩形和它的转置），宽高比例刚好铺贴，
        //      不留缝、不留缺口、不留任何其他形状的碎块。
        // ② 可以机器判定，所以对「每个花式 × 每个镶元宽高比」全跑一遍：
        //   漏铺面积 == 0、内部格子尺寸全部等于基准（±1 px 取整）、格子之间不交叠。
        // ⚠️ 任一组合失败都要指名道姓地打出来（漏铺 / 交叠 按「样式 × 宽高比」分别记账），
        //    否则只看到全局数字，找不出是哪一个宽高比的格点算错。
        if (libOk) {
            const MosaicPattern pats[] = {
                // 横版 / 竖版 / （N行）族：条带模型同样必须严丝合缝 —— 错缝带在左右两端
                // 会出裁边块，但那些块贴着画布边缘，边界块由 onBorder 豁免。
                MosaicPattern::Landscape, MosaicPattern::Landscape2,
                MosaicPattern::Landscape3, MosaicPattern::Landscape5,
                MosaicPattern::Portrait, MosaicPattern::Portrait2,
                MosaicPattern::Portrait3, MosaicPattern::Portrait5,
                MosaicPattern::Parquet11, MosaicPattern::Parquet21, MosaicPattern::Parquet31,
                MosaicPattern::Parquet51, MosaicPattern::Parquet12, MosaicPattern::Parquet13,
                MosaicPattern::Parquet15,
                // 混合系同样必须严丝合缝：竖版带换成**转置**镶元之后，带与带之间
                // （th ↔ tw 交替）本就该闭合，末带补到画布下边缘 ⇒ 漏铺必须是 0。
                MosaicPattern::Mixed12, MosaicPattern::Mixed13, MosaicPattern::Mixed15,
                MosaicPattern::Mixed18, MosaicPattern::Mixed11, MosaicPattern::Mixed21,
                MosaicPattern::Mixed31, MosaicPattern::Mixed51,
                MosaicPattern::Mixed2_12, MosaicPattern::Mixed2_13, MosaicPattern::Mixed2_15,
                MosaicPattern::Mixed2_18, MosaicPattern::Mixed2_11, MosaicPattern::Mixed2_21,
                MosaicPattern::Mixed2_31, MosaicPattern::Mixed2_51};
            const TileAspect aspects[] = {TileAspect::Ar4_3, TileAspect::Ar3_2,
                                          TileAspect::Ar16_9, TileAspect::Ar1_1};
            qint64 holePx = 0;
            int innerOdd = 0, overlap = 0, combos = 0;
            QMap<QString, int> oddBy;
            QStringList oddSample, badCombo;
            QVector<QString> badHole, badOv;
            for (MosaicPattern pat : pats) {
                for (TileAspect ar : aspects) {
                    MosaicParams q = p;
                    q.pattern = pat;
                    q.tileAspect = ar;
                    const QSize cv = q.outputSize();
                    const QSize ts = q.tilePixelSize();
                    // 期望格形 = **实数**基准矩形（tw × tw/A）和它的转置，不是取整后的 ts：
                    // 镶元 62×47 时实数是 62×46.5，而排布要把整幅均匀摊到画布上，
                    // 单格会比 ts 高/矮 1~2 px —— 拿 ts 当尺子会把正常的拉伸误报成「其他形状」。
                    const double a = patternBaseAspect(q);
                    const double wL = cv.width()
                        / double(qMax(1, int(std::lround(cv.width() / double(ts.width())))));
                    const double wP = cv.width()
                        / double(qMax(1, int(std::lround(cv.width() / (double(ts.width()) / a)))));
                    const double hL = wL / a;      // 横版格高
                    const double hP = wP * a;      // 竖版格高 = 横版格的**宽**（真转置）
                    const QVector<MosaicCell> cs = planCells(q, cv, QImage());
                    int oddHere = 0;
                    qint64 holeHere = 0;
                    QRegion cov;
                    for (const MosaicCell &c : cs)
                        cov += c.rect;
                    for (const QRect &hr : QRegion(QRect(0, 0, cv.width(), cv.height())) - cov) {
                        holeHere += qint64(hr.width()) * hr.height();
                        if (badHole.size() < 10)
                            badHole << QString("%1 %2 缝 %3x%4 @%5,%6")
                                           .arg(patternName(pat), tileAspectName(ar))
                                           .arg(hr.width()).arg(hr.height())
                                           .arg(hr.left()).arg(hr.top());
                    }
                    holePx += holeHere;
                    for (const MosaicCell &c : cs) {
                        const QSize s = c.rect.size();
                        const bool base = c.portrait
                            ? (nearCell(s.width(), wP) && nearCell(s.height(), hP))
                            : (nearCell(s.width(), wL) && nearCell(s.height(), hL));
                        const bool onBorder = c.rect.left() == 0 || c.rect.top() == 0
                            || c.rect.right() >= cv.width() - 1
                            || c.rect.bottom() >= cv.height() - 1;
                        if (!base && !onBorder) {
                            ++innerOdd;          // 画布中间的「其他形状」——② 要禁的东西
                            ++oddHere;
                            if (oddSample.size() < 8)
                                oddSample << QString("%1 %2 %3x%4 @%5,%6 portrait=%7")
                                                  .arg(patternName(pat), tileAspectName(ar))
                                                  .arg(s.width()).arg(s.height())
                                                  .arg(c.rect.left()).arg(c.rect.top())
                                                  .arg(c.portrait);
                        }
                    }
                    if (oddHere)
                        oddBy.insert(QString::fromLatin1("%1 %2").arg(patternName(pat),
                                                                      tileAspectName(ar)), oddHere);
                    int ovHere = 0;
                    for (int i = 0; i < cs.size(); ++i)
                        for (int j = i + 1; j < cs.size(); ++j)
                            if (cs[i].rect.intersects(cs[j].rect)) {
                                ++ovHere;
                                if (badOv.size() < 10)
                                    badOv << QString("%1 %2 [%3] %4x%5 @%6,%7 压 [%8] %9x%10 @%11,%12")
                                                 .arg(patternName(pat), tileAspectName(ar))
                                                 .arg(cs[i].portrait ? "竖" : "横")
                                                 .arg(cs[i].rect.width()).arg(cs[i].rect.height())
                                                 .arg(cs[i].rect.left()).arg(cs[i].rect.top())
                                                 .arg(cs[j].portrait ? "竖" : "横")
                                                 .arg(cs[j].rect.width()).arg(cs[j].rect.height())
                                                 .arg(cs[j].rect.left()).arg(cs[j].rect.top());
                            }
                    overlap += ovHere;
                    if (holeHere || ovHere || oddHere)
                        badCombo << QString("%1 %2: 漏铺 %3 px  交叠 %4  其他形状 %5  （画布 %6x%7 镶元 %8x%9）")
                                        .arg(patternName(pat), tileAspectName(ar))
                                        .arg(holeHere).arg(ovHere).arg(oddHere)
                                        .arg(cv.width()).arg(cv.height())
                                        .arg(ts.width()).arg(ts.height());
                    ++combos;
                }
            }
            const bool tight = holePx == 0 && innerOdd == 0 && overlap == 0;
            out << "  全部样式严丝合缝（" << combos << " 组样式×宽高比）: 漏铺 " << holePx
                << " px  内部其他形状 " << innerOdd << " 块  交叠 " << overlap
                << (tight ? "  OK\n" : "  ⚠️ 不满足「只有一种矩形框」!\n");
            for (const QString &s : badCombo)
                out << "      " << s << "\n";
            for (const QString &s : badHole)
                out << "        " << s << "\n";
            for (const QString &s : badOv)
                out << "        " << s << "\n";
            for (auto it = oddBy.constBegin(); it != oddBy.constEnd(); ++it)
                out << "      " << it.key() << ": " << it.value() << " 块\n";
            for (const QString &s : oddSample)
                out << "        " << s << "\n";
        }

        // ---- 混合 / 混合2：带循环与错缝必须逐条对上参考软件的白图实测 ----
        // 原版实测（docs/prev_9..20.png，A3 画布 699x483 逐缝量出来的带序）：
        //   1.5横1竖 → LLPLLPL…、2.3 → LLLP、3.8 → LLLLLP、6.0 → 8 条一带循环；
        //   1横1.3竖 → LP、1横2.7竖 → LPP、1横4.0竖 → LPPP、1横6.7竖 → 1:5；
        //   带序**从画布顶部起、一条横版带打头**（不是中心起排），竖版带比横版带
        //   多 A 倍格子（格 = 基准矩形转 90°，不是把横版格拉高）；
        //   混合2 与混合的**唯一**差别：奇数号带整体左移半格（首块宽 = 满格的一半）。
        // 这几条以前全都不成立 —— 用户说「其他样式还是与原本不符合，混合最突出」。
        if (libOk) {
            struct Exp { MosaicPattern pat; int landBands; int portBands; bool stagger; };
            const Exp exp[] = {
                {MosaicPattern::Mixed12,   2, 1, false}, {MosaicPattern::Mixed13,   3, 1, false},
                {MosaicPattern::Mixed15,   5, 1, false}, {MosaicPattern::Mixed18,   8, 1, false},
                {MosaicPattern::Mixed11,   1, 1, false}, {MosaicPattern::Mixed21,   1, 2, false},
                {MosaicPattern::Mixed31,   1, 3, false}, {MosaicPattern::Mixed51,   1, 5, false},
                {MosaicPattern::Mixed2_12, 2, 1, true},  {MosaicPattern::Mixed2_13,  3, 1, true},
                {MosaicPattern::Mixed2_15, 5, 1, true},  {MosaicPattern::Mixed2_18,  8, 1, true},
                {MosaicPattern::Mixed2_11, 1, 1, true},  {MosaicPattern::Mixed2_21,  1, 2, true},
                {MosaicPattern::Mixed2_31, 1, 3, true},  {MosaicPattern::Mixed2_51,  1, 5, true},
            };
            int badCycle = 0, badStag = 0, badShape = 0;
            QStringList cycSample;
            for (const Exp &e : exp) {
                MosaicParams q = p;
                q.pattern = e.pat;
                const QSize cv = q.outputSize();
                const QSize ts = q.tilePixelSize();
                const double aa = patternBaseAspect(q);
                const double wLa = cv.width()
                    / double(qMax(1, int(std::lround(cv.width() / double(ts.width())))));
                const double wPa = cv.width()
                    / double(qMax(1, int(std::lround(cv.width() / (double(ts.width()) / aa)))));
                const QVector<MosaicCell> cs = planCells(q, cv, QImage());
                QMap<int, QVector<MosaicCell>> byTop;
                for (const MosaicCell &c : cs)
                    byTop[c.rect.top()] << c;
                const int clen = e.landBands + e.portBands;
                int i = 0;
                for (auto it = byTop.constBegin(); it != byTop.constEnd(); ++it, ++i) {
                    const bool wantPort = (i % clen) >= e.landBands;
                    int nPort = 0, nLand = 0, wMin = 1 << 30, wMax = 0;
                    for (const MosaicCell &c : it.value()) {
                        (c.portrait ? nPort : nLand)++;
                        wMin = qMin(wMin, c.rect.width());
                        wMax = qMax(wMax, c.rect.width());
                    }
                    if ((wantPort ? nPort : nLand) != it.value().size()) {
                        ++badCycle;
                        if (cycSample.size() < 8)
                            cycSample << QString("%1 带 %2（号 %3）应 %4，实为 横 %5 / 竖 %6")
                                             .arg(patternName(e.pat)).arg(it.key()).arg(i)
                                             .arg(wantPort ? "全竖" : "全横")
                                             .arg(nLand).arg(nPort);
                    }
                    // 带内每块都必须是基准矩形或其转置（边缘裁切的除外）
                    for (const MosaicCell &c : it.value()) {
                        const bool onEdge = c.rect.left() == 0
                            || c.rect.right() >= cv.width() - 1
                            || c.rect.bottom() >= cv.height() - 1;
                        const bool ok = c.portrait
                            ? (nearCell(c.rect.width(), wPa)
                               && nearCell(c.rect.height(), wPa * aa))
                            : (nearCell(c.rect.width(), wLa)
                               && nearCell(c.rect.height(), wLa / aa));
                        if (!ok && !onEdge) {
                            ++badShape;
                            if (cycSample.size() < 8)
                                cycSample << QString("%1 %2x%3 @%4,%5 不是基准矩形（镶元 %6x%7）")
                                                 .arg(patternName(e.pat)).arg(c.rect.width())
                                                 .arg(c.rect.height()).arg(c.rect.left())
                                                 .arg(c.rect.top()).arg(ts.width()).arg(ts.height());
                        }
                    }
                    const bool isStag = wMin < wMax * 3 / 4;
                    const bool wantStag = e.stagger && (i & 1) != 0;
                    if (isStag != wantStag) {
                        ++badStag;
                        if (cycSample.size() < 8)
                            cycSample << QString("%1 带 %2（号 %3）错缝 = %4，应 %5（首块 %6 / 满块 %7）")
                                             .arg(patternName(e.pat)).arg(it.key()).arg(i)
                                             .arg(isStag ? "有" : "无")
                                             .arg(wantStag ? "有" : "无").arg(wMin).arg(wMax);
                    }
                }
            }
            out << "  混合/混合2 带循环与错缝（" << int(sizeof(exp) / sizeof(exp[0]))
                << " 个样式）: 带序错 " << badCycle << "  带形错 " << badShape
                << "  错缝错 " << badStag
                << (badCycle + badShape + badStag == 0 ? "  OK\n" : "  ⚠️ 与参考软件实测不一致!\n");
            for (const QString &s : cycSample)
                out << "        " << s << "\n";
        }

        // ---- 横版 / 竖版（N行）：N 是**错缝循环长度**，不是一格叠几块 ----
        // 原版白图实测（docs/prev_0..3、prev_22..25）：0 号带与画布左边缘对齐，每往下一条带
        // 整条带格线右移 cw/N，走满 N 条回到对齐 ⇒ 第 r 条带首块宽 = (r mod N)·cw/N。
        // 改之前这里按「一格竖着叠 N 块同向镶元」实现，块数、行高、格线相位三样全错。
        // ⚠️ 混合2 的奇数号带错半格是**另一套**相位（差一个带号），两条都是量出来的，
        //    别互相「统一」—— 所以上面那条 guard 单独管混合族。
        if (libOk) {
            struct Exp2 { MosaicPattern pat; int n; bool portrait; };
            const Exp2 e2[] = {
                {MosaicPattern::Landscape, 1, false}, {MosaicPattern::Landscape2, 2, false},
                {MosaicPattern::Landscape3, 3, false}, {MosaicPattern::Landscape5, 5, false},
                {MosaicPattern::Portrait, 1, true}, {MosaicPattern::Portrait2, 2, true},
                {MosaicPattern::Portrait3, 3, true}, {MosaicPattern::Portrait5, 5, true},
            };
            int badLead = 0, badBandH = 0;
            QStringList leadSample;
            for (const Exp2 &e : e2) {
                MosaicParams q = p;
                q.pattern = e.pat;
                const QSize cv = q.outputSize();
                const QSize ts = q.tilePixelSize();
                const double a = patternBaseAspect(q);
                // 带内格宽：横版带按 tw 分格，竖版带按**实数** th = tw/A（转置）分格
                const double cellBase = e.portrait ? double(ts.width()) / a
                                                   : double(ts.width());
                const int cols = qMax(1, int(std::lround(cv.width() / cellBase)));
                const double cw = cv.width() / double(cols);
                const QVector<MosaicCell> cs = planCells(q, cv, QImage());
                QMap<int, QVector<MosaicCell>> byTop;
                for (const MosaicCell &c : cs)
                    byTop[c.rect.top()] << c;
                int r = 0;
                for (auto it = byTop.constBegin(); it != byTop.constEnd(); ++it, ++r) {
                    // 第 r 条带的格线相对基准**右移** d = (r mod N)·cw/N ⇒ 首块宽 = d
                    //（0 号带 d = 0，首块就是一块满格）
                    const double d = double(r % e.n) * cw / e.n;
                    const int wantLead = qMax(1, int(std::lround(d > 0.5 ? d : cw)));
                    const MosaicCell *first = &it.value().first();
                    for (const MosaicCell &c : it.value())
                        if (c.rect.left() < first->rect.left())
                            first = &c;
                    if (qAbs(first->rect.width() - wantLead) > 1) {
                        ++badLead;
                        if (leadSample.size() < 10)
                            leadSample << QString("%1 带 %2（号 %3）首块 %4，应 %5（cw=%6 右移=%7）")
                                              .arg(patternName(e.pat)).arg(it.key()).arg(r)
                                              .arg(first->rect.width()).arg(wantLead)
                                              .arg(cw, 0, 'f', 1).arg(d, 0, 'f', 1);
                    }
                    // 带高：竖版带 = cw·A（格宽 × A，真转置），横版带 = cw/A
                    const double wantH = e.portrait ? cw * a : cw / a;
                    const int bh = it.value().first().rect.height();
                    if (r + 1 < byTop.size() && !nearCell(bh, wantH)) {
                        ++badBandH;
                        if (leadSample.size() < 10)
                            leadSample << QString("%1 带 %2 高 %3，应 %4").arg(patternName(e.pat))
                                              .arg(it.key()).arg(bh).arg(wantH, 0, 'f', 1);
                    }
                }
            }
            out << "  横版/竖版（N行）错缝相位（" << int(sizeof(e2) / sizeof(e2[0]))
                << " 个样式）: 首块错 " << badLead << "  带高错 " << badBandH
                << (badLead + badBandH == 0 ? "  OK\n" : "  ⚠️ 与参考软件实测不一致!\n");
            for (const QString &s : leadSample)
                out << "        " << s << "\n";
        }

        // ---- 布局框架格线：同一条线上的线段必须**两两不相交、也不相接** ----
        // 叠加层是半透明笔（alpha 165）逐条画的：一条线画两遍就明显比别的线深一截。
        // 花式/混合里竖版块的长边正好压在横版块一串边的延长线上，所以「整段相等才去重」
        // 一定漏 —— 用户量到的「线条粗细不一」就是这个。planGridLines 现在按区间求并集，
        // 这里对**每个样式**验并集真的做干净了。
        if (libOk) {
            int dup = 0, pats = 0;
            QStringList dupSample;
            for (MosaicPattern pat : allPatterns()) {
                MosaicParams q = p;
                q.pattern = pat;
                const QSize cv = q.outputSize();
                const QVector<QLineF> gl = planGridLines(q, cv, QImage());
                ++pats;
                QMap<QPair<int, int>, QVector<QPair<int, int>>> by;   // (横=1/竖=0, 固定坐标) -> [a,b)
                for (const QLineF &l : gl) {
                    const bool horiz = qFuzzyCompare(l.x1(), l.x2());
                    by[horiz ? qMakePair(1, int(l.y1())) : qMakePair(0, int(l.x1()))]
                        << qMakePair(int(horiz ? qMin(l.x1(), l.x2()) : qMin(l.y1(), l.y2())),
                                     int(horiz ? qMax(l.x1(), l.x2()) : qMax(l.y1(), l.y2())));
                }
                for (auto it = by.constBegin(); it != by.constEnd(); ++it) {
                    QVector<QPair<int, int>> v = it.value();
                    std::sort(v.begin(), v.end());
                    for (int i = 1; i < v.size(); ++i) {
                        if (v[i].first >= v[i - 1].second)
                            continue;                    // 前一段在 [a,b) 之外，干净
                        ++dup;
                        if (dupSample.size() < 6)
                            dupSample << QString("%1 线 %2=%3 段 [%4,%5) 压在前一段 [%6,%7) 上")
                                             .arg(patternName(pat))
                                             .arg(it.key().first == 1 ? QStringLiteral("横") : QStringLiteral("竖"))
                                             .arg(it.key().second)
                                             .arg(v[i].first).arg(v[i].second)
                                             .arg(v[i - 1].first).arg(v[i - 1].second);
                    }
                }
            }
            out << "  布局框架格线不叠画（" << pats << " 个样式）: 共线重叠 " << dup
                << (dup == 0 ? "  OK\n" : "  ⚠️ 这些线会被画两遍、明显变深!\n");
            for (const QString &s : dupSample)
                out << "        " << s << "\n";
        }

        // ---- 花式成品：块数与基准网格同量级，且纯色素材下没有一个白点 ----
        if (libOk) {
            MosaicParams q = p;
            q.pattern = MosaicPattern::Parquet31;
            const QSize cv = q.outputSize();
            const QSize ts = q.tilePixelSize();
            const MosaicResult r = buildMosaic(src, lib, q);
            const int nominal = qMax(1, cv.width() / qMax(1, ts.width()))
                                * qMax(1, cv.height() / qMax(1, ts.height()));
            const bool ok = !r.image.isNull() && r.cells > nominal * 8 / 10
                            && r.cells < nominal * 13 / 10;
            out << "  花式（3横1竖）: 画布 " << cv.width() << "x" << cv.height()
                << "  镶元 " << ts.width() << "x" << ts.height()
                << "  块数 " << r.cells << "（基准网格 " << nominal << "）"
                << (ok ? "  OK\n" : "  异常!\n");
            r.image.save(outDir + "/mosaic_parquet.png");
        }

        // ---- 决定性验证：素材库换成纯色块（库里**没有任何白色**）----
        // 成品里若还有纯白像素，就一定是排布漏了地方 —— 比数几何空洞更接近用户看到的画面。
        if (libOk) {
            const QString solidDir = outDir + "/_solidtiles";
            QDir().mkpath(solidDir);
            const QRgb solid[6] = {qRgb(180, 60, 50), qRgb(60, 150, 80), qRgb(50, 90, 190),
                                   qRgb(200, 170, 40), qRgb(120, 70, 160), qRgb(70, 170, 180)};
            for (int i = 0; i < 6; ++i) {
                QImage t(tileSize, QImage::Format_RGB32);
                t.fill(solid[i]);
                t.save(QString("%1/s%2.png").arg(solidDir).arg(i));
            }
            MosaicLibrary slab;
            if (slab.loadFromFolder(solidDir, tileSize)) {
                MosaicParams q = p;
                q.pattern = MosaicPattern::Parquet31;
                const MosaicResult r3 = buildMosaic(src, slab, q);
                qint64 white = 0;
                for (int y = 0; y < r3.image.height(); ++y)
                    for (int x = 0; x < r3.image.width(); ++x)
                        if (r3.image.pixel(x, y) == qRgb(255, 255, 255))
                            ++white;
                out << "    花式纯色素材铺满: 未铺白点 " << white << " px"
                    << (white == 0 ? "  OK\n" : "  ⚠️ 有地方没铺上!\n");
                r3.image.save(outDir + "/mosaic_parquet_solid.png");
            }
        }

        // ---- 「放置顺序」四档必须真的排出不同次序 ----
        // 素材数(6) ≤ 格子数 → 走「每张各占一个均匀分布的格子」那条路，
        // 于是 placements 里下标 0, stride, 2*stride … 的块正好就是 order[0..N-1]。
        {
            const QString ordDir = outDir + "/_ordertiles";
            QDir().mkpath(ordDir);
            const QRgb ordCols[6] = {qRgb(180, 60, 50), qRgb(60, 150, 80), qRgb(50, 90, 190),
                                     qRgb(200, 170, 40), qRgb(120, 70, 160), qRgb(70, 170, 180)};
            for (int i = 0; i < 6; ++i) {
                QImage t(tileSize, QImage::Format_RGB32);
                t.fill(ordCols[i]);
                const QString path = QString("%1/s%2.png").arg(ordDir).arg(i);
                t.save(path);
                // 修改时间与文件名次序同向（s0 最旧 … s5 最新）：「按日期」取新的在前，
                // 排出来应当正好是文件名次序的逆序，两个档位因而可区分。
                QFile tf(path);
                tf.open(QIODevice::ReadWrite);
                tf.setFileTime(QDateTime(QDate(2020, 1, 1 + i), QTime(12, 0)),
                               QFileDevice::FileModificationTime);
                tf.close();
            }
            MosaicLibrary ol;
            if (ol.loadFromFolder(ordDir, tileSize)) {
                const int n = ol.count();
                auto seqOf = [&](TileOrder order, uint seed) {
                    MosaicParams k = p;
                    k.useAllImages = true;
                    k.tileOrder = order;
                    k.seed = seed;
                    const MosaicResult rr = buildMosaic(src, ol, k);
                    const int total = int(rr.placements.size());
                    const int stride = qMax(1, rr.cells / qMax(1, n));
                    QVector<int> seq;
                    for (int ci = 0; ci < total && int(seq.size()) < n; ci += stride)
                        seq << rr.placements[ci].tile;
                    return seq;
                };
                auto isPerm = [n](const QVector<int> &s) {
                    QSet<int> seen;
                    for (int v : s) {
                        if (v < 0 || v >= n || seen.contains(v))
                            return false;
                        seen.insert(v);
                    }
                    return int(s.size()) == n;
                };
                const QVector<int> byName = seqOf(TileOrder::Sequential, p.seed);
                const QVector<int> byDate = seqOf(TileOrder::SequentialDate, p.seed);
                const QVector<int> byFolder = seqOf(TileOrder::Folder, p.seed);
                const QVector<int> rand1 = seqOf(TileOrder::Random, 20261003u);
                const QVector<int> rand2 = seqOf(TileOrder::Random, 20261003u);
                QVector<int> wantName, wantDate;
                for (int i = 0; i < n; ++i) {
                    wantName << i;
                    wantDate << n - 1 - i;
                }
                const auto dump = [](const QVector<int> &s) {
                    QString t;
                    for (int v : s)
                        t += QString::number(v) + ' ';
                    return t;
                };
                out << "  放置顺序（素材 " << n << " 张，各档取到的素材下标）\n"
                    << "      序列      = " << dump(byName)
                    << (byName == wantName ? "  OK\n" : "  异常! 应为 0..N-1\n")
                    << "      按日期    = " << dump(byDate)
                    << (byDate == wantDate ? "  OK\n" : "  异常! 应为新→旧\n")
                    << "      文件夹    = " << dump(byFolder)
                    << (isPerm(byFolder) ? "  OK\n" : "  异常! 没覆盖全部素材\n")
                    << "      随机      = " << dump(rand1)
                    << (isPerm(rand1) ? "  OK\n" : "  异常!\n")
                    << "      随机同种子可复现: " << (rand1 == rand2 ? "是 ✓" : "否 ⚠️")
                    << "   与序列档不同: " << (rand1 != byName ? "是 ✓" : "否（碰巧同序）")
                    << "\n";
            }
        }

        // ---- 蒙板 / 不规则马赛克（原版手册 pp.33-39）----
        // 造一张合成蒙板：白底 + 4 个带黑描边的色块。
        // 期望：白 = 背景（不铺砖）；黑描边 = 并入最近的色块，不单独成块。
        if (libOk) {
            QImage mk(600, 400, QImage::Format_RGB32);
            mk.fill(Qt::white);
            const QRgb cols[4] = {qRgb(200, 40, 40), qRgb(40, 160, 60),
                                  qRgb(50, 80, 200), qRgb(220, 180, 40)};
            for (int i = 0; i < 4; ++i) {
                const int x = 20 + (i % 2) * 290;
                const int y = 20 + (i / 2) * 200;
                for (int yy = y; yy < y + 170; ++yy)
                    for (int xx = x; xx < x + 270; ++xx)
                        mk.setPixel(xx, yy, cols[i]);
            }
            for (int i = 0; i < 4; ++i) {
                const int x = 20 + (i % 2) * 290;
                const int y = 20 + (i / 2) * 200;
                for (int k = 0; k < 3; ++k) {
                    for (int xx = x; xx < x + 270; ++xx) {
                        mk.setPixel(xx, y + k, qRgb(0, 0, 0));
                        mk.setPixel(xx, y + 169 - k, qRgb(0, 0, 0));
                    }
                    for (int yy = y; yy < y + 170; ++yy) {
                        mk.setPixel(x + k, yy, qRgb(0, 0, 0));
                        mk.setPixel(x + 269 - k, yy, qRgb(0, 0, 0));
                    }
                }
            }

            MosaicParams m = p;
            m.sizeUnit = LenUnit::MaskFile;
            m.maskSize = mk.size();
            m.sourceAspect = double(mk.width()) / double(mk.height());
            const QVector<MaskRegion> regs = analyzeMask(mk, m.outputSize(), 24);
            out << "  蒙板分割: 区域 " << regs.size() << "（期望 4，黑描边应被并入）\n";
            for (const MaskRegion &r : regs) {
                out << "    " << r.bounds.width() << "x" << r.bounds.height() << " @ "
                    << r.bounds.x() << "," << r.bounds.y() << "  色 " << r.color.name()
                    << "  形状矩形数 " << r.shape.rectCount() << "\n";
                m.maskMaxRegion.setWidth(qMax(m.maskMaxRegion.width(), r.bounds.width()));
                m.maskMaxRegion.setHeight(qMax(m.maskMaxRegion.height(), r.bounds.height()));
            }
            m.maskRegions = regs.size();

            t.restart();
            const MosaicResult mr = buildMosaic(src, lib, m, {}, {}, mk);
            out << "  蒙板马赛克 -> " << (mr.image.isNull() ? ("失败: " + mr.error) : "OK")
                << "  块数 " << mr.cells << "  用到素材 " << mr.usedTiles
                << "  用时 " << t.elapsed() << "ms\n";
            if (!mr.image.isNull()) {
                const QString op = outDir + "/mosaic_mask.jpg";
                mr.image.save(op, "JPG", 90);
                out << "      写出 " << op << " (" << QFileInfo(op).size() << " B)  "
                    << mr.image.width() << "x" << mr.image.height() << "\n";
                // 背景（左上角）应当是边框色 —— 无边框时按原版默认黑色
                const QColor bg = QColor::fromRgb(mr.image.pixel(2, 2));
                out << "      背景色 " << bg.name() << "（期望 #000000）\n";
            }
        }

        // ---- 官方蒙板示例（原版安装包的 MaskFile Examples）----
        // 用真实蒙板验证 analyzeMask：色块数应 > 0，且不规则蒙板必须出现非矩形形状
        // （rectCount > 1），否则说明区域被当成矩形块处理了。
        {
            const QString maskDir = QDir::cleanPath(outDir + QStringLiteral("/../testdata/masks"));
            const QStringList files = QDir(maskDir).entryList(
                QStringList{QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.bmp")},
                QDir::Files, QDir::Name);
            out << "=== 官方蒙板示例 (" << maskDir << ")\n";
            if (files.isEmpty()) {
                out << "  （未找到示例蒙板，跳过）\n";
            } else if (!libOk) {
                out << "  （素材库不可用，跳过）\n";
            } else {
                for (const QString &fn : files) {
                    const QImage mk = loadImage(maskDir + "/" + fn);
                    if (mk.isNull()) { out << "  SKIP " << fn << "\n"; continue; }

                    MosaicParams m = p;
                    m.sizeUnit = LenUnit::MaskFile;
                    m.maskSize = mk.size();
                    m.sourceAspect = double(mk.width()) / double(mk.height());

                    t.restart();
                    const QVector<MaskRegion> regs = analyzeMask(mk, m.outputSize(), 24);
                    const qint64 ms = t.elapsed();

                    int irregular = 0, rects = 0;
                    QSize biggest;
                    for (const MaskRegion &r : regs) {
                        if (r.shape.rectCount() > 1) ++irregular;
                        rects += r.shape.rectCount();
                        if (r.bounds.width() * r.bounds.height()
                            > biggest.width() * biggest.height())
                            biggest = r.bounds.size();
                    }
                    out << "  " << fn << "  " << mk.width() << "x" << mk.height()
                        << "  色块 " << regs.size()
                        << "  不规则 " << irregular
                        << "  形状矩形合计 " << rects
                        << "  最大色块 " << biggest.width() << "x" << biggest.height()
                        << "  用时 " << ms << "ms\n";

                    // 只对第一张跑完整马赛克，落盘供人工看
                    if (fn == files.first()) {
                        m.maskRegions = regs.size();
                        m.maskMaxRegion = biggest;
                        t.restart();
                        const MosaicResult mr = buildMosaic(src, lib, m, {}, {}, mk);
                        out << "      " << fn << " 蒙板马赛克 -> "
                            << (mr.image.isNull() ? ("失败: " + mr.error) : "OK")
                            << "  块数 " << mr.cells << "  用到素材 " << mr.usedTiles
                            << "  用时 " << t.elapsed() << "ms\n";
                        if (!mr.image.isNull()) {
                            const QString op = outDir + "/mosaic_mask_real.jpg";
                            mr.image.save(op, "JPG", 90);
                            out << "      写出 " << op << " (" << QFileInfo(op).size()
                                << " B)  " << mr.image.width() << "x" << mr.image.height() << "\n";
                            // 判据：画布必须被填满 —— 中心像素不能等于「原图同位置像素」
                            // （相等说明画布漏底、原图透出来了）。同时统计背景色占比，
                            // 它应当等于蒙板里白（背景）像素的比例。
                            const QImage ref = src.scaled(mr.image.size(), Qt::IgnoreAspectRatio,
                                                          Qt::SmoothTransformation);
                            const QColor mc = QColor::fromRgb(mr.image.pixel(mr.image.width() / 2,
                                                                            mr.image.height() / 2));
                            const QColor rc = QColor::fromRgb(ref.pixel(ref.width() / 2,
                                                                        ref.height() / 2));
                            out << "      中心像素 马赛克 " << mc.name() << " / 原图 " << rc.name()
                                << (mc.rgb() == rc.rgb() ? "  ⚠ 相同（疑似漏底）" : "  ✓ 不同（已铺砖）")
                                << "\n";
                            int bgN = 0;
                            const QRgb bgRgb = QColor(Qt::black).rgb();
                            for (int y = 0; y < mr.image.height(); y += 7)
                                for (int x = 0; x < mr.image.width(); x += 7)
                                    if (mr.image.pixel(x, y) == bgRgb) ++bgN;
                            const int total = ((mr.image.width() + 6) / 7) * ((mr.image.height() + 6) / 7);
                            out << "      背景(黑)占比 " << (100.0 * bgN / qMax(1, total)) << "%\n";
                        }
                    }
                }
            }
        }
        out << "\n";
    }

    // ---- 手写模拟（handright 复刻）----
    // 素材在 <repo>/resources/hwsim 下；coretest 一般从 build/ 运行，故向上找一级，
    // 再兜一次运行时分发目录 <exe>/data/hwsim（构建时由 CMake 拷过去）。
    {
        out << "=== 手写模拟\n";
        QString assetRoot;
        for (const QString &cand : {QStringLiteral("../resources/hwsim"),
                                    QStringLiteral("resources/hwsim"),
                                    QStringLiteral("data/hwsim"),
                                    QDir::cleanPath(outDir + QStringLiteral("/../../resources/hwsim"))}) {
            if (QFileInfo::exists(cand + QStringLiteral("/fonts/华阳手写体.ttf"))) {
                assetRoot = cand;
                break;
            }
        }
        if (assetRoot.isEmpty()) {
            out << "  （未找到 resources/hwsim 素材，跳过）\n\n";
        } else {
            const QString bgPath = assetRoot + QStringLiteral("/backgrounds/A4本子.jpg");
            QImage bg = loadImage(bgPath);
            if (bg.isNull()) {
                out << "  SKIP 背景读取失败 " << bgPath << "\n\n";
            } else {
                // 字体由调用方按 pixelSize 设好（与界面一致）
                const int fid = QFontDatabase::addApplicationFont(
                    assetRoot + QStringLiteral("/fonts/华阳手写体.ttf"));
                const QStringList fams = QFontDatabase::applicationFontFamilies(fid);
                out << "  背景 " << QFileInfo(bgPath).fileName() << "  "
                    << bg.width() << "x" << bg.height()
                    << "  字体家族 " << (fams.isEmpty() ? QStringLiteral("(加载失败)")
                                                        : fams.first())
                    << "\n";
                if (!fams.isEmpty()) {
                    const QString text = QStringLiteral(
                        "床前明月光，疑是地上霜。\n举头望明月，低头思故乡。\n\n"
                        "静夜思 · 李白");
                    hwsim::Params p;
                    QFont f(fams.first());
                    f.setPixelSize(p.fontSize);

                    out << "  参数自检：" << (hwsim::validate(bg, f, p).isEmpty()
                                                 ? QStringLiteral("通过")
                                                 : hwsim::validate(bg, f, p))
                        << "\n";

                    // ① 默认参数 + 固定种子 → 落盘供人工看
                    p.seed = 20251003;
                    QElapsedTimer ht;
                    ht.restart();
                    const hwsim::Result r1 = hwsim::render(text, bg, f, p);
                    out << "  渲染（固定种子）-> "
                        << (r1.error.isEmpty() ? QStringLiteral("OK") : r1.error)
                        << "  页数 " << r1.pages.size() << "  用时 " << ht.elapsed() << "ms\n";
                    if (!r1.error.isEmpty()) {
                        out << "  ⚠ 渲染失败\n\n";
                    } else {
                        for (int i = 0; i < r1.pages.size(); ++i) {
                            const QString op = outDir + QString("/hwsim_p%1.png").arg(i);
                            r1.pages.at(i).save(op, "PNG");
                            out << "      写出 " << op << "  " << r1.pages.at(i).width()
                                << "x" << r1.pages.at(i).height() << "\n";
                        }

                        // ② 同种子必须完全一致（σ 全 0 时尤其重要）
                        const hwsim::Result r2 = hwsim::render(text, bg, f, p);
                        const bool same = !r2.pages.isEmpty()
                                          && r2.pages.first() == r1.pages.first();
                        out << "  同种子可复现：" << (same ? QStringLiteral("是 ✓")
                                                          : QStringLiteral("否 ✗"))
                            << "\n";

                        // ③ 落墨像素应当只有「底图原色」与「墨色」两类 → 统计黑色像素占比
                        const QImage &pg = r1.pages.first();
                        int ink = 0, total = 0;
                        for (int y = 0; y < pg.height(); y += 3)
                            for (int x = 0; x < pg.width(); x += 3) {
                                ++total;
                                if (QColor::fromRgb(pg.pixel(x, y)).lightness() < 60) ++ink;
                            }
                        out << "  深色像素占比 " << (100.0 * ink / qMax(1, total)) << "%\n";

                        // ④ 网格模式（作文格）应当也能出图
                        hwsim::Params gp = p;
                        gp.gridLayout = true;
                        gp.lineGap = 0;
                        gp.wordSpacing = 0;
                        const hwsim::Result rg = hwsim::render(QStringLiteral("春眠不觉晓，处处闻啼鸟。"),
                                                               bg, f, gp);
                        out << "  网格模式 -> "
                            << (rg.error.isEmpty() ? QStringLiteral("OK") : rg.error)
                            << "  页数 " << rg.pages.size() << "\n";
                        if (!rg.pages.isEmpty())
                            rg.pages.first().save(outDir + "/hwsim_grid.png", "PNG");

                        // ⑤ 文字超长 → 必须续页，且不得死循环
                        const hwsim::Result rl = hwsim::render(
                            QString(400, QChar(0x6C49)) + QStringLiteral("字测试"), bg, f, p);
                        out << "  超长文本 -> 页数 " << rl.pages.size() << "  "
                            << (rl.error.isEmpty() ? QStringLiteral("OK") : rl.error) << "\n";

                        // ⑥ 参数不合法必须被自检拦下（下边距撑爆纸张）
                        hwsim::Params bp = p;
                        bp.marginDown = bg.height();
                        const QString bad = hwsim::validate(bg, f, bp);
                        out << "  非法参数拦截：" << (bad.isEmpty() ? QStringLiteral("未拦下 ✗")
                                                                    : bad)
                            << "\n";
                    }
                }
                out << "\n";
            }
        }
    }

    // ---- 证件照（证照之星复刻）：规格表 / 抠图 / 色彩 / 流水线 / 排版 ----
    // 合成一张「纯色背景 + 居中肤色椭圆人像」的测试图，判据全部可程序化断言。
    {
        out << "=== 证件照\n";

        // ① 规格表自检：id 唯一、px 与 mm/dpi 换算一致、分类键有效且双向可达
        {
            const QVector<IdSpec> &specs = allSpecs();
            const QVector<IdCategory> &cats = idCategories();
            int bad = 0;
            QSet<QString> ids;
            for (const IdSpec &s : specs) {
                if (ids.contains(QLatin1String(s.id))) {
                    out << "  ⚠ 规格重复 id：" << s.id << "\n";
                    ++bad;
                }
                ids.insert(QLatin1String(s.id));
                // 像素覆盖规格（考试报名类）检查覆盖值本身；其余按 mm/dpi 换算
                const QSize px = specPixelSize(s);
                const QSize want = (s.pxW > 0 && s.pxH > 0)
                                       ? QSize(s.pxW, s.pxH)
                                       : specPixelSize(s, s.dpi);
                if (px.width() < 8 || px.height() < 8 || px != want) {
                    out << "  ⚠ 规格像素异常：" << s.id << " " << px.width() << "x"
                        << px.height() << "（应 " << want.width() << "x" << want.height()
                        << "）\n";
                    ++bad;
                }
            }
            // 分类：每个分类都要查得到规格（键 + 老设置里的中文显示名两条路径），
            // 每个规格的分类也必须是已知键 —— 否则界面上会出现打不开的空白分类
            for (const IdCategory &c : cats) {
                const QString key = QString::fromLatin1(c.key);
                const QString name = QString::fromUtf8(c.name);
                const int n = specsInCategory(key).size();
                if (n == 0 || specsInCategory(name).size() != n) {
                    out << "  ⚠ 分类异常：" << c.key << "（" << n << " 条）\n";
                    ++bad;
                }
            }
            for (const IdSpec &s : specs) {
                bool known = false;
                for (const IdCategory &c : cats)
                    known = known || QLatin1String(c.key) == QLatin1String(s.category);
                if (!known) {
                    out << "  ⚠ 未知分类键：" << s.category << "（" << s.id << "）\n";
                    ++bad;
                }
            }
            out << "  规格表：" << specs.size() << " 条 / " << cats.size()
                << " 类，异常 " << bad << (bad == 0 ? "  ✓" : "  ✗") << "\n";
        }

        // 合成测试人像：纯蓝底 + 肤色椭圆（头）+ 肩部矩形，前景占比可控
        const int sw = 600, sh = 800;
        QImage person(sw, sh, QImage::Format_RGB32);
        person.fill(qRgb(70, 140, 215));   // 蓝底
        {
            QPainter pp(&person);
            pp.setPen(Qt::NoPen);
            pp.setBrush(QColor(224, 172, 140));   // 肤色（落在 YCbCr 肤色域内）
            pp.drawEllipse(QPoint(sw / 2, 300), 110, 140);            // 头
            pp.drawRect(QRect(sw / 2 - 170, 430, 340, 370));          // 肩
            pp.end();
        }

        // ② 抠图：四角必须透明、人像中心必须不透明、羽化带上必须有半透明像素
        {
            MattingParams mp;
            mp.tolerance = 45;
            mp.edgeFeather = 2;
            const QImage cut = cutoutColorKey(person, mp);
            const auto alphaAt = [&cut](int x, int y) {
                return qAlpha(cut.pixel(x, y));
            };
            const int corners = alphaAt(2, 2) + alphaAt(sw - 3, 2) + alphaAt(2, sh - 3)
                                + alphaAt(sw - 3, sh - 3);
            const int center = alphaAt(sw / 2, sh / 2);
            int semi = 0;
            for (int y = 0; y < sh && semi == 0; ++y)
                for (int x = 0; x < sw; ++x) {
                    const int a = alphaAt(x, y);
                    if (a > 0 && a < 255) {
                        semi = a;
                        break;
                    }
                }
            out << "  抠图：四角 alpha 合计 " << corners << "（应为 0），中心 alpha "
                << center << "（应为 255），半透明边缘 "
                << (semi > 0 ? QStringLiteral("有 ✓") : QStringLiteral("无（羽化=0 才允许）"))
                << "\n";

            // ③ 容差越大背景吃掉越多：fg 像素数单调不增（扫描限在合理量程内；
            //    更大容差会触发「全图泛洪 → 放弃抠图」兜底，归入下面第 ④ 条）
            MattingParams lo; lo.tolerance = 20; lo.edgeFeather = 0;
            MattingParams hi; hi.tolerance = 60; hi.edgeFeather = 0;
            const auto fgCount = [](const QImage &img) {
                qint64 n = 0;
                for (int y = 0; y < img.height(); ++y) {
                    const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
                    for (int x = 0; x < img.width(); ++x)
                        if (qAlpha(row[x]) > 127) ++n;
                }
                return n;
            };
            const qint64 nLo = fgCount(cutoutColorKey(person, lo));
            const qint64 nHi = fgCount(cutoutColorKey(person, hi));
            out << "  容差扫描：tol=20 前景 " << nLo << " px，tol=60 前景 " << nHi
                << " px，单调" << (nLo >= nHi ? " ✓" : " ✗") << "\n";

            // ④ 极端容差兜底：tol 拉满应放弃抠图（原样返回），而不是全透明
            MattingParams crazy; crazy.tolerance = 120; crazy.edgeFeather = 0;
            const QImage esc = cutoutColorKey(person, crazy);
            qint64 a255 = 0;
            for (int y = 0; y < esc.height(); ++y) {
                const QRgb *row = reinterpret_cast<const QRgb *>(esc.constScanLine(y));
                for (int x = 0; x < esc.width(); ++x)
                    if (qAlpha(row[x]) == 255) ++a255;
            }
            out << "  极端容差兜底：不透明像素 " << a255 << "（应接近全图 "
                << qint64(sw) * sh << "）" << (a255 > qint64(sw) * sh * 9 / 10 ? "  ✓" : "  ✗")
                << "\n";

            // ⑤ 换底 + 渐变 + 色彩不染背景
            IdPhotoParams ip;
            ip.outPx = specPixelSize(*specById(QStringLiteral("oneInch")));
            ip.matting = mp;
            ip.bg.kind = IdBgKind::Color;
            ip.bg.color = qRgb(255, 0, 0);
            ip.adjust.saturation = 60;
            ip.adjust.contrast = 30;
            const QImage done = runIdPipeline(person, ip);
            if (done.size() != ip.outPx) {
                out << "  流水线：输出尺寸 " << done.width() << "x" << done.height()
                    << " ≠ 规格 " << ip.outPx.width() << "x" << ip.outPx.height() << "  ✗\n";
            } else {
                const QRgb corner = done.pixel(3, 3);
                out << "  流水线：尺寸 " << done.width() << "x" << done.height()
                    << " ✓，红底角像素 " << QColor(corner).name()
                    << (corner == qRgb(255, 0, 0) ? "（未被染色 ✓）" : "（被染色 ✗）")
                    << "\n";
                const QString op = outDir + "/idphoto_done.png";
                done.save(op, "PNG");
                out << "      写出 " << op << "\n";
            }

            // ⑥ 智能裁剪：肤色启发式应把框摆到人像附近（中心偏离图中线 < 15%）
            const QRectF est = estimateHeadCrop(person, 295.0 / 413.0, 7, 42);
            if (est.isEmpty()) {
                out << "  智能裁剪：未定位到头部（返回空框）\n";
            } else {
                const double dx = std::abs(est.center().x() - sw / 2.0) / sw;
                const double ratio = est.width() / est.height();
                out << "  智能裁剪：框 " << est.width() << "x" << est.height()
                    << " 中心偏移 " << dx * 100 << "%，宽高比 " << ratio
                    << (dx < 0.15 && std::abs(ratio - 295.0 / 413.0) < 0.02 ? "  ✓"
                                                                            : "  ⚠")
                    << "\n";
            }

            // ⑦ 排版：一寸 4×2 排上六寸横放相纸，纸面尺寸与格数断言
            SheetParams sp;
            sp.paper = SheetPaper::Photo6in;
            sp.landscape = true;
            sp.cols = 4;
            sp.rows = 2;
            sp.gapMm = 2;
            sp.cutLines = true;
            sp.caption = QStringLiteral("110101199001011234");
            const QImage sheetDone = runIdPipeline(person, ip);
            const QImage sheet = layoutSheet(sheetDone, sp, 300);
            const QSize paper = paperPixelSize(SheetPaper::Photo6in, true, 300);
            out << "  排版：六寸横放 " << paper.width() << "x" << paper.height()
                << " px（应为 1795×1205），版面 " << sheet.width() << "x"
                << sheet.height() << (sheet.size() == paper ? "  ✓" : "  ✗") << "\n";
            if (!sheet.isNull()) {
                const QString op = outDir + "/idphoto_sheet.png";
                sheet.save(op, "PNG");
                out << "      写出 " << op << "\n";
            }

            // ⑧ 边缘去色晕：蓝底换白底后，人像边缘不允许残留蓝边
            {
                MattingParams mp2;
                mp2.tolerance = 45;
                mp2.edgeFeather = 3;
                const QImage onWhite = compositeOnColor(cutoutColorKey(person, mp2),
                                                        qRgb(255, 255, 255));
                // 沿头部椭圆边界一圈采样：半透明带反解后应当接近肤色（r≫b），而不是蓝
                int fringe = 0, samples = 0;
                for (int deg = 0; deg < 360; deg += 3) {
                    const double rad = deg * M_PI / 180.0;
                    const int x = sw / 2 + int(108 * std::cos(rad));
                    const int y = 300 + int(138 * std::sin(rad));
                    if (x < 0 || y < 0 || x >= onWhite.width() || y >= onWhite.height())
                        continue;
                    ++samples;
                    const QRgb c = onWhite.pixel(x, y);
                    if (qBlue(c) > qRed(c) + 40)
                        ++fringe;
                }
                out << "  去色晕：椭圆边界 " << samples << " 个采样点中蓝边 " << fringe
                    << " 个" << (fringe == 0 ? "  ✓" : "  ✗") << "\n";
            }

            // ⑨ 头发感知的智能裁剪：肤色框顶上方有成片深色（头发）时，
            //    头顶锚点应上移到发顶 → 裁剪框顶高于发际线
            {
                QImage withHair(sw, sh, QImage::Format_RGB32);
                withHair.fill(qRgb(70, 140, 215));
                QPainter pp(&withHair);
                pp.setPen(Qt::NoPen);
                pp.setBrush(QColor(52, 40, 36));
                pp.drawEllipse(QPoint(sw / 2, 250), 150, 130);            // 头发（深色）
                pp.setBrush(QColor(224, 172, 140));
                pp.drawEllipse(QPoint(sw / 2, 330), 110, 130);            // 脸（肤色）
                pp.drawRect(QRect(sw / 2 - 170, 460, 340, 340));          // 肩
                pp.end();
                const QRectF estH = estimateHeadCrop(withHair, 295.0 / 413.0, 7, 42);
                const bool ok = !estH.isEmpty() && estH.top() < 330 - 130;   // 高于发际线（y=200）
                out << "  头发感知：裁剪框顶 " << (estH.isEmpty() ? -1.0 : estH.top())
                    << "（发际线 200，应低于它）" << (ok ? "  ✓" : "  ⚠") << "\n";
            }

            // ⑩ 抠图生效标志：正常容差 true；极端容差（兜底放弃）与关闭抠图 false
            {
                IdPhotoParams ipFlag = ip;
                bool a1 = true, a2 = true, a3 = false;
                ipFlag.matting.tolerance = 45;
                runIdPipeline(person, ipFlag, &a1);
                ipFlag.matting.tolerance = 120;
                runIdPipeline(person, ipFlag, &a2);
                ipFlag.mattingOn = false;
                runIdPipeline(person, ipFlag, &a3);
                out << "  抠图标志：正常 " << (a1 ? "✓" : "✗") << " / 极端兜底 "
                    << (!a2 ? "✓" : "✗") << " / 关闭 " << (!a3 ? "✓" : "✗") << "\n";
            }

            // ⑪ 自动排满：六寸横放 + 一寸应得 5×2=10 张，与手动 5 列 2 行的版面逐像素一致
            {
                SheetParams autoP;
                autoP.paper = SheetPaper::Photo6in;
                autoP.landscape = true;
                autoP.gapMm = 2;
                autoP.autoFill = true;
                SheetParams manualP = autoP;
                manualP.autoFill = false;
                manualP.cols = 5;
                manualP.rows = 2;
                const QImage autoSheet = layoutSheet(sheetDone, autoP, 300);
                const QImage manualSheet = layoutSheet(sheetDone, manualP, 300);
                out << "  自动排满：与手动 5×2 一致 "
                    << (autoSheet == manualSheet ? "✓" : "✗") << "\n";
            }
            out << "\n";
        }
    }

    // ---------------------------------------------------------------- 图像超分与增强
    // 引擎就绪才跑（模型目录缺失时跳过，不阻塞其它模块的回归）
    {
        out << "=== 图像超分与增强\n";
        using namespace superres;

        // ① 数学工具：仿射往返 / Lab 往返
        {
            std::vector<std::array<double, 2>> src = {{0, 0}, {100, 0}, {100, 50}};
            std::vector<std::array<double, 2>> dst(3);
            const double ang = 10.0 * 3.14159265358979 / 180.0;
            Affine m;                       // 真相似变换（等比缩放 + 旋转 + 平移）
            m.a() = 2 * std::cos(ang); m.b() = -2 * std::sin(ang); m.tx() = 30;
            m.c() = 2 * std::sin(ang); m.d() = 2 * std::cos(ang);  m.ty() = -20;
            for (int i = 0; i < 3; ++i)
                dst[i] = {m.a() * src[i][0] + m.b() * src[i][1] + m.tx(),
                          m.c() * src[i][0] + m.d() * src[i][1] + m.ty()};
            Affine est;
            const bool ok = estimateAffinePartial2D(src, dst, est);   // cv2 语义：dst ≈ M·src
            double err = 0;
            if (ok) {
                for (int i = 0; i < 3; ++i)
                    err = std::max(err, std::max(std::fabs(est.a() * src[i][0] + est.b() * src[i][1]
                                                          + est.tx() - dst[i][0]),
                                                 std::fabs(est.c() * src[i][0] + est.d() * src[i][1]
                                                          + est.ty() - dst[i][1])));
            }
            out << "  仿射估计（dst ≈ M·src）：" << (ok && err < 1e-6 ? "✓" : "✗")
                << "（误差 " << err << "）\n";

            float rgb[3] = {0.8f, 0.3f, 0.1f}, lab[3], back[3];
            rgbToLab(rgb, lab);
            labToRgb(lab, back);
            double labErr = 0;
            for (int i = 0; i < 3; ++i)
                labErr = std::max(labErr, std::fabs(double(back[i]) - rgb[i]));
            out << "  Lab 往返：" << (labErr < 1e-4 ? "✓" : "✗")
                << "（误差 " << labErr << "）\n";
        }

        const QString modelsRoot = QStringLiteral(
            "C:/Users/rain/Documents/ImageTool/superres/models");
        const EngineEnv env = detectEngine(modelsRoot);
        if (!env.ready()) {
            out << "  （跳过推理用例：模型未就绪）\n\n";
        } else {
            OnnxSession::loadRuntime(QCoreApplication::applicationDirPath());

            // ② 超分：合成图切片 vs 整图一致性（无缝判据）
            {
                QImage src(180, 120, QImage::Format_RGB888);
                for (int y = 0; y < src.height(); ++y)
                    for (int x = 0; x < src.width(); ++x) {
                        const int g = ((x / 16 + y / 16) % 2) ? 200 : 60;
                        src.setPixel(x, y, qRgb(g, x * 255 / src.width(), y * 255 / src.height()));
                    }
                Upscaler tiled(modelFileFor(env, "anime6b"), 4, 128, 32, "cpu");
                Upscaler full(modelFileFor(env, "anime6b"), 4, 4096, 0, "cpu");
                QImage a, b;
                int tiles = 0;
                Progress noCancel;
                const bool okA = tiled.run(src, a, noCancel, tiles);
                const bool okB = full.run(src, b, noCancel, tiles);
                int worst = 0;
                if (okA && okB && a.size() == b.size()) {
                    for (int y = 0; y < a.height(); ++y)
                        for (int x = 0; x < a.width(); ++x)
                            for (int c = 0; c < 3; ++c)
                                worst = std::max(worst, std::abs(int(a.constBits()[size_t(y) * a.bytesPerLine() + x * 3 + c])
                                                     - int(b.constBits()[size_t(y) * b.bytesPerLine() + x * 3 + c])));
                }
                out << "  超分切片无缝（tile=128 vs 整图，最大差 " << worst << "/255）："
                    << (okA && okB && a.size() == QSize(720, 480) && worst <= 4 ? "✓" : "✗") << "\n";
            }

            // ②b 多 pass（16x）：合成图两次推理后应整幅有内容
            {
                QImage src(90, 64, QImage::Format_RGB888);
                for (int y = 0; y < src.height(); ++y)
                    for (int x = 0; x < src.width(); ++x) {
                        const int g = ((x / 8 + y / 8) % 2) ? 200 : 60;
                        src.setPixel(x, y, qRgb(g, x * 255 / src.width(), y * 255 / src.height()));
                    }
                Upscaler up(modelFileFor(env, "general"), 4, 256, 32, "cpu");
                QImage in = src, outImg;
                int tiles = 0;
                Progress noCancel;
                bool ok = true;
                for (int p2 = 0; p2 < 2 && ok; ++p2) {
                    ok = up.run(in, outImg, noCancel, tiles);
                    in = outImg;
                }
                // 非黑覆盖（合成图最暗 60，不应有大片 0）
                double nonBlack = 0;
                if (ok && outImg.size() == QSize(90 * 16, 64 * 16)) {
                    qint64 nz = 0;
                    for (int y = 0; y < outImg.height(); y += 7)
                        for (int x = 0; x < outImg.width(); x += 7) {
                            const QRgb px = outImg.pixel(x, y);
                            if (qRed(px) + qGreen(px) + qBlue(px) > 30)
                                ++nz;
                        }
                    nonBlack = double(nz) / (((outImg.width() + 6) / 7) * ((outImg.height() + 6) / 7));
                }
                outImg.save(outDir + QStringLiteral("/sr_multipass.png"));
                out << "  多 pass（2×4x）尺寸与非黑覆盖：" << (ok && nonBlack > 0.9 ? "✓" : "✗")
                    << "（覆盖 " << nonBlack << "）\n";
            }

            // ③ 抠图：二值化阈下 alpha 只有一档
            {
                QImage src(120, 90, QImage::Format_RGB888);
                src.fill(Qt::white);
                for (int y = 30; y < 60; ++y)
                    for (int x = 30; x < 90; ++x)
                        src.setPixel(x, y, qRgb(30, 30, 30));
                QString err;
                QImage out2;
                Progress noCancel;
                const bool ok = removeBackground(env.modelsRoot + QStringLiteral("/matting/u2netp.onnx"),
                                                 src, out2, 127, "cpu", err, noCancel);
                int alphaValues = 0;
                if (ok && out2.format() == QImage::Format_ARGB32) {
                    QSet<int> levels;
                    for (int y = 0; y < out2.height(); ++y) {
                        const QRgb *line = reinterpret_cast<const QRgb *>(out2.constScanLine(y));
                        for (int x = 0; x < out2.width(); ++x)
                            levels.insert(qAlpha(line[x]));
                    }
                    alphaValues = int(levels.size());
                }
                out << "  抠图输出 alpha 二值化（仅 0/255 两档）："
                    << (ok && alphaValues > 0 && alphaValues <= 2 ? "✓" : "✗")
                    << "（实测 " << alphaValues << " 档）\n";
            }

            // ④ 人脸检测：真人测试图，anchors 数与置信度
            {
                const QString facePath = QStringLiteral(
                    "C:/Users/rain/Documents/ImageTool/docs/superres/testdata/face_test.jpg");
                QImage src(facePath);
                if (src.isNull()) {
                    out << "  （跳过人脸检测：缺测试图）\n";
                } else {
                    OnnxSession det;
                    if (!det.create(env.modelsRoot + QStringLiteral("/face/detection_Resnet50_Final.onnx"),
                                    QStringLiteral("cpu"))) {
                        out << "  人脸检测会话创建失败：" << det.error() << "\n";
                    } else {
                        std::vector<Plane> img = imageToPlanes(src, /*bgr=*/true, 1.0);
                        const int W = src.width(), H = src.height();
                        const int D = 640;
                        const double scale = std::min(double(D) / W, double(D) / H);
                        const int sw = std::max(1, int(std::round(W * scale)));
                        const int sh = std::max(1, int(std::round(H * scale)));
                        std::vector<float> detIn(size_t(3) * D * D);
                        for (int c = 0; c < 3; ++c) {
                            const float pad = (c == 0 ? 104.f : c == 1 ? 117.f : 123.f);
                            std::fill(detIn.begin() + size_t(c) * D * D,
                                      detIn.begin() + size_t(c + 1) * D * D, pad);
                            Plane r = resizeBilinear(img[c], QSize(W, H), QSize(sw, sh));
                            for (int y = 0; y < sh; ++y)
                                for (int x = 0; x < sw; ++x)
                                    detIn[(size_t(c) * D + y) * D + x] = r[size_t(y) * sw + x] - pad;
                        }
                        std::vector<std::vector<float>> detOut;
                        const bool ok = det.runMulti(detIn, {1, 3, D, D}, detOut);
                        const int anchors = ok ? int(detOut[1].size() / 2) : 0;
                        float maxScore = 0;
                        if (ok)
                            for (int a = 0; a < anchors; ++a)
                                maxScore = std::max(maxScore, detOut[1][size_t(a) * 2 + 1]);
                        out << "  人脸检测：anchors " << anchors << "（应 16800），最高置信度 "
                            << maxScore << "：" << (ok && anchors == 16800 && maxScore > 0.97f ? "✓" : "✗") << "\n";
                    }
                }
            }
            out << "\n";
        }
    }

    out << "完成，结果在 " << outDir << "\n";
    return 0;
}