#include "GateKit.h"
#include "core/config/AppConfig.h"
#include "core/image/Filters.h"
#include "core/image/Resample.h"
#include "core/io/ImageIO.h"
#include "features/docclean/Bleach.h"
#include "features/docclean/DocDetect.h"
#include "features/docclean/PaperOutput.h"
#include "features/edit/EditSession.h"
#include "features/edit/Filters.h"
#include "features/edit/Inpaint.h"
#include "features/edit/Transform.h"
#include "features/hwsim/HwSim.h"
#include "features/idphoto/IdAdjust.h"
#include "features/idphoto/IdCloth.h"
#include "features/idphoto/IdDetail.h"
#include "features/idphoto/IdLayout.h"
#include "features/idphoto/IdMatting.h"
#include "features/idphoto/IdPipeline.h"
#include "features/idphoto/IdRotate.h"
#include "features/idphoto/IdSpecs.h"
#include "features/mosaic/Mosaic.h"
#include "infer/OnnxSession.h"
#include "features/superres/Pipelines.h"
#include "features/superres/SuperRes.h"
#include "features/superres/SuperResImg.h"
#include "features/style/EdgeDetect.h"
#include "ui/UndoStack.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QMap>
#include <QPainter>
#include <QSet>
#include <QTextStream>
#include <QThread>

#include <array>

#include <cmath>
#include <random>
#include <vector>

using namespace algo;

// 条带模型判据：整幅均匀摊到画布下缘，行高被拉伸（原版同样如此）⇒ 按比例放行 4% + 1.5px 取整余量；「竖版 = 把横版格拉高」的错法照样拦得住。
static bool nearCell(double v, double want)
{
    return qAbs(v - want) <= qMax(1.5, want * 0.04);
}

// 源图缺失（样本不随仓库）时这些用例根本没跑 ⇒ 报「跳过」，别冒充失败；跑过且失败才打 ✗ 让电池数到。
static QString mosaicVerdict(const QImage &src, const MosaicResult &r)
{
    if (src.isNull())
        return QStringLiteral("跳过（无样本）");
    return r.image.isNull() ? QStringLiteral("✗ 失败: ") + r.error : QStringLiteral("OK");
}

static QString orderVerdict(bool hasSrc, bool ok, const char *why)
{
    if (!hasSrc)
        return QStringLiteral("  跳过（无样本）\n");
    return ok ? QStringLiteral("  OK\n")
              : QStringLiteral("  ✗ ") + QString::fromUtf8(why) + QLatin1Char('\n');
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    const gatekit::ConfigSandbox gateConfig;
    QTextStream out(stdout);

    // 纹理修补种子默认取 time(NULL)：门禁必须钉死，否则结果色每轮都不同。
    if (qEnvironmentVariableIsEmpty("IMTOOL_TEXTURE_SEED"))
        qputenv("IMTOOL_TEXTURE_SEED", "20261206");

    // 外部样本目录（原版工具的测试图，不随仓库）和结果目录都可由参数覆盖。不给 = 没有样本
    //（依赖样本的用例各自跳过）、结果落系统临时目录 —— 门禁不依赖某台机器的盘符路径，也不往仓库里写。
    const QString inDir = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    const QString outDir = argc > 2 ? QString::fromLocal8Bit(argv[2])
                                    : QDir::tempPath() + QStringLiteral("/imtool_algotest");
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
            case ScaleAlgo::Linear: return QStringLiteral("Linear");
            case ScaleAlgo::FastLinear: return QStringLiteral("FastLin");
            }
            return QString();
        };
        const ScaleAlgo algs[] = {ScaleAlgo::Auto,    ScaleAlgo::Area,   ScaleAlgo::Bicubic,
                                  ScaleAlgo::Lanczos, ScaleAlgo::Nearest, ScaleAlgo::Linear,
                                  ScaleAlgo::FastLinear};

        // 平场：权重没归一化的话缩放后亮度会漂（边界塌 / 整体变暗）
        QImage flat(37, 23, QImage::Format_ARGB32);
        flat.fill(QColor(70, 130, 200, 255));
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
            const bool aliasOk = (a == ScaleAlgo::Nearest) ? (mid == 0 || mid == 255)
                                                           : (qAbs(mid - 128) <= 2);

            const QImage e = resampleImage(edge, QSize(64, 64), a);
            QSet<int> levels;
            if (!e.isNull())
                for (int x = 0; x < e.width(); ++x)
                    levels.insert(e.pixelColor(x, 31).red());
            // 插值核在硬边处必然造出中间灰；最近邻只有 2 级，面积平均放大时退化成最近邻（同样 2 级）
            const bool boxLike = (a == ScaleAlgo::Nearest || a == ScaleAlgo::Area);
            const bool smoothOk = boxLike ? (levels.size() <= 2) : (levels.size() >= 8);

// 预乘的意义：透明区不能渗色。返回值是非预乘 ARGB32 ⇒ 判据是 alpha=0 的像素 RGB 必须也是 0（非预乘空间里 r > a 完全合法）。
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
                            ++opaqueRed;
                        }
                    }
            premulOk = premulOk && opaqueRed == 16;

            out << QString("  %1 平场 %2 | 缩到 1/2 中心 %3 (%4) | 硬边放大灰阶 %5 (%6) | 预乘 %7\n")
                       .arg(nameOf(a), -8)
                       .arg(flatOk ? "✓" : "✗")
                       .arg(mid, 3)
                       .arg(aliasOk ? "✓" : "✗")
                       .arg(levels.size(), 3)
                       .arg(smoothOk ? "✓" : "✗")
                       .arg(premulOk ? "✓" : "✗");
        }
        // FastLinear 与 Linear 的唯一差别是「缩小时核展不展宽」：8 倍缩放下前者的 tap 会整块落进
        // 同一条条纹（采出 0/255），后者按 1/scale 展宽后每格都是条纹均值（没有极值）。
        {
            QImage stripes(64, 64, QImage::Format_ARGB32);
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 64; ++x)
                    stripes.setPixelColor(x, y, (x % 16 < 8) ? Qt::white : Qt::black);
            const QImage fast = resampleImage(stripes, QSize(8, 8), ScaleAlgo::FastLinear);
            const QImage lin = resampleImage(stripes, QSize(8, 8), ScaleAlgo::Linear);
            int fastExtreme = 0;
            int linExtreme = 0;
            if (!fast.isNull() && !lin.isNull())
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) {
                        const int fv = fast.pixelColor(x, y).red();
                        const int lv = lin.pixelColor(x, y).red();
                        if (fv <= 4 || fv >= 251)
                            ++fastExtreme;
                        if (lv <= 4 || lv >= 251)
                            ++linExtreme;
                    }
            const bool fastAliased = fastExtreme >= 32;
            const bool linAveraged = linExtreme == 0;
            out << QString("  FastLinear/Linear 8 倍缩小：极值像素 FastLin %1 (%2) | Linear %3 (%4)\n")
                       .arg(fastExtreme, 3)
                       .arg(fastAliased ? "✓ 混叠" : "✗ 该混叠却平滑了")
                       .arg(linExtreme, 3)
                       .arg(linAveraged ? "✓ 已平滑" : "✗ 该平滑却混叠了");
        }
        // 落一张图供肉眼比较：同一个源图 × 5 种算法缩小到 1/4
        QImage src = loadImage(inDir + "/校正图片.jpg");
        if (!src.isNull()) {
            const QSize t(qMax(1, src.width() / 4), qMax(1, src.height() / 4));
            for (ScaleAlgo a : algs)
                resampleImage(src, t, a).save(outDir + QString("/scale_%1.png").arg(int(a)));
            out << "  已写出 scale_0..6.png（同一源图 × 7 种算法缩到 1/4）\n";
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

// 马赛克「格式」下拉：outFormatOrder 每一项都必须真写得出去，无损档还要逐像素读得回来 —— 防「列了本机写不出的档位」（原版 PSB/RAW 一族）；
// TIFF/PSD 走自研编码器（core/io/TiffPsdCodec），这里同时是它们的回归测试；PSD 只写不读，字节层面对错交给 tools/fmtcheck.py。
    {
        QImage rgb(97, 53, QImage::Format_RGB32);
        for (int y = 0; y < rgb.height(); ++y)
            for (int x = 0; x < rgb.width(); ++x)
                rgb.setPixelColor(x, y, QColor((x * 2) & 0xFF, (y * 4) & 0xFF, ((x + y) * 2) & 0xFF));
// 带 alpha 探针走编码器另一分支（TIFF 要写 ExtraSamples、PSD 要 4 通道）—— 文档漂白把带 alpha 的图另存 .tif 时真会走到。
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

// 一档跑一遍：写出 → 读回 → 逐像素比，返回异常数（0 或 1）。tag 只影响文件名（A=带 alpha，P=真图），基准 PNG 由调用方写；
// label 打在行末，探针带 alpha 时自动追加 α / α→丢。
        auto runOne = [&out, &outDir](OutFileFormat f, const QImage &probe, const QString &tag,
                                      const QString &label) -> int {
            const QString sfx = outFormatSuffix(f);
            const QString p = outDir + QStringLiteral("/fmt_%1%2.%3").arg(int(f)).arg(tag).arg(sfx);
            QFile::remove(p);
            const bool lossless = outFormatQuality(f) < 0;
            const bool hasReader = f != OutFileFormat::Psd;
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

// 真图再走一遍自研那两档：合成探针太规整、行只有 97px，PackBits 的字面分支与「一行上千字节」的长度都没压到。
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

        for (auto a : {BleachAlgo::Realtime, BleachAlgo::Fast, BleachAlgo::Adaptive}) {
            t.start();
            QImage r = bleach(img, BleachMode::BlackWhite, a, 60, 60);
            out << "  漂白[" << int(a) << "] 用时 " << t.elapsed() << "ms\n";
            r.save(outDir + "/" + base + "_bleach" + QString::number(int(a)) + ".png");
        }
        QImage rc = bleach(img, BleachMode::Color, BleachAlgo::Realtime, 60, 60);
        rc.save(outDir + "/" + base + "_bleach_color.png");

        sharpen(img, 1.0).save(outDir + "/" + base + "_sharpen.png");
        autoQuantize(img).save(outDir + "/" + base + "_autolevel.png");

        QImage a4 = normalizeToPaper(img.scaled(1000, 1000, Qt::KeepAspectRatio),
                                     PaperSize::A4, false, 300);
        saveWithDpi(a4, outDir + "/" + base + "_a4.png", 300);
        QImage reloaded(outDir + "/" + base + "_a4.png");
        out << "  A4 规格化: " << a4.width() << "x" << a4.height()
            << "  重载DPI: " << reloaded.devicePixelRatio() << "\n";
    }
// 马赛克拼图（AndreaMosaic 复刻）离线验证：用 algotest 已有缩略图当素材库，把测试图拼成马赛克。
    {
        out << "=== 马赛克拼图\n";
        MosaicParams p;
        p.sizeUnit = LenUnit::Cm;
        p.sizeWidth = 42.0;
        p.sizeHeight = 29.0;
        p.resolution = 150;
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
        if (src.isNull())
            out << "  （无源图样本 复杂背景检测四角.jpg：需要源图的用例报「跳过（无样本）」）\n";

        if (libOk) {
            for (int cc : {0, 50}) {
                MosaicParams q = p;
                q.colorChange = cc;
                q.halfTilePercent = (cc == 0) ? 0 : 15;
                t.restart();
                const MosaicResult r = buildMosaic(src, lib, q);
                out << "  colorChange=" << cc << "% ½镶元=" << q.halfTilePercent << "% -> "
                    << mosaicVerdict(src, r)
                    << "  块数 " << r.cells << "  用到素材 " << r.usedTiles
                    << "  用时 " << t.elapsed() << "ms\n";
                if (!r.image.isNull()) {
                    const QString op = outDir + QString("/mosaic_cc%1.jpg").arg(cc);
                    r.image.save(op, "JPG", 90);
                    out << "      写出 " << op << " (" << QFileInfo(op).size() << " B)\n";
                }
            }
        }

// 对每个花式 × 宽高比全跑：漏铺=0、格子尺寸=基准(±1px)、不交叠。⚠️ 失败要指名道姓（漏铺/交叠按样式 × 宽高比分别记账）。
        if (libOk) {
            const MosaicPattern pats[] = {
// 横版/竖版/(N行)族：条带模型同样必须严丝合缝 —— 错缝带两端的裁边块贴着画布边缘，由 onBorder 豁免。
                MosaicPattern::Landscape, MosaicPattern::Landscape2,
                MosaicPattern::Landscape3, MosaicPattern::Landscape5,
                MosaicPattern::Portrait, MosaicPattern::Portrait2,
                MosaicPattern::Portrait3, MosaicPattern::Portrait5,
                MosaicPattern::Parquet11, MosaicPattern::Parquet21, MosaicPattern::Parquet31,
                MosaicPattern::Parquet51, MosaicPattern::Parquet12, MosaicPattern::Parquet13,
                MosaicPattern::Parquet15,
// 混合系同样必须严丝合缝：竖版带换成转置镶元后，带与带（th ↔ tw 交替）本就该闭合，末带补到画布下缘 ⇒ 漏铺必须是 0。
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
// 期望格形 = 实数基准矩形（tw × tw/A）和它的转置，不是取整后的 ts —— 排布把整幅均匀摊开，单格会比 ts 高/矮 1~2px，拿 ts 当尺子会把正常拉伸误报成「其他形状」。
                    const double a = patternBaseAspect(q);
                    const double wL = cv.width()
                        / double(qMax(1, int(std::lround(cv.width() / double(ts.width())))));
                    const double wP = cv.width()
                        / double(qMax(1, int(std::lround(cv.width() / (double(ts.width()) / a)))));
                    const double hL = wL / a;
                    const double hP = wP * a;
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
                            ++innerOdd;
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

// 混合2 与混合的唯一差别：奇数号带整体左移半格（首块宽 = 满格的一半）。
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
                const QVector<MosaicCell> cs = planCells(q, cv, QImage());
                QMap<int, QVector<MosaicCell>> byTop;
                for (const MosaicCell &c : cs)
                    byTop[c.rect.top()] << c;
                const int clen = e.landBands + e.portBands;
                int i = 0;
                for (auto it = byTop.constBegin(); it != byTop.constEnd(); ++it, ++i) {
                    const bool wantPort = (i % clen) >= e.landBands;
                    int nPort = 0, nLand = 0, wFirst = 0, wMax = 0;
                    for (const MosaicCell &c : it.value()) {
                        (c.portrait ? nPort : nLand)++;
                        wMax = qMax(wMax, c.rect.width());
                        if (c.rect.left() == 0)
                            wFirst = c.rect.width();
                    }
                    if ((wantPort ? nPort : nLand) != it.value().size()) {
                        ++badCycle;
                        if (cycSample.size() < 8)
                            cycSample << QString("%1 带 %2（号 %3）应 %4，实为 横 %5 / 竖 %6")
                                             .arg(patternName(e.pat)).arg(it.key()).arg(i)
                                             .arg(wantPort ? "全竖" : "全横")
                                             .arg(nLand).arg(nPort);
                    }
// 带内每块都必须是基准矩形或其转置（边缘裁切的除外）。
// ⚠️ 格宽/格高就是取整后的镶元尺寸 ts，不是「把画布均分」的实数 wL/wP —— 混合族按整数镶元从 0 累加、末块裁到画布边。
                    for (const MosaicCell &c : it.value()) {
                        const bool onEdge = c.rect.left() == 0
                            || c.rect.right() >= cv.width() - 1
                            || c.rect.bottom() >= cv.height() - 1;
                        const bool ok = c.portrait
                            ? (c.rect.width() == ts.height() && c.rect.height() == ts.width())
                            : (c.rect.width() == ts.width() && c.rect.height() == ts.height());
                        if (!ok && !onEdge) {
                            ++badShape;
                            if (cycSample.size() < 8)
                                cycSample << QString("%1 %2x%3 @%4,%5 不是基准矩形（镶元 %6x%7）")
                                                 .arg(patternName(e.pat)).arg(c.rect.width())
                                                 .arg(c.rect.height()).arg(c.rect.left())
                                                 .arg(c.rect.top()).arg(ts.width()).arg(ts.height());
                        }
                    }
// 「错缝」= 贴着画布左缘那一块只有满格的一半（混合2 的奇数号带）。
// ⚠️ 别拿「带内最窄块 < 最宽块」判：末块本就会被画布右缘裁窄（如 1横1.3竖 @4780 宽末块只有 20px），那样每带都误报。
                    const bool isStag = wFirst > 0 && wFirst < wMax * 3 / 4;
                    const bool wantStag = e.stagger && (i & 1) != 0;
                    if (isStag != wantStag) {
                        ++badStag;
                        if (cycSample.size() < 8)
                            cycSample << QString("%1 带 %2（号 %3）错缝 = %4，应 %5（首块 %6 / 满块 %7）")
                                             .arg(patternName(e.pat)).arg(it.key()).arg(i)
                                             .arg(isStag ? "有" : "无")
                                             .arg(wantStag ? "有" : "无").arg(wFirst).arg(wMax);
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

// N 是错缝循环长度（原版白图实测）：0 号带与画布左缘对齐，每往下一带格线右移 cw/N ⇒ 第 r 带首块宽 = (r mod N)·cw/N。
// ⚠️ 混合2 的奇数带错半格是另一套相位（差一个带号），别互相「统一」—— 由上面那条 guard 单独管混合族。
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
// 带内格宽 = 取整后的镶元尺寸（横版带 tw、竖版带 th，真转置）；画布本是格宽整数倍 ⇒ 「按格宽从 0 累加」与「把画布均分」等价。
                const double cw = e.portrait ? double(ts.height()) : double(ts.width());
                const QVector<MosaicCell> cs = planCells(q, cv, QImage());
                QMap<int, QVector<MosaicCell>> byTop;
                for (const MosaicCell &c : cs)
                    byTop[c.rect.top()] << c;
                int r = 0;
                for (auto it = byTop.constBegin(); it != byTop.constEnd(); ++it, ++r) {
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
                    const double wantH = e.portrait ? double(ts.width()) : double(ts.height());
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

        if (libOk) {
            int dup = 0, pats = 0;
            QStringList dupSample;
            for (MosaicPattern pat : allPatterns()) {
                MosaicParams q = p;
                q.pattern = pat;
                const QSize cv = q.outputSize();
                const QVector<QLineF> gl = planGridLines(q, cv, QImage());
                ++pats;
                QMap<QPair<int, int>, QVector<QPair<int, int>>> by;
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
                            continue;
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
                << (dup == 0 ? "  OK\n" : "  ✗ 这些线会被画两遍、明显变深!\n");
            for (const QString &s : dupSample)
                out << "        " << s << "\n";
        }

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
                << (src.isNull() ? "  跳过（无样本）\n"
                                 : (ok ? "  OK\n" : "  ✗ 块数不在基准网格 ±20% 内\n"));
            r.image.save(outDir + "/mosaic_parquet.png");
        }

// ⚠️ 原版下拉 32 项 = 31 样式 + 1 分隔线（第 21 项，见 patternBonusPackIndex()），按下标直接对会错位；平手两族判得不一样是实测结果，不是笔误。
        {
            struct Ref { MosaicPattern pat; int w, h, sw, sh; };
            const Ref refs[] = {
                {MosaicPattern::Landscape,  4876, 3397, 4780, 3222},
                {MosaicPattern::Landscape2, 4876, 3397, 4780, 3222},
                {MosaicPattern::Portrait,   4898, 3392, 4654, 3346},
                {MosaicPattern::Portrait2,  4898, 3392, 4654, 3346},
                {MosaicPattern::Parquet11,  4876, 3397, 4780, 3222},
                {MosaicPattern::Parquet21,  4876, 3397, 4780, 3222},
                {MosaicPattern::Parquet31,  4876, 3397, 4780, 3222},
                {MosaicPattern::Parquet12,  4898, 3392, 4654, 3346},
                {MosaicPattern::Parquet13,  4898, 3392, 4654, 3346},
                {MosaicPattern::Mixed12,    4876, 3397, 4780, 3222},
                {MosaicPattern::Mixed13,    4876, 3397, 4780, 3222},
                {MosaicPattern::Mixed15,    4876, 3397, 4780, 3222},
                {MosaicPattern::Mixed11,    4898, 3392, 4654, 3346},
                {MosaicPattern::Mixed21,    4898, 3392, 4654, 3346},
                {MosaicPattern::Mixed31,    4898, 3392, 4654, 3346},
                {MosaicPattern::Mixed2_12,  4876, 3397, 4780, 3222},
                {MosaicPattern::Mixed2_13,  4876, 3397, 4780, 3222},
                {MosaicPattern::Mixed2_15,  4876, 3397, 4780, 3222},
                {MosaicPattern::Mixed2_11,  4898, 3392, 4654, 3346},
                {MosaicPattern::Mixed2_21,  4898, 3392, 4654, 3346},
                {MosaicPattern::Mixed2_31,  4898, 3392, 4654, 3346},
                {MosaicPattern::Landscape3, 4876, 3397, 4780, 3222},
                {MosaicPattern::Landscape5, 4876, 3397, 4780, 3222},
                {MosaicPattern::Portrait3,  4898, 3392, 4654, 3346},
                {MosaicPattern::Portrait5,  4898, 3392, 4654, 3346},
                {MosaicPattern::Parquet51,  4876, 3397, 4780, 3222},
                {MosaicPattern::Parquet15,  4898, 3392, 4654, 3346},
                {MosaicPattern::Mixed18,    4876, 3397, 4780, 3222},
                {MosaicPattern::Mixed51,    4898, 3392, 4654, 3346},
                {MosaicPattern::Mixed2_18,  4876, 3397, 4780, 3222},
                {MosaicPattern::Mixed2_51,  4898, 3392, 4654, 3346},
            };
            int bad = 0;
            for (const Ref &rf : refs) {
                MosaicParams q;
                q.paper = MosaicPaper::A3;
                q.sizeUnit = LenUnit::Cm;
                q.sizeWidth = 42.0;
                q.sizeHeight = 29.0;
                q.resUnit = ResUnit::Ppi;
                q.resolution = 300;
                q.tileUnit = TileUnit::Tiles;
                q.tileSize = 2000;
                q.sourceAspect = 1600.0 / 1100.0;
                q.pattern = rf.pat;
                const QSize big = q.outputSize();

                MosaicParams s = q;
                s.sizeUnit = LenUnit::Pixel;
                s.sizeWidth = 5000;
                s.sizeHeight = 5000;
                s.tileSize = 100;
                const QSize small = s.outputSize();

                if (big.width() != rf.w || big.height() != rf.h
                    || small.width() != rf.sw || small.height() != rf.sh) {
                    ++bad;
                    out << "      ⚠️ " << patternName(rf.pat)
                        << "  大 " << big.width() << "x" << big.height()
                        << "（应 " << rf.w << "x" << rf.h << "）"
                        << "  小 " << small.width() << "x" << small.height()
                        << "（应 " << rf.sw << "x" << rf.sh << "）\n";
                }
            }
            out << "  画布口径对表参考软件（31 样式 × 2 尺度）: "
                << (bad == 0 ? QStringLiteral("全部命中  OK\n")
                             : QString("有 %1 项不符!\n").arg(bad));
        }

// ★ 面板给的是渲染外接矩形口径：块摆放矩形宽≥高记「横」、否则记「竖」—— 错缝行首块只有 cw/N 宽（159<358）就被记成「竖」。
// 四个数字从原版实测抄来（docs/_amgrid/_band2/_amgen.txt），顺带把错缝相位钉死：相位若错，宽<高的块数不会正好是 12/11。
        {
            struct Panel { MosaicPattern pat; int cells; int land; int port; };
            const Panel pn[] = {
                {MosaicPattern::Landscape3, 96, 84, 12},
                {MosaicPattern::Landscape5, 97, 86, 11},
                {MosaicPattern::Portrait3,  95,  0, 95},
                {MosaicPattern::Portrait5,  96,  0, 96},
            };
            int badP = 0;
            for (const Panel &e : pn) {
                MosaicParams s = p;
                s.sizeUnit = LenUnit::Pixel;
                s.sizeWidth = 5000;
                s.sizeHeight = 5000;
                s.resUnit = ResUnit::Ppi;
                s.resolution = 300;
                s.tileUnit = TileUnit::Tiles;
                s.tileSize = 100;
                s.sourceAspect = 1600.0 / 1100.0;
                s.pattern = e.pat;
                const QVector<MosaicCell> cs = planCells(s, s.outputSize(), QImage());
                int land = 0, port = 0;
                for (const MosaicCell &c : cs)
                    (c.rect.width() >= c.rect.height() ? land : port)++;
                if (cs.size() != e.cells || land != e.land || port != e.port) {
                    ++badP;
                    out << "      ⚠️ " << patternName(e.pat) << "  块 " << cs.size()
                        << "（应 " << e.cells << "）  " << land << "横+" << port << "竖"
                        << "（应 " << e.land << "横+" << e.port << "竖）\n";
                }
            }
            out << "  横版/竖版（N行）面板口径对表参考软件（4 个样式）: "
                << (badP == 0 ? QStringLiteral("全部命中  OK\n")
                              : QString("有 %1 项不符!\n").arg(badP));
        }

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
                QFile tf(path);
                // Qt 6.10 起 QFile::open 带 nodiscard：这里只是借它改文件时间，显式接住返回值
                const bool tfOpened = tf.open(QIODevice::ReadWrite);
                Q_UNUSED(tfOpened);
                tf.setFileTime(QDateTime(QDate(2020, 1, 1 + i), QTime(12, 0)),
                               QFileDevice::FileModificationTime);
                tf.close();
            }
            MosaicLibrary ol;
            if (ol.loadFromFolder(ordDir, tileSize)) {
                const int n = ol.count();
                const bool hasSrc = !src.isNull();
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
                    << orderVerdict(hasSrc, byName == wantName, "应为 0..N-1")
                    << "      按日期    = " << dump(byDate)
                    << orderVerdict(hasSrc, byDate == wantDate, "应为新→旧")
                    << "      文件夹    = " << dump(byFolder)
                    << orderVerdict(hasSrc, isPerm(byFolder), "没覆盖全部素材")
                    << "      随机      = " << dump(rand1)
                    << orderVerdict(hasSrc, isPerm(rand1), "")
                    << "      随机同种子可复现: "
                    << (hasSrc ? (rand1 == rand2 ? "是 ✓" : "否 ✗") : "跳过")
                    << "   与序列档不同: " << (rand1 != byName ? "是 ✓" : "否（碰巧同序）")
                    << "\n";
            }
        }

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
            out << "  蒙板马赛克 -> " << mosaicVerdict(src, mr)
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

// 用真实蒙板验证 analyzeMask：色块数应 >0，且不规则蒙板必须出现非矩形形状（rectCount >1），否则区域被当成了矩形块。
        {
            const QString maskDir = QDir::cleanPath(QDir(QCoreApplication::applicationDirPath())
                                .absoluteFilePath(QStringLiteral("../docs/testdata/masks")));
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

                    if (fn == files.first()) {
                        m.maskRegions = regs.size();
                        m.maskMaxRegion = biggest;
                        t.restart();
                        const MosaicResult mr = buildMosaic(src, lib, m, {}, {}, mk);
                        out << "      " << fn << " 蒙板马赛克 -> "
                            << mosaicVerdict(src, mr)
                            << "  块数 " << mr.cells << "  用到素材 " << mr.usedTiles
                            << "  用时 " << t.elapsed() << "ms\n";
                        if (!mr.image.isNull()) {
                            const QString op = outDir + "/mosaic_mask_real.jpg";
                            mr.image.save(op, "JPG", 90);
                            out << "      写出 " << op << " (" << QFileInfo(op).size()
                                << " B)  " << mr.image.width() << "x" << mr.image.height() << "\n";
// 判据：画布必须被填满 —— 中心像素不能等于「原图同位置像素」（相等 = 漏底）；同时背景色占比应等于蒙板里白（背景）像素的比例。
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

        {
            struct G { const char *file; const char *key; };
            const G gs[] = {
                {"Lizard.jpg", "Lizard"},
                {"Lizard___Original.jpg", "Lizard"},
                {"Lizard___Rotated45.jpg", "Lizard"},
                {"Lizard___CroppedToEye.jpg", "Lizard"},
                {"A___b.png", "A"},
                {"noSeparator.jpg", "noSeparator"},
                {"___lead.jpg", "___lead"},
            };
            int gBad = 0;
            QStringList gSample;
            for (const G &g : gs) {
                const QString got = tileGroupKey(QString::fromLatin1(g.file));
                if (got != QString::fromLatin1(g.key)) {
                    ++gBad;
                    gSample << QString("%1 → %2，应 %3")
                                   .arg(QString::fromLatin1(g.file), got,
                                        QString::fromLatin1(g.key));
                }
            }
            out << "  变体分组键（" << int(sizeof(gs) / sizeof(gs[0])) << " 例）: "
                << (gBad == 0 ? QStringLiteral("全部相符 ✓")
                              : QStringLiteral("错 %1 ✗").arg(gBad))
                << "\n";
            for (const QString &s : gSample)
                out << "        " << s << "\n";

            const QString mdA = outDir + "/mosproc_a";
            QDir().mkpath(mdA);
            const QRgb ca[4] = {qRgb(200, 30, 30), qRgb(60, 200, 80),
                                qRgb(40, 60, 220), qRgb(230, 210, 60)};
            for (int i = 0; i < 4; ++i) {
                QImage t(512, 384, QImage::Format_RGB32);
                t.fill(QColor(ca[i]));
                t.save(QString("%1/t%2.png").arg(mdA).arg(i), "PNG");
            }
// 源图：左半 = 素材 0 的颜色（距离 0，最容易挑）；右半 = 素材 0/1 的逐通道中点（到两张距离精确相等，最难挑）。
            QImage srcA(315, 118, QImage::Format_RGB32);
            const QRgb mid = qRgb((qRed(ca[0]) + qRed(ca[1])) / 2,
                                  (qGreen(ca[0]) + qGreen(ca[1])) / 2,
                                  (qBlue(ca[0]) + qBlue(ca[1])) / 2);
            srcA.fill(QColor(ca[0]));
            for (int y = 0; y < srcA.height(); ++y)
                for (int x = srcA.width() / 2; x < srcA.width(); ++x)
                    srcA.setPixel(x, y, mid);

            MosaicParams q;
            q.sizeUnit = LenUnit::Cm;
            q.sizeWidth = 8.0;
            q.sizeHeight = 3.0;
            q.resolution = 100;
            q.tileUnit = TileUnit::TilesPerRow;
            q.tileSize = 2.0;
            q.pattern = MosaicPattern::Landscape;
            q.imageDetail = ImageDetail::Maximum;   // 候选 = 全部素材，别被粗筛挡掉
            q.mediumDetail = -1;
            q.colorChange = 0;
            q.duplicateLimit = 1;                   // 每张素材只能用一次 → 次序差别才看得见
            q.duplicateSpacing = 0;
            q.useAllImages = false;

            MosaicLibrary libA;
            const bool okA = libA.loadFromFolder(mdA, q.tilePixelSize());
            // 「格子左边界 → 素材下标」，只看归属不看放置先后
            const auto assignOf = [](const MosaicResult &r) {
                QMap<int, int> m;
                for (const MosaicPlacement &pl : r.placements)
                    m.insert(pl.rect.left(), pl.tile);
                return m;
            };
            const auto dumpOf = [](const QMap<int, int> &m) {
                QStringList parts;
                for (auto it = m.constBegin(); it != m.constEnd(); ++it)
                    parts << QString("x%1→#%2").arg(it.key()).arg(it.value());
                return parts.join(QStringLiteral(" "));
            };

            if (!okA || libA.count() != 4) {
                out << "  处理模式：素材库 A 载入失败（" << libA.count() << " 张）✗\n";
            } else {
                MosaicParams qFast = q;
                qFast.processing = MosaicProcessing::Faster;
                MosaicParams qHigh = q;
                qHigh.processing = MosaicProcessing::HighQuality;
                const MosaicResult rFast = buildMosaic(srcA, libA, qFast);
                const MosaicResult rHigh = buildMosaic(srcA, libA, qHigh);
                const QMap<int, int> aFast = assignOf(rFast);
                const QMap<int, int> aHigh = assignOf(rHigh);
                const bool setupOk = rFast.cells == 2 && rHigh.cells == 2
                                     && rFast.placements.size() == 2
                                     && rHigh.placements.size() == 2;
                const bool differ = (aFast != aHigh);
                out << "  处理模式 高品质 vs 快速（" << rFast.cells
                    << " 格 / 素材 4 张 / 复用上限 1）：\n"
                    << "      快速   " << dumpOf(aFast) << "\n"
                    << "      高品质 " << dumpOf(aHigh) << "\n"
                    << "      两档归属不同：" << (differ ? QStringLiteral("是 ✓")
                                                          : QStringLiteral("否 ✗（档位没生效）"))
                    << (setupOk ? "" : "   ⚠ 格数不是 2，判据前提没满足")
                    << "\n";
            }

// 素材库 B：同一张图的 3 个 ___ 变体，复用上限 1 ⇒ 快速档三个文件各算一张 → usedTiles=3；变体档算一张图 → usedTiles=1。差值是算出来的，不是概率。
            const QString mdB = outDir + "/mosproc_b";
            QDir().mkpath(mdB);
            const QRgb cb[3] = {qRgb(190, 60, 60), qRgb(70, 180, 90), qRgb(60, 80, 200)};
            for (int i = 0; i < 3; ++i) {
                QImage t(512, 384, QImage::Format_RGB32);
                t.fill(QColor(cb[i]));
                t.save(QString("%1/G___v%2.png").arg(mdB).arg(i), "PNG");
            }
            MosaicParams q2;
            q2.sizeUnit = LenUnit::Cm;
            q2.sizeWidth = 8.0;
            q2.sizeHeight = 4.0;
            q2.resolution = 100;
            q2.tileUnit = TileUnit::TilesPerRow;
            q2.tileSize = 3.0;
            q2.pattern = MosaicPattern::Landscape;
            q2.imageDetail = ImageDetail::Maximum;
            q2.mediumDetail = -1;
            q2.colorChange = 0;
            q2.duplicateLimit = 1;
            q2.duplicateSpacing = 0;
            q2.useAllImages = true;

            MosaicLibrary libB;
            const bool okB = libB.loadFromFolder(mdB, q2.tilePixelSize());
            if (!okB || libB.count() != 3) {
                out << "  自定义镶元变体：素材库 B 载入失败（" << libB.count() << " 张）✗\n";
            } else {
                MosaicParams q2Fast = q2;
                q2Fast.processing = MosaicProcessing::Faster;
                MosaicParams q2Var = q2;
                q2Var.processing = MosaicProcessing::CustomVariants;
                const MosaicResult bFast = buildMosaic(srcA, libB, q2Fast);
                const MosaicResult bVar = buildMosaic(srcA, libB, q2Var);
                const bool cellsOk = bFast.cells >= 3;
                out << "  自定义镶元变体（G___v0/1/2 = 同一张图，复用上限 1，共 "
                    << bFast.cells << " 格）：\n"
                    << "      快速        用到 " << bFast.usedTiles
                    << " 张（应 3：三个文件各算一张）"
                    << (bFast.usedTiles == 3 ? " ✓" : " ✗") << "\n"
                    << "      自定义变体  用到 " << bVar.usedTiles
                    << " 张（应 1：三个变体算一张）"
                    << (bVar.usedTiles == 1 ? " ✓" : " ✗")
                    << (cellsOk ? "" : "   ⚠ 格数不足 3，判据前提没满足") << "\n";
            }
        }
        out << "\n";
    }

    {
        out << "=== 手写模拟\n";
        QString assetRoot;
        // 素材根候选：先按工作目录（仓库根直接跑），再按可执行文件位置（build/ 下一到两级），与从哪里启动无关。
        const QString exeDir = QCoreApplication::applicationDirPath();
        for (const QString &cand : {QStringLiteral("../resources/hwsim"),
                                    QStringLiteral("resources/hwsim"),
                                    QStringLiteral("data/hwsim"),
                                    QDir::cleanPath(exeDir + QStringLiteral("/../resources/hwsim")),
                                    QDir::cleanPath(exeDir + QStringLiteral("/../../resources/hwsim"))}) {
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

                        const hwsim::Result r2 = hwsim::render(text, bg, f, p);
                        const bool same = !r2.pages.isEmpty()
                                          && r2.pages.first() == r1.pages.first();
                        out << "  同种子可复现：" << (same ? QStringLiteral("是 ✓")
                                                          : QStringLiteral("否 ✗"))
                            << "\n";

                        const QImage &pg = r1.pages.first();
                        int ink = 0, total = 0;
                        for (int y = 0; y < pg.height(); y += 3)
                            for (int x = 0; x < pg.width(); x += 3) {
                                ++total;
                                if (QColor::fromRgb(pg.pixel(x, y)).lightness() < 60) ++ink;
                            }
                        out << "  深色像素占比 " << (100.0 * ink / qMax(1, total)) << "%\n";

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

                        const hwsim::Result rl = hwsim::render(
                            QString(400, QChar(0x6C49)) + QStringLiteral("字测试"), bg, f, p);
                        out << "  超长文本 -> 页数 " << rl.pages.size() << "  "
                            << (rl.error.isEmpty() ? QStringLiteral("OK") : rl.error) << "\n";

                        hwsim::Params bp = p;
                        bp.marginDown = bg.height();
                        const QString bad = hwsim::validate(bg, f, bp);
                        out << "  非法参数拦截：" << (bad.isEmpty() ? QStringLiteral("未拦下 ✗")
                                                                    : bad)
                            << "\n";

                        {
                            hwsim::Params vp = p;
                            vp.layout = hwsim::TextLayout::VerticalRight;
                            const hwsim::Result vr = hwsim::render(text, bg, f, vp);
                            const hwsim::Result vr2 = hwsim::render(text, bg, f, vp);
                            hwsim::Params vl = p;
                            vl.layout = hwsim::TextLayout::VerticalLeft;
                            const hwsim::Result vres = hwsim::render(text, bg, f, vl);

                            const bool okR = vr.error.isEmpty() && !vr.pages.isEmpty();
                            const bool okL = vres.error.isEmpty() && !vres.pages.isEmpty();
                            const bool rep = okR && vr.pages.first() == vr2.pages.first();
                            const bool diffDir =
                                okR && okL && vr.pages.first() != vres.pages.first();
                            const bool diffHorz =
                                okR && vr.pages.first() != r1.pages.first();

                            out << "  竖版（右起）-> "
                                << (okR ? QStringLiteral("OK") : vr.error)
                                << "  页数 " << vr.pages.size() << "\n";
                            out << "  竖版（左起）-> "
                                << (okL ? QStringLiteral("OK") : vres.error)
                                << "  页数 " << vres.pages.size() << "\n";
                            out << "  竖版可复现：" << (rep ? QStringLiteral("是 ✓")
                                                            : QStringLiteral("否 ✗"))
                                << "   右起≠左起：" << (diffDir ? QStringLiteral("是 ✓")
                                                                : QStringLiteral("否 ✗"))
                                << "   竖版≠横版：" << (diffHorz ? QStringLiteral("是 ✓")
                                                                 : QStringLiteral("否 ✗"))
                                << "\n";
                            if (okR)
                                vr.pages.first().save(outDir + "/hwsim_vright.png", "PNG");
                            if (okL)
                                vres.pages.first().save(outDir + "/hwsim_vleft.png", "PNG");
                        }

// 用纯白底图，免得纸张本身的深色像素干扰「最左落墨列」的判定。
                        {
                            QImage white(bg.size(), QImage::Format_RGB32);
                            white.fill(Qt::white);
                            const auto dark = [](QRgb c) {
                                return QColor::fromRgb(c).lightness() < 60;
                            };
                            const auto leftInk = [&dark](const QImage &img, int y0, int y1) {
                                for (int x = 0; x < img.width(); ++x)
                                    for (int y = qMax(0, y0); y <= y1 && y < img.height(); ++y)
                                        if (dark(img.pixel(x, y)))
                                            return x;
                                return -1;
                            };
                            const auto topInk = [&dark](const QImage &img) {
                                for (int y = 0; y < img.height(); ++y)
                                    for (int x = 0; x < img.width(); ++x)
                                        if (dark(img.pixel(x, y)))
                                            return y;
                                return -1;
                            };

                            hwsim::Params i0 = p;
                            i0.paragraphIndent = 0;
                            hwsim::Params i1 = p;
                            i1.paragraphIndent = 200;
                            const hwsim::Result a0 = hwsim::render(text, white, f, i0);
                            const hwsim::Result a1 = hwsim::render(text, white, f, i1);
                            const int l0 = a0.pages.isEmpty()
                                               ? -1
                                               : leftInk(a0.pages.first(), 0,
                                                         a0.pages.first().height() - 1);
                            const int l1 = a1.pages.isEmpty()
                                               ? -1
                                               : leftInk(a1.pages.first(), 0,
                                                         a1.pages.first().height() - 1);
                            const int shift = (l0 >= 0 && l1 >= 0) ? l1 - l0 : -99999;
                            const bool okShift = shift >= 120 && shift <= 280;

                            hwsim::Params w1 = p;
                            w1.paragraphIndent = 300;
                            const hwsim::Result wres =
                                hwsim::render(QString(120, QChar(0x6C49)), white, f, w1);
                            int wrapTopShift = -99999, wrapLeft = -1;
                            if (!wres.pages.isEmpty()) {
                                const QImage &pg = wres.pages.first();
                                const int top = topInk(pg);
                                wrapTopShift = leftInk(pg, top, top + w1.fontSize - 1) - w1.marginLeft;
                                wrapLeft = leftInk(pg, 0, pg.height() - 1);
                            }
                            const bool okWrap = wrapTopShift >= 180 && wrapTopShift <= 420
                                                && wrapLeft >= 0 && wrapLeft <= w1.marginLeft + 80;

                            out << "  段落缩进 200 -> 首行右移 " << shift << " px"
                                << (okShift ? " ✓" : " ✗") << "\n";
                            out << "  折行不缩进（单段）-> 首行右移 " << wrapTopShift
                                << " px、第 2 行回到 " << wrapLeft << " px"
                                << (okWrap ? " ✓" : " ✗") << "\n";
                            if (!a1.pages.isEmpty())
                                a1.pages.first().save(outDir + "/hwsim_indent.png", "PNG");
                        }
                    }
                }
                out << "\n";
            }
        }
    }

    // 合成一张「纯色背景 + 居中肤色椭圆人像」的测试图，判据全部可程序化断言。
    {
        out << "=== 证件照\n";

        {
            const QVector<IdSpec> &specs = allSpecs();
            const QVector<IdCategory> &cats = idCategories();
            int bad = 0;
            QSet<QString> ids;
            for (const IdSpec &s : specs) {
                if (ids.contains(s.id)) {
                    out << "  ⚠ 规格重复 id：" << s.id << "\n";
                    ++bad;
                }
                ids.insert(s.id);
                // 像素：pxW/pxH 覆盖优先，否则按 mm/dpi 换算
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
                if (s.mmW <= 0 || s.mmH <= 0 || s.faceMm <= 0 || s.headMm < 0 || s.dpi <= 0) {
                    out << "  ⚠ 规格字段异常：" << s.id << " mm " << s.mmW << "x" << s.mmH
                        << " face " << s.faceMm << " head " << s.headMm << " dpi " << s.dpi
                        << "\n";
                    ++bad;
                }
                const double top = specHeadTopPct(s);
                const double eye = specEyePct(s);
                if (!(top > 0.0 && top < 100.0) || !(eye > top)) {
                    out << "  ⚠ 辅助线异常：" << s.id << " 头顶 " << top << "% 眼线 " << eye
                        << "%\n";
                    ++bad;
                }
            }
// 分类：每个分类都要查得到规格（键 + 老设置里的中文显示名两条路径），每个规格的分类也必须是已知键 —— 否则界面出现打不开的空白分类。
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
                    known = known || QLatin1String(c.key) == s.category;
                if (!known) {
                    out << "  ⚠ 未知分类键：" << s.category << "（" << s.id << "）\n";
                    ++bad;
                }
            }
            out << "  规格表：" << specs.size() << " 条 / " << cats.size()
                << " 类，异常 " << bad << (bad == 0 ? "  ✓" : "  ✗") << "\n";

// ⚠️ 路径先落具名变量：直接传临时串会触发 GCC 的 -Wdangling-reference 误报。
            const QString whDir = appconfig::moduleDataDir(QStringLiteral("idphoto"));
            const QVector<IdSpec> &wh = warehouseSpecs(whDir);
            if (wh.isEmpty()) {
                out << "  规格仓库：未加载（data/idphoto/warehouse.tsv 缺失，跳过）\n";
            } else {
                int whBad = 0;
                QSet<QString> whNames;
                for (const IdSpec &s : wh) {
                    if (s.name.isEmpty() || s.mmW <= 0 || s.mmH <= 0 || s.dpi <= 0
                        || s.pxW <= 0 || s.pxH <= 0)
                        ++whBad;
                    whNames.insert(s.name);
                }
                out << "  规格仓库：" << wh.size() << " 条，异常 " << whBad
                    << (whBad == 0 ? "  ✓" : "  ✗") << "\n";
            }

// 临时目录做 save → load 往返断言 14 字段逐项等价，删 ini 回出厂表。⚠️ 绝不碰用户真实的预设文件。
            {
                const QString tmpRoot = QDir::tempPath()
                                        + QStringLiteral("/imtool_coretest_sizes");
                QDir(tmpRoot).removeRecursively();
                QDir().mkpath(tmpRoot);

                QVector<IdSpec> want = allSpecs();
                IdSpec extra;
                extra.id = makeSpecId(want);
                extra.name = QStringLiteral("自检规格");
                extra.category = QStringLiteral("common");
                extra.mmW = 33;
                extra.mmH = 44;
                extra.faceMm = 16;
                extra.headMm = 3;
                extra.dpi = 300;
                extra.pxW = 390;
                extra.pxH = 520;
                extra.pxFace = 189;
                extra.pxHead = 35;
                extra.bgColors = QStringLiteral("蓝色，白色");
                extra.sizeLimit = QStringLiteral("20KB到100KB");
                want << extra;
                want[0].name = QStringLiteral("二代证(自检)");

                const bool saved = saveSpecList(tmpRoot, want);
                const QVector<IdSpec> back = specList(tmpRoot);
                bool same = saved && back.size() == want.size();
                if (same) {
                    for (int i = 0; i < want.size(); ++i) {
                        const IdSpec &a = want.at(i);
                        const IdSpec &b = back.at(i);
                        if (a.id != b.id || a.name != b.name || a.category != b.category
                            || !qFuzzyCompare(a.mmW + 1.0, b.mmW + 1.0)
                            || !qFuzzyCompare(a.mmH + 1.0, b.mmH + 1.0)
                            || !qFuzzyCompare(a.faceMm + 1.0, b.faceMm + 1.0)
                            || !qFuzzyCompare(a.headMm + 1.0, b.headMm + 1.0)
                            || a.dpi != b.dpi || a.pxW != b.pxW || a.pxH != b.pxH
                            || a.pxFace != b.pxFace || a.pxHead != b.pxHead
                            || a.bgColors != b.bgColors || a.sizeLimit != b.sizeLimit) {
                            same = false;
                            break;
                        }
                    }
                }
                resetSpecList(tmpRoot);
                const bool resetOk =
                    specList(tmpRoot).size() == allSpecs().size()
                    && !QFile::exists(tmpRoot + QStringLiteral("/presets/user/idphoto_sizes.ini"));
                QDir(tmpRoot).removeRecursively();
                out << "  规格持久化：往返 " << (same ? QStringLiteral("等价")
                                                     : QStringLiteral("不等价"))
                    << "（" << back.size() << " 条），恢复出厂 " << (resetOk ? "OK" : "失败")
                    << ((same && resetOk) ? "  ✓" : "  ✗") << "\n";
            }

            {
                int bad = 0;

                // 恒等：全 0 参数必须逐级等于 0..255（上层靠它把「参数全 0」的代价压成 0）
                const auto isIdentity = [](const std::array<uchar, 256> &l) {
                    for (int i = 0; i < 256; ++i)
                        if (l[i] != uchar(i))
                            return false;
                    return true;
                };
                if (!isIdentity(algo::toneCurveLut(0, 0, true, true))) ++bad;
                if (!isIdentity(algo::toneCurveLut(0, 0, false, false))) ++bad;
                if (!isIdentity(algo::midtoneLut(0))) ++bad;
                if (!isIdentity(algo::colorBalanceLut(0))) ++bad;

                const auto monotone = [](const std::array<uchar, 256> &l) {
                    for (int i = 1; i < 256; ++i)
                        if (l[i] < l[i - 1])
                            return false;
                    return true;
                };
                for (int b : {-100, -37, 0, 12, 100})
                    for (int c : {-50, -25, 0, 25, 50})
                        for (int d = 0; d < 2; ++d)
                            for (int lt = 0; lt < 2; ++lt)
                                if (!monotone(algo::toneCurveLut(b, c, d != 0, lt != 0)))
                                    ++bad;
                for (int m : {-200, -64, -17, 0, 17, 64, 200})
                    if (!monotone(algo::midtoneLut(m))) ++bad;
                for (int v : {-200, -50, 0, 50, 200})
                    if (!monotone(algo::colorBalanceLut(v))) ++bad;

                auto sameLut = [](const std::array<uchar, 256> &a,
                                  const std::array<uchar, 256> &b) { return a == b; };
                if (!sameLut(algo::midtoneLut(200), algo::midtoneLut(64))) ++bad;
                if (!sameLut(algo::midtoneLut(-200), algo::midtoneLut(-64))) ++bad;
                if (!sameLut(algo::colorBalanceLut(200), algo::colorBalanceLut(50))) ++bad;
                if (!sameLut(algo::colorBalanceLut(-200), algo::colorBalanceLut(-50))) ++bad;
                if (!sameLut(algo::toneCurveLut(0, 200, true, true),
                             algo::toneCurveLut(0, 100, true, true)))
                    ++bad;

                // 「暗部调节」只管输入 < 96 的级：>= 96 处权重已到 1 ⇒ 与两个都开逐级相同
                const auto on = algo::toneCurveLut(0, 40, true, true);
                const auto darkOff = algo::toneCurveLut(0, 40, false, true);
                const auto lightOff = algo::toneCurveLut(0, 40, true, false);
                const auto bothOff = algo::toneCurveLut(0, 40, false, false);
                for (int i = 96; i < 256; ++i)
                    if (darkOff[i] != on[i]) ++bad;
                for (int i = 0; i <= 159; ++i)
                    if (lightOff[i] != on[i]) ++bad;
                for (int i = 96; i <= 159; ++i)
                    if (bothOff[i] != on[i]) ++bad;
                for (int i = 0; i < 96; ++i)
                    if (darkOff[i] < on[i]) ++bad;
                for (int i = 160; i < 256; ++i)
                    if (lightOff[i] > on[i]) ++bad;

                const auto midUp = algo::midtoneLut(64);
                const auto midDn = algo::midtoneLut(-64);
                if (midUp[0] != 0 || midUp[255] != 255) ++bad;
                if (midDn[0] != 0 || midDn[255] != 255) ++bad;
                if (!(midUp[128] > 128) || !(midDn[128] < 128)) ++bad;

                // 色彩平衡：就是单通道加减（out = clamp(in + v)）
                {
                    const auto plus = algo::colorBalanceLut(50);
                    const auto minus = algo::colorBalanceLut(-50);
                    for (int i = 0; i < 256; ++i) {
                        if (plus[i] != uchar(qMin(255, i + 50))) ++bad;
                        if (minus[i] != uchar(qMax(0, i - 50))) ++bad;
                    }
                }

// 恒等路径必须别名返回（return src）—— 上层靠它把全 0 参数的代价压成 0；换成全表扫会静默变慢，而像素一模一样、门禁看不出来。
                QImage probeImg(8, 8, QImage::Format_ARGB32);
                probeImg.fill(qRgba(10, 20, 30, 255));
                if (algo::adjustMidtone(probeImg, 0).constBits() != probeImg.constBits()) ++bad;
                if (algo::adjustColorBalance(probeImg, 0, 0, 0).constBits()
                    != probeImg.constBits())
                    ++bad;
                if (algo::adjustBrightnessContrast(probeImg, 0, 0).constBits()
                    != probeImg.constBits())
                    ++bad;

                // 透明像素不被染色（换底后保护纯色背景）—— LUT 类操作的核心不变量
                QImage cut(4, 4, QImage::Format_ARGB32);
                cut.fill(qRgba(200, 100, 50, 0));
                const QImage a1 = algo::adjustMidtone(cut, 64);
                const QImage a2 = algo::adjustColorBalance(cut, 30, -20, 10);
                const QImage a3 = algo::adjustBrightnessContrast(cut, 40, 40, false, false);
                if (qAlpha(a1.pixel(1, 1)) != 0 || qRed(a1.pixel(1, 1)) != 200) ++bad;
                if (qAlpha(a2.pixel(1, 1)) != 0 || qRed(a2.pixel(1, 1)) != 200) ++bad;
                if (qAlpha(a3.pixel(1, 1)) != 0 || qRed(a3.pixel(1, 1)) != 200) ++bad;

                out << "  图像增强曲线：恒等/单调/夹取/暗亮部管辖/透明保护，异常 " << bad
                    << (bad == 0 ? "  ✓" : "  ✗") << "\n";
            }
        }

        const int sw = 600, sh = 800;
        QImage person(sw, sh, QImage::Format_RGB32);
        person.fill(qRgb(70, 140, 215));
        {
            QPainter pp(&person);
            pp.setPen(Qt::NoPen);
            pp.setBrush(QColor(224, 172, 140));
            pp.drawEllipse(QPoint(sw / 2, 300), 110, 140);
            pp.drawRect(QRect(sw / 2 - 170, 430, 340, 370));
            pp.end();
        }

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

            const IdSpec *specOne = specById(QStringLiteral("oneInch"));
            const QSize outPxOne = specPixelSize(*specOne);
            const QRectF est = estimateHeadCrop(person, outPxOne, specFacePx(*specOne),
                                                specHeadPx(*specOne));
            if (est.isEmpty()) {
                out << "  智能裁剪：未定位到头部（返回空框）\n";
            } else {
                const double dx = std::abs(est.center().x() - sw / 2.0) / sw;
                const double ratio = est.width() / est.height();
                const double wantRatio = double(outPxOne.width()) / outPxOne.height();
                out << "  智能裁剪：框 " << est.width() << "x" << est.height()
                    << " 中心偏移 " << dx * 100 << "%，宽高比 " << ratio
                    << (dx < 0.15 && std::abs(ratio - wantRatio) < 0.02 ? "  ✓" : "  ⚠")
                    << "\n";
            }

// ⚠️ 旧百分比模型只保证宽高比与位置，脸宽对不对它不管（用包围盒宽度还会被肩宽带偏，见 IdMatting.cpp）。
            if (!est.isEmpty()) {
                const double magOut = outPxOne.height() / est.height();
                const double impliedFace = 220.0 * magOut;
                const double wantFace = specFacePx(*specOne);
                out << "  绝对量不变量：隐含脸宽 " << impliedFace << " px（规格 " << wantFace
                    << "）" << (std::abs(impliedFace - wantFace) <= 3.0 ? "  ✓" : "  ✗")
                    << "\n";
            }

            SheetParams sp;
            sp.paper = SheetPaper::Photo6in;
            sp.landscape = true;
            sp.cols = 4;
            sp.rows = 2;
            sp.gapXMm = 2;
            sp.gapYMm = 2;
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

            {
                QImage withHair(sw, sh, QImage::Format_RGB32);
                withHair.fill(qRgb(70, 140, 215));
                QPainter pp(&withHair);
                pp.setPen(Qt::NoPen);
                pp.setBrush(QColor(52, 40, 36));
                pp.drawEllipse(QPoint(sw / 2, 250), 150, 130);
                pp.setBrush(QColor(224, 172, 140));
                pp.drawEllipse(QPoint(sw / 2, 330), 110, 130);
                pp.drawRect(QRect(sw / 2 - 170, 460, 340, 340));
                pp.end();
                const QRectF estH = estimateHeadCrop(withHair, outPxOne, specFacePx(*specOne),
                                                     specHeadPx(*specOne));
                const bool ok = !estH.isEmpty() && estH.top() < 330 - 130;
                out << "  头发感知：裁剪框顶 " << (estH.isEmpty() ? -1.0 : estH.top())
                    << "（发际线 200，应低于它）" << (ok ? "  ✓" : "  ⚠") << "\n";
            }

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

            {
                SheetParams autoP;
                autoP.paper = SheetPaper::Photo6in;
                autoP.landscape = true;
                autoP.gapXMm = 2;
                autoP.gapYMm = 2;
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

            {
                const int samples[][3] = {{240, 197, 172}, {205, 158, 130}, {128, 128, 128}};
                int maxErr = 0;
                for (const auto &s : samples) {
                    const QRgb back = labToRgb(rgbToLab(s[0], s[1], s[2]));
                    maxErr = std::max({maxErr, std::abs(qRed(back) - s[0]),
                                       std::abs(qGreen(back) - s[1]),
                                       std::abs(qBlue(back) - s[2])});
                }
                out << "  肤色 Lab 往返：" << (maxErr <= 1 ? "✓" : "✗")
                    << "（最大误差 " << maxErr << "）\n";

                SkinParams tgt;
                tgt.r = 250;
                tgt.g = 210;
                tgt.b = 190;
                const QImage person32 = person.convertToFormat(QImage::Format_ARGB32);
                const QImage id = applySkinCorrect(person32, tgt, QPolygonF());
                out << "  肤色无区域恒等："
                    << (id.constBits() == person32.constBits() ? "✓" : "✗") << "\n";

                {
                    QPolygonF reg;
                    reg << QPointF(250, 250) << QPointF(350, 250) << QPointF(350, 350)
                        << QPointF(250, 350);
                    const QImage fixed = applySkinCorrect(person32, tgt, reg);
                    const RegionMean rm = measureRegionMean(fixed, {reg});
                    const bool near = rm.ok && std::abs(int(rm.r) - tgt.r) <= 12
                                      && std::abs(int(rm.g) - tgt.g) <= 12
                                      && std::abs(int(rm.b) - tgt.b) <= 12;
                    out << "  肤色校正落到目标：" << (near ? "✓" : "✗") << "（重测 " << int(rm.r)
                        << "," << int(rm.g) << "," << int(rm.b) << " 目标 " << tgt.r << ","
                        << tgt.g << "," << tgt.b << "）\n";
                }

                // regions 空 = 用户没圈过 ⇒ 流水线必须与接入前逐字节一致
                IdPhotoParams ipSkin = ip;
                const QImage withoutSkin = runIdPipeline(person, ipSkin);
                ipSkin.skinTarget = tgt;
                const QImage stillWithout = runIdPipeline(person, ipSkin);
                out << "  区域空跳过：" << (withoutSkin == stillWithout ? "✓" : "✗") << "\n";
            }

            {
                QImage det(64, 64, QImage::Format_ARGB32);
                det.fill(qRgb(205, 158, 130));
                det.setPixel(32, 32, qRgb(250, 238, 220));
                const int luma0 = (299 * qRed(det.pixel(32, 32)) + 587 * qGreen(det.pixel(32, 32))
                                   + 114 * qBlue(det.pixel(32, 32))) / 1000;
                const QImage noHot = removeHighlight(det, 100);
                const QRgb hot = noHot.pixel(32, 32);
                const int luma1 = (299 * qRed(hot) + 587 * qGreen(hot) + 114 * qBlue(hot)) / 1000;
                out << "  高光力度0恒等："
                    << (removeHighlight(det, 0).constBits() == det.constBits() ? "✓" : "✗") << "\n";
                out << "  高光被压暗：" << (luma1 < luma0 ? "✓" : "✗")
                    << "（" << luma0 << " → " << luma1 << "）\n";

                det.setPixel(32, 32, qRgb(90, 60, 45));
                algo::StainSpot sp;
                sp.pos = QPointF(32, 32);
                sp.radius = 5;
                const QImage noStain = removeStain(det, {sp});
                const auto skinDist = [](QRgb c) {
                    return std::abs(qRed(c) - 205) + std::abs(qGreen(c) - 158)
                           + std::abs(qBlue(c) - 130);
                };
                out << "  斑点空列表恒等："
                    << (removeStain(det, {}).constBits() == det.constBits() ? "✓" : "✗") << "\n";
                out << "  斑点回填拉近肤色：" << (skinDist(noStain.pixel(32, 32)) < skinDist(det.pixel(32, 32)) ? "✓" : "✗")
                    << "\n";

                QImage alphaPx(16, 16, QImage::Format_ARGB32);
                alphaPx.fill(qRgba(200, 160, 140, 77));
                algo::EraserStroke st;
                st.pos = QPointF(8, 8);
                st.radius = 3;
                st.color = qRgb(0, 0, 255);
                const QRgb painted = eraserPaint(alphaPx, {st}).pixel(8, 8);
                out << "  橡皮空笔画恒等："
                    << (eraserPaint(alphaPx, {}).constBits() == alphaPx.constBits() ? "✓" : "✗") << "\n";
                out << "  橡皮保 alpha：" << (qAlpha(painted) == 77 ? "✓" : "✗") << "\n";
            }

// 补底 / 白补底版几何（自动倾斜矫正专用：原版实测补底恒纯白）。
            {
                QImage rot(64, 48, QImage::Format_ARGB32);
                rot.fill(qRgb(10, 230, 40));
                rot.setPixel(0, 0, qRgb(255, 0, 0));
                const QImage rr = algo::rotateRight(rot);
                out << "  右旋90°尺寸互换：" << (rr.size() == QSize(48, 64) ? "✓" : "✗") << "\n";
                out << "  右旋角点映射："
                    << (rr.pixel(rr.width() - 1, 0) == qRgb(255, 0, 0) ? "✓" : "✗") << "\n";
                out << "  右旋∘左旋恒等："
                    << (algo::rotateLeft(rr) == rot ? "✓" : "✗") << "\n";

                out << "  任意角0°别名："
                    << (algo::rotateArbitrary(rot, 0.0).constBits() == rot.constBits() ? "✓"
                                                                                       : "✗")
                    << "\n";
                const QImage a45 = algo::rotateArbitrary(rot, 45.0);
                out << "  任意角出界补源角色："
                    << (a45.pixel(0, 0) == rot.pixel(0, 0) ? "✓" : "✗") << "\n";

                // 白补底版（自动倾斜矫正走它，原版实测补底 = 纯白、与源角色无关）：
                const QImage wf = algo::rotateArbitrary(rot, 30.0, qRgb(255, 255, 255));
                out << "  白补底角点纯白："
                    << (wf.pixel(0, 0) == qRgb(255, 255, 255) ? "✓" : "✗") << "\n";
                out << "  白补底 bbox 扩大："
                    << (wf.width() > rot.width() && wf.height() > rot.height() ? "✓" : "✗")
                    << "\n";
                out << "  白补底中心保源色："
                    << (wf.pixel(wf.width() / 2, wf.height() / 2) == qRgb(10, 230, 40) ? "✓"
                                                                                      : "✗")
                    << "\n";
            }

            {
                QImage cell(40, 60, QImage::Format_RGB32);
                cell.fill(qRgb(0, 128, 255));   // 纯蓝成品照（像素探针靠它）
                SheetParams bp;
                bp.paper = SheetPaper::Photo6in;
                bp.landscape = true;
                bp.cols = 3;
                bp.rows = 2;
                bp.cutLines = false;
                bp.caption.clear();
                bp.centered = false;   // 非居中 + 0 边距 ⇒ 网格贴原点，探针坐标可直接算
                bp.originXMm = 0;
                bp.originYMm = 0;
                const QRgb blue = qRgb(0, 128, 255);
                const QRgb white = qRgb(255, 255, 255);
                const int gap5 = qRound(5 * 300 / 25.4);

                bp.gapXMm = 5;
                bp.gapYMm = 0;
                const QImage gx = layoutSheet(cell, bp, 300);
                bp.gapXMm = 0;
                bp.gapYMm = 5;
                const QImage gy = layoutSheet(cell, bp, 300);
                out << "  横距只推第二列："
                    << (gx.pixel(40 + gap5 + 5, 10) == blue
                        && gx.pixel(40 + 5, 10) == white ? "✓" : "✗") << "\n";
                out << "  纵距只推第二行："
                    << (gy.pixel(10, 60 + gap5 + 5) == blue
                        && gy.pixel(10, 60 + 5) == white ? "✓" : "✗") << "\n";

                bp.gapXMm = 0;
                bp.gapYMm = 0;
                bp.centered = false;
                bp.originXMm = 10;
                bp.originYMm = 10;
                const QImage org = layoutSheet(cell, bp, 300);
                const int orgPx = qRound(10 * 300 / 25.4);
                out << "  起始坐标：左上留白 "
                    << (org.pixel(4, 4) == white && org.pixel(orgPx + 4, orgPx + 4) == blue
                        ? "✓" : "✗") << "\n";
                bp.centered = true;
                const QImage ctr = layoutSheet(cell, bp, 300);
                const int x0 = (ctr.width() - 3 * 40) / 2;
                const int y0 = (ctr.height() - 2 * 60) / 2;
                out << "  居中：版心外留白、版心内有照 "
                    << (ctr.pixel(4, 4) == white && ctr.pixel(x0 + 4, y0 + 4) == blue
                        ? "✓" : "✗") << "\n";

// Code39 宽度公式 u×(16n−1)，n = 规范化后的正文（两端补 * 起止符）：“ABC”→n=5；“a1!”→小写转大写、'!' 剔除 → n=4。
                out << "  条码宽度公式："
                    << (code39Size(QStringLiteral("ABC"), 1, 20) == QSize(16 * 5 - 1, 20)
                        && code39Size(QStringLiteral("a1!"), 2, 10)
                               == QSize(2 * (16 * 4 - 1), 10)
                        ? "✓" : "✗") << "\n";

                // 空白底版：照片与号码都不画（纸面留白），版面尺寸不变
                const QImage plate = layoutSheet(cell, bp, 300, /*blankPlate=*/true);
                out << "  空白底版：格内留白、尺寸不变 "
                    << (plate.size() == ctr.size() && plate.pixel(x0 + 4, y0 + 4) == white
                        && ctr.pixel(x0 + 4, y0 + 4) == blue ? "✓" : "✗") << "\n";

                SheetParams cp;
                cp.paper = SheetPaper::Custom;
                cp.customMM = QSizeF(40, 60);
                cp.landscape = false;
                out << "  自定义纸毫米换算："
                    << (paperSizePx(cp, 300) == QSize(472, 709) ? "✓" : "✗");
                cp.landscape = true;
                out << " / 横放互换 "
                    << (paperSizePx(cp, 300) == QSize(709, 472) ? "✓" : "✗") << "\n";
            }

            {
                out << "  sizeLimitKb 解析："
                    << (algo::sizeLimitKb(QStringLiteral("200KB以下")) == 200
                            && algo::sizeLimitKb(QStringLiteral("20KB到100KB")) == 100
                            && algo::sizeLimitKb(QStringLiteral("无要求")) == 0
                            && algo::sizeLimitKb(QString()) == 0
                            && algo::sizeLimitKb(QStringLiteral("5kb到50KB")) == 50
                        ? "✓"
                        : "✗")
                    << "\n";
                QImage noisy(400, 500, QImage::Format_ARGB32);
                for (int y = 0; y < noisy.height(); ++y)
                    for (int x = 0; x < noisy.width(); ++x)
                        noisy.setPixel(x, y, qRgb((x * 37 + y * 53) & 255, (x ^ y) & 255,
                                                  (x * 7 + y * 11) & 255));
                const int qNone = algo::encodeQualityForLimit(noisy, 0);
                const int q10 = algo::encodeQualityForLimit(noisy, 10);
                const int q50 = algo::encodeQualityForLimit(noisy, 50);
                out << "  二分降质：无上限→100 "
                    << (qNone == 100 ? "✓" : "✗");
                out << " / 10KB 档在 1..99 "
                    << (q10 >= 1 && q10 < 100 ? "✓" : "✗");
                out << " / 单调（50K≥10K）"
                    << (q50 >= q10 ? "✓" : "✗");
                out << " / 1KB 天花板 q=1 "
                    << (algo::encodeQualityForLimit(noisy, 1) == 1 ? "✓" : "✗") << "\n";
            }
            {
                using namespace algo;
                const QString croot = appconfig::dataDir() + QStringLiteral("/idphoto");
                const ClothImage c = loadClothFile(clothFilePath(croot, 0, 0, 1));
                out << "  .cloth 装载（man/ZY/01）：" << (c.valid() ? "✓" : "✗") << "（"
                    << c.rgb.width() << "x" << c.rgb.height() << " W1=" << c.w1 << " W2=" << c.w2
                    << " W3=" << c.w3 << "）\n";
                if (!c.valid()) {
                    out << "  （data/idphoto/cloth 缺失，跳过服装用例）\n";
                } else {
                    const uchar *row0 = c.mask.constScanLine(0);
                    bool cleared = true;
                    for (int x = 0; x < 6; ++x)
                        if (row0[x] != 0)
                            cleared = false;
                    out << "  水印 alpha 已清零：" << (cleared ? "✓" : "✗") << "\n";

                    // 放置：mouthW == 颈口宽 ⇒ ratio=100 ⇒ destW/H 即原尺寸，destX/Y 由中心对齐
                    const int notchW = c.w2 - c.w1 + 1;
                    const int notchCx = (c.w1 + c.w2) / 2;
                    const ClothPlacement pl = clothPlacement(c, 200, 250, notchW);
                    out << "  ratio=100 时 destW/H=原尺寸且 destX=neckX-notchCx："
                        << (pl.destW == c.rgb.width() && pl.destH == c.rgb.height()
                                    && pl.destX == 200 - notchCx && pl.destY == 250 - c.w3
                                ? "✓"
                                : "✗")
                        << "\n";
                    const ClothPlacement dbl = clothPlacement(c, 300, 400, notchW * 2);
                    out << "  ratio 翻倍则 destW/H 翻倍且位移按中心缩放："
                        << (dbl.destW == c.rgb.width() * 2 && dbl.destH == c.rgb.height() * 2
                                    && dbl.destX == 300 - notchCx * 2 && dbl.destY == 400 - c.w3 * 2
                                ? "✓"
                                : "✗")
                        << "\n";
// 合成：非法 cloth ⇒ 原样返回；合法 ⇒ 尺寸不变、可复现、真改到像素（落点要压在画布上，否则 clipH 为负、一次都不进循环 = 没测）。
                    const QImage base = [] {
                        QImage b(120, 160, QImage::Format_ARGB32);
                        b.fill(qRgb(200, 180, 160));
                        return b;
                    }();
                    const int mw = std::max(1, notchW / 2);
                    const QImage r1 = applyCloth(base, c, 60, 80, mw);
                    const QImage r2 = applyCloth(base, c, 60, 80, mw);
                    int diff = 0;
                    for (int y = 0; y < base.height(); ++y) {
                        const QRgb *pa = reinterpret_cast<const QRgb *>(base.constScanLine(y));
                        const QRgb *pb = reinterpret_cast<const QRgb *>(r1.constScanLine(y));
                        for (int x = 0; x < base.width(); ++x)
                            if (pa[x] != pb[x])
                                ++diff;
                    }
                    out << "  非法 cloth 不改像素："
                        << (compositeCloth(base, ClothImage(), pl) == base ? "✓" : "✗")
                        << " / 合成尺寸不变且可复现："
                        << (r1.size() == base.size() && r1 == r2 ? "✓" : "✗") << " / 真改到像素："
                        << (diff > 0 ? "✓" : "✗") << "（改动 " << diff << " px）\n";
                    ClothFit f{5, 5, 5};
                    nudgeCloth(f, ClothNudge::ZoomOut);
                    nudgeCloth(f, ClothNudge::Up);
                    nudgeCloth(f, ClothNudge::Left);
                    ClothFit g{200, 250, 120};
                    nudgeCloth(g, ClothNudge::ZoomIn);
                    nudgeCloth(g, ClothNudge::Down);
                    nudgeCloth(g, ClothNudge::Right);
                    out << "  微调负向下限 10："
                        << (f.mouthW == 10 && f.neckY == 10 && f.neckX == 10 ? "✓" : "✗")
                        << " / 微调正向 +2,+2,+1："
                        << (g.mouthW == 122 && g.neckY == 252 && g.neckX == 201 ? "✓" : "✗")
                        << "\n";
                }
            }
// ⚠️ src/ui/UndoStack.cpp 是唯一编进 coretest 的 ui 层文件（只依赖 QtCore/QtGui，无 QWidget）—— 见 CMakeLists 里 coretest 那行的说明。
            {
                const auto snap = [](int tag) {
                    ui::PageSnapshot s;
                    s.image = QImage(8, 8, QImage::Format_ARGB32);
                    s.image.fill(qRgb(tag, tag, tag));
                    s.crop = QRectF(0, 0, tag, tag);
                    s.label = QStringLiteral("s%1").arg(tag);
                    return s;
                };
                ui::UndoStack st;
                const bool emptyOk = st.count() == 0 && st.index() == -1 && !st.canUndo()
                                     && !st.canRedo();
                const bool boundsOk = st.undo() == nullptr && st.index() == -1
                                      && st.redo() == nullptr && st.index() == -1;
                st.push(snap(1));
                st.push(snap(2));
                st.push(snap(3));
                const bool topOk = st.count() == 3 && st.index() == 2 && st.canUndo()
                                   && !st.canRedo();
                const bool sameOk = !st.push(snap(3)) && st.count() == 3;
                // 回退一步后推新步 ⇒ 尾巴被截断
                st.undo();
                const bool redoAlive = st.canRedo() && st.count() == 3;
                st.push(snap(9));
                const bool truncOk = st.count() == 3 && st.index() == 2 && !st.canRedo()
                                     && st.labelAt(2) == QStringLiteral("s9");
                ui::UndoStack s2;
                s2.push(snap(1));
                s2.push(snap(2));
                s2.push(snap(3));
                s2.undo();
                const bool sameNoTrunc = !s2.push(snap(2)) && s2.count() == 3 && s2.canRedo();
                ui::UndoStack s3;
                for (int i = 0; i < 5; ++i)
                    s3.push(snap(i), 600);
                const bool budgetOk = s3.count() == 2 && s3.index() == 1
                                      && s3.labelAt(0) == QStringLiteral("s3");
                out << "  空栈游标 -1 且越界取步不动游标：" << (emptyOk && boundsOk ? "✓" : "✗")
                    << " / 三推后停在栈顶：" << (topOk ? "✓" : "✗")
                    << " / 同状态不占位：" << (sameOk ? "✓" : "✗")
                    << " / 回退后推新步截断 redo：" << (redoAlive && truncOk ? "✓" : "✗")
                    << " / 同状态不截尾：" << (sameNoTrunc ? "✓" : "✗")
                    << " / 预算丢最旧留 ≥2：" << (budgetOk ? "✓" : "✗")
                    << "（kMinKeep=" << ui::UndoStack::kMinKeep << "）\n";
            }
            out << "\n";
        }

        {
            QImage bw(32, 16, QImage::Format_ARGB32);
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 32; ++x)
                    bw.setPixel(x, y, x < 16 ? qRgb(205, 158, 130) : qRgb(60, 90, 140));
            const QImage gray = algo::toGrayscale(bw);
            const auto notGray = [](const QImage &img) {
                int bad = 0;
                for (int y = 0; y < img.height(); ++y)
                    for (int x = 0; x < img.width(); ++x) {
                        const QRgb p = img.pixel(x, y);
                        if (qRed(p) != qGreen(p) || qGreen(p) != qBlue(p))
                            ++bad;
                    }
                return bad;
            };
            out << "  转黑白全灰度：" << (notGray(gray) == 0 ? "✓" : "✗")
                << "（非灰度像素 " << notGray(gray) << "）\n";
            const int expect = qGray(qRgb(205, 158, 130));
            const int avg = (205 + 158 + 130) / 3;
            out << "  灰度值加权（肤色 205,158,130 → " << expect
                << "，非简单平均 " << avg << "）："
                << (qRed(gray.pixel(0, 0)) == expect && expect != avg ? "✓" : "✗") << "\n";
            out << "  allGray 恒等别名："
                << (algo::toGrayscale(gray).constBits() == gray.constBits() ? "✓" : "✗") << "\n";
            out << "  尺寸不变：" << (gray.size() == bw.size() ? "✓" : "✗") << "\n";
            out << "\n";
        }
    }

    // 引擎就绪才跑（模型目录缺失时跳过，不阻塞其它模块的回归）
    {
        out << "=== 图像超分与增强\n";
        using namespace superres;
        using namespace infer;

        {
            std::vector<std::array<double, 2>> src = {{0, 0}, {100, 0}, {100, 50}};
            std::vector<std::array<double, 2>> dst(3);
            const double ang = 10.0 * 3.14159265358979 / 180.0;
            Affine m;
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

        {
            // 本地抠图模型（用户自下载，key = "u:<文件名>"）：文件名白名单分类 +
            // rembg/ 目录扫描 + key→(文件,口径) 解析。纯逻辑，不依赖真模型文件。
            MattingKind k;
            const bool whitelist =
                mattingKindForFile(QStringLiteral("u2net_test.onnx"), k) && k == MattingKind::U2Net
                && mattingKindForFile(QStringLiteral("silueta-x.onnx"), k) && k == MattingKind::U2Net
                && mattingKindForFile(QStringLiteral("my_isnet-anime.onnx"), k) && k == MattingKind::IsnetAnime
                && mattingKindForFile(QStringLiteral("isnet-general-x.onnx"), k) && k == MattingKind::IsnetGeneral
                && mattingKindForFile(QStringLiteral("BiRefNet-DIS.onnx"), k) && k == MattingKind::BiRefNet
                && mattingKindForFile(QStringLiteral("bria-rmbg-2.0_fp16.onnx"), k) && k == MattingKind::Rmbg2
                && mattingKindForFile(QStringLiteral("birefnet-toonout-fp16.onnx"), k) && k == MattingKind::Toonout
                && mattingKindForFile(QStringLiteral("modnet_photographic_portrait_matting.onnx"), k)
                && k == MattingKind::Modnet
                && mattingModelByKey(QStringLiteral("modnet")).kind == MattingKind::Modnet
                && mattingModelByKey(QStringLiteral("modnet")).file
                       == QStringLiteral("modnet_photographic_portrait_matting.onnx")
                && mattingModelByKey(QStringLiteral("birefnet-toonout")).kind == MattingKind::Toonout
                && mattingModelByKey(QStringLiteral("birefnet-toonout")).file == QStringLiteral("birefnet-toonout-fp16.onnx")
                && mattingModelByKey(QStringLiteral("birefnet-lite-matting")).kind == MattingKind::BiRefNet
                && mattingModelByKey(QStringLiteral("birefnet-lite-matting")).file == QStringLiteral("birefnet-lite-matting-fp16.onnx")
                && mattingKindForFile(QStringLiteral("birefnet-lite-matting-fp16.onnx"), k)
                && k == MattingKind::BiRefNet
                && mattingModelByKey(QStringLiteral("ben2")).kind == MattingKind::Ben2
                && mattingModelByKey(QStringLiteral("ben2")).file == QStringLiteral("BEN2_Base.onnx")
                && mattingKindForFile(QStringLiteral("BEN2_Base.onnx"), k) && k == MattingKind::Ben2
                && mattingModelByKey(QStringLiteral("rmbg2")).key == QStringLiteral("rmbg2-fp16")
                && mattingModelByKey(QStringLiteral("rmbg2-fp16")).kind == MattingKind::Rmbg2
                && mattingModelByKey(QStringLiteral("rmbg2-fp16")).file == QStringLiteral("bria-rmbg-2.0_fp16.onnx");
            const bool rejectsUnknown =
                !mattingKindForFile(QStringLiteral("foo.onnx"), k)
                && !mattingKindForFile(QStringLiteral("rmbg.onnx"), k);
            out << "  抠图文件名白名单分类：" << (whitelist ? "✓" : "✗")
                << "；未知名拒绝（严格白名单）：" << (rejectsUnknown ? "✓" : "✗") << "\n";

            const QString tmpRoot = QDir::tempPath() + QStringLiteral("/imtool_coretest_rembg");
            QDir(tmpRoot).removeRecursively();
            QDir().mkpath(tmpRoot + QStringLiteral("/rembg"));
            for (const QString &f : {QStringLiteral("u2net_test.onnx"), QStringLiteral("foo.onnx"),
                                     QStringLiteral("isnet-anime.onnx"),
                                     QStringLiteral("isnet-general-use.onnx")}) {
                QFile f2(tmpRoot + QStringLiteral("/rembg/") + f);
                if (f2.open(QIODevice::WriteOnly))
                    f2.write("dummy", 5);
            }
            const auto extras = scanExtraMattingModels(tmpRoot);
            const bool scanOk = extras.size() == 1 && extras.first().key == QStringLiteral("u:u2net_test.onnx")
                             && extras.first().file == QStringLiteral("u2net_test.onnx")
                             && extras.first().kind == MattingKind::U2Net;
            out << "  rembg/ 本地模型扫描（静态表排除 + 白名单丢弃 foo）：" << (scanOk ? "✓" : "✗") << "\n";

            const MattingModelSpec byKey = mattingModelByKey(QStringLiteral("u:u2net_test.onnx"));
            const bool keyOk = byKey.file == QStringLiteral("u2net_test.onnx")
                            && byKey.kind == MattingKind::U2Net
                            && mattingModelByKey(QStringLiteral("u:foo.onnx")).key == QStringLiteral("anime");
            EngineEnv tmpEnv;
            tmpEnv.modelsRoot = tmpRoot;
            const bool pathOk = mattingFileFor(tmpEnv, QStringLiteral("u:u2net_test.onnx"))
                                == tmpRoot + QStringLiteral("/rembg/u2net_test.onnx");
            out << "  \"u:\" key 解析（含未知回落 anime / 文件路径拼接）：" << (keyOk && pathOk ? "✓" : "✗") << "\n";
            QDir(tmpRoot).removeRecursively();
        }

        // 模型根：沿用产品的候选目录（defaultModelRoots），取第一个存在的；都不在就跳过推理用例。
        QString modelsRoot;
        for (const QString &r : defaultModelRoots()) {
            if (QFileInfo::exists(r)) {
                modelsRoot = r;
                break;
            }
        }
        const EngineEnv env = detectEngine(modelsRoot);
        if (!env.ready()) {
            out << "  （跳过推理用例：模型未就绪）\n\n";
        } else {
            OnnxSession::loadRuntime(QCoreApplication::applicationDirPath());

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

            {
                QImage src(120, 90, QImage::Format_RGB888);
                src.fill(Qt::white);
                for (int y = 30; y < 60; ++y)
                    for (int x = 30; x < 90; ++x)
                        src.setPixel(x, y, qRgb(30, 30, 30));
                QString err;
                QImage out2;
                Progress noCancel;
                const bool ok = removeBackground(env.modelsRoot + QStringLiteral("/rembg/u2netp.onnx"),
                                                 MattingKind::U2Net, src, out2, 127, "cpu", err,
                                                 noCancel);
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

            for (const QString &key : {QStringLiteral("modnet")}) {
                const QString path = mattingFileFor(env, key);
                if (!QFileInfo::exists(path)) {
                    out << "  （跳过 MODNet 推理：" << key << " 模型缺失）\n";
                    continue;
                }
                QImage src(96, 128, QImage::Format_RGB888);
                src.fill(Qt::white);
                for (int y = 24; y < 104; ++y)
                    for (int x = 24; x < 72; ++x)
                        src.setPixel(x, y, qRgb(40, 80, 120));
                QString err;
                QImage out4;
                Progress noCancel;
                const bool ok = removeBackground(path, MattingKind::Modnet, src, out4,
                                                 0, "cpu", err, noCancel);
                QSet<int> levels;
                int corner = 255;
                if (ok && out4.format() == QImage::Format_ARGB32) {
                    for (int y = 0; y < out4.height(); ++y) {
                        const QRgb *line = reinterpret_cast<const QRgb *>(out4.constScanLine(y));
                        for (int x = 0; x < out4.width(); ++x)
                            levels.insert(qAlpha(line[x]));
                    }
                    corner = qAlpha(out4.pixel(0, 0));
                }
                out << "  MODNet " << key << "（软 alpha + 保尺寸）："
                    << (ok && out4.size() == src.size() && levels.size() > 2 && corner == 0
                            ? "✓" : "✗")
                    << "（" << levels.size() << " 档 / 四角 " << corner << "）\n";
            }

            {
                const QString facePath = QDir(QCoreApplication::applicationDirPath())
                                             .absoluteFilePath(QStringLiteral("../docs/superres/testdata/face_test.jpg"));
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

    {
        out << "=== 图像编辑（抹除 / 变换 / 滤镜）\n";

// 造一张有结构的测试图：左半非周期随机纹理（给纹理修补），右半水平渐变（给平滑填充）。
// 左半也不能用周期条纹（块宽 = 纹理周期时块匹配退化，「相位对齐」与「错开一条」无法区分），必须非周期随机纹理。
        const int W = 320, H = 240;
        QImage src(W, H, QImage::Format_ARGB32);
// 固定种子的简易价值噪声：16px 一格随机基色 + 格内 4px 子格微扰，保证非周期、可复现、有高低频结构供块匹配。
        {
            std::mt19937 noiseRng(0xC0FFEEu);
            constexpr int kCell = 16;
            const int cw = (W / 2) / kCell + 2, ch = H / kCell + 2;
            std::vector<QColor> cells(size_t(cw) * ch);
            for (QColor &c : cells) {
                const int r = int(noiseRng() % 180) + 40;
                const int g = int(noiseRng() % 180) + 40;
                const int b = int(noiseRng() % 180) + 40;
                c = QColor(r, g, b);
            }
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) {
                    if (x >= W / 2) {
                        const int g = 40 + (x - W / 2) * 200 / (W / 2);
                        src.setPixelColor(x, y, QColor(200, g, 90));
                        continue;
                    }
                    const int cx = x / kCell, cy = y / kCell;
                    QColor c = cells[size_t(cy) * cw + cx];
                    const int sub = ((x / 4) % 2 ? 1 : 0) + ((y / 4) % 2 ? 2 : 0);
                    const int jit = (sub - 1) * 12;
                    c = QColor(qBound(0, c.red() + jit, 255), qBound(0, c.green() + jit, 255),
                               qBound(0, c.blue() + jit, 255));
                    src.setPixelColor(x, y, c);
                }
            }
        }

        const QRect blockA(210, 90, 60, 60);
        const QRect blockB(40, 90, 64, 64);
        for (const QRect &b : {blockA, blockB})
            for (int y = b.top(); y <= b.bottom(); ++y)
                for (int x = b.left(); x <= b.right(); ++x)
                    src.setPixelColor(x, y, Qt::white);

        QImage mask = algo::makeMask(QSize(W, H));
        algo::maskFillRect(mask, blockA);
        algo::maskFillRect(mask, blockB);
        out << "  掩码：空=" << (algo::maskIsEmpty(mask) ? "是" : "否")
            << "（应「否」）；方块A(渐变) " << blockA.width() << "x" << blockA.height()
            << "，方块B(纹理) " << blockB.width() << "x" << blockB.height() << "\n";

        // 逐用例打量。之所以每个用例单独判据，是因为「可复原性」取决于空洞周围有没有
        struct Case {
            const char *name;
            QRect block;
            bool smoothFriendly;
        };
        const Case cases[] = {
            {"渐变区", blockA, true},
            {"纹理区", blockB, false},
        };

        struct ModeDef { algo::RemoveMode m; const char *name; };
        // ⚠️ 加模式要在这里同步加一行（否则新档位拿不到回归覆盖）。
        // ⚠️ 例外：AiLama/AiMigan（AI 模型修补）**故意不进**本表——它们依赖
        //    models/inpaint/ 的模型文件，无模型环境会让 coretest 误红；覆盖在 samplebench + 人工目检。
        const ModeDef modeDefs[] = {
            {algo::RemoveMode::Smooth, "平滑填充"},
            {algo::RemoveMode::Edge, "边缘填充"},
            {algo::RemoveMode::Texture, "纹理修补"},
            {algo::RemoveMode::Sample, "取样修补"},
            {algo::RemoveMode::Texture2, "纹理修补(2)"},
        };

        for (const Case &cs : cases) {
// 两种区域用两套判据（「正确答案」本身不同）：渐变区真值可预测 → 逐像素判据，填充色与同列参考色的曼哈顿差在容差内；
// 纹理区真值逐像素不可预测（拿色差判谁都无法通过）→ 只验统计特性：不残留纯白、洞内均值接近周围、高频能量 ≥ 平滑填充 × 系数（区分「铺进纹理」vs「抹成糊」）。
            const bool smoothCase = cs.smoothFriendly;
            const QPoint probe = cs.block.center();
            const QColor ref(src.pixel(probe.x(), cs.block.top() - 4));

            double refMean = 0;
            int refCnt = 0;
            for (int y = cs.block.top() - 6; y <= cs.block.bottom() + 6; ++y) {
                for (int x = cs.block.left() - 6; x <= cs.block.right() + 6; ++x) {
                    if (x < 0 || y < 0 || x >= W || y >= H)
                        continue;
                    if (cs.block.contains(x, y))
                        continue;
                    const QColor c(src.pixel(x, y));
                    refMean += (c.red() + c.green() + c.blue()) / 3.0;
                    ++refCnt;
                }
            }
            refMean = refCnt ? refMean / refCnt : 0;

            out << "  ── " << cs.name << " 空洞 x " << cs.block.left() << ".."
                << cs.block.right() << "，探测点 (" << probe.x() << "," << probe.y()
                << ")，参考邻居色 " << ref.name() << "，周边均值 "
                << int(refMean + 0.5) << "\n";

            QImage smoothRes;
            for (const ModeDef &d : modeDefs) {
                algo::RemoveOptions opt;
                opt.mode = d.m;
                QElapsedTimer t;
                t.start();
                const QImage res = algo::removeRegion(src, mask, opt);
                if (d.m == algo::RemoveMode::Smooth)
                    smoothRes = res;
                const qint64 ms = t.elapsed();
                const QColor got(res.pixel(probe));
                const bool notWhite = got.red() < 230 || got.green() < 230 || got.blue() < 230;

                double holeMean = 0;
                double holeHF = 0;
                int holeCnt = 0, hfCnt = 0;
                for (int y = cs.block.top(); y <= cs.block.bottom(); ++y) {
                    for (int x = cs.block.left(); x <= cs.block.right(); ++x) {
                        const QColor c(res.pixel(x, y));
                        holeMean += (c.red() + c.green() + c.blue()) / 3.0;
                        ++holeCnt;
                        if (x + 1 <= cs.block.right()) {
                            const QColor c2(res.pixel(x + 1, y));
                            holeHF += std::abs(c.red() - c2.red()) + std::abs(c.green() - c2.green())
                                    + std::abs(c.blue() - c2.blue());
                            ++hfCnt;
                        }
                    }
                }
                holeMean = holeCnt ? holeMean / holeCnt : 0;
                holeHF = hfCnt ? holeHF / hfCnt : 0;

                bool ok;
                QString detail;
                if (smoothCase) {
                    const int dist = qAbs(got.red() - ref.red()) + qAbs(got.green() - ref.green())
                                   + qAbs(got.blue() - ref.blue());
                    ok = notWhite && dist <= 60;
                    detail = QStringLiteral("与参考差 %1（应 ≤ 60）").arg(dist);
                } else {
                    const double meanDev = qAbs(holeMean - refMean);
                    ok = notWhite && meanDev <= 40.0 && holeHF >= 2.0;
                    detail = QStringLiteral("洞内均值 %1（与周边差 %2，应 ≤ 40）高频 %3（应 ≥ 2）")
                                 .arg(int(holeMean + 0.5))
                                 .arg(int(meanDev + 0.5))
                                 .arg(holeHF, 0, 'f', 1);
                }
                out << "    " << d.name << "：结果 " << got.name() << "  " << detail
                    << "  用时 " << ms << " ms  " << (ok ? "✓" : "✗") << "\n";

// 掩码外的像素必须一个都没动。
// ⚠️ 例外：纹理修补在洞外本来就会动一圈（原版引擎行为：合成区比洞外扩 3*粗尺度级数 px），带宽由 algo::textureOutsideBand() 给出。
                const int band = (d.m == algo::RemoveMode::Texture)
                                     ? algo::textureOutsideBand(W, H) : 0;
                const QRect bandA = blockA.adjusted(-band, -band, band, band);
                const QRect bandB = blockB.adjusted(-band, -band, band, band);
                bool outsideIntact = true;
                for (int x = 0; x < W && outsideIntact; x += 7) {
                    for (int y = 0; y < H; y += 7) {
                        if (blockA.contains(x, y) || blockB.contains(x, y))
                            continue;
                        if (bandA.contains(x, y) || bandB.contains(x, y))
                            continue;
                        if (res.pixel(x, y) != src.pixel(x, y)) { outsideIntact = false; break; }
                    }
                }
                out << "      掩码外保持不变：" << (outsideIntact ? "✓" : "✗");
                if (band > 0)
                    out << "（纹理修补允许洞外 " << band << " px 合成区）";
                out << "\n";
            }

            if (smoothCase) {
                double excess = 0;
                int reversals = 0;
                for (int y = cs.block.top(); y <= cs.block.bottom(); y += 3) {
                    int prev = -1;
                    for (int x = cs.block.left(); x <= cs.block.right(); ++x) {
                        const QColor c(smoothRes.pixel(x, y));
                        const int lum = (c.red() + c.green() + c.blue()) / 3;
                        if (prev >= 0 && lum < prev - 1) {
                            excess += (prev - lum);
                            ++reversals;
                        }
                        prev = lum;
                    }
                }
                const bool mono = (excess <= 12.0 && reversals <= 3);
                out << "      渐变单调性（无条纹/接缝）：回退 " << int(excess)
                    << " 次数 " << reversals << "（应 ≤12 且 ≤3）  "
                    << (mono ? "✓" : "✗") << "\n";
            }
        }

        // 空掩码必须原样返回（页面「没选区就不能点移除」依赖它）
        QImage emptyMask = algo::makeMask(QSize(W, H));
        const QImage same = algo::removeRegion(src, emptyMask);
        out << "  空掩码原样返回：" << (same == src ? "✓" : "✗") << "\n";

// ⚠️ 起因：90px 笔刷在 1200×800 图上涂 440×240 再点「移除」直接 SIGSEGV —— n2（洞像素数）>65539 时 0x7fff*(n2-1) 溢出 int32 变负 → idx2 负 → 越界读；小洞回...
// 判据是「能跑完」（修复前 coretest 在此直接 SIGSEGV、整个门禁崩掉），另验「洞中心不再是纯白」防「不崩但什么都没做」的假通过。
        {
            const int BW = 600, BH = 400;
            QImage big(BW, BH, QImage::Format_ARGB32);
            for (int y = 0; y < BH; ++y) {
                for (int x = 0; x < BW; ++x) {
                    big.setPixelColor(x, y, QColor((x * 7 + y * 3) % 256, (y * 11) % 256,
                                                   (x * 5) % 256));
                }
            }
            const QRect bigHole(120, 80, 300, 250);
            for (int y = bigHole.top(); y <= bigHole.bottom(); ++y)
                for (int x = bigHole.left(); x <= bigHole.right(); ++x)
                    big.setPixelColor(x, y, Qt::white);

            QImage bigMask = algo::makeMask(QSize(BW, BH));
            algo::maskFillRect(bigMask, bigHole);

            algo::RemoveOptions bigOpt;
            bigOpt.mode = algo::RemoveMode::Texture;
            bigOpt.dilate = 0;
            bigOpt.feather = 0;                           // 与离线对照同口径（硬切）
            const QImage bigRes = algo::removeRegion(big, bigMask, bigOpt);
            const QColor center = bigRes.pixelColor(bigHole.center().x(), bigHole.center().y());
            out << "  大洞 75000 px（> 65539，曾触发 int32 溢出崩溃）纹理修补跑通不崩："
                << (bigRes.size() == big.size() ? "✓" : "✗")
                << "；洞中心不再是纯白（" << center.name() << "）："
                << (center != QColor(Qt::white) ? "✓" : "✗") << "\n";
        }

        const QImage rotCw = algo::rotateQuarter(src, +1);
        const QImage rotCcw = algo::rotateQuarter(src, -1);
        out << "  顺时针：尺寸 " << rotCw.width() << "x" << rotCw.height()
            << "（应 " << H << "x" << W << "）  "
            << (rotCw.size() == QSize(H, W) ? "✓" : "✗");
        const QImage rot180 = algo::rotateQuarter(rotCw, +1);
        const QImage back = algo::rotateQuarter(rot180, +1);
        const QImage back2 = algo::rotateQuarter(back, +1);
        out << "；四次旋转回原图：" << (back2 == src ? "✓" : "✗");
        out << "；顺逆互补：" << (algo::rotateQuarter(rotCcw, +1) == src ? "✓" : "✗") << "\n";

        const QImage fh = algo::flipImage(src, true);
        const QImage fv = algo::flipImage(src, false);
        out << "  水平翻转两次回原图：" << (algo::flipImage(fh, true) == src ? "✓" : "✗")
            << "；垂直翻转两次回原图：" << (algo::flipImage(fv, false) == src ? "✓" : "✗")
            << "；水平翻转 ≠ 原图：" << (fh != src ? "✓" : "✗") << "\n";

        const QRect cropRect(50, 40, 120, 90);
        const QImage cropped = algo::cropTo(src, cropRect);
        out << "  裁剪：尺寸 " << cropped.width() << "x" << cropped.height()
            << "（应 120x90）  " << (cropped.size() == QSize(120, 90) ? "✓" : "✗");
        out << "；内容对齐：" << (cropped.pixel(0, 0) == src.pixel(50, 40) ? "✓" : "✗") << "\n";
        // 越界矩形要被夹回图内，不能崩
        const QImage clamped = algo::cropTo(src, QRect(-30, -30, 100, 100));
        out << "  越界矩形自动求交：尺寸 " << clamped.width() << "x" << clamped.height()
            << "（应 70x70）  " << (clamped.size() == QSize(70, 70) ? "✓" : "✗") << "\n";

        const auto &fl = algo::filters();
        out << "  滤镜共 " << fl.size() << " 个（应 13）\n";
        bool allFiltersOk = true;
        for (const algo::FilterInfo &fi : fl) {
            const QImage f = algo::applyFilter(src, fi.id, 100);
            if (f.size() != src.size() || f.isNull()) {
                allFiltersOk = false;
                out << "    ✗ " << fi.id << "（" << fi.name << "）尺寸/空图异常\n";
            }
        }
        out << "  全部滤镜都能输出同尺寸图：" << (allFiltersOk ? "✓" : "✗") << "\n";
        const QImage zero = algo::applyFilter(src, QStringLiteral("bw"), 0);
        out << "  强度 0 时原图不变（bw）：" << (zero == src ? "✓" : "✗") << "\n";
        // 黑白滤镜：结果必须 R=G=B
        const QImage bw = algo::applyFilter(src, QStringLiteral("bw"), 100);
        bool grayOk = true;
        for (int x = 0; x < W && grayOk; x += 11)
            for (int y = 0; y < H; y += 11) {
                const QColor c(bw.pixel(x, y));
                if (c.red() != c.green() || c.green() != c.blue()) { grayOk = false; break; }
            }
        out << "  黑白滤镜输出为灰阶：" << (grayOk ? "✓" : "✗") << "\n";
        out << "  未知滤镜原样返回：" << (algo::applyFilter(src, QStringLiteral("__nope__")) == src ? "✓" : "✗")
            << "\n";
        // 一键增强：动态范围不该变小
        const QImage enh = algo::autoEnhance(src);
        auto range = [](const QImage &im) {
            int lo = 255, hi = 0;
            for (int x = 0; x < im.width(); x += 3)
                for (int y = 0; y < im.height(); y += 3) {
                    const int l = qGray(im.pixel(x, y));
                    lo = qMin(lo, l); hi = qMax(hi, l);
                }
            return hi - lo;
        };
        out << "  一键增强：动态范围 " << range(src) << " -> " << range(enh)
            << "  " << (range(enh) >= range(src) ? "✓" : "✗") << "\n";
        out << "\n";
    }

// 用户报的 BUG：「抹除中选区后无法撤销」—— 根因在模型层：选区原先只活在画布上、根本不进撤销栈。
    {
        out << "== 编辑会话（EditSession：选区也是可撤销的一步）==\n";
        const int SW = 120, SH = 90;
// 基础图刻意用有纹理的图案而不是纯色：纯色上「边缘填充」填出来的和原来一模一样，「图确实变了」那条判据会假失败。
        QImage sbase(SW, SH, QImage::Format_ARGB32);
        for (int y = 0; y < SH; ++y)
            for (int x = 0; x < SW; ++x)
                sbase.setPixel(x, y, qRgb((x * 7 + y * 3) % 256, (y * 11) % 256, (x * 5) % 256));

        edit::EditSession s;
        s.setBaseImage(sbase);
        out << "  新会话没有选区：" << (s.mask().isNull() ? "✓" : "✗") << "\n";

        QImage sel = makeMask(QSize(SW, SH));
        maskFillRect(sel, QRect(10, 10, 40, 30));
        edit::EditOp opSel;
        opSel.type = edit::EditOp::Type::Select;
        opSel.mask = sel;

        const QImage beforeSel = s.image();
        s.push(opSel);
        out << "  记一步「选择」：可以撤销 " << (s.canUndo() ? "✓" : "✗")
            << "；图没被改动 " << (s.image() == beforeSel ? "✓" : "✗")
            << "；选区已就位 " << (s.mask() == sel ? "✓" : "✗") << "\n";

        s.undo();
        out << "  撤销选区：回到空 " << (s.mask().isNull() ? "✓" : "✗")
            << "；栈已到底 " << (!s.canUndo() ? "✓" : "✗") << "\n";
        s.redo();
        out << "  重做选区：又回来 " << (s.mask() == sel ? "✓" : "✗") << "\n";

        edit::EditOp opRm;
        opRm.type = edit::EditOp::Type::Remove;
        opRm.mask = sel;
        opRm.removeMode = RemoveMode::Edge;
        s.push(opRm);
        out << "  抹除后选区被消费 " << (s.mask().isNull() ? "✓" : "✗")
            << "；图确实变了 " << (s.image() != beforeSel ? "✓" : "✗") << "\n";
        s.undo();
        out << "  撤销抹除：选区恢复 " << (s.mask() == sel ? "✓" : "✗")
            << "；图回到抹除前 " << (s.image() == beforeSel ? "✓" : "✗") << "\n";

        // 几何变换会丢掉选区 —— 旧选区的坐标系已经不存在了
        edit::EditOp opRot;
        opRot.type = edit::EditOp::Type::Rotate;
        opRot.quarter = 1;
        s.push(opRot);
        out << "  旋转后选区被丢掉 " << (s.mask().isNull() ? "✓" : "✗")
            << "；尺寸已换 " << (s.image().size() == QSize(SH, SW) ? "✓" : "✗") << "\n";

        // 连续两次选区：撤销一次要回到**第一个**选区，而不是一路回到空
        QImage sel2 = makeMask(QSize(SW, SH));
        maskFillRect(sel2, QRect(60, 50, 30, 20));
        edit::EditSession s2;
        s2.setBaseImage(sbase);
        s2.push(opSel);
        edit::EditOp opSel2 = opSel;
        opSel2.mask = sel2;
        s2.push(opSel2);
        out << "  两步选区：当前 = 第二个 " << (s2.mask() == sel2 ? "✓" : "✗");
        s2.undo();
        out << "；撤销一步 = 第一个 " << (s2.mask() == sel ? "✓" : "✗");
        s2.undo();
        out << "；再撤销 = 空 " << (s2.mask().isNull() ? "✓" : "✗") << "\n";

        // 尺寸对不上的 Select 必须被挡掉（否则会流到 removeRegion 里）
        edit::EditSession s3;
        s3.setBaseImage(sbase);
        edit::EditOp bad = opSel;
        bad.mask = makeMask(QSize(SW + 7, SH + 5));
        s3.push(bad);
        out << "  尺寸不符的选区被丢弃：" << (s3.mask().isNull() ? "✓" : "✗") << "\n";

        // 撤销 / 重做 = 从底图重放。带结果的步骤（抹除 / 滤镜 / 叠加层）必须把结果随身存档、重放只贴不算 ——
        // 否则带随机种子的纹理填充每重放一次就换一副样子（重做出来对不上当场看到的）。
        {
            edit::EditSession t;
            t.setBaseImage(sbase);

            QImage hole = makeMask(QSize(SW, SH));
            maskFillRect(hole, QRect(30, 20, 50, 40));
            edit::EditOp opT;
            opT.type = edit::EditOp::Type::Remove;
            opT.mask = hole;
            opT.removeMode = RemoveMode::Texture;
            t.push(opT);
            const QImage seenTex = t.image().copy();
            // 纹理填充的种子取「当前秒」：跨过这一秒再重放，才能暴露「重放时重跑填充」这类回归
            const qint64 sec = QDateTime::currentSecsSinceEpoch();
            while (QDateTime::currentSecsSinceEpoch() == sec)
                QThread::msleep(20);
            t.undo();
            const bool texUndo = t.image() == sbase;
            t.redo();
            out << "  纹理抹除：图确实变了 " << (seenTex != sbase ? "✓" : "✗")
                << "；隔一秒撤销回到底图 " << (texUndo ? "✓" : "✗")
                << "；重做与当场看到的逐字节一致 " << (t.image() == seenTex ? "✓" : "✗") << "\n";

            const QImage enhanced = autoEnhance(sbase);
            edit::EditOp opF;
            opF.type = edit::EditOp::Type::Filter;
            opF.enhance = true;
            t.pushComputed(opF, enhanced);
            const QImage seenF = t.image().copy();
            t.undo();
            const bool fUndo = t.image() == seenTex;
            t.redo();
            out << "  一键增强经 pushComputed 入栈：结果即增强图 " << (seenF == enhanced ? "✓" : "✗")
                << "；撤销回到抹除后 " << (fUndo ? "✓" : "✗")
                << "；重做逐字节一致 " << (t.image() == seenF ? "✓" : "✗") << "\n";
            edit::EditSession t2;
            t2.setBaseImage(sbase);
            t2.pushComputed(opF, QImage());       // 结果拿不出手 → 退回 push() 同步重算
            out << "  pushComputed 结果为空时退回同步计算：" << (t2.image() == enhanced ? "✓" : "✗") << "\n";

            QImage layer(sbase.size(), QImage::Format_ARGB32);
            layer.fill(Qt::transparent);
            {
                QPainter lp(&layer);
                lp.fillRect(QRect(60, 50, 30, 20), QColor(220, 40, 40));
            }
            edit::EditOp opO;
            opO.type = edit::EditOp::Type::Overlay;
            opO.overlay = layer;
            t.push(opO);
            const QImage seenO = t.image().copy();
            const bool oPlaced = seenO.pixel(70, 60) == qRgb(220, 40, 40)
                && seenO.pixel(5, 5) == seenF.pixel(5, 5);
            t.undo();
            const bool oUndo = t.image() == seenF;
            t.redo();
            out << "  叠加层：落在指定位置、框外不动 " << (oPlaced ? "✓" : "✗")
                << "；撤销回到增强后 " << (oUndo ? "✓" : "✗")
                << "；重做逐字节一致 " << (t.image() == seenO ? "✓" : "✗") << "\n";

            edit::EditOp opE;
            opE.type = edit::EditOp::Type::Remove;
            opE.mask = makeMask(QSize(SW, SH));  // 全零掩码
            opE.removeMode = RemoveMode::Texture;
            t.push(opE);
            const bool eNoop = t.image() == seenO;
            t.undo();
            const bool eUndo = t.image() == seenO;
            out << "  空掩码抹除：图不变 " << (eNoop ? "✓" : "✗")
                << "；撤销后仍不变 " << (eUndo ? "✓" : "✗") << "\n";

            t.push(opRot);
            const QImage seenR = t.image().copy();
            t.undo();
            const bool rUndo = t.image() == seenO;
            t.redo();
            out << "  抹除 → 增强 → 叠加 → 旋转连着重放：撤销回到叠加后 " << (rUndo ? "✓" : "✗")
                << "；重做 = 叠加结果转 90° " << (t.image() == seenR && seenR == rotateQuarter(seenO, 1) ? "✓" : "✗")
                << "\n";
        }
        out << "\n";
    }

    // 图像风格化：复刻 edge-detection 的四种检测器与样式输出。
    {
        out << "== 图像风格化（EdgeDetect）==\n";
        const auto yn = [](bool v) { return v ? QStringLiteral("✓") : QStringLiteral("✗"); };
        const auto count = [](const QImage &img, auto pred) {
            int n = 0;
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    if (pred(img.pixel(x, y)))
                        ++n;
                }
            }
            return n;
        };
        QImage src(160, 120, QImage::Format_RGB32);
        src.fill(Qt::white);
        for (int y = 30; y < 80; ++y)
            for (int x = 40; x < 100; ++x)
                src.setPixel(x, y, qRgb(20, 20, 20));
        // 一个孤立小点，供「去短边」验证；与主矩形不连通。
        for (int y = 95; y < 99; ++y)
            for (int x = 130; x < 134; ++x)
                src.setPixel(x, y, qRgb(10, 10, 10));

        stylize::Params p;
        p.blur = 0.0;
        const stylize::Result canny = stylize::detect(src, p);
        const auto isWhite = [](QRgb v) { return qGray(v) > 200; };
        const int cannyN = count(canny.image, isWhite);
        const int nearRect = [&] {
            int n = 0;
            for (int y = 27; y < 83; ++y)
                for (int x = 37; x < 103; ++x)
                    if (qGray(canny.image.pixel(x, y)) > 200)
                        ++n;
            return n;
        }();
        out << "  Canny 有效轮廓 " << yn(cannyN > 60 && cannyN < 1000)
            << "；轮廓集中在矩形边界 " << yn(nearRect > cannyN / 2) << "\n";

        stylize::Params grad = p;
        grad.method = stylize::Method::Gradient;
        const stylize::Result gSobel = stylize::detect(src, grad);
        grad.op = stylize::Operator::Scharr;
        const stylize::Result gScharr = stylize::detect(src, grad);
        grad.op = stylize::Operator::Roberts;
        const stylize::Result gRoberts = stylize::detect(src, grad);
        out << "  梯度幅值有软边 " << yn(gSobel.image != canny.image)
            << "；Scharr/Prewitt 口径有差异 " << yn(gSobel.image != gScharr.image)
            << "；Roberts 口径有差异 " << yn(gSobel.image != gRoberts.image) << "\n";

        stylize::Params log = p;
        log.method = stylize::Method::Log;
        log.high = 8.0;
        const stylize::Result logRes = stylize::detect(src, log);
        out << "  LoG 零交叉成线 " << yn(count(logRes.image, isWhite) > 20)
            << "；与 Canny 不同 " << yn(logRes.image != canny.image) << "\n";

        stylize::Params xdog = p;
        xdog.method = stylize::Method::XDog;
        xdog.blur = 2.0;
        xdog.xdogSharpness = 1.0;
        const stylize::Result xdogRes = stylize::detect(src, xdog);
        const int grayPx = count(xdogRes.image, [](QRgb v) {
            const int g = qGray(v);
            return g > 8 && g < 247;
        });
        out << "  XDoG 产生灰度线稿 " << yn(grayPx > 60)
            << "；不是二值轮廓 " << yn(xdogRes.image != canny.image) << "\n";

        stylize::Params shortEdge = p;
        shortEdge.minLength = 60;
        const stylize::Result cleaned = stylize::detect(src, shortEdge);
        int dotPixels = 0;
        for (int y = 92; y < 101; ++y)
            for (int x = 127; x < 137; ++x)
                if (qGray(cleaned.image.pixel(x, y)) > 200)
                    ++dotPixels;
        out << "  去短边清掉孤立噪点 " << yn(dotPixels == 0)
            << "；主轮廓仍在 " << yn(count(cleaned.image, isWhite) > 40) << "\n";

        stylize::Params thick = p;
        thick.thickness = 3;
        const stylize::Result thickRes = stylize::detect(src, thick);
        out << "  线宽膨胀生效 " << yn(count(thickRes.image, isWhite) > cannyN) << "\n";

        QImage hues(80, 40, QImage::Format_RGB32);
        for (int y = 0; y < hues.height(); ++y)
            for (int x = 0; x < hues.width(); ++x)
                hues.setPixel(x, y, x < 40 ? qRgb(255, 0, 0) : qRgb(0, 130, 0));
        stylize::Params color = p;
        color.blur = 0.0;
        color.autoThresholds = false;
        color.low = 10.0;
        color.high = 20.0;
        const stylize::Result lumaOnly = stylize::detect(hues, color);
        color.colorEdges = true;
        const stylize::Result colorEdges = stylize::detect(hues, color);
        int lumaEdge = 0, colorEdge = 0;
        for (int y = 5; y < 35; ++y) {
            if (qGray(lumaOnly.image.pixel(39, y)) > 200
                || qGray(lumaOnly.image.pixel(40, y)) > 200) ++lumaEdge;
            if (qGray(colorEdges.image.pixel(39, y)) > 200
                || qGray(colorEdges.image.pixel(40, y)) > 200) ++colorEdge;
        }
        out << "  同亮度异色边界：亮度口径无响应 " << yn(lumaEdge == 0)
            << "；颜色口径检出 " << yn(colorEdge > 10) << "\n";

        stylize::Params transparent = p;
        transparent.bgMode = stylize::BackgroundMode::Transparent;
        const stylize::Result alpha = stylize::detect(src, transparent);
        out << "  透明背景有 alpha 层次 "
            << yn(count(alpha.image, [](QRgb v) { return qAlpha(v) == 0; }) > 0
                  && count(alpha.image, [](QRgb v) { return qAlpha(v) == 255; }) > 0) << "\n";
        stylize::Params rainbow = p;
        rainbow.edgeMode = stylize::EdgeColorMode::Direction;
        const stylize::Result dir = stylize::detect(src, rainbow);
        QSet<QRgb> colors;
        for (int y = 27; y < 83; ++y)
            for (int x = 37; x < 103; ++x)
                if (qGray(dir.image.pixel(x, y)) > 90)
                    colors.insert(dir.image.pixel(x, y));
        out << "  方向彩虹色随边缘方向变化 " << yn(colors.size() >= 2) << "\n";
        stylize::Params overlay = p;
        overlay.bgMode = stylize::BackgroundMode::Image;
        const stylize::Result over = stylize::detect(src, overlay);
        out << "  叠加原图保留底图颜色 "
            << yn(qGray(over.image.pixel(60, 50)) < 100 && over.image != canny.image) << "\n";
        out << "\n";
    }

    out << "完成，结果在 " << outDir << "\n";
    return 0;
}