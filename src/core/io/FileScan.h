#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>

namespace algo {

// 「扫一个目录里的图片」的唯一实现：文件列表的拖放展开、批量压缩的工作集、
// 马赛克的素材库都走这里，避免同一件事在三处各写一遍过滤/排除/排序。

struct ImageScanEntry {
    QString path;
    qint64 mtimeMs = 0;   // 修改时间：放置顺序「按日期」要用
    int scanSeq = 0;      // 扫到的原始次序：放置顺序「按文件夹」要用（排序后仍保留）
};

// recursive = false 时只看 dir 本层；excludeDirs 里的目录连子树一起跳过（输出目录
// 必须排掉，否则上一轮的产物会被当成新输入再处理一遍）。
// 返回按路径不区分大小写排序，scanSeq 保持排序前的扫描次序。
QVector<ImageScanEntry> scanImages(const QString &dir, bool recursive,
                                   const QStringList &excludeDirs = {});

// 只要路径列表（不关心时间与扫描次序的调用方用这个）。
QStringList findImages(const QString &dir, bool recursive,
                       const QStringList &excludeDirs = {});

// 拖放 / 文件对话框的混合输入：目录展开成其中的图片（递归），文件按后缀过滤。
QStringList expandImagePaths(const QStringList &paths);

// 拖放事件里的 URL 列表 → 本地路径（网络快捷方式等非本地 URL 直接跳过）。
QStringList dropLocalPaths(const QList<QUrl> &urls);

// 页面级拖放：在 dropLocalPaths 之上再展开目录、只留图片。
// 目录树面板用的是上一款（它要能拖进一个文件夹来导航，不是要图片清单）。
QStringList expandDropUrls(const QList<QUrl> &urls);

// 「输出就落在源目录、文件名只多一个后缀」的工作集过滤（批量压缩的「原路径重命名」、
// 超分的「输出到源目录」共用）：名字去掉扩展名后已经以 suffixes 里某个后缀结尾的，
// 视为上一轮的产物剔除，否则 a.jpg → a_x4.png → a_x4_x4.png 越滚越多。
QStringList filterOutSuffixedProducts(const QStringList &paths, const QStringList &suffixes);

} // namespace algo
