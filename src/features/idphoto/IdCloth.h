#pragma once

#include <QImage>
#include <QString>

namespace algo {


struct ClothImage {
    QImage rgb;
    QImage mask;   // 混合权重（Format_Grayscale8，0..255）
    int w1 = 0;
    int w2 = 0;
    int w3 = 0;
    bool valid() const { return !rgb.isNull() && !mask.isNull() && w2 > w1; }
};

ClothImage loadClothFile(const QString &path);

ClothImage loadClothPng(const QString &path);

QString clothTabDir(int tab);
QString clothStyleDir(int style);

QString clothFilePath(const QString &rootDir, int tab, int style, int slot);
QString clothThumbPath(const QString &rootDir, int tab, int style, int slot);

struct ClothPlacement {
    int destX = 0, destY = 0, destW = 0, destH = 0;
};
ClothPlacement clothPlacement(const ClothImage &cloth, int neckX, int neckY, int mouthW);

// 把 cloth 合成到 base（base 尺寸不变；越界部分按 max(0,·) 取源偏移 + min 取裁剪宽高）。
QImage compositeCloth(const QImage &base, const ClothImage &cloth, const ClothPlacement &pl);

QImage applyCloth(const QImage &base, const ClothImage &cloth, int neckX, int neckY, int mouthW);

struct ClothFit {
    int neckX = 0;
    int neckY = 0;
    int mouthW = 0;
};

// 6 个微调按钮（TFRM_CLOTH Btn_Cloth*Click）。
// ⚠️ 反直觉但已逐条复核：缩小/上移/左移走 max(10, x−k)，即三个「负向」操作有下限 10；三个「正向」操作是无上限的 +=。
enum class ClothNudge { ZoomIn, ZoomOut, Up, Down, Left, Right };
void nudgeCloth(ClothFit &fit, ClothNudge which);

} // namespace algo
