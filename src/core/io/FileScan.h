#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>

namespace algo {

// 「扫一个目录里的图片」的唯一实现：文件列表的拖放展开、图像处理的工作集、
// 马赛克的素材库都走这里，避免同一件事在三处各写一遍过滤/排除/排序。

struct ImageScanEntry {
    QString path;
    qint64 mtimeMs = 0;
    int scanSeq = 0;
};

// recursive = false 时只看 dir 本层；excludeDirs 连子树跳过（输出目录必须排掉，否则上一轮产物会被再处理一遍）。
QVector<ImageScanEntry> scanImages(const QString &dir, bool recursive,
                                   const QStringList &excludeDirs = {});

QStringList findImages(const QString &dir, bool recursive,
                       const QStringList &excludeDirs = {});

QStringList expandImagePaths(const QStringList &paths);

QStringList dropLocalPaths(const QList<QUrl> &urls);

QStringList expandDropUrls(const QList<QUrl> &urls);

// 「输出落在源目录、文件名只多一个后缀」的工作集过滤（压缩「原路径重命名」/超分「输出到源目录」共用）：
// 去掉扩展名后已以某后缀结尾的视为上一轮产物剔除，否则 a_x4.png → a_x4_x4.png 越滚越多。
QStringList filterOutSuffixedProducts(const QStringList &paths, const QStringList &suffixes);

} // namespace algo
