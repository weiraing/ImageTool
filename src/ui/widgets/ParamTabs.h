#pragma once

#include <QHBoxLayout>
#include <QList>
#include <QTabWidget>

class QResizeEvent;
class QSpacerItem;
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

    // 本页卡片的宽度下限（默认 ParamCard::kMinWidth）。必须在 addCard() 之前调用。
    // ⚠️ 卡片数多时（手写模拟一页 6 张）按 kMinWidth 算出的总宽会超出可用宽度 ——
    //    卡片是 setFixedWidth，布局无法压缩，于是右侧操作区被顶出窗口。
    //    这类页面按「卡内内容真正需要多宽」放宽下限（见 relayoutPage 的 qBound）。
    void setPageCardMinWidth(int w);

    // 本页卡片宽度**按 n 列等分计算**（n ≥ 实际卡数；0 = 按实际卡数）。
    // 用于「本页只有 2 张卡，但要和别的分页的 4 张卡等宽」—— 否则 avail/2 会顶到上限
    // （ParamCard::kMaxWidth），切分页时卡片宽度跳一大截、右半边空一片。
    // 必须在 addCard() 之前调用。
    void setPageCardSlots(int n);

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
        // 卡片与右侧操作区之间的弹性项。行内顺序恒为 [卡片…][gap][操作区]，
        // 见 addPage / addCard / attachSide 里的说明。
        QSpacerItem *gap = nullptr;
        int minW = 0;   // 0 = 用 ParamCard::kMinWidth（见 setPageCardMinWidth）
        // 0 = 按实际卡数等分（见 setPageCardSlots）。
        // ⚠️ 成员名不能叫 `slots` —— 那是 Qt 的宏（`#define slots`），`int slots = 0;`
        //    会被预处理成 `int = 0;`，moc 只会报一句误导性的
        //    「Meta object features not supported for nested classes」。
        int colSlots = 0;
    };

    void relayoutPage(PageInfo &p);
    // 把 side_ 移到当前页的卡片行末尾（弹性项之后，因此靠右）
    void attachSide();

    QList<PageInfo> pages_;
    QWidget *side_ = nullptr;      // 操作区本体（调用方固定宽度）
    QWidget *sideWrap_ = nullptr;  // 操作区外套（顶部让出卡片标题区高度）
    int curPage_ = -1;
};
