#pragma once

#include <QRgb>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

namespace algo {

// 证件照规格（证照之星「证照规格设置」复刻，字段对齐原软件 size.mdb 表 112）。规格是两个独立事实：打印尺寸(毫米，含脸颊宽度/头顶距离) 与裁切规格(像素)，两者不必相等（仓库 496 条里 224 条对不上）⇒ px 独...
// 裁剪模板靠「脸颊宽度 + 头顶距离」两个绝对量定位 —— 原软件用 ASM 人脸关键点实测后按规格缩放，不是百分比（旧百分比模型已逆向纠正）。
struct IdSpec {
    QString id;
    QString name;
    QString category;
    double mmW = 0.0;
    double mmH = 0.0;
    double faceMm = 0.0;
    double headMm = 0.0;
    int dpi = 300;
    int pxW = 0;
    int pxH = 0;
    int pxFace = 0;
    int pxHead = 0;
    QString bgColors;
    QString sizeLimit;
};

struct IdCategory {
    const char *key;
    const char *name;
};

// 规格名取显示名。⚠️ 规格名是**数据**（来自 size.mdb / warehouse.tsv 的原文），
// 不是可翻译文案 —— 它同时是导出文件名的一部分，换语言不该改名。故原样返回。
QString specDisplayName(const IdSpec &spec);
QString categoryDisplayName(const IdCategory &cat);

const QVector<IdSpec> &allSpecs();
const QVector<IdCategory> &idCategories();
QVector<IdSpec> specsInCategory(const QString &category);
const IdSpec *specById(const QString &id);

// 规格仓库 = 原软件 warehouse.sz 的 496 条，运行时从 <moduleDataDir>/warehouse.tsv 读（moduleDataDir 由调用方注入）。
// 文件缺失或格式不符时返回空表（不崩）；结果按 moduleDataDir 缓存一次。
const QVector<IdSpec> &warehouseSpecs(const QString &moduleDataDir);

// 输出像素尺寸：pxW/pxH 覆盖优先，否则 mm/dpi 四舍五入。
QSize specPixelSize(const IdSpec &spec);
QSize specPixelSize(const IdSpec &spec, int dpi);

// 脸颊宽度 / 头顶距离的像素值：pxFace/pxHead 优先，否则 mm/dpi 换算。
int specFacePx(const IdSpec &spec);
int specHeadPx(const IdSpec &spec);

double specHeadTopPct(const IdSpec &spec);
double specEyePct(const IdSpec &spec);

QRgb specDefaultBg(const IdSpec &spec);

// 背景色中文名 → RGB（0 = 不认识）。覆盖仓库枚举全部写法：白/蓝/红/深蓝/浅蓝/淡蓝/天蓝/青/灰/黄 + 各渐变名（渐变取主色）。
// 底色是规格数据的一部分（warehouse 第 5 字段），界面与引擎共用这一张表。
QRgb bgColorByName(const QString &name);

QStringList bgColorNames(const QString &enumText);

// 规格的文件大小限制原文 → 上限 KB（0 = 无要求，G5/G50 保存时联动用）。
// 仓库 112 种写法只有两类：「无要求」与 KB 数字；取文中最大的 KB 数即为上限，没有数字 → 0。
int sizeLimitKb(const QString &sizeLimitText);

// specList() 是界面与引擎的当前真源：用户 ini 能解出至少一条就用它，否则回出厂表（删掉 ini = 恢复出厂）。
QVector<IdSpec> specList(const QString &moduleDataDir);
bool saveSpecList(const QString &moduleDataDir, const QVector<IdSpec> &specs);
void resetSpecList(const QString &moduleDataDir);

QString makeSpecId(const QVector<IdSpec> &existing);

const IdSpec *specByIdIn(const QVector<IdSpec> &list, const QString &id);

} // namespace algo
