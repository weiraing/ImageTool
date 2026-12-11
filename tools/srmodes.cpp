// 超分四模式端到端验证 + 效果对比：对 upscale / matting / face / color 各跑真实 ONNX 管线，输出结果图与客观指标（尺寸倍率、alpha 档数、人脸数、饱和度变化、与输入的像素差），并把同一模式的...
// 只链 imtool_algo（core + 算法层），不依赖界面 —— 与 coretest 同一套路数。
#include "GateKit.h"
#include "infer/OnnxSession.h"
#include "features/superres/Pipelines.h"
#include "features/superres/SuperRes.h"
#include "features/superres/SuperResImg.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSet>
#include <QTextStream>

#include <cmath>
#include <initializer_list>
#include <tuple>
#include <vector>

using namespace superres;
using namespace infer;

namespace {


double meanSaturation(const QImage &img)
{
    if (img.isNull())
        return 0.0;
    const QImage rgb = img.convertToFormat(QImage::Format_RGB32);
    double sum = 0;
    qint64 n = 0;
    for (int y = 0; y < rgb.height(); y += 2) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int x = 0; x < rgb.width(); x += 2) {
            const int r = qRed(line[x]), g = qGreen(line[x]), b = qBlue(line[x]);
            const int mx = std::max(r, std::max(g, b));
            const int mn = std::min(r, std::min(g, b));
            sum += mx == 0 ? 0.0 : double(mx - mn) / mx;
            ++n;
        }
    }
    return n ? sum / n : 0.0;
}

// 非零饱和度像素占比：判断「是不是整幅都上了色」而不是只改了几个像素。
double coloredRatio(const QImage &img, double eps = 0.06)
{
    if (img.isNull())
        return 0.0;
    const QImage rgb = img.convertToFormat(QImage::Format_RGB32);
    qint64 hit = 0, n = 0;
    for (int y = 0; y < rgb.height(); y += 2) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int x = 0; x < rgb.width(); x += 2) {
            const int r = qRed(line[x]), g = qGreen(line[x]), b = qBlue(line[x]);
            const int mx = std::max(r, std::max(g, b));
            const int mn = std::min(r, std::min(g, b));
            if (mx > 0 && double(mx - mn) / mx > eps)
                ++hit;
            ++n;
        }
    }
    return n ? double(hit) / n : 0.0;
}

// alpha 取值档数（抠图二值化的判据：二值模式应只有 0 / 255 两档）
int alphaLevels(const QImage &img, int &minA, int &maxA)
{
    minA = 255;
    maxA = 0;
    if (img.isNull() || !img.hasAlphaChannel())
        return 0;
    const QImage a = img.convertToFormat(QImage::Format_ARGB32);
    QSet<int> levels;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            const int v = qAlpha(line[x]);
            levels.insert(v);
            minA = std::min(minA, v);
            maxA = std::max(maxA, v);
        }
    }
    return int(levels.size());
}

int cornerAlpha(const QImage &img, int band = 8)
{
    if (img.isNull() || !img.hasAlphaChannel())
        return 255;
    const QImage a = img.convertToFormat(QImage::Format_ARGB32);
    const int w = a.width(), h = a.height();
    qint64 sum = 0;
    int n = 0;
    const int bw = std::min(band, w), bh = std::min(band, h);
    for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x) {
            sum += qAlpha(a.pixel(x, y));
            sum += qAlpha(a.pixel(w - 1 - x, y));
            sum += qAlpha(a.pixel(x, h - 1 - y));
            sum += qAlpha(a.pixel(w - 1 - x, h - 1 - y));
            n += 4;
        }
    return n ? int(sum / n) : 255;
}

// 前景覆盖率：alpha >= 128 的像素占比（抠图应显著小于 1，否则等于没抠）
double foregroundRatio(const QImage &img)
{
    if (img.isNull() || !img.hasAlphaChannel())
        return 1.0;
    const QImage a = img.convertToFormat(QImage::Format_ARGB32);
    qint64 fg = 0, n = 0;
    for (int y = 0; y < a.height(); y += 2) {
        const QRgb *line = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        for (int x = 0; x < a.width(); x += 2) {
            if (qAlpha(line[x]) >= 128)
                ++fg;
            ++n;
        }
    }
    return n ? double(fg) / n : 1.0;
}

void absDiff(const QImage &a, const QImage &b, double &mean, int &worst)
{
    mean = -1.0;
    worst = -1;
    if (a.isNull() || b.isNull() || a.size() != b.size())
        return;
    const QImage x = a.convertToFormat(QImage::Format_RGB32);
    const QImage y = b.convertToFormat(QImage::Format_RGB32);
    qint64 sum = 0;
    qint64 n = 0;
    worst = 0;
    for (int r = 0; r < x.height(); ++r) {
        const QRgb *lx = reinterpret_cast<const QRgb *>(x.constScanLine(r));
        const QRgb *ly = reinterpret_cast<const QRgb *>(y.constScanLine(r));
        for (int c = 0; c < x.width(); ++c) {
            const int dr = std::abs(qRed(lx[c]) - qRed(ly[c]));
            const int dg = std::abs(qGreen(lx[c]) - qGreen(ly[c]));
            const int db = std::abs(qBlue(lx[c]) - qBlue(ly[c]));
            sum += dr + dg + db;
            worst = std::max(worst, std::max(dr, std::max(dg, db)));
            n += 3;
        }
    }
    mean = n ? double(sum) / n : -1.0;
}

double sharpness(const QImage &img)
{
    if (img.isNull())
        return 0.0;
    const QImage g = img.convertToFormat(QImage::Format_RGB32);
    double sum = 0;
    qint64 n = 0;
    for (int y = 1; y < g.height(); y += 2) {
        const QRgb *p = reinterpret_cast<const QRgb *>(g.constScanLine(y));
        const QRgb *q = reinterpret_cast<const QRgb *>(g.constScanLine(y - 1));
        for (int x = 1; x < g.width(); x += 2) {
            sum += std::abs(qGray(p[x]) - qGray(q[x]));
            sum += std::abs(qGray(p[x]) - qGray(p[x - 1]));
            n += 2;
        }
    }
    return n ? sum / n : 0.0;
}


QImage fitTo(const QImage &src, int maxEdge)
{
    if (src.isNull() || std::max(src.width(), src.height()) <= maxEdge)
        return src;
    return src.scaled(maxEdge, maxEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

// 测试素材是「Original | Upscaled 8x」左右对比截图：取左侧那张，避免图内自带对照组干扰。
QImage leftPanel(const QImage &src)
{
    if (src.isNull())
        return src;
    return src.copy(int(src.width() * 0.075), int(src.height() * 0.04),
                    int(src.width() * 0.395), int(src.height() * 0.82));
}

QImage sideBySide(const std::vector<QImage> &imgs, int h, int gap = 6)
{
    int totalW = 0;
    std::vector<QImage> scaled;
    for (const QImage &im : imgs) {
        if (im.isNull())
            continue;
        QImage s = (im.height() == h) ? im
                                      : im.scaled(std::max(1, im.width() * h / std::max(1, im.height())), h,
                                                  Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        totalW += s.width();
        scaled.push_back(s);
    }
    if (scaled.empty())
        return {};
    totalW += gap * int(scaled.size() - 1);
    QImage out(totalW, h, QImage::Format_RGB32);
    out.fill(Qt::white);
    QPainter p(&out);
    int x = 0;
    for (const QImage &s : scaled) {
        p.drawImage(x, 0, s);
        x += s.width() + gap;
    }
    return out;
}

QImage centerCrop(const QImage &img, int edge)
{
    if (img.isNull())
        return {};
    const int e = std::min(edge, std::min(img.width(), img.height()));
    if (e <= 0)
        return img;
    return img.copy((img.width() - e) / 2, (img.height() - e) / 2, e, e);
}

QImage labeledRow(const std::vector<QString> &labels, const std::vector<QImage> &imgs,
                  int h, int gap = 6)
{
    const QImage strip = sideBySide(imgs, h, gap);
    if (strip.isNull())
        return {};
    const int barH = 28;
    QImage out(strip.width(), strip.height() + barH, QImage::Format_RGB32);
    out.fill(Qt::white);
    QPainter p(&out);
    p.drawImage(0, 0, strip);
    QFont f = p.font();
    f.setPointSize(9);
    p.setFont(f);
    p.setPen(QColor(0x16, 0x18, 0x1C));
    int x = 0;
    for (size_t i = 0; i < imgs.size(); ++i) {
        if (imgs[i].isNull())
            continue;
        // 与 sideBySide 内部同一套缩放：按高度等比
        const int w = std::max(1, imgs[i].width() * h / std::max(1, imgs[i].height()));
        if (i < labels.size())
            p.drawText(QRect(x, strip.height(), w, barH), Qt::AlignCenter, labels[i]);
        x += w + gap;
    }
    return out;
}

QImage checkerBoard(int w, int h, int cell = 14)
{
    QImage out(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool on = ((x / cell) + (y / cell)) % 2 != 0;
            out.setPixel(x, y, on ? qRgb(0xD8, 0xDA, 0xDE) : qRgb(0xF4, 0xF5, 0xF7));
        }
    return out;
}

QImage onChecker(const QImage &rgba)
{
    if (rgba.isNull())
        return {};
    QImage bg = checkerBoard(rgba.width(), rgba.height());
    QPainter p(&bg);
    p.drawImage(0, 0, rgba);
    return bg;
}

QImage alphaMask(const QImage &rgba)
{
    if (rgba.isNull())
        return {};
    const QImage a = rgba.convertToFormat(QImage::Format_ARGB32);
    QImage m(a.size(), QImage::Format_RGB32);
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *l = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        QRgb *o = reinterpret_cast<QRgb *>(m.scanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            const int v = qAlpha(l[x]);
            o[x] = qRgb(v, v, v);
        }
    }
    return m;
}

QString sz(const QImage &i)
{
    return i.isNull() ? QStringLiteral("(空)")
                      : QStringLiteral("%1×%2").arg(i.width()).arg(i.height());
}

QString mark(bool ok)
{
    return ok ? QStringLiteral("✓") : QStringLiteral("✗");
}

QString num(double v, int prec = 2)
{
    return QString::number(v, 'f', prec);
}

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    const gatekit::ConfigSandbox gateConfig;
    QTextStream out(stdout);

    QString modelsRoot = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    // 结果图默认落系统临时目录（不往仓库里写）；样本按可执行文件位置回到仓库的 docs/superres/testdata。
    const QString outDir = argc > 2 ? QString::fromLocal8Bit(argv[2])
                                    : QDir::tempPath() + QStringLiteral("/imtool_srmodes");
    const QString device = argc > 3 ? QString::fromLocal8Bit(argv[3]) : QStringLiteral("dml");
    QDir().mkpath(outDir);

    if (modelsRoot.isEmpty()) {
        for (const QString &r : defaultModelRoots())
            if (QFileInfo::exists(r + QStringLiteral("/rembg/u2netp.onnx"))) { modelsRoot = r; break; }
    }
    const EngineEnv env = detectEngine(modelsRoot);
    out << "引擎根: " << env.modelsRoot << "\n设备: " << device << "\n";
    if (!env.ready()) {
        out << "引擎未就绪，缺少:\n";
        for (const QString &m : env.missing)
            out << "  - " << m << "\n";
        return 1;
    }
    if (!OnnxSession::loadRuntime(QCoreApplication::applicationDirPath())) {
        out << "加载 onnxruntime 失败: " << OnnxSession::lastError() << "\n";
        return 1;
    }

    const QString dataDir = QDir(QCoreApplication::applicationDirPath())
                                .absoluteFilePath(QStringLiteral("../docs/superres/testdata"));
    Progress noCancel;
    int pass = 0, fail = 0;

    // 可选：argv[5] = 抠图输入图覆盖（横评用户自选图片用）
    QImage matOverride;
    if (argc > 5) {
        matOverride = QImage(QString::fromLocal8Bit(argv[5]));
        if (!matOverride.isNull())
            matOverride = matOverride.convertToFormat(QImage::Format_RGB32);
    }
    out << "\n=== 样本（取素材左半，裁到合适尺寸）\n";
    const QImage upIn = fitTo(leftPanel(QImage(dataDir + QStringLiteral("/sample_1.jpg"))), 160);
    const QImage matIn = !matOverride.isNull()
                             ? matOverride
                             : fitTo(leftPanel(QImage(dataDir + QStringLiteral("/sample_1.jpg"))), 320);
    const QImage faceIn = fitTo(QImage(dataDir + QStringLiteral("/face_test.jpg")), 512);
    QImage colIn = fitTo(leftPanel(QImage(dataDir + QStringLiteral("/sample_1_gray.png"))), 256);
    if (!colIn.isNull())
        colIn = colIn.convertToFormat(QImage::Format_RGB32);
    out << "  upscale: " << sz(upIn) << "    matting: " << sz(matIn)
        << "    face: " << sz(faceIn) << "    color: " << sz(colIn) << "\n";
    if (upIn.isNull() || matIn.isNull() || faceIn.isNull() || colIn.isNull()) {
        out << "样本缺失（docs/superres/testdata），中止\n";
        return 1;
    }
    upIn.save(outDir + QStringLiteral("/in_upscale.png"));
    matIn.save(outDir + QStringLiteral("/in_matting.png"));
    faceIn.save(outDir + QStringLiteral("/in_face.png"));
    colIn.save(outDir + QStringLiteral("/in_color.png"));

    out << "\n=== 设备对照（general 模型，同一输入）\n";
    {
        // dmlActive()：会话最终**真的**跑在 DML 上（create 成功但回退 CPU 时为 false）。
        OnnxSession probe;
        if (probe.create(env.modelsRoot + QStringLiteral("/upscale/realesr-general-x4v3.onnx"),
                         QStringLiteral("dml")))
            out << "  DML 会话：" << (probe.dmlActive() ? "已启用 GPU" : "回退到 CPU（GPU 不可用）")
                << "\n";
        else
            out << "  DML 会话创建失败：" << probe.error() << "\n";

        QImage gpuImg, cpuImg;
        int t1 = 0, t2 = 0;
        QElapsedTimer t;
        t.start();
        Upscaler gpu(modelFileFor(env, QStringLiteral("general")), 4, 256, 32, QStringLiteral("dml"));
        const bool okGpu = gpu.run(upIn, gpuImg, noCancel, t1);
        const double sGpu = t.elapsed() / 1000.0;
        t.restart();
        Upscaler cpu(modelFileFor(env, QStringLiteral("general")), 4, 256, 32, QStringLiteral("cpu"));
        const bool okCpu = cpu.run(upIn, cpuImg, noCancel, t2);
        const double sCpu = t.elapsed() / 1000.0;
        if (okGpu && okCpu) {
            double d = 0;
            int worst = 0;
            absDiff(gpuImg, cpuImg, d, worst);
            // GPU 与 CPU 的浮点累加顺序不同，逐像素有 1~3 的取整差属正常；
            // 判据看「平均差」而不是「最大差」。
            const bool consistent = d < 1.0;
            out << "  GPU " << num(sGpu) << "s / CPU " << num(sCpu) << "s"
                << "  （GPU 快 " << num(sCpu / std::max(0.01, sGpu), 2) << "×）\n"
                << "  输出一致性：平均差 " << num(d) << "、最大差 " << worst << "/255"
                << "  " << mark(consistent) << "\n";
            consistent ? ++pass : ++fail;
            gpuImg.save(outDir + QStringLiteral("/device_gpu.png"));
            cpuImg.save(outDir + QStringLiteral("/device_cpu.png"));
        } else {
            ++fail;
            out << "  失败 GPU=" << okGpu << " CPU=" << okCpu << "\n";
        }
    }

    out << "\n=== 切片对照（general 模型，DML，800² 输入，每档先预热一遍再计时）\n";
    {
        // 800² 让三档都落在多片区间（256→16 片 / 512→4 片 / 768→4 片），对照
        // 「大切片省每片固定开销与重叠冗余」的真实收益；预热丢掉 DML 首次 Run 的
        // graph 编译。不同 tile 的输出应几乎逐像素一致（padding 感受野口径同 32）。
        const QImage tileIn = fitTo(leftPanel(QImage(dataDir + QStringLiteral("/sample_1.jpg"))), 800);
        if (tileIn.isNull()) {
            out << "  样本缺失，跳过\n";
        } else {
            QImage base;
            int baseTile = 0;
            for (int tile : {256, 512, 768}) {
                Upscaler up(modelFileFor(env, QStringLiteral("general")), 4, tile, 32, device);
                if (!up.ok()) {
                    ++fail;
                    out << "  tile=" << tile << " 会话创建失败：" << up.error() << "\n";
                    continue;
                }
                QImage warm;
                int n0 = 0;
                up.run(tileIn, warm, noCancel, n0);   // DML 首次 Run 含执行计划编译
                QElapsedTimer t;
                t.start();
                QImage res;
                int nTiles = 0;
                if (!up.run(tileIn, res, noCancel, nTiles)) {
                    ++fail;
                    out << "  tile=" << tile << " 推理失败：" << up.error() << "\n";
                    continue;
                }
                const double s = t.elapsed() / 1000.0;
                QString cons = QStringLiteral("-");
                if (!base.isNull()) {
                    double d = 0;
                    int worst = 0;
                    absDiff(base, res, d, worst);
                    cons = QStringLiteral("对 tile=%1 平均差 %2、最大差 %3/255")
                               .arg(baseTile).arg(num(d)).arg(worst);
                } else {
                    base = res;
                    baseTile = tile;
                }
                out << "  tile=" << tile << "  " << num(s) << "s  片数 " << nTiles
                    << "  " << cons << "\n";
            }
        }
    }

    out << "\n=== 模式 upscale（AI 超分放大）\n";
    {
        // 对比图按「原图同一块区域」裁剪再统一放大到同一尺寸，否则 ×2 与 ×4 的裁块
        const int refEdge = 64;
        std::vector<QImage> tiles;
        std::vector<QString> labels{QStringLiteral("双线性 ×4（参照）")};
        tiles.push_back(centerCrop(upIn, refEdge).scaled(256, 256, Qt::IgnoreAspectRatio,
                                                         Qt::SmoothTransformation));

        for (const ModelSpec &m : upscaleModels()) {
            QElapsedTimer t;
            t.start();
            Upscaler up(modelFileFor(env, QLatin1String(m.key)), m.scale, 256, 32, device);
            QImage res;
            int nTiles = 0;
            const bool ok = up.run(upIn, res, noCancel, nTiles);
            const double secs = t.elapsed() / 1000.0;
            if (!ok) {
                ++fail;
                out << "  " << QString(QLatin1String(m.key)).leftJustified(8)
                    << "失败: " << up.error() << "\n";
                continue;
            }
            const bool sizeOk = res.size() == upIn.size() * m.scale;
            sizeOk ? ++pass : ++fail;
            res.save(outDir + QStringLiteral("/upscale_%1.png").arg(QLatin1String(m.key)));
            out << "  " << QString(QLatin1String(m.key)).leftJustified(8)
                << sz(upIn) << " → " << sz(res)
                << QStringLiteral("  ×%1").arg(m.scale)
                << "  " << num(secs) << "s"
                << "  tiles=" << nTiles
                << "  锐度=" << num(sharpness(res), 1)
                << "  尺寸" << mark(sizeOk) << "\n";
            tiles.push_back(centerCrop(res, refEdge * m.scale));
            labels.push_back(QStringLiteral("%1 ×%2").arg(QLatin1String(m.key)).arg(m.scale));
        }

        // 16x：同一 4x 模型连续两遍
        {
            QElapsedTimer t;
            t.start();
            Upscaler up(modelFileFor(env, QStringLiteral("general")), 4, 256, 32, device);
            QImage in = upIn, res;
            int nTiles = 0;
            bool ok = true;
            for (int p = 0; p < 2 && ok; ++p) {
                ok = up.run(in, res, noCancel, nTiles);
                in = res;
            }
            const bool sizeOk = ok && res.size() == upIn.size() * 16;
            sizeOk ? ++pass : ++fail;
            out << "  " << QStringLiteral("16x").leftJustified(8)
                << sz(upIn) << " → " << sz(res)
                << "  ×16  " << num(t.elapsed() / 1000.0) << "s"
                << "  尺寸" << mark(sizeOk) << "\n";
            if (ok && sizeOk)
                res.save(outDir + QStringLiteral("/upscale_16x.png"));
        }

        const QImage bilinear = upIn.scaled(upIn.size() * 4, Qt::IgnoreAspectRatio,
                                            Qt::SmoothTransformation);
        out << "  对照：双线性 ×4 锐度 = " << num(sharpness(bilinear), 1)
            << "（各模型明显更高才说明是「超分」而不是插值）\n";
        if (tiles.size() >= 2)
            labeledRow(labels, tiles, 256).save(outDir + QStringLiteral("/compare_upscale_models.png"));
        out << "  → compare_upscale_models.png（[双线性参照] + 各模型，同一原图 64×64 区域）\n";
    }

    out << "\n=== 模式 matting（背景移除抠图）\n";
    {
        const QString u2 = env.modelsRoot + QStringLiteral("/rembg/u2netp.onnx");
        std::vector<QImage> row{matIn};
        std::vector<QString> rowLabels{QStringLiteral("原图")};
        for (const bool soft : {false, true}) {            QImage res;
            QString err;
            QElapsedTimer t;
            t.start();
            const bool ok = removeBackground(u2, MattingKind::U2Net, matIn, res, soft ? 0 : 127,
                                             device, err, noCancel);
            const double secs = t.elapsed() / 1000.0;
            const QString tag = soft ? QStringLiteral("软边缘") : QStringLiteral("二值边缘");
            if (!ok) {
                ++fail;
                out << "  " << tag << " 失败: " << err << "\n";
                continue;
            }
            int mn = 0, mx = 0;
            const int lv = alphaLevels(res, mn, mx);
            const int ca = cornerAlpha(res);
            const double fg = foregroundRatio(res);
            const bool sizeOk = res.size() == matIn.size();
            const bool alphaOk = soft ? (lv > 2) : (lv <= 2);
            const bool bgOk = ca == 0;
            const bool cutOk = fg < 0.98;
            (sizeOk && alphaOk && bgOk && cutOk) ? ++pass : ++fail;
            res.save(outDir + QStringLiteral("/matting_%1.png").arg(soft ? "soft" : "bin"));
            alphaMask(res).save(outDir + QStringLiteral("/matting_%1_mask.png").arg(soft ? "soft" : "bin"));
            onChecker(res).save(outDir + QStringLiteral("/matting_%1_checker.png").arg(soft ? "soft" : "bin"));
            out << "  " << tag << "  " << sz(matIn) << " → " << sz(res)
                << "  alpha档数=" << lv << "（" << mn << "~" << mx << "）"
                << "  四角alpha=" << ca
                << "  前景占比=" << num(fg * 100, 1) << "%"
                << "  " << num(secs) << "s"
                << "  尺寸" << mark(sizeOk) << " 边缘" << mark(alphaOk)
                << " 背景" << mark(bgOk) << " 有抠除" << mark(cutOk) << "\n";
            row.push_back(onChecker(res));
            rowLabels.push_back(tag + QStringLiteral("（棋盘底）"));
            if (!soft) {
                row.push_back(alphaMask(res));
                rowLabels.push_back(QStringLiteral("二值 alpha 掩膜"));
            }
        }
        labeledRow(rowLabels, row, 320).save(outDir + QStringLiteral("/compare_matting.png"));
        out << "  → compare_matting.png（原图 | 二值贴棋盘底 | 二值掩膜 | 软边缘贴棋盘底）\n";

        // 可选：argv[4] = rembg/ 下额外模型文件名、"all"（横评目录内全部白名单模型），
        // 或静态档 key（"key:light" 这样带前缀，口径由 mattingModelByKey 定，不经文件名白名单）。
        // argv[5] = 抠图输入图覆盖路径（横评用户自选图片）。
        const auto runExtra = [&](const QString &extraFile) {
            const bool byKey = extraFile.startsWith(QLatin1String("key:"));
            const MattingModelSpec spec = byKey
                ? mattingModelByKey(extraFile.mid(4)) : MattingModelSpec{};
            const QString file = byKey ? spec.file : extraFile;
            const QString extraPath = env.modelsRoot + QStringLiteral("/rembg/") + file;
            MattingKind extraKind = byKey ? spec.kind : MattingKind::U2Net;
            if ((!byKey && !mattingKindForFile(extraFile, extraKind))
                || (byKey && extraFile.mid(4) != spec.key) || !QFileInfo::exists(extraPath)) {
                out << "  附加模型不可用: " << extraFile << "（白名单/key 未收录或文件不存在）\n";
                ++fail;
                return;
            }
            for (const bool soft : {false, true}) {
                QImage res;
                QString err;
                QElapsedTimer t;
                t.start();
                const bool ok = removeBackground(extraPath, extraKind, matIn, res,
                                                 soft ? 0 : 127, device, err, noCancel);
                const double secs = t.elapsed() / 1000.0;
                const QString tag = soft ? QStringLiteral("软边缘") : QStringLiteral("二值边缘");
                if (!ok) {
                    ++fail;
                    out << "  " << QFileInfo(file).completeBaseName() << " " << tag
                        << " 失败: " << err.section('\n', 0, 0).left(80) << "\n";
                    continue;
                }
                int mn = 0, mx = 0;
                const int lv = alphaLevels(res, mn, mx);
                const int ca = cornerAlpha(res);
                const double fg = foregroundRatio(res);
                const bool sizeOk = res.size() == matIn.size();
                const bool alphaOk = soft ? (lv > 2) : (lv <= 2);
                const bool bgOk = ca == 0;
                const bool cutOk = fg < 0.98;
                (sizeOk && alphaOk && bgOk && cutOk) ? ++pass : ++fail;
                const QString base = byKey ? extraFile.mid(4) : QFileInfo(file).completeBaseName();
                res.save(outDir + QStringLiteral("/matting_extra_%1_%2.png").arg(base, soft ? "soft" : "bin"));
                out << "  " << base << "（口径 kind=" << int(extraKind) << "）" << tag
                    << "  " << sz(matIn) << " → " << sz(res)
                    << "  alpha档数=" << lv << "（" << mn << "~" << mx << "）"
                    << "  四角alpha=" << ca
                    << "  前景占比=" << num(fg * 100, 1) << "%"
                    << "  " << num(secs) << "s"
                    << "  尺寸" << mark(sizeOk) << " 边缘" << mark(alphaOk)
                    << " 背景" << mark(bgOk) << " 有抠除" << mark(cutOk) << "\n";
            }
        };
        if (argc > 4 && QString::fromLocal8Bit(argv[4]) == QStringLiteral("all")) {
            const QFileInfoList onnx = QDir(env.modelsRoot + QStringLiteral("/rembg"))
                                           .entryInfoList({QStringLiteral("*.onnx")}, QDir::Files,
                                                          QDir::Name);
            for (const QFileInfo &fi : onnx) {
                MattingKind k;
                if (!mattingKindForFile(fi.fileName(), k))
                    continue;   // 白名单外的文件不进横评
                const QString fp16 = fi.completeBaseName() + QStringLiteral("_fp16.onnx");
                if (QFileInfo::exists(fi.absolutePath() + QLatin1Char('/') + fp16))
                    continue;   // 有 FP16 兄弟时跳过 FP32 原件（DML 必 OOM）
                runExtra(fi.fileName());
            }
        } else if (argc > 4) {
            runExtra(QString::fromLocal8Bit(argv[4]));
        }
    }

    out << "\n=== 模式 face（人像增强）\n";
    {
        for (const bool bg : {false, true}) {
            FaceResult fr;
            QString err;
            QElapsedTimer t;
            t.start();
            const bool ok = enhanceFaces(env.modelsRoot, faceIn, fr, bg, device,
                                         modelFileFor(env, QStringLiteral("general")), noCancel, err);
            const double secs = t.elapsed() / 1000.0;
            const QString tag = bg ? QStringLiteral("背景同步2x") : QStringLiteral("仅增强");
            if (!ok) {
                ++fail;
                out << "  " << tag << " 失败: " << err << "\n";
                continue;
            }
            const QImage &res = fr.image;
            const QImage cmp = res.size() == faceIn.size()
                                   ? faceIn
                                   : faceIn.scaled(res.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            double d = 0;
            int worst = 0;
            absDiff(cmp, res, d, worst);
            const bool faceOk = fr.faces >= 1;
            const bool sizeOk = bg ? (res.size() == faceIn.size() * 2) : (res.size() == faceIn.size());
            const bool changed = d > 0.3;
            (faceOk && sizeOk && changed) ? ++pass : ++fail;
            res.save(outDir + QStringLiteral("/face_%1.png").arg(bg ? "bg2x" : "plain"));
            out << "  " << tag << "  " << sz(faceIn) << " → " << sz(res)
                << "  检测人脸=" << fr.faces
                << "  平均像素差=" << num(d) << "（最大 " << worst << "）"
                << "  锐度=" << num(sharpness(res), 1)
                << "  " << num(secs) << "s"
                << "  人脸" << mark(faceOk) << " 尺寸" << mark(sizeOk) << " 有改动" << mark(changed) << "\n";
            if (!bg) {
                labeledRow({QStringLiteral("原图"), QStringLiteral("人像增强后")},
                           {faceIn, res}, 512).save(outDir + QStringLiteral("/compare_face.png"));
                const int e = std::min(240, std::min(faceIn.width(), faceIn.height()));
                const QImage b4 = centerCrop(faceIn, e).scaled(e * 2, e * 2, Qt::IgnoreAspectRatio,
                                                               Qt::FastTransformation);
                const QImage af = centerCrop(res, e).scaled(e * 2, e * 2, Qt::IgnoreAspectRatio,
                                                            Qt::FastTransformation);
                double zd = 0;
                int zw = 0;
                absDiff(centerCrop(faceIn, e), centerCrop(res, e), zd, zw);
                labeledRow({QStringLiteral("脸部 2×（原图）"), QStringLiteral("脸部 2×（增强后）")},
                           {b4, af}, e * 2).save(outDir + QStringLiteral("/compare_face_zoom.png"));
                out << "    脸部中心 " << e << "×" << e << " 区域：平均差 " << num(zd)
                    << "、最大差 " << zw << " → compare_face_zoom.png\n";
            }
        }
    }

    out << "\n=== 模式 color（黑白照上色）\n";
    // 三档上色口径各跑一段：ddcolor 为基线对比图（compare_color.png），另两档各出独立产物；
    // 模型缺失的档跳过（不失败），与 superresgate 的口径一致。
    for (const auto &[kind, file, tag, title] : std::initializer_list<std::tuple<ColorizeKind, const char *, const char *, const char *>>{
             { ColorizeKind::Ddcolor, "ddcolor_modelscope.onnx", "color", "ddcolor" },
             { ColorizeKind::Ddcolor, "ddcolor_qcom_fp32.onnx", "color_qcom", "qcom" },
             { ColorizeKind::Deoldify, "deoldify_artistic_fp16.onnx", "color_deoldify", "deoldify" },
         }) {
        const QString path = env.modelsRoot + QStringLiteral("/colorize/") + QLatin1String(file);
        if (!QFileInfo::exists(path)) {
            out << "  跳过 " << QLatin1String(title)
                << "（models/colorize/" << QLatin1String(file) << " 不存在）\n";
            continue;
        }
        QImage res;
        QString err;
        QElapsedTimer t;
        t.start();
        const bool ok = colorize(path, kind, colIn, res, device, err);
        const double secs = t.elapsed() / 1000.0;
        if (!ok) {
            ++fail;
            out << "  " << QLatin1String(title) << " 失败: " << err << "\n";
            continue;
        }
        const double satIn = meanSaturation(colIn);
        const double satOut = meanSaturation(res);
        const double ratioOut = coloredRatio(res);
        const bool sizeOk = res.size() == colIn.size();
        const bool colorOk = satOut > satIn + 0.05 && ratioOut > 0.5;
        (sizeOk && colorOk) ? ++pass : ++fail;
        res.save(outDir + QStringLiteral("/%1_out.png").arg(QLatin1String(tag)));
        out << "  [" << QLatin1String(title) << "] " << sz(colIn) << " → " << sz(res)
            << "  输入饱和度=" << num(satIn, 3)
            << " → 输出饱和度=" << num(satOut, 3)
            << "  有色像素占比=" << num(ratioOut)
            << "  " << num(secs) << "s"
            << "  尺寸" << mark(sizeOk) << " 上色" << mark(colorOk) << "\n";
        labeledRow({QStringLiteral("灰度输入"), QStringLiteral("上色输出")},
                   {colIn, res}, 256).save(outDir + QStringLiteral("/compare_%1.png").arg(QLatin1String(tag)));
    }
    out << "  → compare_color.png（ddcolor 基线）/ compare_color_qcom.png / compare_color_deoldify.png\n";

    out << "\n=== 汇总：通过 " << pass << " 项，失败 " << fail << " 项\n";
    out << "结果图在 " << outDir << "\n";
    return fail == 0 ? 0 : 1;
}
