#include "features/idphoto/IdSpecs.h"

#include <QCoreApplication>

namespace algo {

// 规格表：尺寸取各发证机关的通行口径；像素以 mm/dpi 换算（300dpi 一寸 = 295×413）。
// 考试报名类官方只公布像素（且逐年可能调整，以报名系统当年要求为准），用 pxW/pxH 覆盖。
// 名称列套 QT_TRANSLATE_NOOP：编译期就是原字符串，只是让 tools/strings.py 把词条收进
// 「IdSpecs」上下文（清单在 resources/strings/imtool_<语言>.ts）；
// 显示一律走 specDisplayName()；导出文件名继续用原文（见 IdSpecs.h 的说明）。
const QVector<IdSpec> &allSpecs()
{
    static const QVector<IdSpec> kSpecs = {
        // ---- 常用 ----
        {"oneInch",       QT_TRANSLATE_NOOP("IdSpecs", "标准一寸"),   "common", 25, 35, 300, 7, 42, "白/蓝/红", "#FFFFFF"},
        {"smallOneInch",  QT_TRANSLATE_NOOP("IdSpecs", "小一寸"),     "common", 22, 32, 300, 7, 42, "白/蓝",    "#FFFFFF"},
        {"bigOneInch",    QT_TRANSLATE_NOOP("IdSpecs", "大一寸"),     "common", 33, 48, 300, 7, 42, "白/蓝",    "#FFFFFF"},
        {"twoInch",       QT_TRANSLATE_NOOP("IdSpecs", "标准二寸"),   "common", 35, 49, 300, 7, 42, "白/蓝/红", "#FFFFFF"},
        {"smallTwoInch",  QT_TRANSLATE_NOOP("IdSpecs", "小二寸"),     "common", 35, 45, 300, 7, 42, "白/蓝",    "#FFFFFF"},
        // ---- 证件 ----
        {"idcard",        QT_TRANSLATE_NOOP("IdSpecs", "居民身份证"), "idcard", 26, 32, 350, 10, 45, "白", "#FFFFFF"},
        {"shebao",        QT_TRANSLATE_NOOP("IdSpecs", "社会保障卡"), "idcard", 26, 32, 350, 10, 45, "白", "#FFFFFF"},
        {"driving",       QT_TRANSLATE_NOOP("IdSpecs", "机动车驾驶证"), "idcard", 22, 32, 300, 8, 42, "白", "#FFFFFF"},
        {"passport",      QT_TRANSLATE_NOOP("IdSpecs", "护照"),       "idcard", 33, 48, 300, 8, 42, "白", "#FFFFFF"},
        {"hkmt",          QT_TRANSLATE_NOOP("IdSpecs", "港澳台通行证"), "idcard", 33, 48, 300, 8, 42, "白", "#FFFFFF"},
        // ---- 签证 ----
        {"visaUs",        QT_TRANSLATE_NOOP("IdSpecs", "美国签证"),   "visa", 51, 51, 300, 8, 42, "白", "#FFFFFF"},
        {"visaJp",        QT_TRANSLATE_NOOP("IdSpecs", "日本签证"),   "visa", 45, 45, 300, 8, 42, "白", "#FFFFFF"},
        {"visaEu",        QT_TRANSLATE_NOOP("IdSpecs", "申根签证"),   "visa", 35, 45, 300, 8, 42, "白", "#FFFFFF"},
        {"visaUk",        QT_TRANSLATE_NOOP("IdSpecs", "英国签证"),   "visa", 35, 45, 300, 8, 42, "白", "#FFFFFF"},
        {"visaCa",        QT_TRANSLATE_NOOP("IdSpecs", "加拿大签证"), "visa", 50, 70, 300, 8, 42, "白", "#FFFFFF"},
        // ---- 考试与职业（报名系统按像素收图，px 覆盖换算值）----
        {"cet",           QT_TRANSLATE_NOOP("IdSpecs", "四六级/计算机等级"), "exam", 25, 34, 144, 7, 42, "蓝/白/红", "#438EDB", 144, 192},
        {"gwy",           QT_TRANSLATE_NOOP("IdSpecs", "公务员考试"), "exam", 25, 35, 300, 7, 42, "蓝/白",  "#438EDB", 295, 413},
        {"teacher",       QT_TRANSLATE_NOOP("IdSpecs", "教师资格认定"), "exam", 25, 35, 300, 7, 42, "白",    "#FFFFFF", 295, 413},
        {"putonghua",     QT_TRANSLATE_NOOP("IdSpecs", "普通话水平测试"), "exam", 25, 35, 300, 7, 42, "蓝",   "#438EDB", 295, 413},
        // ---- 生活 ----
        {"marriage",      QT_TRANSLATE_NOOP("IdSpecs", "结婚证合影"), "life", 53, 35, 300, 0, 0, "红",   "#BE0011"},
        {"resume",        QT_TRANSLATE_NOOP("IdSpecs", "简历照"),     "life", 25, 35, 300, 7, 42, "白/蓝", "#FFFFFF"},
        {"graduation",    QT_TRANSLATE_NOOP("IdSpecs", "毕业证"),     "life", 35, 49, 300, 7, 42, "蓝",   "#438EDB"},
        {"studentCard",   QT_TRANSLATE_NOOP("IdSpecs", "学生证"),     "life", 25, 35, 300, 7, 42, "蓝/红", "#438EDB"},
    };
    return kSpecs;
}

const QVector<IdCategory> &idCategories()
{
    // 顺序就是界面「分类」下拉的顺序，与上面规格表的分组注释保持一致
    static const QVector<IdCategory> kCats = {
        {"common", QT_TRANSLATE_NOOP("IdSpecs", "常用")},
        {"idcard", QT_TRANSLATE_NOOP("IdSpecs", "证件")},
        {"visa",   QT_TRANSLATE_NOOP("IdSpecs", "签证")},
        {"exam",   QT_TRANSLATE_NOOP("IdSpecs", "考试与职业")},
        {"life",   QT_TRANSLATE_NOOP("IdSpecs", "生活")},
    };
    return kCats;
}

QVector<IdSpec> specsInCategory(const QString &category)
{
    QString key = category;
    for (const IdCategory &c : idCategories()) {
        if (category == QString::fromUtf8(c.name)) {   // 老设置里存的是中文显示名
            key = QString::fromLatin1(c.key);
            break;
        }
    }
    QVector<IdSpec> out;
    for (const IdSpec &s : allSpecs())
        if (key == QLatin1String(s.category))
            out << s;
    return out;
}

const IdSpec *specById(const QString &id)
{
    for (const IdSpec &s : allSpecs())
        if (id == QLatin1String(s.id))
            return &s;
    return nullptr;
}

QSize specPixelSize(const IdSpec &spec)
{
    if (spec.pxW > 0 && spec.pxH > 0)
        return QSize(spec.pxW, spec.pxH);
    return specPixelSize(spec, spec.dpi);
}

QSize specPixelSize(const IdSpec &spec, int dpi)
{
    // mm → px：1in = 25.4mm
    const int w = qRound(spec.wMm * dpi / 25.4);
    const int h = qRound(spec.hMm * dpi / 25.4);
    return QSize(qMax(1, w), qMax(1, h));
}

QString specDisplayName(const IdSpec &spec)
{
    // 没装翻译器时 translate() 原样返回中文，所以中文界面零成本
    return QCoreApplication::translate("IdSpecs", spec.name);
}

QString categoryDisplayName(const IdCategory &cat)
{
    return QCoreApplication::translate("IdSpecs", cat.name);
}

} // namespace algo
