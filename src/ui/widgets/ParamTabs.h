#pragma once

#include <QHBoxLayout>
#include <QList>
#include <QTabWidget>

class QResizeEvent;
class ParamCard;

// 上方参数控制区的容器：一个参数分页对应顶部 Tab 条上的一个标签，每页内多张参数卡片横向排列。
// 第一个分页放常用设置，其余放不常用设置。
//
// 卡片宽度由可用宽度自适应计算（见 relayoutPage），限制在 [ParamCard::kMinWidth,
// ParamCard::kMaxWidth]，因此卡片既不会随窗口无限变宽，也不会被 Qt 平均分配剩余空间
// 而在卡片之间留下大缝隙。
//
// 分页条显示在卡片行上方，是这一区唯一的导航；页面之间切换由主窗口左侧「功能模块」侧栏负责。
// 调用方只管 addParamPage()（见 WorkbenchPage）。
//
// 可选地通过 setSideWidget() 挂一个「右上操作区」到卡片行最右侧：
// 它与卡片是同一行的兄弟控件，高度由两者中较高者决定，因此天然与卡片等高。
class ParamTabs : public QTabWidget
{
    Q_OBJECT

public:
    explicit ParamTabs(QWidget *parent = nullptr);

    // 新建一个分页，之后用 addCard() 往里加卡片
    void addPage(const QString &title);

    // 在当前分页追加一张卡片
    ParamCard *addCard(const QString &title, int minWidth = 200);

    // 把操作区挂到卡片行最右侧（靠右、与卡片等高）。切分页时自动跟随，
    // 宽度由调用方固定（见 WorkbenchPage::kActionColumnWidth）。
    void setSideWidget(QWidget *widget);

    // 全部分页/卡片建完后调用，把选中项复位到第一个分页
    void selectFirst();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    struct PageInfo {
        QWidget *page = nullptr;
        QHBoxLayout *row = nullptr;
        QList<ParamCard *> cards;
    };

    void relayoutPage(PageInfo &p);
    // 把 side_ 移到当前页的卡片行末尾（弹性项之后，因此靠右）
    void attachSide();

    QList<PageInfo> pages_;
    QWidget *side_ = nullptr;      // 操作区本体（调用方固定宽度）
    QWidget *sideWrap_ = nullptr;  // 操作区外套（顶部让出卡片标题区高度）
    int curPage_ = -1;
};
