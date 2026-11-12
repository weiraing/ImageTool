#pragma once

#include <QColor>
#include <QImage>
#include <QLineF>
#include <QRect>
#include <QRegion>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

class QThreadPool;

// 马赛克拼图（照片马赛克）：用一堆小照片（镶元）拼出目标大图；参数模型对齐参考软件
// ⚠️ 原版的网页 / 文字报告 / Deep Zoom 瓦片、视频相关项、「有键但算法不读」的项
namespace algo {

struct MosaicParams;


// 长度单位。**顺序 = 原版「马赛克图尺寸」下拉里各单位出现的先后**（厘米/英寸/英尺/米/像素/兆像素/块镶元/蒙板文件）。
// Tiles = 总块数；MaskFile = 画布尺寸由蒙板图决定（原版手册原文），走不规则马赛克。
enum class LenUnit { Cm, Inch, Feet, M, Pixel, MegaPixel, Tiles, MaskFile };
QString lenUnitName(LenUnit u);
QString lenUnitSuffix(LenUnit u);
double lenToCm(double v, LenUnit u);
double pixelToLen(double px, LenUnit u, int dpi);

enum class ResUnit { Ppi, Dpi };
QString resUnitName(ResUnit u);

// 镶元尺寸的表示方式（原版 TileUnit）。
// **顺序 = 原版「镶元尺寸」下拉里单位的先后**（厘米 / 英寸 / 像素 / 块镶元 / 块镶元 x 行）
enum class TileUnit { Cm, Inch, Pixel, Tiles, TilesPerRow };
QString tileUnitName(TileUnit u);


// 「马赛克图尺寸」下拉框。原版 29 项 = 17 具名预设 + 7 自定义占位 + 3 视频预设（不做，见文件头 ⚠️）
// +「www × hhh 英寸」+「蒙板文件」；自定义占位收成一个 Custom（单位交给「尺寸单位」下拉）⇒ 19 具名 + Custom。
enum class MosaicPaper {
    LetterA4, A3, Inch20, Feet3, Feet6, Cm50, M1, M2,
    Px5000, Px10000, Mp50, Mp100, Mp200, Mp500, Mp10000,
    Tiles30, Tiles50,
    WwwHhhInch,
    MaskFile, Custom
};

// 一个预设 = 单位 + 宽 + 高（原版就是这么存的：MosaicSizeUnit / Width / Height）
struct PaperPreset {
    LenUnit unit = LenUnit::Cm;
    double width = 0.0;
    double height = 0.0;
    bool keepUser = false;
};
PaperPreset paperPreset(MosaicPaper paper);
QString paperName(MosaicPaper paper);

// 「（N行）」= **错缝循环长度**：每下一条带格线右移 cw/N，走满 N 条回到对齐（N **不**改行列数与块数）。
//   ⚠️ 斜排只对「宽高比 pu:qu 且 pu == qu+1」（4:3、3:2）闭合，16:9 / 1:1 退回竖版条带 + 横版铺砖（parquetUsesDiagonal）。
enum class MosaicPattern {
    Landscape, Landscape2, Landscape3, Landscape5,
    Portrait, Portrait2, Portrait3, Portrait5,
    Parquet11, Parquet21, Parquet31, Parquet51,
    Parquet12, Parquet13, Parquet15,
    Mixed11, Mixed12, Mixed13, Mixed15, Mixed18, Mixed21, Mixed31, Mixed51,
    Mixed2_11, Mixed2_12, Mixed2_13, Mixed2_15, Mixed2_18, Mixed2_21, Mixed2_31, Mixed2_51
};

QVector<MosaicPattern> allPatterns();
// 样式下拉里第 index 项对应的样式。⚠️ 下拉顺序是**原版下拉的顺序**（免费版 21 项 + 大礼包 10 项），
// 与 MosaicPattern 枚举值**不是一一对应** —— userData / ini / 预设存的都是**下标**，取值一律走这里。
MosaicPattern patternAt(int index);
QString patternName(MosaicPattern p);
// 原版「大礼包」分隔线在样式下拉里的位置（0 基下标；之前免费版 21 项，之后 10 项属「大礼包」）。
int patternBonusPackIndex();
// 该样式**自身编码**的宽高比（宽/高）：竖版系列 < 1、横版系列 > 1，混合标签的 N:M 即此几何比例。
// ⚠️ 它**不决定镶元形状** —— 镶元形状只看「镶元宽高比」(patternBaseAspect)；花式的 N:M 是每行块数循环。
double patternAspect(MosaicPattern p);
int patternKind(MosaicPattern p);
// 是不是「花式」（N横 M竖）—— 斜排或竖版条带，块数**不等于** cols × rows，
bool patternIsParquet(MosaicPattern p);

// 原版启动选程序版本就是在选它：AndreaMosaic = 4:3 通用、Cinescope = 16:9 电影帧、DSLR = 3:2 单反、Square = 1:1。
enum class TileAspect { Ar4_3, Ar3_2, Ar16_9, Ar1_1 };
QString tileAspectName(TileAspect v);
double tileAspectValue(TileAspect v);
// 花式「N横 M竖」的两个块数（供诊断工具核对块数比，别用 patternAspect 反推）。
QPair<int, int> parquetGroupCounts(MosaicPattern p);
// 混合「N横 M竖」的带循环：每 (k 条横版带 + m 条竖版带) 一循环（同样别反推）。
QPair<int, int> mixedBandCounts(MosaicPattern p);
bool parquetUsesDiagonal(MosaicPattern p, TileAspect aspect);
// 实际生效的基准宽高比 —— **恒等于「镶元宽高比」**；样式名里的 N:M 不改变镶元形状（花式/混合也一样）。
double patternBaseAspect(const MosaicParams &p);


// 原版「图像反差」共 3 档，顺序照抄原版下拉：最佳品质 / 较强 / 较弱
enum class ImageCompare { Best, Stronger, Weaker };
QString imageCompareName(ImageCompare v);

enum class ImageDetail { Automatic, None, VeryLow, Low, Medium, High, VeryHigh, Maximum };
QString imageDetailName(ImageDetail v);
// 粗筛保留的候选素材数（原版「图像细节」）
int imageDetailShortlist(ImageDetail v);

// 原版「处理模式」(MosaicProcessing)：手册 p.18「This option specify how the images are selected」
// Faster = 逐块就地取最优、省内存；CustomVariants = HQ 之上 + `名字___变体.jpg` 分组（同名一组算同一张图）。
enum class MosaicProcessing { HighQuality, Faster, CustomVariants };
QString mosaicProcessingName(MosaicProcessing v);

// 自定义镶元变体的分组键：`Lizard___Rotated45.jpg` → `Lizard`；没有 `___` 时返回去扩展名的文件名（文件自己一组）。
// ⚠️ 分组只在 CustomVariants 下生效；另两档每个文件都算独立素材（手册：High Quality / Faster 会当三张不同图）。
QString tileGroupKey(const QString &filePath);

// 原版「颜色权值修改」共 5 档，顺序照抄原版下拉：
enum class ColorChangePriority { HighTile, GoodTile, Balanced, GoodDetail, HighDetail };
QString colorPriorityName(ColorChangePriority v);
double colorPriorityScale(ColorChangePriority v);

// 「使用全部图片」时的放置顺序（原版没有这个下拉，是本工具自加的）
enum class TileOrder { Folder, Sequential, SequentialDate, Random };
QString tileOrderName(TileOrder v);

// 原版「边框颜色」共 11 项，顺序照抄原版下拉（黑/白/红/蓝/绿/黄/橙/青/紫/灰/自定义）。
// ⚠️ **原版没有「无边框」** —— 它是「边框尺寸」下拉的第一项（BorderSizeWidth = 0），本工具由「尺寸 = 0」表示。
enum class BorderColor { Black, White, Red, Blue, Green, Yellow, Orange, Cyan, Purple, Gray, Custom };
QString borderColorName(BorderColor v);
QColor borderColorValue(BorderColor v);
QColor borderColorResolved(const MosaicParams &p);

// 原版「文件格式」下拉 25 项，本工具做真写得出去的 11 项：BMP / PPM / 5 档 JPG（Qt 原生）、
// PNG 与 WebP（原版没有：无损 / 同画质更小）、TIFF / PSD（Qt 无 TIFF 插件，走 core/io/TiffPsdCodec 自研编码器）。
enum class OutFileFormat {
    Png, Webp, Bmp, Ppm,
    Jpg100, Jpg95, Jpg80, Jpg60, Jpg40,                         // 原版的品质档
    Tiff, Psd
};
// 下拉的展示顺序：无损在前、有损按品质降序。枚举值不变，只是列出的先后不同。
const OutFileFormat *outFormatOrder(int *count);
QString outFormatName(OutFileFormat v);
QString outFormatSuffix(OutFileFormat v);
int outFormatQuality(OutFileFormat v);

// 原版 MosaicSubdirectory 共 3 种：不建立 / 建立一个 / 新建一个子目录
enum class SubdirMode { None, Create, New };
QString subdirModeName(SubdirMode v);

// 原版 MosaicFilename 共 2 种：保存一个新的马赛克图 / 覆盖当前的马赛克图
enum class FileNameMode { New, Overwrite };
QString fileNameModeName(FileNameMode v);

// 原版 Split Mosaic：成品切成多张时，宽/高按 像素 / 镶元数 / 行列数 三种口径指定（原版手册）。
enum class SplitUnit { Pixel, Tiles, ColumnsRows };
QString splitUnitName(SplitUnit v);

// 原版 Tile Images Window 的目录列表口径（本工具只处理静态图片，保留三种语义）：
// Include = 目录 + 全部子目录（原版默认）；OnlyRoot = 只扫本目录；Exclude = 目录 + 子目录但排除「排除目录」。
enum class TileDirMode { Include, OnlyRoot, Exclude };
QString tileDirModeName(TileDirMode v);

enum class FinalAction { Ask, OpenFolder, Nothing };
QString finalActionName(FinalAction v);

enum class ProcPriority { Lowest, VeryLow, Low, Lower, Normal, High, Higher, Highest };
QString procPriorityName(ProcPriority v);

enum class TilePriorityArea { CenterWide, CenterStrong, CenterSmall, Edge, All, None };
QString tileAreaName(TilePriorityArea v);


struct MosaicParams {
    MosaicPaper paper = MosaicPaper::A3;
    LenUnit sizeUnit = LenUnit::Cm;
    double sizeWidth = 42.0;
    double sizeHeight = 29.0;
    ResUnit resUnit = ResUnit::Ppi;
    int resolution = 300;

    TileUnit tileUnit = TileUnit::TilesPerRow;
    double tileSize = 40.0;
    MosaicPattern pattern = MosaicPattern::Landscape;
    TileAspect tileAspect = TileAspect::Ar4_3;   // 原版靠 4 个可执行文件提供

    int halfTilePercent = 0;
    int quarterTilePercent = 0;
    int duplicateLimit = 0;
    int duplicateSpacing = 3;
    int colorChange = 30;
    ColorChangePriority colorPriority = ColorChangePriority::Balanced;

    bool vOriginal = true;
    bool vMirror = true;
    bool vFlipVertically = false;
    bool vRotate90 = true;
    bool vRotate180 = false;
    bool vRotate270 = true;
    // false = 铺满格子后居中裁掉多余边缘（不形变）。花式/收边块的宽高比与镶元不一致时，
    //         差值靠**裁切**消化而不是压扁，这是本模块的默认行为。
    bool integralTiles = false;

    ImageCompare imageCompare = ImageCompare::Best;
    ImageDetail imageDetail = ImageDetail::Automatic;
    // 原版默认 MosaicProcessing = standard（= High Quality 档，见枚举注释）
    MosaicProcessing processing = MosaicProcessing::HighQuality;
    bool useAllImages = false;
    TileOrder tileOrder = TileOrder::Folder;
    TilePriorityArea tileArea = TilePriorityArea::CenterWide;
    int weightRed = 1;
    int weightGreen = 1;
    int weightBlue = 1;
    int mediumDetail = -1;

    // 原版默认 BorderColor = 0（黑色）+ BorderSizeWidth = 0 → 实际不描边
    BorderColor borderColor = BorderColor::Black;
    QColor borderCustom = QColor(120, 120, 120);
    LenUnit borderUnit = LenUnit::Pixel;           // BorderSizeUnit（原版只有 像素/英寸/厘米）
    double borderSize = 0.0;

    // 原版默认 FileFormat = 96 → 对应「高品质 (.JPG 95%)」
    OutFileFormat fileFormat = OutFileFormat::Jpg95;
    SubdirMode subdir = SubdirMode::None;
    FileNameMode fileNameMode = FileNameMode::New;
    bool individualTiles = false;
    bool splitMosaic = false;
    SplitUnit splitUnit = SplitUnit::Pixel;          // Split Mosaic 的宽高口径
    int splitWidth = 0;
    int splitHeight = 0;
    bool createMaskFile = false;

    TileDirMode tileDirMode = TileDirMode::Include;
    QStringList excludeDirs;

    int threadCount = 0;
    int memoryMaxMB = 1500;
    ProcPriority priority = ProcPriority::Lowest;
    bool tileListLoad = false;
    bool tileListSave = false;
    FinalAction finalAction = FinalAction::Ask;

    double sourceAspect = 0.0;
    unsigned seed = 20261003;

    QString maskPath;
    QSize maskSize;
    // 蒙板分块后最大一块的像素尺寸 —— 素材库按它载入，避免镶元被放大到糊
    QSize maskMaxRegion;
    int maskRegions = 0;

    QSize limitSize() const;
    QSize outputSize() const;
    QSize tilePixelSize() const;
    QSize tilePixelSizeLimit() const;
};

QSize mosaicOutputSize(double wCm, double hCm, int dpi);

QSize mosaicTileSize(const QSize &output, int tilesPerRow, double aspect);

// 实际行数（按镶元高把画布整除，避免底部留缝）
int mosaicRows(const QSize &output, const QSize &tile);

// 把 D4 群的一个元素编号映射成变换矩阵。0..3 = 原图/旋90/旋180/旋270，4..7 = 各再叠加一次水平镜像（6 == 垂直翻转）。
// ⚠️ **特征提取与最终绘制必须用同一个变换**，否则匹配出来的朝向和画出来的不一致。
QTransform mosaicVariantTransform(int variant);

QVector<int> mosaicEnabledVariants(const MosaicParams &p);


struct MosaicTileSource {
    QString path;
    QString groupKey;
    QImage image;
    QVector<float> feature;       // 8×8×3 采样，用于内容相似度
    // 8 个变形各自的 8×8×3 特征。载入时就把「8×8 采样图」按同一个变换矩阵转一遍再读，
    QVector<QVector<float>> variantFeature;
    float avg[3] = {0.f, 0.f, 0.f};
    // 「放置顺序」的两种排序键，扫目录时顺手记下（载入后库里按文件名排，不能靠下标推回来）：
    int scanSeq = 0;
    qint64 mtimeMs = 0;
};

// 素材库：把一个目录下的图片全部载入并预处理成镶元。
// 载入时就把原图缩到镶元尺寸并丢弃原图 —— 否则几百张原图会把内存吃光。
class MosaicLibrary
{
public:
    // 哪些后缀算图片由 core/io/FileScan 统一决定（algo::imageSuffixes()）；maxTiles 兜住超大目录；tileSize 变化需重载。
    // mode/excludeDirs = 原版 Tile Images Window 的目录列表口径（含子目录 / 仅本目录 / 排除指定）。
    bool loadFromFolder(const QString &dir, const QSize &tileSize, int maxTiles = 4000,
                        const std::function<bool(int, int)> &progress = {},
                        const std::function<bool()> &cancel = {},
                        TileDirMode mode = TileDirMode::Include,
                        const QStringList &excludeDirs = {},
                        QThreadPool *pool = nullptr);
    // 只保留 paths 里列出的素材（配合原版的「载入镶元列表」）。
    // paths 为空、或一个都没匹配上时保持原样 —— 否则用户一勾就把库清空了。
    void filterByPaths(const QStringList &paths);
    void clear();

    int count() const { return tiles_.size(); }
    const QVector<MosaicTileSource> &tiles() const { return tiles_; }
    const QString &folder() const { return folder_; }
    const QStringList &skipped() const { return skipped_; }
    QSize tileSize() const { return tileSize_; }

private:
    QVector<MosaicTileSource> tiles_;
    QStringList skipped_;
    QString folder_;
    QSize tileSize_;
};


struct MosaicPlacement {
    int tile = -1;
    int variant = 0;
    QRect rect;
    int shift[3] = {0, 0, 0};
    QRegion shape;
};

struct MosaicResult {
    QImage image;
    QVector<MosaicPlacement> placements;
    int cells = 0;
    int usedTiles = 0;
    QString error;
};

MosaicResult buildMosaic(const QImage &source, const MosaicLibrary &lib,
                         const MosaicParams &params,
                         const std::function<bool(int, int)> &progress = {},
                         const std::function<bool()> &cancel = {},
                         const QImage &mask = QImage());

// 生成蒙板（原版 CreateMaskFile）：每个格子的亮度 = 该格平均亮度，
QImage buildMaskImage(const MosaicResult &result, const MosaicParams &params);

// 相邻格共边只出现一次（同一条线上的线段按区间求并集，15×6 网格 = 6×16 + 7×15 条线）。
// ⚠️ 必须并集而不是「整段相等才去重」：花式/混合竖版长边压在横版一串边的延长线上，叠画两遍就是更深的线。
QVector<QLineF> planGridLines(const MosaicParams &params, const QSize &out,
                              const QImage &mask = QImage(), int maxLines = 6000);

// 一块镶元在画布上占的格子。**只有诊断工具（griddump）会用到** —— 验证「不交叠」「横竖块数比例」
// 两条硬约束（只给格线验不出来：两块重叠时多出的边混在一堆线里看不出来）。
struct MosaicCell {
    QRect rect;
    bool portrait = false;
};
QVector<MosaicCell> planCells(const MosaicParams &params, const QSize &out,
                              const QImage &mask = QImage());

struct MaskRegion {
    QRect bounds;
    QRegion shape;
    QColor color;
};

QVector<MaskRegion> analyzeMask(const QImage &mask, const QSize &output, int minArea = 24);

struct MosaicInfo {
    QSize limitSize;
    QSize outputSize;
    QSize tileSize;
    int cols = 0;
    int rows = 0;
    int totalCells = 0;
    int baseCells = 0;
    int halfCells = 0;
    int quarterCells = 0;
    double fileSizeMB = 0.0;
    int tileCount = 0;
    QString patternName;
};

MosaicInfo mosaicInfo(const MosaicParams &params, int libraryCount);

}
