#include "features/idphoto/IdSpecs.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSettings>
#include <QStringConverter>
#include <QTextStream>

namespace algo {

namespace {

constexpr double kEyeGapPct = 35.0;

struct BgName {
    const char *name;
    QRgb rgb;
};

const BgName kBgNames[] = {
    {"白",       qRgb(255, 255, 255)},
    {"白色",     qRgb(255, 255, 255)},
    {"蓝",       qRgb(0x43, 0x8E, 0xDB)},
    {"蓝色",     qRgb(0x43, 0x8E, 0xDB)},
    {"标准蓝",   qRgb(0x43, 0x8E, 0xDB)},
    {"红",       qRgb(0xBE, 0x00, 0x11)},
    {"红色",     qRgb(0xBE, 0x00, 0x11)},
    {"深蓝",     qRgb(0x2C, 0x4A, 0x80)},
    {"浅蓝",     qRgb(0xA8, 0xCB, 0xEA)},
    {"淡蓝",     qRgb(0xA8, 0xCB, 0xEA)},
    {"淡蓝色",   qRgb(0xA8, 0xCB, 0xEA)},
    {"天蓝",     qRgb(0x87, 0xCE, 0xEB)},
    {"天蓝色",   qRgb(0x87, 0xCE, 0xEB)},
    {"青色",     qRgb(0x00, 0xA0, 0xA0)},
    {"灰",       qRgb(0xDC, 0xDC, 0xDC)},
    {"灰色",     qRgb(0xDC, 0xDC, 0xDC)},
    {"淡灰",     qRgb(0xE6, 0xE6, 0xE6)},
    {"黄色",     qRgb(0xF5, 0xC5, 0x18)},
    {"蓝白渐变",   qRgb(0x43, 0x8E, 0xDB)},
    {"浅蓝白渐变", qRgb(0xA8, 0xCB, 0xEA)},
    {"淡蓝白渐变", qRgb(0xA8, 0xCB, 0xEA)},
    {"灰白渐变",   qRgb(0xDC, 0xDC, 0xDC)},
    {"蓝边渐变",   qRgb(0x43, 0x8E, 0xDB)},
};

QString trimmed(const QString &s)
{
    return s.trimmed();
}

} // namespace

// 内置「常用规格」= 原软件 size.mdb 表 112 的 18 条出厂规格（逐字，见 mdb_specs.txt）。
// 规格名是数据（不是可翻译文案）：直接写中文字面量不进 tr()，显示走 specDisplayName()（原样返回），导出文件名也用它。
const QVector<IdSpec> &allSpecs()
{
    static const QVector<IdSpec> kSpecs = [] {
        const auto mk = [](const char *id, const char *name, double mmW, double mmH,
                           double faceMm, double headMm, int dpi) {
            IdSpec s;
            s.id = QString::fromLatin1(id);
            s.name = QString::fromUtf8(name);
            s.category = QStringLiteral("common");
            s.mmW = mmW;
            s.mmH = mmH;
            s.faceMm = faceMm;
            s.headMm = headMm;
            s.dpi = dpi;
            return s;
        };
        return QVector<IdSpec>{
            mk("idcard2",    "二代证",      26,   32,   15, 1,   350),
            mk("socialcard", "社保卡",      26,   32,   15, 1,   350),
            mk("oneInch",    "标准1寸",     25,   35,   13, 1.5, 300),
            mk("twoInch",    "标准2寸",     35,   49,   18, 2.5, 300),
            mk("driving",    "驾驶证照",    22,   32,   12, 1.5, 300),
            mk("graduation", "毕业证照",    40.6, 54.2, 21, 1.7, 300),
            mk("marriage",   "结婚证照(双)", 53,  35,   32, 3.5, 300),
            mk("police",     "警官证",      33.9, 45.1, 18, 2,   300),
            mk("passportCn", "中国护照",    33,   48,   17, 2,   300),
            mk("hkmo",       "港澳通行证",  33,   48,   17, 2,   300),
            mk("visaUs",     "美国签证",    51,   51,   25, 2,   300),
            mk("visaEu",     "欧洲签证",    35,   45,   18, 2,   300),
            mk("visaJp",     "日本签证",    45,   45,   22, 2,   300),
            mk("visaCa",     "加拿大签证",  35,   45,   18, 2,   300),
            mk("visaAu",     "澳大利亚签证", 35,  45,   18, 2,   300),
            mk("visaKr",     "韩国签证",    35,   45,   18, 2,   300),
            mk("visaSg",     "新加坡签证",  35,   45,   18, 2,   300),
            mk("twPass",     "台湾通行证",  33,   48,   18, 2,   300),
        };
    }();
    return kSpecs;
}

const QVector<IdCategory> &idCategories()
{
    // 原软件只有一个「常用规格」列表（TFRM_SIZE 的 ListBox_Size）——
    static const QVector<IdCategory> kCats = {
        {"common", QT_TRANSLATE_NOOP("IdSpecs", "常用规格")},
    };
    return kCats;
}

QVector<IdSpec> specsInCategory(const QString &category)
{
    QString key = category;
    for (const IdCategory &c : idCategories()) {
        if (category == QString::fromUtf8(c.name)) {
            key = QString::fromLatin1(c.key);
            break;
        }
    }
    QVector<IdSpec> out;
    for (const IdSpec &s : allSpecs())
        if (key == s.category)
            out << s;
    return out;
}

const IdSpec *specById(const QString &id)
{
    for (const IdSpec &s : allSpecs())
        if (id == s.id)
            return &s;
    return nullptr;
}

const QVector<IdSpec> &warehouseSpecs(const QString &moduleDataDir)
{
    static QHash<QString, QVector<IdSpec>> cache;
    const auto it = cache.constFind(moduleDataDir);
    if (it != cache.constEnd())
        return it.value();

    QVector<IdSpec> specs;
    const QString path = moduleDataDir + QStringLiteral("/warehouse.tsv");
    QFile f(path);
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&f);
        in.setEncoding(QStringConverter::Utf8);
        bool header = true;
        int row = 0;
        while (!in.atEnd()) {
            const QString line = in.readLine();
            if (header) {
                header = false;
                continue;
            }
            if (line.trimmed().isEmpty())
                continue;
            const QStringList p = line.split(u'\t');
            if (p.size() < 8)
                continue;
            IdSpec s;
            s.id = QStringLiteral("wh:%1").arg(row++);
            s.name = trimmed(p.at(0));
            s.mmW = p.at(1).toDouble();
            s.mmH = p.at(2).toDouble();
            s.pxW = p.at(3).toInt();
            s.pxH = p.at(4).toInt();
            s.dpi = p.at(5).toInt();
            s.bgColors = trimmed(p.at(6));
            s.sizeLimit = trimmed(p.at(7));
            if (s.name.isEmpty() || s.mmW <= 0 || s.mmH <= 0 || s.dpi <= 0)
                continue;
            specs << s;
        }
    }
    return *cache.insert(moduleDataDir, specs);
}

QSize specPixelSize(const IdSpec &spec)
{
    if (spec.pxW > 0 && spec.pxH > 0)
        return QSize(spec.pxW, spec.pxH);
    return specPixelSize(spec, spec.dpi);
}

QSize specPixelSize(const IdSpec &spec, int dpi)
{
    const int w = qRound(spec.mmW * dpi / 25.4);
    const int h = qRound(spec.mmH * dpi / 25.4);
    return QSize(qMax(1, w), qMax(1, h));
}

int specFacePx(const IdSpec &spec)
{
    if (spec.pxFace > 0)
        return spec.pxFace;
    return qMax(0, qRound(spec.faceMm * spec.dpi / 25.4));
}

int specHeadPx(const IdSpec &spec)
{
    if (spec.pxHead > 0)
        return spec.pxHead;
    return qMax(0, qRound(spec.headMm * spec.dpi / 25.4));
}

double specHeadTopPct(const IdSpec &spec)
{
    const QSize px = specPixelSize(spec);
    if (px.height() <= 0 || spec.headMm <= 0)
        return 0.0;
    return specHeadPx(spec) * 100.0 / px.height();
}

double specEyePct(const IdSpec &spec)
{
    const double top = specHeadTopPct(spec);
    if (top <= 0.0)
        return 0.0;
    return top + kEyeGapPct;
}

QRgb specDefaultBg(const IdSpec &spec)
{
    const QStringList names = bgColorNames(spec.bgColors);
    for (const QString &n : names) {
        const QRgb c = bgColorByName(n);
        if (c != 0)
            return c;
    }
    return 0;
}

QStringList bgColorNames(const QString &enumText)
{
    // 仓库用「，」分隔，个别行用「、」；两种都切，去掉空项与重复。
    QStringList parts = enumText.split(QRegularExpression(QStringLiteral("[，、,]")));
    QStringList out;
    for (const QString &raw : parts) {
        const QString n = raw.trimmed();
        if (!n.isEmpty() && !out.contains(n))
            out << n;
    }
    return out;
}

QRgb bgColorByName(const QString &name)
{
    const QString n = name.trimmed();
    for (const BgName &b : kBgNames)
        if (n == QString::fromUtf8(b.name))
            return b.rgb;
    return 0;
}

int sizeLimitKb(const QString &sizeLimitText)
{
    static const QRegularExpression re(QStringLiteral("(\\d+)\\s*KB"),
                                       QRegularExpression::CaseInsensitiveOption);
    int maxKb = 0;
    auto it = re.globalMatch(sizeLimitText);
    while (it.hasNext()) {
        const int kb = it.next().captured(1).toInt();
        if (kb > maxKb)
            maxKb = kb;
    }
    return maxKb;
}

QString specDisplayName(const IdSpec &spec)
{
    return spec.name;
}

QString categoryDisplayName(const IdCategory &cat)
{
    return QCoreApplication::translate("IdSpecs", cat.name);
}


namespace {

QString userSpecPath(const QString &moduleDataDir)
{
    return moduleDataDir + QStringLiteral("/presets/user/idphoto_sizes.ini");
}

void writeSpec(QSettings &s, const IdSpec &sp)
{
    s.setValue(QStringLiteral("id"), sp.id);
    s.setValue(QStringLiteral("name"), sp.name);
    s.setValue(QStringLiteral("category"), sp.category);
    s.setValue(QStringLiteral("mmW"), sp.mmW);
    s.setValue(QStringLiteral("mmH"), sp.mmH);
    s.setValue(QStringLiteral("faceMm"), sp.faceMm);
    s.setValue(QStringLiteral("headMm"), sp.headMm);
    s.setValue(QStringLiteral("dpi"), sp.dpi);
    s.setValue(QStringLiteral("pxW"), sp.pxW);
    s.setValue(QStringLiteral("pxH"), sp.pxH);
    s.setValue(QStringLiteral("pxFace"), sp.pxFace);
    s.setValue(QStringLiteral("pxHead"), sp.pxHead);
    s.setValue(QStringLiteral("bgColors"), sp.bgColors);
    s.setValue(QStringLiteral("sizeLimit"), sp.sizeLimit);
}

IdSpec readSpec(QSettings &s)
{
    IdSpec sp;
    sp.id = s.value(QStringLiteral("id")).toString();
    sp.name = s.value(QStringLiteral("name")).toString();
    sp.category = s.value(QStringLiteral("category"), QStringLiteral("common")).toString();
    sp.mmW = s.value(QStringLiteral("mmW")).toDouble();
    sp.mmH = s.value(QStringLiteral("mmH")).toDouble();
    sp.faceMm = s.value(QStringLiteral("faceMm")).toDouble();
    sp.headMm = s.value(QStringLiteral("headMm")).toDouble();
    sp.dpi = s.value(QStringLiteral("dpi"), 300).toInt();
    sp.pxW = s.value(QStringLiteral("pxW")).toInt();
    sp.pxH = s.value(QStringLiteral("pxH")).toInt();
    sp.pxFace = s.value(QStringLiteral("pxFace")).toInt();
    sp.pxHead = s.value(QStringLiteral("pxHead")).toInt();
    sp.bgColors = s.value(QStringLiteral("bgColors")).toString();
    sp.sizeLimit = s.value(QStringLiteral("sizeLimit")).toString();
    return sp;
}

} // namespace

QVector<IdSpec> specList(const QString &moduleDataDir)
{
    const QString path = userSpecPath(moduleDataDir);
    if (!QFile::exists(path))
        return allSpecs();
    QSettings s(path, QSettings::IniFormat);
    const int n = s.beginReadArray(QStringLiteral("spec"));
    QVector<IdSpec> out;
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        const IdSpec sp = readSpec(s);
        // 坏行跳过；一条都解不出（ini 被写坏）时回出厂表，别让界面空掉
        if (sp.name.isEmpty() || sp.mmW <= 0 || sp.mmH <= 0 || sp.dpi <= 0)
            continue;
        out << sp;
    }
    s.endArray();
    return out.isEmpty() ? allSpecs() : out;
}

bool saveSpecList(const QString &moduleDataDir, const QVector<IdSpec> &specs)
{
    const QString path = userSpecPath(moduleDataDir);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings s(path, QSettings::IniFormat);
    s.clear();
    s.beginWriteArray(QStringLiteral("spec"), specs.size());
    for (int i = 0; i < specs.size(); ++i) {
        s.setArrayIndex(i);
        writeSpec(s, specs.at(i));
    }
    s.endArray();
    s.sync();
    return s.status() == QSettings::NoError;
}

void resetSpecList(const QString &moduleDataDir)
{
    QFile::remove(userSpecPath(moduleDataDir));
}

QString makeSpecId(const QVector<IdSpec> &existing)
{
    for (int n = 1; n < 100000; ++n) {
        const QString id = QStringLiteral("user:%1").arg(n);
        bool used = false;
        for (const IdSpec &s : existing)
            used = used || s.id == id;
        if (!used)
            return id;
    }
    return QStringLiteral("user:0");
}

const IdSpec *specByIdIn(const QVector<IdSpec> &list, const QString &id)
{
    for (const IdSpec &s : list)
        if (s.id == id)
            return &s;
    return nullptr;
}

} // namespace algo
