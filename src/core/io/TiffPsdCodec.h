#pragma once

#include <QByteArray>

class QImage;

// ---------------------------------------------------------------- TIFF / PSD
//
// Qt 的图片插件里没有这两个格式（这套 Qt 6.9 只带 qgif / qico / qjpeg / qsvg），
// 而原版「文件格式」下拉里这一族是主力，所以自己写一个。
//
// 范围就卡在「导出一张成品图」，不做通用实现：
//   · 8 bit/通道，RGB 或 RGBA（源图带 alpha 就写 RGBA，否则 RGB，不白涨 25%）；
//   · TIFF 单 strip、chunky；PSD 扁平不分层；
//   · 压缩用 PackBits 行程编码 —— TIFF 里叫 PackBits(32773)、PSD 里叫 RLE(1)，
//     字节级是同一套东西，所以两个格式共用一个编码器。
//
// 故意不做的：
//   · **不写分辨率标签**。本程序的 PNG / JPG 输出现在也没带 DPI（DPI 只在界面上算尺寸用），
//     单给 TIFF 开一条特殊通路只会让各格式之间不一致；要嵌 DPI 得连着 saveImage 签名一起改。
//   · 不写 16bit / 分平面 / LZW / Deflate，不写分层 PSD，也不写 PSB
//     （PSD v1 的边长上限 30000px，超了才需要 PSB —— 本程序的画布上限够不着）。
//
// 读取只覆盖上面这个子集：本程序存出去的那张一定读得回来，
// 外面来的 TIFF（LZW / 16bit / 多 strip）一律返回空图按读失败处理。
// PSD 不提供读取 —— 现实里的 PSD 基本都带图层，那个解析器要写得比这里多十倍。
// 验收分两层：coretest 跑「自己写、自己读回来」的逐像素往返（含带 alpha 的那条分支），
// tools/fmtcheck.py 再拿 Pillow 和 libtiff 两个独立实现判一遍 —— 这两个格式的成品是
// 要交给 Photoshop / 看图软件的，自洽证明不了别人读得懂。
namespace algo {

QByteArray encodeTiff(const QImage &img);
QByteArray encodePsd(const QImage &img);

// 只认 encodeTiff 写得出的那些变体；不支持或数据不合法时返回空图。
QImage decodeTiff(const QByteArray &data);

}
