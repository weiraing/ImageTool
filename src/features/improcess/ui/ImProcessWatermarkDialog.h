#pragma once

#include "features/improcess/ImProcess.h"

#include <QString>

class QWidget;

namespace improcess_ui {

// 原版「水印...」对话框：两页签（图片 / 文字）+ 不透明度 / 位置 / 旋转 / 边界。
// 确定后把整组水印字段写回 params，返回 true；取消返回 false 且不动 params。
bool editWatermarkParams(algo::ImProcessParams &params, bool enabledByCard,
                         const QString &previewSrc, QWidget *parent);

} // namespace improcess_ui
