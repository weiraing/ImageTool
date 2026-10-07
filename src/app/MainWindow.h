#pragma once

#include <QHash>
#include <QMainWindow>
#include <QRect>
#include <QString>
#include <QStringList>

class QButtonGroup;
class QCloseEvent;
class QComboBox;
class QEvent;
class QLabel;
class QPushButton;
class QStackedWidget;
class QWidget;

class CompressPage;
class DocCleanPage;
class HwSimPage;
class SuperResPage;
class IdPhotoPage;
class MosaicPage;

// 应用主窗口：自绘标题栏 + 左侧功能导航 + 右侧功能页堆栈 + 底部状态栏。
// 窗口是**无边框**的（系统标题栏已去掉），顶部的 #TitleBar 负责拖动 / 双击最大化，
// 窗口边缘的缩放由 nativeEvent 里的 WM_NCHITTEST 交给系统处理。
//
// 退出时会把窗口位置尺寸、是否最大化、当前模块记进 config/app.ini 的 [shell] 组，
// 下次启动回到同一状态（存的是普通状态下的几何，最大化时不覆盖它）。
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    void openFiles(const QStringList &files);

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;

private:
    QWidget *buildTitleBar();
    QWidget *buildSidebar();
    QPushButton *addNavItem(const QString &glyph, const QString &text, const QString &moduleKey,
                            QWidget *page);
    void toggleMaximized();
    void syncMaxButton();
    void restoreShellState();
    void saveShellState();
    void rememberNormalGeometry();
    void addShellShortcuts();
    void chooseImages();

    QWidget *titleBar_ = nullptr;
    QWidget *winBtns_ = nullptr;      // 三个窗口按钮的容器（WM_NCHITTEST 要把它排除在 HTCAPTION 之外）
    QPushButton *maxBtn_ = nullptr;
    qint64 captionDownMs_ = 0;        // 上一次 HTCAPTION 按下时刻（自己数双击用）
    qint64 lastToggleMs_ = 0;         // 上一次最大化/还原时刻（双击两条路去重用）
    QRect normalGeom_;                // 普通状态下的几何（最大化时 Windows 给的不是客户区，不能直接用）
    QStackedWidget *stack_ = nullptr;
    QButtonGroup *navGroup_ = nullptr;
    QComboBox *lang_ = nullptr;       // 侧栏底部的语言选择（只有一种语言时不创建）
    QLabel *moduleLabel_ = nullptr;
    // 模块键 ↔ 导航：navByKey_ 用于恢复上次所在模块，pageModule_ 用于退出时记下当前模块
    QHash<QString, QPushButton *> navByKey_;
    QHash<const QWidget *, QString> pageModule_;
    DocCleanPage *docPage_ = nullptr;
    CompressPage *compressPage_ = nullptr;
    MosaicPage *mosaicPage_ = nullptr;
    HwSimPage *hwsimPage_ = nullptr;
    SuperResPage *superResPage_ = nullptr;
    IdPhotoPage *idPhotoPage_ = nullptr;
};
