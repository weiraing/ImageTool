#pragma once

#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

namespace algo {

// 证件照规格模板（证照之星「规格模板」的复刻）。
// 尺寸均为**竖版** mm（结婚证合影是横版特例，w > h）；px 由 mm/dpi 换算，
// 个别考试报名规格官方只给像素（144×192 这类），用 pxW/pxH 覆盖换算值。
// headTopPct / eyePct 是裁剪模板的两条辅助线：头顶线、眼线距照片上边的高度百分比，
// 与 ImageCanvas 裁剪框联动（见 IdPhotoPage）。
struct IdSpec {
    const char *id;
    const char *name;       // 中文原文：既是界面显示名，也是导出文件名的一部分
    const char *category;   // 分类键，取值见 idCategories()
    int wMm;
    int hMm;
    int dpi;                // 该规格的行业标准输出分辨率
    int headTopPct;
    int eyePct;
    const char *bgHint;     // 常用底色提示（展示用）
    const char *bgDefault;  // 「一键完成」套用的默认底色（#RRGGBB）
    int pxW = 0;            // 非 0 时覆盖 mm/dpi 换算（考试报名的像素规格）
    int pxH = 0;
};

// 分类：键是 ASCII，界面显示 name。设置文件里存的是键，
// 所以换了界面语言（乃至改了中文名）都不会让上次选的分类恢复不上。
struct IdCategory {
    const char *key;
    const char *name;
};

// name / bgHint 存的是中文原文，显示时要过一遍翻译表 —— 用下面两个取显示名，
// 没装翻译器时它们原样返回中文。⚠️ 拼**导出文件名**请继续用 QString::fromUtf8(spec.name)：
// 文件名是用户到硬盘上找的东西，属于数据不属于文案，换语言不该改名。
QString specDisplayName(const IdSpec &spec);
QString categoryDisplayName(const IdCategory &cat);

const QVector<IdSpec> &allSpecs();
const QVector<IdCategory> &idCategories();
// 按分类键取规格；传旧的中文显示名也认（老版本设置文件里存的是名字）。
QVector<IdSpec> specsInCategory(const QString &category);
const IdSpec *specById(const QString &id);

// 输出像素尺寸：pxW/pxH 覆盖优先，否则 mm/dpi 四舍五入。
QSize specPixelSize(const IdSpec &spec);
QSize specPixelSize(const IdSpec &spec, int dpi);

} // namespace algo
