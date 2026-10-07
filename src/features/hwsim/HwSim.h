#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QString>
#include <QVector>

// 手写模拟：把一段文字用「手写体 + 逐字抖动 + 逐笔画扰动」渲染到纸张背景上。
//
// 算法移植自参考软件（F:\WinTools\X-效率文档\手写模拟）所用的 handright 库，流程：
//   ① 排版：按字符逐个落笔（可选网格模式），每个字做高斯抖动
//      —— 字号、行位置、字距各一个 σ；
//   ② 掩膜：整页文字画成二值图（字=前景），取前景包围盒；
//   ③ 笔画：对包围盒内前景做 4 连通域洪泛，每个连通域算作一根「笔画」；
//   ④ 扰动：每根笔画整体做一次高斯平移 + 绕自身包围盒中心的高斯旋转，
//      再把笔画像素以墨色写到背景上（后写覆盖先写）。
//
// ⚠️ 与参考软件一致的三处细节（改了就"不像手写"）：
//   · 字号为 0 或 σ 为 0 时，`gauss()` **不消耗随机数**（handright 的 gauss 短路）；
//   · 笔画顺序 = 包围盒内按 y 行优先、x 列优先扫描时"首次命中"的先后；
//   · 旋转 θ==0 时直接返回原点（跳过三角函数），保证 σ=0 时输出完全确定。
namespace hwsim {

// 参数与参考软件界面上的 16 个数值字段一一对应（另加 2 个文件路径由界面持有）。
struct Params {
    // ---- 排版 ----
    int fontSize = 100;        // 字号（参考：ztdx）
    int lineGap = 50;          // 字竖直间距（zszjj）；实际行距 = 本值 + 字号
    int wordSpacing = 0;       // 字水平间距（zspjj）
    int marginUp = 200;        // 上边距（bianju_up）
    int marginDown = 500;      // 下边距（bianju_down）
    int marginLeft = 250;      // 左边距（bianju_left）
    int marginRight = 20;      // 右边距（bianju_right）

    // ---- 随机扰动（σ）----
    int fontSizeSigma = 0;         // 字号波动（ztdx_）
    int lineGapSigma = 0;          // 行位置波动（zszjj_）
    int wordSpacingSigma = 0;      // 字距波动（zspjj_）
    int perturbXSigma = 4;         // 笔画水平位移波动（spbhwy_）
    int perturbYSigma = 4;         // 笔画竖直位移波动（szbhwy_）
    double perturbThetaSigma = 0.05;   // 笔画旋转波动（bhxz_）

    // ---- 其他 ----
    QColor ink = QColor(0, 0, 0);                 // 墨色
    QString endChars = QStringLiteral("，。");      // 行尾标点（避开右边距）
    bool gridLayout = false;                      // 网格排版（作文格）：步进 = 字距 + 字号
    quint64 seed = 0;                             // 0 = 每次随机
};

struct Result {
    QVector<QImage> pages;   // 一页或多页（文字超出一张纸时续页）
    QString error;           // 非空表示失败（参数不合法 / 字体无效）
};

// 参数自检：返回空串表示可用，否则返回人类可读的原因（与 handright 的 _check_template 对应）
QString validate(const QImage &background, const QFont &font, const Params &p);

// 渲染。background 为纸张底图（原样保留，只在其上落墨）；
// font 需已由调用方从字体文件加载并设好 pixelSize。
Result render(const QString &text, const QImage &background, const QFont &font,
              const Params &p);

} // namespace hwsim
