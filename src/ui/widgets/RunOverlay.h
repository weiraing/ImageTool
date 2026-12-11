#pragma once

#include <QWidget>

class QEvent;
class QPaintEvent;
class QPushButton;
class QTimer;

// 处理中遮罩（复刻 Upscayl renderer/components/main-content/progress-bar.tsx）：
// 半透明灰底 + 居中白卡：旋转 spinner / 进度文本 / 呼吸副标题 /「停止」按钮。
// 替代页头进度条 —— 处理进度只在预览区展示。超分页、形状拼图页、马赛克拼图页共用。
// 几何跟随父画布（eventFilter 同旧空态提示口径）。
class RunOverlay : public QWidget
{
    Q_OBJECT

public:
    explicit RunOverlay(QWidget *parent);

    void begin();                    // 显示 + 启动动画（文本随后单独喂）
    void setText(const QString &t);  // 进度文本（百分数 / 加载引擎提示）
    void end();                      // 隐藏 + 停动画
    void setStopVisible(bool on);    // 停止钮可选（马赛克页不提供取消入口）

signals:
    void stopRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void relayout();

    QTimer *anim_ = nullptr;
    int spinDeg_ = 0;
    double pulse_ = 0.0;
    QString text_;
    QPushButton *stopBtn_ = nullptr;
};
