#pragma once

#include <QImage>
#include <QScrollArea>
#include <QVector>

// 纵向连续滚动的多页预览（参考 ommcmm 手写文字生成器的预览滑动展示）：
// 所有页上下堆叠在一根滚动轴上，滚轮/滚动条滑动浏览，替代「页码下拉框」翻页。
// ⚠️ 原页是全分辨率 QImage（几百页 = 数十 GB），可视页才按视口宽缩放，
//    缩放缓存走 QCache 字节上限自动逐出 —— 滑动来回不爆内存。
class PageStackView : public QScrollArea
{
    Q_OBJECT

public:
    explicit PageStackView(QWidget *parent = nullptr);

    // 一页或多页（页序即页码）；空表 = 清空。纸张单页也走它（setImages({paperImage()})）。
    void setImages(const QVector<QImage> &images);

    // 引导文案挂到可视区（预览提示随状态换；挂 view/viewport/内容三层，悬停必中）
    void setInfoTip(const QString &tip);

private:
    class Stack;
    Stack *stack_ = nullptr;
};
