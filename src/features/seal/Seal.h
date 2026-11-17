#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>

// 电子印章生成（复刻「电子印章图片生成器 V3.0」的参数面）：透明底 ARGB32，纯几何绘制，无任何第三方依赖。
// ⚠️ 印章字体用系统字体族名（不捆绑字体文件），因此渲染结果不跨机器逐字节稳定 —— 门禁只断言结构，不做字节哈希。
namespace seal {

// ⚠️ 序数即 paramgate 契约：只许尾部追加（Round=0 / Square=1 历史值不变）。
enum class Shape { Round, Square, Ellipse, Personal };
// 中心图案：Preset = 内置贴图（索引见 RoundParams::centerPreset，0 号是空白贴图 = 无图案）；
// Image = 用户导入图片。复刻原工具的 25 格图标下拉（4 色实为同图按印章色染色，本项目渲染期直接染色）。
enum class CenterPattern { Preset, Image };
enum class RiderLayout { Parallel, Arc };
enum class InnerPos { Top, Bottom };   // 内环文字位置（内环内上弧/下弧，出厂下弧）
// 椭圆章中心内容（复刻 raybyte stamp 站的椭圆章表单）。
enum class EllipseCenter { Star, Text, None };

// 做旧-毛边/防伪纹路（drawstamp.com/maker 口径，三形状共享同一份 collect 值）
struct EdgeFx {
    bool roughEdge = false;             // 毛边开关（边界擦除圆斑咬边）
    double roughEdgeWidth = 0.2;        // 基础斑径（mm，0.05~0.5；站方默认 0.2）
    double roughEdgeHeight = 5.0;       // 深度系数（0.1~5；站方默认 5，线宽×值×0.01 的次级随机深度）
    double roughEdgeProbability = 0.3;  // 生斑概率（0~1；站方口径 rand>概率 才生斑 ⇒ 值越大缺口越少）
    double roughEdgeShift = 0.0;        // 斑环沿外法线偏移（px，-10~10；0 = 贴边界咬半齿，正 = 向外）
    int roughEdgePoints = 360;          // 采样点数（100~1000，沿椭圆等分）
    bool securityPattern = false;       // 防伪纹路开关（环切向擦除短线 = 刻痕断口）
    int securityPatternCount = 5;       // 纹路数量（站方默认 5）
    double securityPatternLength = 3.0; // 纹路长度（mm，站方默认 3）
    double securityPatternWidth = 0.15; // 纹路宽度（mm，站方默认 0.15）
    double securityPatternAngleRange = 40.0;  // 切向抖动角范围（°，站方固定 40）
};

struct RoundParams {
    QString mainText = QStringLiteral("某某有限公司");   // 上弧主文字
    double arcAngle = 240.0;        // 夹角（主文字弧覆盖的总角度）
    int textMargin = 4;             // 边距（主文字到外环圈的距离，像素；原版固定 4）
    int fontSize = 44;
    int charSpacing = 2;            // 字符间距（像素，折算成角距加在夹角之外）
    int charWidth = 100;            // 字符宽度（% 字形横向拉伸，原版「字符宽度」）
    QString bottomText;             // 下弧文字（原版出厂为空，渲染需勾对比线组的场景自定）
    int bottomSize = 20;            // 下弧文字字号（原为 附文一字号×1.1 隐式派生，20 = 出厂等价；跨小类影响已拆除）
    int bottomSpacing = 0;          // 下弧字距（像素，字间空隙，0 = 紧排，负 = 收紧重叠）
    int bottomCharWidth = 100;      // 下弧字宽（% 字形横向拉伸）
    int bottomDist = 150;           // 下弧中心位移 = 文字行中心到章心的距离（像素，0~章半径；150 ≈ 420 画布的环底内侧）
    bool guideLines = false;        // 对比线（下弧文字两侧横线，原版「对比线/平行线」组）
    int guideLineLength = 70;       // 线长（像素）
    int guideLineWidth = 2;         // 线宽（像素）
    int guideShift = 0;             // 对比线垂直位移（像素，正 = 下移，原版该组「上下移」）
    QString rider1 = QStringLiteral("附文一");         // 附文 1～3（各字号/上下移独立，复刻原版三条附文各自可调）
    QString rider2 = QStringLiteral("附文二");
    QString rider3 = QStringLiteral("公司财务章");
    int rider1Size = 18;
    int rider2Size = 18;
    int rider3Size = 24;            // 原版附文三尺寸默认比附文一/二大 1.33 倍
    bool rider1On = true;           // 附文一启用（未勾选整块置灰且不渲染）
    bool rider2On = true;
    bool rider3On = true;
    int rider1Spacing = 0;          // 字距（像素，负 = 收紧；0 = 紧排，出厂水平渲染口径不变）
    int rider2Spacing = 0;
    int rider3Spacing = 0;
    int rider1CharWidth = 100;      // 字宽（% 字形横向拉伸，逐条独立）
    int rider2CharWidth = 100;
    int rider3CharWidth = 100;
    RiderLayout rider1Layout = RiderLayout::Parallel;   // 排列（弧形/水平，逐条独立）
    RiderLayout rider2Layout = RiderLayout::Parallel;
    RiderLayout rider3Layout = RiderLayout::Parallel;
    int rider1Dist = 0;             // 中心位移（文字到印章中心的距离，像素；0 = 默认位置）
    int rider2Dist = 0;
    int rider3Dist = 0;
    bool innerRing = false;
    int innerRingWidth = 2;
    QString innerText = QStringLiteral("版权所有");     // 内环文字（原版出厂值；内环未勾选不渲染）
    int innerFontSize = 18;         // 内环文字独立字号
    bool innerBold = false;         // 内环文字加粗
    int innerSpacing = 2;           // 内环字距（像素，字间空隙，0 = 紧排；原引用正文字距，已独立）
    int innerRadius = 71;           // 内环圆圈半径（像素，0~章半径；71 ≈ 420 画布原派生值，跨卡派生已拆除）
    int innerDist = 60;             // 内环距离 = 文字中心到章心的距离（像素，0~章半径；60 ≈ 420 画布贴内环内侧）
    InnerPos innerPos = InnerPos::Bottom;   // 内环文字位置（内环内上弧/下弧，出厂下弧）
    EdgeFx edge;                    // 做旧-毛边/防伪纹路（共享卡 collect 统一写入）
    bool aging = false;             // 做旧-老化（擦除/加深/噪点/噪线，applyAging 站方口径）
    int agingLevel = 55;            // 0~100，平方曲线
    bool spotAging = false;         // 做旧-斑点（圆形腐蚀斑，applySpotAging drawstamp 口径）
    int spotLevel = 50;             // 0~100
    bool doubleRing = false;        // 双外环
    int ringWidth = 6;              // 印章厚度（外环线宽，原版「印章厚度」）
    int roundW = 100;               // 印章宽度（% 画布，<100 = 椭圆章，复刻原版「印章宽度/高度」）
    int roundH = 100;               // 印章高度（% 画布）
    CenterPattern center = CenterPattern::Preset;
    int centerPreset = 0;           // 中心贴图索引 0..24（顺序 = 原工具下拉顺序：0 = 实心五角星，24 = 空白）
    int centerSize = 50;            // 图案大小（% 半径占比）
    QString imagePath;              // 中心自定义图片
};

// 方形章（2026-11-15 改复刻 raybyte stamp 站方形章口径，替换原版「每列字数/四边微调」组）：
// 印面本体 = 输出尺寸 - 20（四周 10px 透明 padding），画布 = 尺寸 + 20（与椭圆章同款）。
struct SquareParams {
    QString text = QStringLiteral("特普朗印");   // 站方出厂默认
    int fontSize = 0;               // 0 = 自动：按 (内区 - 4)/列数 取整；>0 手动（允许溢出压边框，站方同款）
    bool doubleBorder = true;       // 双线边框（控制内边线/双线间距是否生效）
    int outerBorder = 4;            // 外边线宽 1..10（站方表单出厂 4）
    int innerBorder = 1;            // 内边线宽 0..5
    int borderGap = 3;              // 双线间距 0..30
    bool aging = false;             // 做旧-老化（共享卡 collect 统一写入三形状）
    EdgeFx edge;                    // 做旧-毛边/防伪纹路（共享卡 collect 统一写入）
    int agingLevel = 55;            // 0~100，平方曲线
    bool spotAging = false;         // 做旧-斑点（drawstamp 圆形腐蚀斑）
    int spotLevel = 50;             // 0~100
};

// 椭圆章（复刻 raybyte stamp 站椭圆章：发票专用章 40×30mm 一类）。
// 几何与其源码逐项对齐：本体 = (W-20)×(H-20)（四周 10px 透明 padding），默认 320×236（基准 240）。
struct EllipseParams {
    QString company = QStringLiteral("上海科技有限责任公司");   // 外圈文字（沿椭圆弧，顶部 -90° 对称展开）
    int companySize = 26;
    int companySpacing = 18;        // 字间距（像素）
    int companyMargin = 4;          // 文字弧相对外环的内缩（像素）
    EllipseCenter centerType = EllipseCenter::Star;
    QString centerText;             // 中心自定义文字（centerType = Text 时渲染）
    int centerSize = 50;            // 五角星半径 = 大小×0.5
    int centerOffsetY = 0;
    int centerOffsetX = 0;
    QString stampName = QStringLiteral("发票专用章");           // 章名（水平文字，基于中心偏移）
    int stampNameSize = 20;
    int stampNameOffsetY = 40;      // 正 = 下移
    int stampNameOffsetX = 0;
    QString security = QStringLiteral("01234567890");          // 防伪码（底部弧排 flip 正读）
    int securitySize = 14;
    int securitySpacing = 2;
    int securityMargin = 4;
    int outerBorder = 8;            // 外边线宽
    bool showInner = false;         // 内边线开关
    int innerBorder = 1;            // 内边线宽
    int borderGap = 6;              // 内边线相对外环的间距
    bool aging = true;              // 做旧-老化（结构默认仅门禁直渲用；共享卡 collect 统一覆盖）
    EdgeFx edge;                    // 做旧-毛边/防伪纹路（共享卡 collect 统一写入）
    int agingLevel = 50;            // 0~100，平方曲线放大梯度
    bool spotAging = false;         // 做旧-斑点（drawstamp 圆形腐蚀斑）
    int spotLevel = 50;             // 0~100
};

// 私章篆刻（复刻 raybyte stamp 站私章：12 个固定印蜕模板 + 动态填字）。
// 模板图含外轮廓/分格/纹饰/磨损，按 alpha 蒙版上色；白文=文字镂空（凿字）、朱文=画红字。
struct PersonalParams {
    int templateId = 10;            // 1..12，对应 shapes/s01..s12.png（顺序 = 站方 001..012）
    QString text = QStringLiteral("金恩正印");                 // 姓名/闲章内容
    int fontSize = 55;              // 逻辑像素（站方出厂 55 @ 220 尺寸）
    int spacingX = 0;               // 左右间距
    int spacingY = 10;              // 上下间距
};

struct Params {
    Shape shape = Shape::Round;
    RoundParams round;
    SquareParams square;
    EllipseParams ellipse;
    PersonalParams personal;
    QColor color = QColor(0xE6, 0x00, 0x12);
    QString fontFamily;             // 系统字体族名；空 = 默认字体
    int width = 420;
    int height = 420;
    int dpi = 96;
    // 中心贴图目录（<exe>/data/seal/patterns，页面构造时算好传入；空 = 贴图缺失，
    // 21 号实心五角星退回矢量绘制 —— 门禁/无资源环境仍能出图）
    QString patternDir;
    // 私章印蜕模板目录（<exe>/data/seal/shapes，同 patternDir 口径；空/缺文件 = 模板缺失，
    // 退回整面矩形 + 凿字，门禁/无资源环境仍能出图）
    QString shapesDir;
};

struct Result {
    QImage image;
    QString error;
};

// ── 纯几何（无字体依赖，门禁直接断言）───────────────────────────────────
// 上弧主文字各字符的位置角（度，数学约定 0=右 90=上，逆时针为正；返回序 = 从左端到右端）。
// 字符间距折算成角距（radiusPx 处每像素的角度）加在夹角之外，夹角仍保证被字符铺满。
QVector<double> arcTopAngles(int count, double spanDeg, double offsetDeg, double extraGapDeg);
// 下弧文字各字符的位置角（返回序 = 从左端到右端，方向与上弧相反）。
QVector<double> arcBottomAngles(int count, double spanDeg, double offsetDeg, double extraGapDeg);
// 圆位置角 → 屏幕坐标（y 向下）。
QPointF polarPoint(const QPointF &center, qreal radius, double angleDeg);
// 方形章网格（站方 raybyte 口径）：列数 = ceil(√n)（1 字独占 / 2~4 字 2 列 / 5~9 字 3 列 / 10~16 字 4 列），
// 返回第 i 个字的 (col, row)：col = 行内自右数列号、row = 行号（行优先、每行右→左、行自上而下）。
QVector<QPoint> squareGridCells(int charCount);

// 椭圆弧排字（复刻 raybyte drawEllipseArcText 口径，门禁可直测）：返回各字符的
// 落点与旋转角（弧度）。步长按「中心角处弧速」一次折算（step = (字号+间距)/avgSpeed），
// 字符朝向用椭圆法线角 atan2(sin(t)/ery, cos(t)/erx)；flip=false 顶部展开（字头朝外，
// 中心角 -π/2），true 底部展开（字头朝心、字符顺序反转正读，中心角 +π/2）。
struct EllipseGlyph {
    QPointF pos;        // 椭圆坐标（未含中心平移）
    double rotateRad;   // 字符旋转角
};
QVector<EllipseGlyph> ellipseArcGlyphs(int charCount, qreal erx, qreal ery,
                                       double centerAngleRad, double fontSize,
                                       double letterSpacing, bool flip);

// 私章格位：第 i 个字相对印面中心的偏移向量（x/y ∈ {-1,0,1}，x 向右 y 向下），
// 站方排布实证（楷体一二三四直调其 API）：行优先、每行右→左、行自上而下 ——
// 4 字 = 上行「一右/二左」+ 下行「三右/四左」；2 字单行右→左；3 字上行 2 字 + 下行居中；
// 1 字居中(0,0)；>4 字站方 HTTP 400 拒绝（validate 拦截）。渲染期乘以「画布 22% + 用户间距」。
QVector<QPointF> personalCells(int charCount);

// 中心贴图复色：贴图是灰度 ramp（g=0 全色 … g=255 白，与原工具 ImageList 四色版同构），
// 逐像素 lerp(color, white, g)。页面给下拉图标染色也走它，保证与预览同一套观感。
QImage tintPatternTile(const QImage &grayTile, const QColor &color);

QString validate(const Params &p);
Result render(const Params &p);

} // namespace seal
