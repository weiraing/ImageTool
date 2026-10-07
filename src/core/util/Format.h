#pragma once

#include <QString>

namespace util {

// 把字节数格式化成给人看的字符串：`812 B` / `12.3 KB` / `1.23 MB`。
// 负值（未知大小）返回 `—`。
//
// 原本压缩页与马赛克页各写了一份逐字节相同的实现，这里收敛成一份：
// 两页的「预计体积 / 节省比例」都读它，避免以后改了一处忘了另一处。
QString humanSize(qint64 bytes);

// 任意名字 → Windows 合法文件名：`\/:*?"<>|` 换成 `_`，去首尾空白与结尾的点。
// 给「另存为预设」这类拿用户输入当文件名的地方用（马赛克预设、手写模拟预设）。
QString sanitizeFileName(const QString &name);

} // namespace util
