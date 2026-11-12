#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <functional>

QT_BEGIN_NAMESPACE
class QPainter;
QT_END_NAMESPACE

// 形状拼图：把一堆照片自动铺进一个形状里（长方形 / 格 / 心形 / 圆形 / 文字 / 定制）。
// 复刻参考软件 Shape Collage Pro（Qt4）：初始撒点 → 排斥 + 包含的力导向松弛，步长退火
//    对比看「同参数下的观感」，不是 md5。四个尺寸参数**恒有且只有一个「自动」**（由 resolveAuto 反解）。
namespace shapecollage {

enum class ShapeKind {
    Rect,
    Grid,
    Heart,
    Circle,
    Text,
    Custom,   // 定制形状（载入/手绘一张图，暗色区域 = 形状内；手绘黑笔、原版 mask 黑形白底）
};

enum class Unit { Px, Cm, Inch, Mm };

enum class BgKind {
    Color,
    Transparent,
    Photo,
};

enum class AutoParam {
    CollageSize,
    PhotoSize,
    Count,
    Spacing,
};

inline constexpr int kPrintDpi = 300;

// 参数区间 —— **逐项对齐参考软件 Shape Collage Pro 4.1**。取值手法：往它的 QSettings（gui JSON）里写
// 极端值 → 启动 → 优雅退出 → 读回被夹紧的值。⚠️ 带 X10 的是「滑块量程 = 数值 × 10」的那几个（原版接法）。
namespace limits {
inline constexpr int kSpacingMin = 0;
inline constexpr int kSpacingBaseMin = 25;
inline constexpr int kSpacingBaseMax = 200;
inline constexpr int kSpacingMax = 500;
inline constexpr int kBorderMaxX10 = 1000;     // 边界尺寸 0..100（%），滑块 ×10
inline constexpr int kRandomnessMax = 100;
inline constexpr int kAvgAngleMax = 180;
inline constexpr int kMaxAngleMax = 180;
inline constexpr int kShadowBaseX10 = 50;
inline constexpr int kShadowMaxX10 = 500;
inline constexpr int kTextSpacingMax = 300;    // 文字字间距 0..300（原版对话框里实测 0..300，出厂 100）
} // namespace limits

struct Params {
    ShapeKind shape = ShapeKind::Rect;
    QString shapeText = QStringLiteral("K");     // 文字形状的内容（原版出厂就是 "K"）
    // 原版出厂字体 = **Arial**（gui_factory.json）；空串会让掩膜用应用默认字体，与原版对不上。
    QString textFontFamily = QStringLiteral("Arial");
    bool textBold = false;                       // 原版出厂：Arial 常规体，非粗
    bool textItalic = false;
    int textSpacing = 100;                       // 字间距 0..300（原版出厂 100，见 limits::kTextSpacingMax）
    bool textVertical = false;                   // 竖排（原版 shape.font.vertical）
    QString customShapePath;

    // ⚠️ 出厂 = **照片尺寸自动**（参考软件出厂是拼贴尺寸自动，此处是**有意偏离**：用户更常从
    //    「我要多大一张照片」出发）。改这里要连 ShapePage.h 的 autoParam_ 一起看（两处都是出厂口径）。
    AutoParam autoParam = AutoParam::PhotoSize;
    double collageW = 1280.0;                    // 拼贴尺寸（collageUnit 单位），原版出厂 1280×800 px
    double collageH = 800.0;
    Unit collageUnit = Unit::Px;
    double photoSize = 200.0;
    Unit photoUnit = Unit::Px;
    bool countAll = true;
    int count = 150;
    double spacingPct = 67.0;                    // 图片间距（%），原版出厂 67

    BgKind bg = BgKind::Color;
    QColor bgColor = QColor(255, 255, 255);
    QString bgPhotoPath;
    QColor borderColor = QColor(0xF3, 0xF3, 0xF3);   // 原版出厂 #F3F3F3（不是纯白）
    double borderPct = 3.3;

    int randomness = 50;                         // 旋转随机性 0..100（原版出厂 50）
    int avgAngle = 0;
    int maxAngle = 60;                           // 相对平均角的最大偏离 0..180（原版出厂 60）
    double shadowX = 1.0;                        // 阴影 X 偏移（照片尺寸的 %），原版出厂 1
    double shadowY = 1.0;
    bool noShadow = false;
    // 锯齿边界（原版 tooltip：Create a jagged (natural) boundary...）。⚠️ 实测口径：
    // **勾上 = 形状有效区整个不参与**（hasMask 连带关掉门控），照片散满画布；不勾 = 排成形状。
    bool jagged = false;
    bool sameSize = true;
    // 「观赏布局动画」（原版在「选项」菜单里，出厂打开）：打开时把松弛过程中的中间
    bool animate = true;
    // 「形状剪影」（我方新增）：勾上 = 预览里压一层 8% 黑的形状轮廓；不勾（出厂）= 预览与成品同口径。
    // ⚠️ 只影响**预览**：存盘的 Result::image 永远不带剪影。
    bool shapeSilhouette = false;

    quint64 seed = 0;
};

// 一张照片在拼贴里的落位（拼贴像素坐标系，原点左上）
struct Placement {
    int imageIndex = 0;    // 对应输入列表里的第几张（张数不足时会循环取用）
    QPointF center;
    QSizeF size;           // 缩放后的宽高（未旋转的轴对齐尺寸）
    double angle = 0.0;
};

struct Result {
    QImage image;
    // 实际用来裁形的掩膜（Grayscale8，255 = 形状内）。
    // ⚠️ 它**不等于** buildShapeMask(p, 画布尺寸)：形状是**缩放后摆在画布中间**的
    QImage mask;
    // `mask` 的**分配矩形**（画布像素）。⚠️ 不等于墨点包围盒：形状原图自带留白
    QRect maskRect;
    QVector<Placement> placements;
    Params resolved;
    QSize canvas;
    int photoPx = 0;
    QVector<QImage> thumbs;
    // 「观赏布局动画」用的中间帧（仅当 Params::animate 为真时非空）。
    // ⚠️ 是**先记完再回放**：本实现的松弛只要几十毫秒，边算边播等于一闪而过（参考软件慢才看得见）。
    QVector<QVector<Placement>> frames;
    // 逐帧进度百分比（与 frames 一一对应，0..100，只增不减）—— 原版按收敛误差算（定义未逆出），
    // 本实现按**帧号线性**归一化：只增不减、0 起 100 止与原版相同，中间值不保证逐点相同。
    QVector<int> framePct;
    QString error;
};

// ⚠️ 以下几族已拆出、用它们的 TU 自己 include；ShapeCollage.h **不**反向 include（对方要读 Params，反向即循环）：

// 逐帧流式回调（「边算边播」用）：**每记下一帧就回调一次**，发生在**工作线程**里，
// 界面侧必须自己排队切回 UI 线程再画。pct = 帧号线性归一（0..99；末帧的 100 由界面在成品落地时补）。
using FrameSink = std::function<void(const QVector<Placement> &frame, int pct)>;

// 生成拼贴。paths 为空时返回 error；cancel 每轮检查（置位则尽早返回）；progress 回调 0..100。
// onFrame 非空 = 边算边播：松弛主循环每轮记帧同时回调一次；⚠️ 与 create() 返回值**同源同序**
Result create(const QStringList &paths, const Params &p,
              const std::atomic_bool *cancel = nullptr,
              const std::function<void(int)> &progress = {},
              const FrameSink &onFrame = {});

} // namespace shapecollage
