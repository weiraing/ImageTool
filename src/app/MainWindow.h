#pragma once

#include <QHash>
#include <QMainWindow>
#include <QRect>
#include <QString>
#include <QStringList>

class QButtonGroup;
class QCloseEvent;
class QEvent;
class QFrame;
class QGraphicsOpacityEffect;
class QLabel;
class QParallelAnimationGroup;
class QPropertyAnimation;
class QPushButton;
class QStackedWidget;
class QWidget;

class EditPage;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    static int defaultShellWidth();
    void openFiles(const QStringList &files);

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *buildSidebar();
    QPushButton *addNavItem(const QString &glyph, const QString &text, const QString &moduleKey,
                            QWidget *page);
    // 悬浮浮层：弹性展开 + 淡入显示模块名，离开时淡出缩回。
    void showNavFlyout(QPushButton *button);
    void hideNavFlyout();
    void restoreShellState();
    // 把窗口框整体夹回桌面可用区（标题栏必须留在屏内，否则关闭按钮够不着关不掉软件）。
    // ⚠️ 只在首次显示后跑一次：窗口框厚度要等原生窗口建好才量得到，构造期全是 0。
    void clampToDesktop();
    void saveShellState();
    void rememberModule(const QString &moduleKey);
    void updateWindowTitleFromPage();
    void rememberNormalGeometry();
    void addShellShortcuts();
    void chooseImages();

    QString baseTitle_;
    QRect normalGeom_;                // 普通状态下的几何（最大化时 Windows 给的不是客户区，不能直接用）
    QStackedWidget *stack_ = nullptr;
    QButtonGroup *navGroup_ = nullptr;
    QWidget *sidebar_ = nullptr;
    QWidget *navFlyout_ = nullptr;    // hover 时从图标右缘滑出的名字浮层，与按钮连成一体
    QLabel *navFlyoutText_ = nullptr;
    QGraphicsOpacityEffect *navFlyoutFade_ = nullptr;
    QPropertyAnimation *navFlyoutAnim_ = nullptr;
    QPropertyAnimation *navFlyoutFadeAnim_ = nullptr;
    QParallelAnimationGroup *navFlyoutGroup_ = nullptr;
    QPushButton *flyoutButton_ = nullptr;
    bool flyoutExpanding_ = false;
    // 恢复上次模块期间为 true：`nav->click()` 会触发「切换即记」那条接线，
    // 别让它把刚读出来的值又写回去（多余的磁盘写，且掩盖「读失败」这类问题）。
    bool restoring_ = false;
    bool shellFixupDone_ = false;   // showEvent 一次性桌面校正的闸（见 clampToDesktop）
    QHash<QString, QPushButton *> navByKey_;
    QHash<const QWidget *, QString> pageModule_;
    EditPage *editPage_ = nullptr;
};
