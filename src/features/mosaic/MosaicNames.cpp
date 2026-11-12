#include "features/mosaic/Mosaic.h"
#include "features/mosaic/MosaicInternal.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include <QCoreApplication>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QPainter>
#include <QPair>
#include <QTransform>
#include <QVector>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <limits>

namespace algo {

int patternBonusPackIndex()
{
    return 21;
}


QString lenUnitName(LenUnit u)
{
    switch (u) {
    case LenUnit::Cm: return QCoreApplication::translate("Mosaic", "厘米");
    case LenUnit::Inch: return QCoreApplication::translate("Mosaic", "英寸");
    case LenUnit::Feet: return QCoreApplication::translate("Mosaic", "英尺");
    case LenUnit::M: return QCoreApplication::translate("Mosaic", "米");
    case LenUnit::Pixel: return QCoreApplication::translate("Mosaic", "像素");
    case LenUnit::MegaPixel: return QCoreApplication::translate("Mosaic", "兆像素");
    case LenUnit::Tiles: return QCoreApplication::translate("Mosaic", "块镶元");
    case LenUnit::MaskFile: return QCoreApplication::translate("Mosaic", "蒙板文件");
    }
    return QCoreApplication::translate("Mosaic", "厘米");
}

QString lenUnitSuffix(LenUnit u)
{
    switch (u) {
    case LenUnit::Cm: return QStringLiteral("cm");
    case LenUnit::Inch: return QStringLiteral("in");
    case LenUnit::Feet: return QStringLiteral("ft");
    case LenUnit::M: return QStringLiteral("m");
    case LenUnit::Pixel: return QStringLiteral("px");
    case LenUnit::MegaPixel: return QStringLiteral("MP");
    case LenUnit::Tiles: return QStringLiteral("tile");
    case LenUnit::MaskFile: return QStringLiteral("mask");
    }
    return QStringLiteral("cm");
}

double lenToCm(double v, LenUnit u)
{
    switch (u) {
    case LenUnit::Cm: return v;
    case LenUnit::Inch: return v * 2.54;
    case LenUnit::Feet: return v * 30.48;
    case LenUnit::M: return v * 100.0;
    case LenUnit::Pixel:
    case LenUnit::MegaPixel:
    case LenUnit::Tiles:
    case LenUnit::MaskFile: return 0.0;
    }
    return v;
}

double pixelToLen(double px, LenUnit u, int dpi)
{
    if (dpi <= 0)
        return px;
    switch (u) {
    case LenUnit::Pixel: return px;
    case LenUnit::Cm: return px / dpi * 2.54;
    case LenUnit::Inch: return px / dpi;
    case LenUnit::Feet: return px / dpi / 12.0;
    case LenUnit::M: return px / dpi * 0.0254;
    case LenUnit::MegaPixel: return double(px) / 1e6;
    case LenUnit::Tiles:
    case LenUnit::MaskFile: return 0.0;
    }
    return px;
}

QString resUnitName(ResUnit u)
{
    return u == ResUnit::Ppi ? QStringLiteral("PPI") : QStringLiteral("DPI");
}

QString tileUnitName(TileUnit u)
{
    switch (u) {
    case TileUnit::Cm: return QCoreApplication::translate("Mosaic", "厘米");
    case TileUnit::Inch: return QCoreApplication::translate("Mosaic", "英寸");
    case TileUnit::Pixel: return QCoreApplication::translate("Mosaic", "像素");
    case TileUnit::Tiles: return QCoreApplication::translate("Mosaic", "块镶元");
    case TileUnit::TilesPerRow: return QCoreApplication::translate("Mosaic", "块镶元 x 行");
    }
    return QCoreApplication::translate("Mosaic", "厘米");
}


// 每个预设的「单位 + 宽 + 高」，逐项实测自原版：信笺/A4 = 29×21 厘米、A3 = 42×29 厘米、
PaperPreset paperPreset(MosaicPaper paper)
{
    switch (paper) {
    case MosaicPaper::LetterA4: return {LenUnit::Cm, 29.0, 21.0, false};
    case MosaicPaper::A3: return {LenUnit::Cm, 42.0, 29.0, false};
    case MosaicPaper::Inch20: return {LenUnit::Inch, 20.0, 20.0, false};
    case MosaicPaper::Feet3: return {LenUnit::Feet, 3.0, 3.0, false};
    case MosaicPaper::Feet6: return {LenUnit::Feet, 6.0, 6.0, false};
    case MosaicPaper::Cm50: return {LenUnit::Cm, 50.0, 50.0, false};
    case MosaicPaper::M1: return {LenUnit::M, 1.0, 1.0, false};
    case MosaicPaper::M2: return {LenUnit::M, 2.0, 2.0, false};
    case MosaicPaper::Px5000: return {LenUnit::Pixel, 5000.0, 5000.0, false};
    case MosaicPaper::Px10000: return {LenUnit::Pixel, 10000.0, 10000.0, false};
    case MosaicPaper::Mp50: return {LenUnit::MegaPixel, 50.0, 50.0, false};
    case MosaicPaper::Mp100: return {LenUnit::MegaPixel, 100.0, 100.0, false};
    case MosaicPaper::Mp200: return {LenUnit::MegaPixel, 200.0, 200.0, false};
    case MosaicPaper::Mp500: return {LenUnit::MegaPixel, 500.0, 500.0, false};
    case MosaicPaper::Mp10000: return {LenUnit::MegaPixel, 10000.0, 10000.0, false};
    case MosaicPaper::Tiles30: return {LenUnit::Tiles, 30.0, 30.0, false};
    case MosaicPaper::Tiles50: return {LenUnit::Tiles, 50.0, 50.0, false};
    case MosaicPaper::WwwHhhInch: return {LenUnit::Inch, 1980.0, 1080.0, false};
    case MosaicPaper::MaskFile: return {LenUnit::MaskFile, 1.0, 1.0, false};
    case MosaicPaper::Custom: break;
    }
    return {LenUnit::Cm, 42.0, 29.0, true};
}

QString paperName(MosaicPaper paper)
{
    switch (paper) {
    case MosaicPaper::LetterA4: return QCoreApplication::translate("Mosaic", "信笺/A4");
    case MosaicPaper::A3: return QStringLiteral("A3");
    case MosaicPaper::Inch20: return QCoreApplication::translate("Mosaic", "20 英寸");
    case MosaicPaper::Feet3: return QCoreApplication::translate("Mosaic", "3 英尺");
    case MosaicPaper::Feet6: return QCoreApplication::translate("Mosaic", "6 英尺");
    case MosaicPaper::Cm50: return QCoreApplication::translate("Mosaic", "50 厘米");
    case MosaicPaper::M1: return QCoreApplication::translate("Mosaic", "1 米");
    case MosaicPaper::M2: return QCoreApplication::translate("Mosaic", "2 米");
    case MosaicPaper::Px5000: return QCoreApplication::translate("Mosaic", "5000 像素");
    case MosaicPaper::Px10000: return QCoreApplication::translate("Mosaic", "10000 像素");
    case MosaicPaper::Mp50: return QCoreApplication::translate("Mosaic", "50 兆像素");
    case MosaicPaper::Mp100: return QCoreApplication::translate("Mosaic", "100 兆像素");
    case MosaicPaper::Mp200: return QCoreApplication::translate("Mosaic", "200 兆像素");
    case MosaicPaper::Mp500: return QCoreApplication::translate("Mosaic", "500 兆像素");
    case MosaicPaper::Mp10000: return QCoreApplication::translate("Mosaic", "10000 兆像素");
    case MosaicPaper::Tiles30: return QCoreApplication::translate("Mosaic", "30 块镶元");
    case MosaicPaper::Tiles50: return QCoreApplication::translate("Mosaic", "50 块镶元");
    case MosaicPaper::WwwHhhInch: return QCoreApplication::translate("Mosaic", "www × hhh 英寸");
    case MosaicPaper::MaskFile: return QCoreApplication::translate("Mosaic", "蒙板文件");
    case MosaicPaper::Custom: break;
    }
    return QCoreApplication::translate("Mosaic", "自定义");
}

MosaicPattern patternAt(int index)
{
    const QVector<MosaicPattern> all = allPatterns();
    return all.at(qBound(0, index, all.size() - 1));
}

QString patternName(MosaicPattern p)
{
    // 表里存的是中文原文；没装翻译器时 translate() 原样返回，所以中文界面零成本。
    return QCoreApplication::translate("Mosaic", patternDef(p).name);
}

double patternAspect(MosaicPattern p)
{
    return patternDef(p).aspect;
}

int patternKind(MosaicPattern p)
{
    return patternDef(p).kind;
}

bool patternIsParquet(MosaicPattern p)
{
    return patternDef(p).kind == 3;
}

QPair<int, int> parquetGroupCounts(MosaicPattern p)
{
    return parquetCounts(p);
}

QPair<int, int> mixedBandCounts(MosaicPattern p)
{
    return mixedBandCycle(p);
}

// 花式能否走参考软件同款的 45° 斜排 —— 推导见 planCellList kind == 3 段：斜排格点对**任意 N:M**
// 1:1 横竖同形，两者都退回竖版条带 + 横版铺砖的兜底排布。
bool parquetUsesDiagonal(MosaicPattern p, TileAspect aspect)
{
    if (patternDef(p).kind != 3)
        return false;
    int pu = 4, qu = 3;
    tileAspectUnits(aspect, pu, qu);
    return pu == qu + 1;
}

QString tileAspectName(TileAspect v)
{
    switch (v) {
    case TileAspect::Ar4_3: return QStringLiteral("4:3");
    case TileAspect::Ar3_2: return QStringLiteral("3:2");
    case TileAspect::Ar16_9: return QStringLiteral("16:9");
    case TileAspect::Ar1_1: return QStringLiteral("1:1");
    }
    return QStringLiteral("4:3");
}

double tileAspectValue(TileAspect v)
{
    switch (v) {
    case TileAspect::Ar4_3: return 4.0 / 3.0;
    case TileAspect::Ar3_2: return 3.0 / 2.0;
    case TileAspect::Ar16_9: return 16.0 / 9.0;
    case TileAspect::Ar1_1: return 1.0;
    }
    return 4.0 / 3.0;
}

double patternBaseAspect(const MosaicParams &p)
{
    return qMax(0.05, tileAspectValue(p.tileAspect));
}


QString imageCompareName(ImageCompare v)
{
    switch (v) {
    case ImageCompare::Best: return QCoreApplication::translate("Mosaic", "最佳品质");
    case ImageCompare::Stronger: return QCoreApplication::translate("Mosaic", "较强");
    case ImageCompare::Weaker: return QCoreApplication::translate("Mosaic", "较弱");
    }
    return QCoreApplication::translate("Mosaic", "最佳品质");
}

QString imageDetailName(ImageDetail v)
{
    switch (v) {
    case ImageDetail::Automatic: return QCoreApplication::translate("Mosaic", "自动");
    case ImageDetail::None: return QCoreApplication::translate("Mosaic", "无细节");
    case ImageDetail::VeryLow: return QCoreApplication::translate("Mosaic", "极低细节");
    case ImageDetail::Low: return QCoreApplication::translate("Mosaic", "低细节");
    case ImageDetail::Medium: return QCoreApplication::translate("Mosaic", "中等细节");
    case ImageDetail::High: return QCoreApplication::translate("Mosaic", "高细节");
    case ImageDetail::VeryHigh: return QCoreApplication::translate("Mosaic", "超高细节");
    case ImageDetail::Maximum: return QCoreApplication::translate("Mosaic", "最高细节");
    }
    return QCoreApplication::translate("Mosaic", "自动");
}

int imageDetailShortlist(ImageDetail v)
{
    switch (v) {
    case ImageDetail::None: return 1;
    case ImageDetail::VeryLow: return 8;
    case ImageDetail::Low: return 16;
    case ImageDetail::Medium: return 32;
    case ImageDetail::High: return 64;
    case ImageDetail::VeryHigh: return 128;
    case ImageDetail::Maximum: return 1 << 30;
    case ImageDetail::Automatic: break;
    }
    return kShortlist;
}

QString mosaicProcessingName(MosaicProcessing v)
{
    switch (v) {
    // 文案照抄原版下拉（手册 p.18 的节标题：High Quality / Faster / Custom Tile Variants）
    case MosaicProcessing::HighQuality: return QCoreApplication::translate("Mosaic", "高品质");
    case MosaicProcessing::Faster: return QCoreApplication::translate("Mosaic", "快速");
    case MosaicProcessing::CustomVariants:
        return QCoreApplication::translate("Mosaic", "自定义镶元变体");
    }
    return QCoreApplication::translate("Mosaic", "高品质");
}

QString tileGroupKey(const QString &filePath)
{
    // 手册 p.14：原名后加**三个下划线**接变体名（Lizard.jpg + Lizard___Rotated45.jpg + …）
    // 三张算「同一张图」的变体 ⇒ 分组键 = 第一个 `___` 之前的部分。
    const QString stem = QFileInfo(filePath).completeBaseName();
    const int i = stem.indexOf(QStringLiteral("___"));
    return i > 0 ? stem.left(i) : stem;
}

QString colorPriorityName(ColorChangePriority v)
{
    switch (v) {
    case ColorChangePriority::HighTile: return QCoreApplication::translate("Mosaic", "高镶元品质");
    case ColorChangePriority::GoodTile: return QCoreApplication::translate("Mosaic", "较好的镶元品质");
    case ColorChangePriority::Balanced: return QCoreApplication::translate("Mosaic", "均衡的");
    case ColorChangePriority::GoodDetail: return QCoreApplication::translate("Mosaic", "较好细节的");
    case ColorChangePriority::HighDetail: return QCoreApplication::translate("Mosaic", "高细节的");
    }
    return QCoreApplication::translate("Mosaic", "均衡的");
}

double colorPriorityScale(ColorChangePriority v)
{
    switch (v) {
    case ColorChangePriority::HighTile: return 0.55;
    case ColorChangePriority::GoodTile: return 0.80;
    case ColorChangePriority::Balanced: return 1.00;
    case ColorChangePriority::GoodDetail: return 1.25;
    case ColorChangePriority::HighDetail: return 1.50;
    }
    return 1.0;
}

QString tileOrderName(TileOrder v)
{
    switch (v) {
    case TileOrder::Folder: return QCoreApplication::translate("Mosaic", "文件夹");
    case TileOrder::Sequential: return QCoreApplication::translate("Mosaic", "序列");
    case TileOrder::SequentialDate: return QCoreApplication::translate("Mosaic", "按日期");
    case TileOrder::Random: return QCoreApplication::translate("Mosaic", "随机");
    }
    return QCoreApplication::translate("Mosaic", "文件夹");
}

QString borderColorName(BorderColor v)
{
    switch (v) {
    case BorderColor::Black: return QCoreApplication::translate("Mosaic", "黑色");
    case BorderColor::White: return QCoreApplication::translate("Mosaic", "白色");
    case BorderColor::Red: return QCoreApplication::translate("Mosaic", "红色");
    case BorderColor::Blue: return QCoreApplication::translate("Mosaic", "蓝色");
    case BorderColor::Green: return QCoreApplication::translate("Mosaic", "绿色");
    case BorderColor::Yellow: return QCoreApplication::translate("Mosaic", "黄色");
    case BorderColor::Orange: return QCoreApplication::translate("Mosaic", "橙色");
    case BorderColor::Cyan: return QCoreApplication::translate("Mosaic", "青色");
    case BorderColor::Purple: return QCoreApplication::translate("Mosaic", "紫色");
    case BorderColor::Gray: return QCoreApplication::translate("Mosaic", "灰色");
    case BorderColor::Custom: return QCoreApplication::translate("Mosaic", "自定义");
    }
    return QCoreApplication::translate("Mosaic", "黑色");
}

QColor borderColorValue(BorderColor v)
{
    switch (v) {
    case BorderColor::Black: return QColor(0, 0, 0);
    case BorderColor::White: return QColor(255, 255, 255);
    case BorderColor::Red: return QColor(220, 40, 40);
    case BorderColor::Blue: return QColor(40, 90, 220);
    case BorderColor::Green: return QColor(30, 160, 60);
    case BorderColor::Yellow: return QColor(240, 210, 40);
    case BorderColor::Orange: return QColor(240, 140, 30);
    case BorderColor::Cyan: return QColor(40, 190, 200);
    case BorderColor::Purple: return QColor(140, 60, 190);
    case BorderColor::Gray: return QColor(140, 140, 140);
    case BorderColor::Custom: break;
    }
    return QColor(Qt::black);
}

QColor borderColorResolved(const MosaicParams &p)
{
    if (p.borderColor == BorderColor::Custom)
        return p.borderCustom;
    return borderColorValue(p.borderColor);
}

// 下拉的展示顺序：无损在前、有损按品质降序。列不列得出去由 ImageIO::canSaveSuffix 决定。
const OutFileFormat *outFormatOrder(int *count)
{
    // 展示顺序和枚举值是两回事：后者存进 config 动不得，前者只是给人看的先后。
    static constexpr OutFileFormat kOrder[] = {
        OutFileFormat::Png, OutFileFormat::Webp, OutFileFormat::Tiff, OutFileFormat::Psd,
        OutFileFormat::Bmp, OutFileFormat::Ppm,
        OutFileFormat::Jpg100, OutFileFormat::Jpg95, OutFileFormat::Jpg80,
        OutFileFormat::Jpg60, OutFileFormat::Jpg40,
    };
    if (count != nullptr)
        *count = int(sizeof(kOrder) / sizeof(kOrder[0]));
    return kOrder;
}

// 档位名称：JPG 那几档的措辞照抄原版下拉；PNG / WebP 是原版没有、按同一句式补的
QString outFormatName(OutFileFormat v)
{
    switch (v) {
    case OutFileFormat::Png: return QCoreApplication::translate("Mosaic", "无损 (.PNG)");
    case OutFileFormat::Webp: return QCoreApplication::translate("Mosaic", "网页 (.WebP  80%)");
    case OutFileFormat::Tiff: return QCoreApplication::translate("Mosaic", "无损 (.TIFF)");
    case OutFileFormat::Psd: return QCoreApplication::translate("Mosaic", "Photoshop (.PSD)");
    case OutFileFormat::Bmp: return QCoreApplication::translate("Mosaic", "最佳品质 (.BMP)");
    case OutFileFormat::Ppm: return QCoreApplication::translate("Mosaic", "最佳品质 (.PPM)");
    case OutFileFormat::Jpg100: return QCoreApplication::translate("Mosaic", "超高品质 (.JPG  100%)");
    case OutFileFormat::Jpg95: return QCoreApplication::translate("Mosaic", "高品质 (.JPG  95%)");
    case OutFileFormat::Jpg80: return QCoreApplication::translate("Mosaic", "较高品质 (.JPG  80%)");
    case OutFileFormat::Jpg60: return QCoreApplication::translate("Mosaic", "一般品质 (.JPG  60%)");
    case OutFileFormat::Jpg40: return QCoreApplication::translate("Mosaic", "低品质 (.JPG  40%)");
    }
    return QCoreApplication::translate("Mosaic", "高品质 (.JPG  95%)");
}

QString outFormatSuffix(OutFileFormat v)
{
    switch (v) {
    case OutFileFormat::Png: return QStringLiteral("png");
    case OutFileFormat::Webp: return QStringLiteral("webp");
    case OutFileFormat::Tiff: return QStringLiteral("tiff");
    case OutFileFormat::Psd: return QStringLiteral("psd");
    case OutFileFormat::Bmp: return QStringLiteral("bmp");
    case OutFileFormat::Ppm: return QStringLiteral("ppm");
    case OutFileFormat::Jpg100:
    case OutFileFormat::Jpg95:
    case OutFileFormat::Jpg80:
    case OutFileFormat::Jpg60:
    case OutFileFormat::Jpg40: return QStringLiteral("jpg");
    }
    return QStringLiteral("jpg");
}

int outFormatQuality(OutFileFormat v)
{
    switch (v) {
    case OutFileFormat::Jpg100: return 100;
    case OutFileFormat::Jpg95: return 95;
    case OutFileFormat::Jpg80: return 80;
    case OutFileFormat::Jpg60: return 60;
    case OutFileFormat::Jpg40: return 40;
    case OutFileFormat::Webp: return 80;
    case OutFileFormat::Png:
    case OutFileFormat::Tiff:
    case OutFileFormat::Psd:
    case OutFileFormat::Bmp:
    case OutFileFormat::Ppm: break;
    }
    return -1;
}

QString subdirModeName(SubdirMode v)
{
    switch (v) {
    case SubdirMode::None: return QCoreApplication::translate("Mosaic", "不建立子目录");
    case SubdirMode::Create: return QCoreApplication::translate("Mosaic", "建立一个子目录");
    case SubdirMode::New: return QCoreApplication::translate("Mosaic", "新建一个子目录");
    }
    return QCoreApplication::translate("Mosaic", "不建立子目录");
}

QString fileNameModeName(FileNameMode v)
{
    return v == FileNameMode::New ? QCoreApplication::translate("Mosaic", "保存一个新的马赛克图")
                                  : QCoreApplication::translate("Mosaic", "覆盖当前的马赛克图");
}

QString splitUnitName(SplitUnit v)
{
    switch (v) {
    case SplitUnit::Pixel: return QCoreApplication::translate("Mosaic", "像素");
    case SplitUnit::Tiles: return QCoreApplication::translate("Mosaic", "镶元数");
    case SplitUnit::ColumnsRows: return QCoreApplication::translate("Mosaic", "行列数");
    }
    return QCoreApplication::translate("Mosaic", "像素");
}

QString tileDirModeName(TileDirMode v)
{
    switch (v) {
    case TileDirMode::Include: return QCoreApplication::translate("Mosaic", "含子目录");
    case TileDirMode::OnlyRoot: return QCoreApplication::translate("Mosaic", "仅本目录");
    case TileDirMode::Exclude: return QCoreApplication::translate("Mosaic", "排除指定");
    }
    return QCoreApplication::translate("Mosaic", "含子目录");
}

QString finalActionName(FinalAction v)
{
    switch (v) {
    case FinalAction::Ask: return QCoreApplication::translate("Mosaic", "询问");
    case FinalAction::OpenFolder: return QCoreApplication::translate("Mosaic", "打开文件夹");
    case FinalAction::Nothing: return QCoreApplication::translate("Mosaic", "无动作");
    }
    return QCoreApplication::translate("Mosaic", "询问");
}

QString procPriorityName(ProcPriority v)
{
    switch (v) {
    case ProcPriority::Lowest: return QCoreApplication::translate("Mosaic", "最低");
    case ProcPriority::VeryLow: return QCoreApplication::translate("Mosaic", "很低");
    case ProcPriority::Low: return QCoreApplication::translate("Mosaic", "低");
    case ProcPriority::Lower: return QCoreApplication::translate("Mosaic", "较低");
    case ProcPriority::Normal: return QCoreApplication::translate("Mosaic", "普通");
    case ProcPriority::High: return QCoreApplication::translate("Mosaic", "高");
    case ProcPriority::Higher: return QCoreApplication::translate("Mosaic", "较高");
    case ProcPriority::Highest: return QCoreApplication::translate("Mosaic", "最高");
    }
    return QCoreApplication::translate("Mosaic", "最低");
}

QString tileAreaName(TilePriorityArea v)
{
    switch (v) {
    case TilePriorityArea::CenterWide: return QCoreApplication::translate("Mosaic", "中央 宽");
    case TilePriorityArea::CenterStrong: return QCoreApplication::translate("Mosaic", "中央 强");
    case TilePriorityArea::CenterSmall: return QCoreApplication::translate("Mosaic", "中央 小");
    case TilePriorityArea::Edge: return QCoreApplication::translate("Mosaic", "边缘");
    case TilePriorityArea::All: return QCoreApplication::translate("Mosaic", "全部");
    case TilePriorityArea::None: return QCoreApplication::translate("Mosaic", "无");
    }
    return QCoreApplication::translate("Mosaic", "中央 宽");
}


} // namespace algo
