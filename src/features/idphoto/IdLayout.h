#pragma once

#include <QImage>
#include <QSize>
#include <QSizeF>
#include <QString>

class QPainter;

namespace algo {

enum class SheetPaper { Photo6in, A4, A5, Custom };

enum class CodeStyle { Bar, Text };
enum class CodePos { Inside, Outside, Bottom };

QSize paperPixelSize(SheetPaper paper, bool landscape, int dpi);
QSize paperPixelSizeMM(const QSizeF &mm, bool landscape, int dpi);

QSize maxGrid(const QSize &paperPx, const QSize &cellPx, int gapXPx, int gapYPx);

struct SheetParams {
    SheetPaper paper = SheetPaper::Photo6in;
    QSizeF customMM{102.0, 152.0};
    bool landscape = true;
    int cols = 4;
    int rows = 2;
    int gapXMm = 1;
    int gapYMm = 1;
    bool autoFill = false;
    bool cutLines = true;
    QString caption;
    // codeOn=true（号码非空即画）/ Text / Outside（画在照片下方）；centered=false + origin 1mm（GAP G41 口径）。
    bool codeOn = true;
    CodeStyle codeStyle = CodeStyle::Text;
    CodePos codePos = CodePos::Outside;
    double codeHeightMm = 4;
    QString codeFont;
    bool centered = false;
    double originXMm = 1;
    double originYMm = 1;
    QImage backPlate;
    QString backPlatePath;
};

// SheetParams 的纸张像素尺寸（内置按枚举，Custom 按毫米）——布局与页面行列上限同一个口径。
QSize paperSizePx(const SheetParams &p, int dpi);

// 把成品照平铺到一张相纸上：网格（居中或起始坐标）+ 裁切线 + 证件号码 + 底版；每格尺寸即 photo 尺寸；手动行列钳到「纸面装得下」上限（号码行高算进行距）。
// blankPlate=true = 导出空白底版（TFRM_PRINTSETUP Item_Export）：照片与号码都不画，只留纸面（含底版图）与裁切线（原 DFM 存 JPG，无透明语义）。
QImage layoutSheet(const QImage &photo, const SheetParams &p, int dpi,
                   bool blankPlate = false);

// Code39 条形码自绘（无外部依赖）：text 规范化为大写合法字符（小写转大写、非法跳过、两端补 * 起止符）。
QSize code39Size(const QString &text, int unitPx, int heightPx);
void drawCode39(QPainter *p, const QPointF &topLeft, const QString &text,
                int unitPx, int heightPx);

} // namespace algo
