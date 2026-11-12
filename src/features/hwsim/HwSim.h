#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QString>
#include <QVector>

// 手写模拟算法（移植自参考软件的 handright 库）：排版（逐字落笔+高斯抖动）→ 二值掩膜取包围盒 → 4 连通域洪泛切「笔画」→ 每笔高斯平移+绕包围盒中心旋转后落墨（后写覆盖先写）。
// ⚠️ 与参考软件一致的三处细节（改了就"不像手写"）：σ==0 时 gauss 不消耗随机数；笔画顺序 = 包围盒内 y 行优先、x 列优先的首次命中序；θ==0 直接返回原点（σ=0 输出完全确定）。
namespace hwsim {

// 文字排版方向。竖版时字沿列自上而下排、列横向推进：Horizontal 横版 / VerticalRight 竖版右起（传统竖排）/ VerticalLeft 竖版左起。
// 口径：竖版把「行距」当列距、「字距」当列内字间距；四个边距仍是文字块到纸边的留白，与横版同一套参数。
enum class TextLayout {
    Horizontal,
    VerticalRight,
    VerticalLeft,
};

// 参数与参考软件界面上的 16 个数值字段一一对应（另加 2 个文件路径由界面持有）。
// ⚠️ paragraphIndent 是本项目扩展，参考软件没有 ⇒ 不进 18 行预设格式（加了两边就对不上），只落 config/hwsim.ini。
struct Params {
    int fontSize = 100;
    int lineGap = 50;
    int wordSpacing = 0;
    int marginUp = 200;
    int marginDown = 500;
    int marginLeft = 250;
    int marginRight = 20;
    // 段落缩进（像素）。只作用于每段第一行（段边界 = 页首 + 硬换行）；自动折行的新行不是新段落，不缩进。
    int paragraphIndent = 0;

    int fontSizeSigma = 0;
    int lineGapSigma = 0;
    int wordSpacingSigma = 0;
    int perturbXSigma = 4;
    int perturbYSigma = 4;
    double perturbThetaSigma = 0.05;

    // 出厂 0：新增参数必须让 0% 的落墨路径与旧版逐字节一致。
    int inkJitter = 0;

    QColor ink = QColor(0, 0, 0);
    QString endChars = QStringLiteral("，。");
    bool gridLayout = false;
    TextLayout layout = TextLayout::Horizontal;
    quint64 seed = 0;
};

struct Result {
    QVector<QImage> pages;
    QString error;
};

// 参数自检：返回空串表示可用，否则返回人类可读的原因（与 handright 的 _check_template 对应）
QString validate(const QImage &background, const QFont &font, const Params &p);

// 渲染。background 为纸张底图（原样保留，只在其上落墨）；
Result render(const QString &text, const QImage &background, const QFont &font,
              const Params &p);

} // namespace hwsim
