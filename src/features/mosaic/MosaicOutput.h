#pragma once

// 马赛克拼图的「输出命名与分割几何」—— **纯函数**，无 UI、无 I/O；放算法层（不含 QWidget）。
// 之所以是纯函数：**文件是否存在以谓词注入**（门禁喂确定性夹具）⇒ 全部分支可离线逐字节门禁

#include "features/mosaic/Mosaic.h"

#include <QSize>
#include <QString>

#include <functional>

namespace algo {

// 输出文件路径：`<dir>/<stem><suffix>.<ext>`；newFileMode 且已存在 ⇒ 依次试 _2.._999。
// ⚠️ **病理回退（逐字保留原实现）**：_2.._999 全被占时返回**最初的路径**（即覆盖）——门禁显式锁这条。
QString mosaicOutputPath(const QString &dir, const QString &stem, const QString &suffix,
                         const QString &ext, bool newFileMode,
                         const std::function<bool(const QString &)> &exists);

// 分割马赛克图的**行列数**推导（原版手册：宽高可用 像素 / 镶元数 / 行列数 三种口径指定）。
// 返回 `false` = 两种口径都没给出可用值 ⇒ 调用方回退到交互式询问。
bool mosaicSplitGrid(const QSize &result, SplitUnit unit, int wv, int hv,
                     const QSize &tilePx, int *cols, int *rows);

QString mosaicSplitPieceName(const QString &dir, const QString &base, int row1, int col1,
                             const QString &ext);

QString mosaicMaskFileName(const QString &dir, const QString &base);

// 「独立镶元」子目录名 / 素材清单文件名（都是落盘用的固定名字，非界面文案）。
// ⚠️ 清单名必须**读写同源**：写端 writeTileList() 与读端 startLibraryLoad() 都用它。
QString mosaicTilesSubdirName();
QString mosaicTileListName();

} // namespace algo
