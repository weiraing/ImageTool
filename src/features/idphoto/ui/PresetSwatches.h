#pragma once

#include "features/idphoto/IdBackSet.h"
#include "ui/SwatchStyle.h"

#include <QHBoxLayout>
#include <QIcon>
#include <QPushButton>
#include <QSize>
#include <QVector>

#include <functional>

namespace idui {

// 按 presets 顺序建 Shape1..N 色块：纯色进 colorRow、图片进 imageRow；下标严格等于 Shape 编号 − 1。
inline QVector<QPushButton *> buildPresetSwatches(const QVector<algo::BackgroundPreset> &presets,
                                                  const QString &specsDir, QWidget *parent,
                                                  QHBoxLayout *colorRow, QHBoxLayout *imageRow,
                                                  const std::function<void(int)> &onPick)
{
    QVector<QPushButton *> btns;
    btns.reserve(presets.size());
    for (int i = 0; i < presets.size(); ++i) {
        const algo::BackgroundPreset &p = presets.at(i);
        auto *sw = new QPushButton(parent);
        sw->setObjectName(QStringLiteral("Shape%1").arg(i + 1));
        sw->setAccessibleName(algo::backgroundPresetDisplayName(p));
        sw->setToolTip(algo::backgroundPresetDisplayName(p));
        sw->setCheckable(true);
        sw->setAutoExclusive(false);
        sw->setFocusPolicy(Qt::NoFocus);
        if (p.kind == 1) {
            sw->setFixedSize(39, 39);
            sw->setIconSize(QSize(35, 35));
            sw->setStyleSheet(swatchStyle(0, false));
            const QString img = algo::resolveBackgroundImage(specsDir, p.imageName);
            if (!img.isEmpty())
                sw->setIcon(QIcon(img));
            imageRow->addWidget(sw);
        } else {
            sw->setFixedSize(22, 22);
            sw->setStyleSheet(swatchStyle(p.color, true));
            colorRow->addWidget(sw);
        }
        QObject::connect(sw, &QPushButton::clicked, sw, [onPick, i] { onPick(i); });
        btns << sw;
    }
    colorRow->addStretch(1);
    imageRow->addStretch(1);
    return btns;
}

} // namespace idui
