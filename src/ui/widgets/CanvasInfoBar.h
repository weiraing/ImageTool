#pragma once

#include <QWidget>

class QLabel;

// 画布信息条：画布下方那一行提示文字（「在左侧目录树中选择图片」/「a.jpg · 2400 × 1021 px」…）。
//
// 这一行原来还并排放着「适应窗口 / 1:1 / 2× / 标尺 / 滚轮反转」五个控件。
// 按用户要求（四个模块统一）：
//   · 「适应窗口」「1:1」搬到画布窗格标题行的右端（见 CanvasPane），
//     紧挨「预览 / 原图 / 漂白结果」这些标题文字，高度贴合标题行；
//   · 「2×」「标尺」「滚轮反转」三个入口**取消**。
//     对应的能力仍留在 ImageCanvas 里（zoomTo / setRulerUnit / setWheelReversed），
//     只是界面上没有入口 —— 与「操作区不设停止按钮」的处理一致，日后要恢复很容易。
class CanvasInfoBar : public QWidget
{
    Q_OBJECT

public:
    // emptyHint：还没有图时这一行显示什么（各模块措辞不同，构造时给一次就够）。
    explicit CanvasInfoBar(const QString &emptyHint, QWidget *parent = nullptr);

    // 显示文件信息；传空串 = 回到 emptyHint。
    void setInfo(const QString &text);

private:
    QLabel *info_ = nullptr;
    QString emptyHint_;
};
