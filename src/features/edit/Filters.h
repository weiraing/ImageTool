#pragma once

#include <QImage>
#include <QString>
#include <QVector>

namespace algo {

// 内置滤镜（复刻参考软件「滤镜」页）：纯本地算法，不依赖任何素材文件，对任意分辨率成立。
struct FilterInfo {
    QString id;       // 稳定标识（存 ini 用，别用显示名）
    QString name;     // 界面显示名（走 tr()）
};

const QVector<FilterInfo> &filters();

QString filterName(const QString &id);

QImage applyFilter(const QImage &src, const QString &id, int intensity = 100);

QImage autoEnhance(const QImage &src);

} // namespace algo
