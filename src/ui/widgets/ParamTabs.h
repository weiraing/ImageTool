#pragma once

#include <QHBoxLayout>
#include <QList>
#include <QTabWidget>

class QResizeEvent;
class QSpacerItem;
class ParamCard;

class ParamTabs : public QTabWidget
{
    Q_OBJECT

public:
    explicit ParamTabs(QWidget *parent = nullptr);

    void addPage(const QString &title);

    ParamCard *addCard(const QString &title, int minWidth = 200);

    // 本页卡片的宽度下限（默认 ParamCard::kMinWidth），必须在 addCard() 之前调用。
    // ⚠️ 卡片多时按 kMinWidth 算出的总宽会超出可用宽度，操作区被顶出窗口；按卡内真实需要放宽。
    void setPageCardMinWidth(int w);

    void setPageCardSlots(int n);

    void setSideWidget(QWidget *widget);

    void selectFirst();

    // 参数区最小宽度必须自己定：QTabWidget 默认实现 = Σ 卡片 setFixedWidth，与 relayoutPage
    // 形成正反馈死锁（窗口压窄时卡片缩不回去、底部出横向滚动条），见 .cpp。
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    struct PageInfo {
        QWidget *page = nullptr;
        QHBoxLayout *row = nullptr;
        QList<ParamCard *> cards;
        // 卡片与右侧操作区之间的弹性项。行内顺序恒为 [卡片…][gap][操作区]，
        QSpacerItem *gap = nullptr;
        int minW = 0;
        // 0 = 按实际卡数等分（见 setPageCardSlots）。
        // ⚠️ 成员名不能叫 slots —— 那是 Qt 的宏，会被预处理掉并让 moc 报误导性错误。
        int colSlots = 0;
    };

    void relayoutPage(PageInfo &p);
    void attachSide();

    QList<PageInfo> pages_;
    QWidget *side_ = nullptr;
    QWidget *sideWrap_ = nullptr;
    int curPage_ = -1;
};
