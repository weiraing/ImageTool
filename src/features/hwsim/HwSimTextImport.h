#pragma once

#include <QString>

// 手写模拟「导入 TXT / DOCX」的文字装载（纯变换，不碰控件）：
// · .txt —— 字节自动识别：UTF-16 BOM / UTF-8（严格解码，失败回退系统 ANSI=GBK）；
// · .docx —— zip 里取 word/document.xml，按 <w:p> 抽段、<w:t> 取文、<w:br>/<w:tab> 转
//   换行/制表、XML 实体解码。18 行预设与 ini 契约无关，本文件只管「文件 → 文本」。
namespace hwsim {

// 读入一个文字文件。成功返回文本（可能为空），error 保持空串；失败返回空串、
// *error 为人类可读原因。.docx 用 Qt 私有 QZipReader 解 zip（见 HwSimTextImport.cpp 头注释）。
QString hwsimLoadTextFromFile(const QString &path, QString *error = nullptr);

// 纯函数：word/document.xml 的 XML 文本 → 正文（每个 <w:p> 一行）。可直接喂字符串做门禁。
QString hwsimDocxXmlToText(const QString &xml);

// 纯函数：文本文件字节 → QString（BOM / UTF-8 严格 / 系统 ANSI 三级识别）。
QString hwsimDecodeTextBytes(const QByteArray &bytes);

} // namespace hwsim
