#pragma once

#include "ui/WorkbenchPage.h"

class QHBoxLayout;
class QPushButton;
class QSplitter;
class QTabWidget;
class QVBoxLayout;
class ImageListPanel;
class ParamCard;

// 通用「左预览 + 下图片列表 / 右参数区」版式：八个功能页共用（超分、形状拼图、文档漂白、手写模拟、
// 证件照、马赛克拼图、内容感知缩放、风格迁移）。右栏固定 300：顶部操作带（40）+ 参数页签（28）+ 卡片列；
// 重置钮贴在页签栏最右端。
class SidebarPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit SidebarPage(const QString &title, QWidget *parent = nullptr);

protected:
    // 新建参数页签，返回卡片容器（已带 12px 左右边距、卡片间距 8）。
    QVBoxLayout *addControlTab(const QString &title);
    // 建卡并加进当前页签；卡片按内容定高，不参与拉伸。
    ParamCard *addCard(const QString &title);

    // 动作按钮：基类建好并登记，这里放进顶部操作带（28px 扁平键、24px 图标）。
    QPushButton *addAction(const QString &text, const QString &glyph,
                           const QString &tip = QString());
    QPushButton *addResetAction(const QString &tip);

    // 组装左列「上预览 / 下列表」+ 右参数区。files 宽度跟随左列。
    void buildSidebarWorkArea(QWidget *preview, ImageListPanel *files,
                              const QString &splitKey = QStringLiteral("workspaceV"));
    // 泛化重载：底部不是图片列表（手写模拟的文字输入区）。分栏手柄可拖、无高度锁。
    void buildSidebarWorkArea(QWidget *preview, QWidget *bottom,
                              const QString &splitKey = QStringLiteral("workspaceV"),
                              int bottomHeight = 240);

    // 单列左区：整列交给调用方，没有「上预览 / 下列表」分栏（图像处理 = 标题条 + 列表/预览切换栈）。
    void buildSinglePaneWorkArea(QWidget *left, ImageListPanel *files);

    QTabWidget *paramTabs() const { return paramTabs_; }

    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void placeResetTabButton();

    QWidget *controlArea_ = nullptr;
    QWidget *actionHead_ = nullptr;
    QHBoxLayout *headBox_ = nullptr;
    QTabWidget *paramTabs_ = nullptr;
    QVBoxLayout *currentTabBox_ = nullptr;
    QSplitter *vsplit_ = nullptr;
};
