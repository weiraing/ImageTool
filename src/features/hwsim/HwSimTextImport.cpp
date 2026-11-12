#include "features/hwsim/HwSimTextImport.h"

// QZipReader 是 Qt **私有**头：zip 解包 Qt 内部本就有（qzip.cpp），docx 解 zip 直接复用，
// 不引第三方库。⚠️ 私有 API 属 Qt 内部契约，本项目钉在 Qt 6.10（CMakeCache 的 Qt6_DIR），
// 升级 Qt 若编译失败按新头微调即可 —— QZipReader(fileName)/exists()/fileData() 十几年没变过。
#include <QtCore/private/qzipreader_p.h>

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringConverter>
#include <QStringDecoder>

namespace hwsim {

namespace {

// XML 实体解码（单遍，&amp;lt; 这种双转义只解一层才是对的）。
QString decodeXmlEntities(const QString &in)
{
    static const QRegularExpression ent(
        QStringLiteral("&(#x?[0-9a-fA-F]+|amp|lt|gt|quot|apos);"));
    QString out;
    out.reserve(in.size());
    qsizetype last = 0;
    auto it = ent.globalMatch(in);
    while (it.hasNext()) {
        const auto m = it.next();
        out += in.mid(last, m.capturedStart() - last);
        const QString body = m.captured(1);
        if (body.startsWith(QLatin1Char('#'))) {
            bool ok = false;
            const int ch = body.startsWith(QStringLiteral("#x"), Qt::CaseInsensitive)
                               ? body.mid(2).toInt(&ok, 16)
                               : body.mid(1).toInt(&ok, 10);
            out += (ok && ch > 0) ? QString(QChar(ch)) : m.captured(0);
        } else if (body == QLatin1String("lt")) {
            out += QLatin1Char('<');
        } else if (body == QLatin1String("gt")) {
            out += QLatin1Char('>');
        } else if (body == QLatin1String("quot")) {
            out += QLatin1Char('"');
        } else if (body == QLatin1String("apos")) {
            out += QLatin1Char('\'');
        } else {   // amp
            out += QLatin1Char('&');
        }
        last = m.capturedEnd();
    }
    out += in.mid(last);
    return out;
}

} // namespace

QString hwsimDecodeTextBytes(const QByteArray &bytes)
{
    // BOM 优先（Qt 的 fromUtf8/decode 不吃 BOM，得自己剥）；
    // UTF-8 严格解码失败 → 系统编码（中文 Windows = GBK/CP936）。Qt6 没有 GB18030 codec。
    if (bytes.size() >= 2 && uchar(bytes.at(0)) == 0xFF && uchar(bytes.at(1)) == 0xFE)
        return QStringDecoder(QStringConverter::Utf16LE).decode(bytes.mid(2));
    if (bytes.size() >= 2 && uchar(bytes.at(0)) == 0xFE && uchar(bytes.at(1)) == 0xFF)
        return QStringDecoder(QStringConverter::Utf16BE).decode(bytes.mid(2));

    QStringDecoder utf8(QStringConverter::Utf8);
    const QString text = utf8.decode(bytes);
    if (!utf8.hasError())
        return text;
    return QStringDecoder(QStringConverter::System).decode(bytes);
}

QString hwsimDocxXmlToText(const QString &xml)
{
    // 一个 token 正则同时吃三种东西，保持出现顺序：文本 run / 制表 / 段内换行。
    // ⚠️ 文本 run 必须 <w:t 后跟 '>' 或空白 —— 否则 <w:tab/> 会被 <w:t[^>]*> 抢先吞掉。
    // w:t 的内容在合法 XML 里不可能有裸 '<'（会转义成 &lt;）⇒ ([^<]*) 够用。
    static const QRegularExpression tok(
        QStringLiteral("<w:t(?:\\s[^>]*)?>([^<]*)</w:t>|<w:tab[^>]*/>|<w:br[^>]*/>"));

    // 按 </w:p> 切段：每段拼出一行；空段（文档里的空行）照留。
    // ⚠️ 自闭合空段 <w:p/>（可带属性）不产生 </w:p> —— 先展开成 <w:p></w:p> 再切，
    //     空行才不会丢。\b 挡住 <w:pPr/>：w:p 后面跟的是字母 P，词边界不成立，不会误伤。
    QString body = xml;
    static const QRegularExpression selfClosedPara(
        QStringLiteral("<w:p\\b[^>]*/>"));
    body.replace(selfClosedPara, QStringLiteral("<w:p></w:p>"));

    QString out;
    const QStringList chunks = body.split(QStringLiteral("</w:p>"));
    for (int i = 0; i < chunks.size(); ++i) {
        QString line;
        auto it = tok.globalMatch(chunks.at(i));
        while (it.hasNext()) {
            const auto m = it.next();
            const QString cap = m.captured(0);
            if (cap.startsWith(QStringLiteral("<w:tab")))
                line += QLatin1Char('\t');
            else if (cap.startsWith(QStringLiteral("<w:br")))
                line += QLatin1Char('\n');
            else
                line += decodeXmlEntities(m.captured(1));
        }
        out += line;
        if (i + 1 < chunks.size())
            out += QLatin1Char('\n');
    }
    return out;
}

QString hwsimLoadTextFromFile(const QString &path, QString *error)
{
    if (error)
        error->clear();

    if (QFileInfo(path).suffix().compare(QLatin1String("docx"), Qt::CaseInsensitive) == 0) {
        // docx = zip：取 word/document.xml（Qt 私有 QZipReader，见文件头注释）
        QZipReader reader(path);
        if (!reader.exists()) {
            if (error)
                *error = QCoreApplication::translate(
                    "HwSimPage", "不是有效的 docx 文件（或无法读取）。\n%1").arg(path);
            return {};
        }
        const QByteArray xmlBytes = reader.fileData(QStringLiteral("word/document.xml"));
        if (xmlBytes.isEmpty()) {
            if (error)
                *error = QCoreApplication::translate(
                    "HwSimPage", "docx 里没有 word/document.xml（不是 Word 正文文档）。\n%1").arg(path);
            return {};
        }
        return hwsimDocxXmlToText(QString::fromUtf8(xmlBytes));
    }

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QCoreApplication::translate("HwSimPage", "读不了这个文件：\n%1").arg(path);
        return {};
    }
    return hwsimDecodeTextBytes(f.readAll());
}

} // namespace hwsim
