#pragma once

#include <QColor>
#include <QImage>
#include <QLineF>
#include <QRect>
#include <QRegion>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

// 马赛克拼图（照片马赛克）：用一堆小照片（镶元）拼出目标大图。
// 复刻参考软件 AndreaMosaic（中文封装版「图片以马赛克拼图生成」）的参数与行为。
//
// 参数模型完全对齐原版设置文件 `AndreaMosaicSettings12x9.txt` 的键：
//   MosaicSizeUnit/Width/Height、ResolutionUnit/Size、TileUnit/Size、MultiSize2/4、
//   TileDuplication、DuplicateSpacing、Pattern、ColorChange、TileVariants、
//   ImageCompare、ImageDetail、ColorChangePriority、UseAllImages、
//   FileFormat、MosaicDirectory/Subdirectory/Filename、
//   IndividualTiles、SplitMosaic、CreateMaskFile、IntegralTiles、
//   BorderColor/SizeUnit/SizeWidth、Advanced.Options.*、Advanced.ImageCompare.*
// ⚠️ 原版的 WebPageSize（网页）、TextReport（文字报告）、Deep Zoom Composer（瓦片
//    金字塔）三项附加产物按用户要求不做：它们只多存文件、不参与拼图画面。
// ⚠️ 本工具只做静态图片马赛克：原版的视频相关项（ConsecutiveFrames、视频预设尺寸、
//    .AVI 输出、从影片提取帧的处理模式）一律不实现，对应参数与下拉条目都不存在。
// ⚠️ 原版还有几个「设置文件里有键、但本实现的算法从不读取」的项（MemoryBlockSizeMB
//    分块粒度、TilePrioritySize、MosaicFastPreview、MosaicProcessing 的品质档位），
//    界面上留着一个改了没反应的开关更糟 —— 这些键在本工具里不存在，读到旧预设也会被忽略。
namespace algo {

struct MosaicParams;   // 定义在文件后半（patternBaseAspect 需要引用）

// ---- 单位 --------------------------------------------------------------

// 长度单位。**顺序 = 原版「马赛克图尺寸」下拉里各单位出现的先后**
// （厘米 / 英寸 / 英尺 / 米 / 像素 / 兆像素 / 块镶元 / 蒙板文件）。
// 后三项不是长度：
//   MegaPixel —— 原版手册：写 5000 PX 时是最长边上限，写 50 MP 时是**总像素数**
//                 （宽 × 高），两者语义不同，所以单独一项而不是换算关系；
//   Tiles     —— 整张成品一共多少块镶元（宽 × 高 = 总块数）；
//   MaskFile  —— 原版手册「Set the parameter Mosaic Size to the value Maskfile」，
//                 画布尺寸改由蒙板图决定，走不规则马赛克（每块同色区域一块镶元）。
enum class LenUnit { Cm, Inch, Feet, M, Pixel, MegaPixel, Tiles, MaskFile };
QString lenUnitName(LenUnit u);       // 厘米 / 英寸 / 英尺 / 米 / 像素 / 兆像素 / 块镶元 / 蒙板文件
QString lenUnitSuffix(LenUnit u);     // cm / in / ft / m / px / MP / tile / mask
// 长度换算成厘米；Pixel / MegaPixel / Tiles / MaskFile 无意义（返回 0）
double lenToCm(double v, LenUnit u);
// 像素数 → 该单位的数值（Pixel 直接返回像素数）
double pixelToLen(double px, LenUnit u, int dpi);

enum class ResUnit { Ppi, Dpi };
QString resUnitName(ResUnit u);

// 镶元尺寸的表示方式（原版 TileUnit）。
// **顺序 = 原版「镶元尺寸」下拉里单位的先后**（厘米 / 英寸 / 像素 / 块镶元 / 块镶元 x 行）
enum class TileUnit { Cm, Inch, Pixel, Tiles, TilesPerRow };
QString tileUnitName(TileUnit u);

// ---- 画布规格 ----------------------------------------------------------

// 「马赛克图尺寸」下拉框。原版共 29 项 = 17 个具名预设
// （信笺/A4、A3、20 英寸、3 英尺、6 英尺、50 厘米、1 米、2 米、5000 像素、10000 像素、
//   50/100/200/500/10000 兆像素、30/50 块镶元）
// + 7 个自定义占位（nnnn 厘米/英寸/英尺/米/像素/兆像素/块镶元）
// + 3 个视频预设（见文件头 ⚠️，不做）+「www × hhh 英寸」+「蒙板文件」。
// 这里把 7 个自定义占位收成一个 Custom（单位交给「尺寸单位」下拉），
// 于是 19 个具名预设 + Custom。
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
    bool keepUser = false;   // Custom：保留用户当前填的单位与宽高
};
PaperPreset paperPreset(MosaicPaper paper);
QString paperName(MosaicPaper paper);

// ---- 镶元样式（原版 Pattern，共 31 项 + 1 条分隔线）--------------------
//   横版 / 竖版                     —— 横向条带，每带一行镶元；竖版整幅真 90° 转置
//                                      （列数 = 横版的 A 倍、带高 ≈ 横版的格宽），不是把格拉高
//   横版（N行）/ 竖版（N行）        —— **错缝循环长度**：每往下一条带，整条带格线右移 cw/N，
//                                      走满 N 条回到与画布左边缘对齐（第 r 条带左移
//                                      ((N−1) − r mod N)·cw/N）。N **不**改变行列数与块数
//   花式（N横 M竖）                 —— 参考软件同款的 **45° 斜排**：竖版沿对角线成串走位，
//                                      横版挤在竖版串剩下的空隙里，每行水平方向恒为「N 横 + M 竖」，
//                                      画布被基准矩形和它转 90° 那一种框完整分割（无缝无缺口）。
//                                      ⚠️ 斜排只对「镶元宽高比 pu:qu 且 pu == qu+1」（4:3、3:2）闭合，
//                                      16:9 / 1:1 退回竖版条带 + 横版铺砖（判据 parquetUsesDiagonal）。
//   混合（N横 M竖）                 —— 横向**条带**循环：k 条横版带跟 m 条竖版带，带内镶元真 90°
//                                      转置（所以竖版带比横版带多 A 倍格子），两种带各自与画布左右
//                                      边缘对齐。带序从画布**顶部**起、一条横版带打头，末带裁到画布底。
//   混合2（N横 M竖）                —— 与混合**只差一条**：奇数号带整体左移半格错缝，
//                                      于是左右两端各出一块半宽镶元。
// ⚠️ 花式是**中心起排**（过画布中心那一格为起点向四周铺开），混合 / 混合2 是**从顶部起排** ——
//    两条都拿参考软件白图逐缝量过，别把它们归成一个。
// ⚠️ 花式的「N:M」是**每行水平方向**的块数循环；总块数比是 N·tw : M·th（4:3 镶元时
//    「3横1竖」总块数 4:1）—— 竖版块比横版行高，两条比例在几何上不可能同时为 N:M。
//    混合的「N:M」同理是**带数**循环 k:m，块数比 = k·cols_L : m·cols_P = k : m·A。
// ⚠️ 原版**没有「正方形」样式**（正方形由 `AndreaMosaicSquare.exe` 变体提供，
//    本工具归到「镶元宽高比 = 1:1」）。
enum class MosaicPattern {
    Landscape, Landscape2, Landscape3, Landscape5,
    Portrait, Portrait2, Portrait3, Portrait5,
    Parquet11, Parquet21, Parquet31, Parquet51,
    Parquet12, Parquet13, Parquet15,
    Mixed11, Mixed12, Mixed13, Mixed15, Mixed18, Mixed21, Mixed31, Mixed51,
    Mixed2_11, Mixed2_12, Mixed2_13, Mixed2_15, Mixed2_18, Mixed2_21, Mixed2_31, Mixed2_51
};

// 全部样式（下拉框按这个顺序建）
QVector<MosaicPattern> allPatterns();
// 样式下拉里第 index 项对应的样式。
// ⚠️ 下拉里的顺序是**原版下拉的顺序**（免费版 21 项 + 大礼包 10 项），
//    与 MosaicPattern 的枚举值**不是一一对应**（例如第 2 项是竖版 Portrait = 4，
//    而 MosaicPattern(2) 是 Landscape3）。下拉项 userData / ini / 预设文件里存的
//    都是这个**下标**，取值一律走这里，别直接 `MosaicPattern(下标)`。
MosaicPattern patternAt(int index);
QString patternName(MosaicPattern p);
// 原版「大礼包」分隔线在样式下拉里的位置（0 基下标）——
// 它之前是免费版的 21 项，之后 10 项属于「大礼包」
int patternBonusPackIndex();
// 该样式**自身编码**的宽高比（宽/高）：竖版系列 < 1，横版系列 > 1，
// 混合系列的标签里那个 N:M 就是这个几何比例。
// ⚠️ 它**不决定镶元形状** —— 镶元形状只看「镶元宽高比」(patternBaseAspect)；
//    花式系列的 N:M 更不是几何比例，而是每行水平方向的**块数**循环（见 parquetCounts）。
double patternAspect(MosaicPattern p);
// 样式族：0 横版 / 1 竖版 / 3 花式（N横M竖，竖版排成竖直条带）/ 4 混合（逐行交替）
// / 5 混合2（逐列交替）—— 排布算法按这个分派，诊断工具也照它自检。
int patternKind(MosaicPattern p);
// 是不是「花式」（N横 M竖）—— 斜排或竖版条带，块数**不等于** cols × rows，
// 信息面板要按实际规划结果报数（Mosaic.cpp 里的 kind == 3）。
bool patternIsParquet(MosaicPattern p);

// ---- 镶元宽高比（原版靠 4 个可执行文件提供，这里做成一个参数）------------
//   原版启动时选程序版本就是在选它：
//     AndreaMosaic         = 4:3  通用图片
//     AndreaMosaic Cinescope = 16:9 电影帧
//     AndreaMosaic DSLR    = 3:2  单反 / NTSC
//     AndreaMosaic Square  = 1:1  正方形
enum class TileAspect { Ar4_3, Ar3_2, Ar16_9, Ar1_1 };
QString tileAspectName(TileAspect v);
double tileAspectValue(TileAspect v);
// 花式「N横 M竖」的两个块数（供诊断工具核对块数比，别用 patternAspect 反推）。
QPair<int, int> parquetGroupCounts(MosaicPattern p);
// 混合「N横 M竖」的带循环：每 (k 条横版带 + m 条竖版带) 一循环（同样别反推）。
QPair<int, int> mixedBandCounts(MosaicPattern p);
// 该「花式样式 × 镶元宽高比」是否走参考软件同款的 45° 斜排。
// 斜排对任意 N:M 都闭合，但要求镶元是「相邻整数比」（pu == qu + 1，即 4:3、3:2）；
// 16:9 竖版找不到可用路链、1:1 横竖同形，两者都退回竖版条带 + 横版铺砖。
bool parquetUsesDiagonal(MosaicPattern p, TileAspect aspect);
// 实际生效的基准宽高比 —— **恒等于「镶元宽高比」**（正方形镶元就是 1:1）。
// 花式 / 混合系列也一样用镶元形状，样式名里的 N:M 不改变镶元形状。
double patternBaseAspect(const MosaicParams &p);

// ---- 匹配与输出相关的枚举（全部照抄原版 token）--------------------------

// 原版「图像反差」共 3 档，顺序照抄原版下拉：最佳品质 / 较强 / 较弱
enum class ImageCompare { Best, Stronger, Weaker };
QString imageCompareName(ImageCompare v);

enum class ImageDetail { Automatic, None, VeryLow, Low, Medium, High, VeryHigh, Maximum };
QString imageDetailName(ImageDetail v);
// 粗筛保留的候选素材数（原版「图像细节」）
int imageDetailShortlist(ImageDetail v);

// 原版「颜色权值修改」共 5 档，顺序照抄原版下拉：
// 高镶元品质 / 较好的镶元品质 / 均衡的 / 较好细节的 / 高细节的
enum class ColorChangePriority { HighTile, GoodTile, Balanced, GoodDetail, HighDetail };
QString colorPriorityName(ColorChangePriority v);
// 颜色平移量的倍率
double colorPriorityScale(ColorChangePriority v);

// 「使用全部图片」时的放置顺序（原版没有这个下拉，是本工具自加的）
enum class TileOrder { Folder, Sequential, SequentialDate, Random };
QString tileOrderName(TileOrder v);

// 原版「边框颜色」共 11 项，顺序照抄原版下拉：
// 黑色 / 白色 / 红色 / 蓝色 / 绿色 / 黄色 / 橙色 / 青色 / 紫色 / 灰色 / nnn,nnn,nnn RGB值
// ⚠️ **原版这里没有「无边框」** —— 「无边框」是「边框尺寸」下拉的第一项
//    （等价于 BorderSizeWidth = 0），本工具由「尺寸 = 0」表示。
enum class BorderColor { Black, White, Red, Blue, Green, Yellow, Orange, Cyan, Purple, Gray, Custom };
QString borderColorName(BorderColor v);
QColor borderColorValue(BorderColor v);
// 取实际生效的边框色（Custom 时用 params.borderCustom）
QColor borderColorResolved(const MosaicParams &p);

// 原版「文件格式」下拉 25 项，本工具做其中真写得出去的 11 项：
//   · BMP / PPM / 5 档 JPG —— Qt 原生插件
//   · PNG —— 原版没有，但本机写得、且是无损，补上
//   · WebP —— libwebp 静态编在本程序里（同画质比 JPG 小），原版也没有
//   · TIFF / PSD —— 本程序的 Qt 没装 TIFF 插件，所以走 core/io/TiffPsdCodec 自己写的编码器
//     （8bit/通道、无损、TIFF 单 strip、PSD 不分层；适用范围见那个文件的头注释）
// 原版剩下的 14 项仍然不列，不是「暂时不支持」而是做了没意义：PSB 是给 >30000px 的
// 超大画布的（本程序画布上限够不着）；RAW 是无头 RGB 字节流，存出去没人认得；
// 16bit 的 TIFF / PSD 变体则纯属把文件涨一倍 —— 整条管线就是 8bit，多出来的位宽里
// 不会凭空多出一个比特的信息。
//
// ⚠️ **枚举值只增不改、也不在中间插**：config/mosaic.ini 里存的 fileFormat 就是它，
//    中间插一项会把老设置静默串到别的档位上（现在的 5 = 高品质 JPG，改了就变味）。
//    下拉里「给人看的先后」是另一回事，走 outFormatOrder()，别把两者混为一谈。
enum class OutFileFormat {
    Png, Webp, Bmp, Ppm,                                        // 无损 / 省空间
    Jpg100, Jpg95, Jpg80, Jpg60, Jpg40,                         // 原版的品质档
    Tiff, Psd                                                   // 自研编码器补上的两档
};
// 下拉的展示顺序：无损在前、有损按品质降序。枚举值不变，只是列出的先后不同。
const OutFileFormat *outFormatOrder(int *count);
QString outFormatName(OutFileFormat v);
QString outFormatSuffix(OutFileFormat v);
int outFormatQuality(OutFileFormat v);   // 有损格式的编码质量；无损格式返回 -1（用默认）

// 原版 MosaicSubdirectory 共 3 种：不建立 / 建立一个 / 新建一个子目录
enum class SubdirMode { None, Create, New };
QString subdirModeName(SubdirMode v);

// 原版 MosaicFilename 共 2 种：保存一个新的马赛克图 / 覆盖当前的马赛克图
enum class FileNameMode { New, Overwrite };
QString fileNameModeName(FileNameMode v);

// 原版 Split Mosaic：成品切成多张时，宽/高可以按三种口径指定
// （手册：「you need to set the Width and the Height in one of the three available
//   units: pixels, tiles or columns/rows」）
enum class SplitUnit { Pixel, Tiles, ColumnsRows };
QString splitUnitName(SplitUnit v);

// 原版 Tile Images Window 的目录列表口径。本工具只处理静态图片，保留三种语义：
//   Include    = 目录 + 全部子目录（原版默认）
//   OnlyRoot   = 只扫本目录，不进子目录
//   Exclude    = 目录 + 子目录，但排除「排除目录」里的路径
enum class TileDirMode { Include, OnlyRoot, Exclude };
QString tileDirModeName(TileDirMode v);

enum class FinalAction { Ask, OpenFolder, Nothing };
QString finalActionName(FinalAction v);

enum class ProcPriority { Lowest, VeryLow, Low, Lower, Normal, High, Higher, Highest };
QString procPriorityName(ProcPriority v);

enum class TilePriorityArea { CenterWide, CenterStrong, CenterSmall, Edge, All, None };
QString tileAreaName(TilePriorityArea v);

// ---- 参数 --------------------------------------------------------------

struct MosaicParams {
    // ===== 画布尺寸 =====
    MosaicPaper paper = MosaicPaper::A3;   // 界面上的「规格」下拉（非自定义时决定单位/宽/高）
    LenUnit sizeUnit = LenUnit::Cm;    // MosaicSizeUnit
    double sizeWidth = 42.0;           // MosaicSizeWidth
    double sizeHeight = 29.0;          // MosaicSizeHeight
    ResUnit resUnit = ResUnit::Ppi;    // ResolutionUnit
    int resolution = 300;              // ResolutionSize

    // ===== 镶元尺寸 =====
    TileUnit tileUnit = TileUnit::TilesPerRow;   // TileUnit
    double tileSize = 40.0;                      // TileSize
    MosaicPattern pattern = MosaicPattern::Landscape;
    TileAspect tileAspect = TileAspect::Ar4_3;   // 原版靠 4 个可执行文件提供

    // ===== 镶元参数 =====
    int halfTilePercent = 0;           // MultiSize2  「½ 镶元」%
    int quarterTilePercent = 0;        // MultiSize4  「¼ 镶元」%
    int duplicateLimit = 0;            // TileDuplication，0 = 无限次
    int duplicateSpacing = 3;          // DuplicateSpacing
    int colorChange = 30;              // ColorChange %
    ColorChangePriority colorPriority = ColorChangePriority::Balanced;

    // ===== 变形方式（TileVariants 位掩码）=====
    bool vOriginal = true;
    bool vMirror = true;
    bool vFlipVertically = false;
    bool vRotate90 = true;
    bool vRotate180 = false;
    // 默认同时放开 90 和 270：竖版格子需要一个能倒过来的朝向，
    // 少一档会让竖图素材明显更难匹配（与改动前的默认朝向集合保持一致）。
    bool vRotate270 = true;
    // false = 铺满格子后居中裁掉多余边缘（不形变）。花式/收边块的宽高比与镶元不一致时，
    //         差值靠**裁切**消化而不是压扁，这是本模块的默认行为。
    bool integralTiles = false;        // IntegralTiles（true = 整块铺满，允许拉伸）

    // ===== 匹配 =====
    ImageCompare imageCompare = ImageCompare::Best;
    ImageDetail imageDetail = ImageDetail::Automatic;
    bool useAllImages = false;         // UseAllImages
    TileOrder tileOrder = TileOrder::Folder;
    TilePriorityArea tileArea = TilePriorityArea::CenterWide;
    int weightRed = 1;                 // Advanced.ImageCompare.ProrityRed
    int weightGreen = 1;
    int weightBlue = 1;
    int mediumDetail = -1;             // Advanced.ImageCompare.MediumDetail，-1 = 不覆盖

    // ===== 边框 =====
    // 原版默认 BorderColor = 0（黑色）+ BorderSizeWidth = 0 → 实际不描边
    BorderColor borderColor = BorderColor::Black;  // BorderColor
    QColor borderCustom = QColor(120, 120, 120);   // BorderColor = Custom 时的实际颜色
    LenUnit borderUnit = LenUnit::Pixel;           // BorderSizeUnit（原版只有 像素/英寸/厘米）
    double borderSize = 0.0;                       // BorderSizeWidth

    // ===== 输出 =====
    // 原版默认 FileFormat = 96 → 对应「高品质 (.JPG 95%)」
    OutFileFormat fileFormat = OutFileFormat::Jpg95;  // FileFormat
    SubdirMode subdir = SubdirMode::None;            // MosaicSubdirectory
    FileNameMode fileNameMode = FileNameMode::New;   // MosaicFilename
    bool individualTiles = false;                    // IndividualTiles
    bool splitMosaic = false;                        // SplitMosaic
    SplitUnit splitUnit = SplitUnit::Pixel;          // Split Mosaic 的宽高口径
    int splitWidth = 0;                              // Split 的宽（按 splitUnit），0 = 自动
    int splitHeight = 0;                             // Split 的高
    bool createMaskFile = false;                     // CreateMaskFile

    // ===== 素材列表（原版 Tile Images Window）=====
    TileDirMode tileDirMode = TileDirMode::Include;
    QStringList excludeDirs;                         // 「排除目录」列表

    // ===== 高级 =====
    int threadCount = 0;                             // Advanced.Options.ThreadCount
    int memoryMaxMB = 1500;                          // Advanced.Options.MemoryMaxSizeMB
    ProcPriority priority = ProcPriority::Lowest;
    bool tileListLoad = false;
    bool tileListSave = false;
    FinalAction finalAction = FinalAction::Ask;

    // ===== 运行期辅助（界面填，不进设置）=====
    double sourceAspect = 0.0;         // 源图宽/高；>0 时画布等比装入纸张上限
    unsigned seed = 20261003;          // ½/¼ 细分的随机种子，固定则结果可复现

    // ===== 蒙板（sizeUnit == MaskFile 时生效）=====
    QString maskPath;                  // 蒙板图路径（界面选，随设置持久化）
    QSize maskSize;                    // 蒙板图原始像素尺寸（运行期，界面读出来填）
    // 蒙板分块后最大一块的像素尺寸 —— 素材库按它载入，避免镶元被放大到糊
    QSize maskMaxRegion;
    int maskRegions = 0;               // 分割出来的色块数（运行期，供信息面板显示）

    // 画布上限像素尺寸（纸张 × 分辨率）
    QSize limitSize() const;
    // 实际输出像素尺寸（按源图宽高比装入上限）
    QSize outputSize() const;
    // 单块镶元像素尺寸
    QSize tilePixelSize() const;
    // 按**纸张上限**算的镶元尺寸（素材库载入用，与源图宽高比无关）
    QSize tilePixelSizeLimit() const;
};

// 输出像素尺寸 = 纸张(cm)/2.54 × DPI
QSize mosaicOutputSize(double wCm, double hCm, int dpi);

// 镶元像素尺寸：按「每行块数」定宽，再按基准宽高比 aspect 定高
QSize mosaicTileSize(const QSize &output, int tilesPerRow, double aspect);

// 实际行数（按镶元高把画布整除，避免底部留缝）
int mosaicRows(const QSize &output, const QSize &tile);

// 把 D4 群的一个元素编号映射成变换矩阵。0..3 = 原图 / 旋90 / 旋180 / 旋270，
// 4..7 = 上面四种各再叠加一次水平镜像（其中 6 == 垂直翻转）。
// **特征提取与最终绘制必须用同一个变换**，否则匹配出来的朝向和画出来的不一致。
QTransform mosaicVariantTransform(int variant);

// 当前参数允许的变形编号集合（按勾选项推导）。全不勾时退回 {0}。
QVector<int> mosaicEnabledVariants(const MosaicParams &p);

// ---- 素材库 ------------------------------------------------------------

struct MosaicTileSource {
    QString path;
    QImage image;                 // 已按「完整可见」缩放进镶元框的图（未裁剪）
    QVector<float> feature;       // 8×8×3 采样，用于内容相似度
    // 8 个变形各自的 8×8×3 特征。载入时就把「8×8 采样图」按同一个变换矩阵转一遍再读，
    // 因此与绘制时对整张镶元做的变换**严格一致**（转 8×8 是纯置换，几乎不花时间）。
    QVector<QVector<float>> variantFeature;
    float avg[3] = {0.f, 0.f, 0.f};
    // 「放置顺序」的两种排序键，扫目录时顺手记下（载入后库里按文件名排，
    // 所以这两个值不能靠下标推回来）：
    //   scanSeq  = QDirIterator 的原始返回次序（=「文件夹」档）
    //   mtimeMs  = 文件修改时间，毫秒（=「按日期」档）
    int scanSeq = 0;
    qint64 mtimeMs = 0;
};

// 素材库：把一个目录下的图片全部载入并预处理成镶元。
// 载入时就把原图缩到镶元尺寸并丢弃原图 —— 否则几百张原图会把内存吃光。
class MosaicLibrary
{
public:
    // 哪些后缀算图片由 core/io/FileScan 统一决定（algo::imageSuffixes()）。
    // maxTiles 上限用于兜住超大素材目录。tileSize 变化时需重新 load。
    // 解码 + 预处理按 CPU 核数并行（上千张图时是数量级的差别）；
    // progress 回调 (done,total)，返回 false 或 cancel() 为真都会提前中断。
    // mode/excludeDirs 对应原版 Tile Images Window 的目录列表口径
    // （含子目录 / 仅本目录 / 排除指定目录）。
    bool loadFromFolder(const QString &dir, const QSize &tileSize, int maxTiles = 4000,
                        const std::function<bool(int, int)> &progress = {},
                        const std::function<bool()> &cancel = {},
                        TileDirMode mode = TileDirMode::Include,
                        const QStringList &excludeDirs = {});
    // 只保留 paths 里列出的素材（配合原版的「载入镶元列表」）。
    // paths 为空、或一个都没匹配上时保持原样 —— 否则用户一勾就把库清空了。
    void filterByPaths(const QStringList &paths);
    void clear();

    int count() const { return tiles_.size(); }
    const QVector<MosaicTileSource> &tiles() const { return tiles_; }
    const QString &folder() const { return folder_; }
    // 读取失败 / 尺寸过小的文件，用于在界面上提示
    const QStringList &skipped() const { return skipped_; }
    QSize tileSize() const { return tileSize_; }

private:
    QVector<MosaicTileSource> tiles_;
    QStringList skipped_;
    QString folder_;
    QSize tileSize_;
};

// ---- 生成 --------------------------------------------------------------

struct MosaicPlacement {
    int tile = -1;      // 素材下标
    int variant = 0;    // 变形编号
    QRect rect;         // 在输出图中的位置
    int shift[3] = {0, 0, 0};   // 颜色修正量（已按 colorChange 缩放）
    // 蒙板模式下这一块的实际形状（不规则）；为空表示「整块矩形」
    QRegion shape;
};

struct MosaicResult {
    QImage image;
    QVector<MosaicPlacement> placements;
    int cells = 0;        // 实际放置的块数
    int usedTiles = 0;    // 用到的不同素材数
    QString error;
};

// 生成马赛克。source 为源图，lib 为素材库。
// progress(done, total) 每若干块回调一次；返回 false 表示请求中断。
// cancel 非空时也会被轮询，用于及时中断。
// mask 仅在 params.sizeUnit == LenUnit::MaskFile 时使用（不规则马赛克）；
// 为空时会退回按 params.maskPath 自行载入。
MosaicResult buildMosaic(const QImage &source, const MosaicLibrary &lib,
                         const MosaicParams &params,
                         const std::function<bool(int, int)> &progress = {},
                         const std::function<bool()> &cancel = {},
                         const QImage &mask = QImage());

// 生成蒙板（原版 CreateMaskFile）：每个格子的亮度 = 该格平均亮度，
// 输出一张与原图同尺寸的灰度图，可用图像软件手工修饰后再当模板用。
QImage buildMaskImage(const MosaicResult &result, const MosaicParams &params);

// ---- 布局框架（预览图上叠加的镶元格线）--------------------------------
//
// 复刻参考软件：改参数时会在预览图上直接画出「布局操作的框架」——
// 也就是每一块镶元在画布上占的格子。
//
// 返回**画布坐标**下的格线；相邻格子共用的那条边只出现一次（同一条线上的线段按区间
// 求并集，重叠/相接的都并掉），所以一条 15×6 的网格是 6×16 + 7×15 条线，而不是 90×4 条。
// ⚠️ 必须是并集而不是「整段相等才去重」：花式/混合里竖版块的长边正好压在横版块一串
//    边的延长线上，半透明笔叠画两遍就是一条明显更深的线。
//
// ⚠️ 与 buildMosaic 共用同一份格子规划（planCellList），½ / ¼ 细分也用同一个
//    随机种子 —— 预览里画出来的框架与真正生成出来的排布逐块一致。
//
// maxLines = 一次最多交出多少条格线段（默认 6000）。
// 段数超预算时**抽稀**：同方向「每 N 条坐标留 1 条」，留下的都还是真实存在的格线，
// 只是不再条条都画。原来这里是「格子超过 6000 块就整张不画」—— 400 块镶元 × 行
// 就是 17.8 万格，于是预览条上的「网格」开关点了毫无反应（用户报的失效）。
// 只有密到画布上每块镶元不到 1 px（超过 kMaxOverlayCells）时才真的返回空。
QVector<QLineF> planGridLines(const MosaicParams &params, const QSize &out,
                              const QImage &mask = QImage(), int maxLines = 6000);

// 一块镶元在画布上占的格子。**只有诊断工具（griddump）会用到** ——
// 用来验证「格子之间不交叠」「横版块 : 竖版块 = 样式说明的比例」这两条硬约束。
// （只给格线是验不出来的：两块重叠时，多出来的那条边混在一堆线里看不出来。）
struct MosaicCell {
    QRect rect;
    bool portrait = false;
};
QVector<MosaicCell> planCells(const MosaicParams &params, const QSize &out,
                              const QImage &mask = QImage());

// ---- 不规则马赛克 / 蒙板（原版手册 pp.33-39）----------------------------
//
// 蒙板图规则（原版原文）：
//   · 每块**连通同色区域**变成一个镶元；
//   · **白色 = 背景**，不铺镶元，最终由「边框颜色」填上；
//   · **黑色 = 并入最近的镶元**（画细线/曲线勾勒形状时用）；
//   · 太小的同色区域也会被并入最近的镶元；
//   · 蒙板图尺寸决定成品尺寸（按源图宽高比裁剪）。
struct MaskRegion {
    QRect bounds;          // 区域的包围盒（镶元就画在这里）
    QRegion shape;         // 区域的真实形状（不规则时用它裁剪）
    QColor color;          // 区域的平均色（用于匹配镶元）
};

// 解析蒙板：把 mask 缩到 output 尺寸（并按 output 的宽高比裁剪），
// 做连通同色区域分割。minArea 以下的区域并入最近邻。
// 返回的列表**不含**白色背景区；背景色由调用方用边框色填。
QVector<MaskRegion> analyzeMask(const QImage &mask, const QSize &output, int minArea = 24);

// 「马赛克图信息」面板需要的一行数据
struct MosaicInfo {
    QSize limitSize;      // 纸张上限尺寸（参考软件里叫「上限尺寸」）
    QSize outputSize;     // 实际画布尺寸（按源图宽高比装入上限）
    QSize tileSize;
    int cols = 0;
    int rows = 0;
    int totalCells = 0;
    int baseCells = 0;      // 未细分的基准块数
    int halfCells = 0;      // ½ 细分**额外**多出来的块数
    int quarterCells = 0;   // ¼ 细分额外多出来的块数
    double fileSizeMB = 0.0;
    int tileCount = 0;
    QString patternName;
};

MosaicInfo mosaicInfo(const MosaicParams &params, int libraryCount);

}
