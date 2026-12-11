#include "features/idphoto/ui/StainDialog.h"

#include "ui/widgets/DialogFooter.h"
#include "ui/widgets/DialogStyle.h"
#include "ui/widgets/OpsUndoBar.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/ui/DetailCanvas.h"
#include "ui/widgets/DialogSize.h"

#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QVBoxLayout>

namespace idui {

StainDialog::StainDialog(const QImage &image, QWidget *parent)
    : QDialog(parent)
    , src_(image)
{
    setWindowTitle(StainDialog::tr("去除皮肤斑点"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    // 蓝底（原 clSkyBlue）只留给真正需要盯的半径数值，短句灰字点题。
    auto *headRow = new QHBoxLayout;
    headRow->setObjectName(QStringLiteral("StainHeadRow"));
    headRow->setSpacing(8);
    auto *tip = new QLabel(StainDialog::tr("点击斑点即可去除，滚动滚轮调节笔刷大小"), this);
    tip->setObjectName(QStringLiteral("Lbl_Tip"));
    tip->setStyleSheet(ui::dialogStyle::guide());
    headRow->addWidget(tip);
    headRow->addStretch(1);
    statusLbl_ = new QLabel(this);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    statusLbl_->setStyleSheet(ui::dialogStyle::status());
    headRow->addWidget(statusLbl_);
    radiusLbl_ = new QLabel(this);
    radiusLbl_->setObjectName(QStringLiteral("Lbl_Radius"));
    radiusLbl_->setStyleSheet(ui::dialogStyle::badge());
    headRow->addWidget(radiusLbl_);
    root->addLayout(headRow);

    // 画布各自钉控件级底色；viewport 与画布都要写，否则 paintEvent 的 fillRect 会盖回来。
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("ScrollArea_Detail"));
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignCenter);
    scroll->setStyleSheet(ui::dialogStyle::canvasFrame(
        QStringLiteral("QScrollArea#ScrollArea_Detail")));
    scroll->viewport()->setStyleSheet(ui::dialogStyle::canvasBackdrop());
    canvas_ = new BrushCanvas;
    canvas_->setObjectName(QStringLiteral("StainRubber"));
    canvas_->setStyleSheet(QStringLiteral("QWidget#StainRubber{%1}")
                               .arg(ui::dialogStyle::canvasBackdrop()));
    canvas_->setImage(src_);
    canvas_->setRadius(5);
    {
        QSettings cfg = appconfig::settings(QStringLiteral("idphoto"));
        const int saved = cfg.value(QStringLiteral("stainBrushRadius"), 5).toInt();
        if (saved >= 2 && saved <= 50)
            canvas_->setRadius(saved);
    }
    canvas_->onPick = [this](const QPointF &p) { onPick(p); };
    canvas_->onRadiusChanged = [this](int) {
        syncRadius();
        QSettings cfg = appconfig::settings(QStringLiteral("idphoto"));
        cfg.setValue(QStringLiteral("stainBrushRadius"), radius());
    };
    scroll->setWidget(canvas_);
    root->addWidget(scroll, 1);

    // 底部操作排（OpsSep + 撤销/恢复/重载 + 取消/确定）：公共件 ui::DialogFooter / OpsUndoBar
    //（原手抄 ~77 行，与 Rubber/SkinRegion 同款；样式串唯一拷贝在公共件里）。
    auto *undoBar = new ui::OpsUndoBar(StainDialog::tr("重  载"),
                                       StainDialog::tr("清空所有斑点，回到原图"), this);
    const ui::DialogFooter footer =
        ui::makeDialogFooter(QStringLiteral("StainOpsRow"), undoBar, QString(), true, this);
    // 撤销/恢复按钮的使能态仍走页面成员（syncButtons 等处引用），指回公共件里的按钮。
    undoBtn_ = undoBar->undoBtn();
    redoBtn_ = undoBar->redoBtn();
    okBtn_ = footer.ok;
    okBtn_->setEnabled(false);
    root->addWidget(footer.sep);
    root->addLayout(footer.row);

    connect(footer.ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(footer.cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(undoBar, &ui::OpsUndoBar::undoRequested, this, &StainDialog::onUndo);
    connect(undoBar, &ui::OpsUndoBar::redoRequested, this, &StainDialog::onRedo);
    connect(undoBar, &ui::OpsUndoBar::reloadRequested, this, &StainDialog::onReload);

    syncRadius();
    syncButtons();
    ui::fixDialogSize(this, 480, 640);
}

int StainDialog::radius() const
{
    return canvas_ ? canvas_->radius() : 5;
}

void StainDialog::syncRadius()
{
    if (radiusLbl_)
        radiusLbl_->setText(StainDialog::tr("笔刷 %1 px").arg(radius()));
}

void StainDialog::onPick(const QPointF &pos)
{
    algo::StainSpot sp;
    sp.pos = pos;
    sp.radius = canvas_->radius();
    spots_ << sp;
    redo_.clear();
    refresh();
    syncButtons();
}

void StainDialog::onUndo()
{
    if (spots_.isEmpty())
        return;
    redo_ << spots_.takeLast();
    refresh();
    syncButtons();
}

void StainDialog::onRedo()
{
    if (redo_.isEmpty())
        return;
    spots_ << redo_.takeLast();
    refresh();
    syncButtons();
}

void StainDialog::onReload()
{
    spots_.clear();
    redo_.clear();
    refresh();
    syncButtons();
}

void StainDialog::refresh()
{
    canvas_->setImage(algo::removeStain(src_, spots_));
}

void StainDialog::syncButtons()
{
    undoBtn_->setEnabled(!spots_.isEmpty());
    redoBtn_->setEnabled(!redo_.isEmpty());
    okBtn_->setEnabled(!spots_.isEmpty());
    if (statusLbl_) {
        statusLbl_->setText(spots_.isEmpty()
                                ? StainDialog::tr("尚未修改")
                                : StainDialog::tr("已点 %1 处").arg(spots_.size()));
    }
}

} // namespace idui
