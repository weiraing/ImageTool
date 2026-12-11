#pragma once

#include <QString>

class QWidget;

namespace improcess_ui {

// 图像处理页的对话框共用件：弹窗外壳 QSS / 色块样式 / 「插入日期/时间」选择器。
QString projectDialogStyle(const QString &id);
QString dialogSwatchStyle(const QString &background, const QString &foreground = QString());
QString pickDateFormat(QWidget *parent, bool &ok);

} // namespace improcess_ui
