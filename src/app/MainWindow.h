#pragma once

#include <QHash>
#include <QMainWindow>
#include <QRect>
#include <QString>
#include <QStringList>

class QButtonGroup;
class QCloseEvent;
class QEvent;
class QLabel;
class QPushButton;
class QStackedWidget;
class QWidget;

class CompressPage;
class DocCleanPage;
class EditPage;
class HwSimPage;
class SealPage;
class ShapePage;
class SuperResPage;
class IdPhotoPage;
class MosaicPage;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    void openFiles(const QStringList &files);

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    QWidget *buildSidebar();
    QPushButton *addNavItem(const QString &glyph, const QString &text, const QString &moduleKey,
                            QWidget *page);
    void restoreShellState();
    // 把窗口框整体夹回桌面可用区（标题栏必须留在屏内，否则关闭按钮够不着关不掉软件）。
    // ⚠️ 只在首次显示后跑一次：窗口框厚度要等原生窗口建好才量得到，构造期全是 0。
    void clampToDesktop();
    void saveShellState();
    void rememberModule(const QString &moduleKey);
    void rememberNormalGeometry();
    void addShellShortcuts();
    void chooseImages();

    QRect normalGeom_;                // 普通状态下的几何（最大化时 Windows 给的不是客户区，不能直接用）
    QStackedWidget *stack_ = nullptr;
    QButtonGroup *navGroup_ = nullptr;
    QLabel *moduleLabel_ = nullptr;
    // 恢复上次模块期间为 true：`nav->click()` 会触发「切换即记」那条接线，
    // 别让它把刚读出来的值又写回去（多余的磁盘写，且掩盖「读失败」这类问题）。
    bool restoring_ = false;
    bool shellFixupDone_ = false;   // showEvent 一次性桌面校正的闸（见 clampToDesktop）
    QHash<QString, QPushButton *> navByKey_;
    QHash<const QWidget *, QString> pageModule_;
    DocCleanPage *docPage_ = nullptr;
    CompressPage *compressPage_ = nullptr;
    MosaicPage *mosaicPage_ = nullptr;
    HwSimPage *hwsimPage_ = nullptr;
    SealPage *sealPage_ = nullptr;
    ShapePage *shapePage_ = nullptr;
    SuperResPage *superResPage_ = nullptr;
    IdPhotoPage *idPhotoPage_ = nullptr;
    EditPage *editPage_ = nullptr;
};
