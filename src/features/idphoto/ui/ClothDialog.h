#pragma once

#include "features/idphoto/IdCloth.h"

#include <QDialog>
#include <QImage>
#include <QString>
#include <QVector>

class QPushButton;
class QTabWidget;
class QToolButton;
class QWidget;

namespace idui {

class ClothCanvas;

// 「衣服替换」对话框 —— 复刻 TFRM_CLOTH。原控件 objectName 沿用 Delphi 原名：Lbl_Tip/Lbl_Tip2 提示；画布（ClothCanvas，十字光标画横线）；TabControl_Cloth 4...
// 语义（同原软件）：脖子画横线 → (neckX,neckY,mouthW) → 按素材颈口等比缩放定位；画线前点缩略图只弹提示；微调立即重绘；确定后结果烘进裁剪区（破坏性）。
class ClothDialog : public QDialog
{
    Q_OBJECT

public:
    ClothDialog(const QImage &image, const QString &rootDir, QWidget *parent = nullptr);

    QImage result() const { return result_; }
    bool dirty() const { return drawn_ && cloth_.valid(); }

    // 只读缝（门禁用）：最近一次提示文案。门禁先 setMessagesSuppressed(true)，再读本函数断言。
    QString lastMessage() const { return lastMessage_; }
    void setMessagesSuppressed(bool on) { suppressMessages_ = on; }
    // 只读缝（门禁用）：当前颈线状态 (neckX, neckY, mouthW)。
    algo::ClothFit fit() const { return fit_; }

private:
    void refreshThumbs();
    void render();
    void setEditControlsEnabled(bool on);
    void pickSlot(int slot);
    void pickStyle(int style);
    void pickTab(int tab);
    void onLoadCustom();
    void onNudge(algo::ClothNudge which);
    void clearMessage() { lastMessage_.clear(); }
    void showLoadFailed();
    void showDrawFirst();
    void onLineDrawn(int neckX, int neckY, int mouthW);

    QImage src_;
    QImage result_;
    QString rootDir_;
    algo::ClothImage cloth_;
    algo::ClothFit fit_;
    bool drawn_ = false;
    int tab_ = 0;
    int style_ = 0;
    bool suppressMessages_ = false;
    QString lastMessage_;

    ClothCanvas *canvas_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    QPushButton *styleBtns_[4] = {nullptr, nullptr, nullptr, nullptr};
    QPushButton *nudgeBtns_[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    QPushButton *loadBtn_ = nullptr;
    QPushButton *okBtn_ = nullptr;
    QVector<QWidget *> slotPanels_[4];
    QVector<QToolButton *> slotButtons_[4];
};

} // namespace idui
