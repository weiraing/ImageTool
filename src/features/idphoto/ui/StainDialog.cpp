#include "features/idphoto/ui/StainDialog.h"

#include "core/config/AppConfig.h"
#include "features/idphoto/ui/DetailCanvas.h"

#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QVBoxLayout>

namespace idui {

// 旧版三处松散：① 整宽浅蓝提示条横贯 622px 只放一句长句；② 画布无边界，照片左右各 ~100px
StainDialog::StainDialog(const QImage &image, QWidget *parent)
    : QDialog(parent)
    , src_(image)
{
    setWindowTitle(StainDialog::tr("去除皮肤斑点"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    // 不再用整宽蓝底（原 clSkyBlue）：短句灰字点题，蓝底只留给真正需要盯的半径数值。
    auto *headRow = new QHBoxLayout;
    headRow->setObjectName(QStringLiteral("StainHeadRow"));
    headRow->setSpacing(8);
    auto *tip = new QLabel(StainDialog::tr("点击斑点即可去除，滚动滚轮调节笔刷大小"), this);
    tip->setObjectName(QStringLiteral("Lbl_Tip"));
    tip->setStyleSheet(QStringLiteral("color:#5F646C;font-size:12px;"));
    headRow->addWidget(tip);
    headRow->addStretch(1);
    statusLbl_ = new QLabel(this);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    statusLbl_->setStyleSheet(QStringLiteral("color:#9AA0A8;font-size:11px;"));
    headRow->addWidget(statusLbl_);
    radiusLbl_ = new QLabel(this);
    radiusLbl_->setObjectName(QStringLiteral("Lbl_Radius"));
    radiusLbl_->setStyleSheet(QStringLiteral(
        "background:#E9F0FE;color:#2F6FEB;border-radius:4px;"
        "padding:2px 8px;font-size:11px;font-weight:600;"));
    headRow->addWidget(radiusLbl_);
    root->addLayout(headRow);

    // 画布各自钉控件级底色；viewport 与画布都要写，否则 paintEvent 的 fillRect 会盖回来。
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("ScrollArea_Detail"));
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignCenter);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea#ScrollArea_Detail{border:1px solid #D2D4D9;border-radius:6px;"
        "background:#F0F1F3;}"));
    scroll->viewport()->setStyleSheet(QStringLiteral("background:#F0F1F3;"));
    canvas_ = new BrushCanvas;
    canvas_->setObjectName(QStringLiteral("StainRubber"));
    canvas_->setStyleSheet(QStringLiteral("QWidget#StainRubber{background:#F0F1F3;}"));
    canvas_->setImage(src_);
    canvas_->setRadius(5);
    {
        QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
        const int saved = cfg.value(QStringLiteral("stainBrushRadius"), 5).toInt();
        if (saved >= 2 && saved <= 50)
            canvas_->setRadius(saved);
    }
    canvas_->onPick = [this](const QPointF &p) { onPick(p); };
    canvas_->onRadiusChanged = [this](int) {
        syncRadius();
        QSettings cfg = AppConfig::settings(QStringLiteral("idphoto"));
        cfg.setValue(QStringLiteral("stainBrushRadius"), radius());
    };
    scroll->setWidget(canvas_);
    root->addWidget(scroll, 1);

    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("OpsSep"));
    sep->setFrameShape(QFrame::HLine);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QStringLiteral(
        "QFrame#OpsSep{background:#E4E5E8;border:0;min-height:1px;max-height:1px;}"));
    root->addWidget(sep);

    auto *opsRow = new QHBoxLayout;
    opsRow->setObjectName(QStringLiteral("StainOpsRow"));
    opsRow->setSpacing(6);
    auto *gb = new QGroupBox(this);
    gb->setObjectName(QStringLiteral("GB_Operate"));
    gb->setStyleSheet(QStringLiteral(
        "QGroupBox#GB_Operate{border:0;background:transparent;margin:0;padding:0;}"));
    auto *ops = new QHBoxLayout(gb);
    ops->setContentsMargins(0, 0, 0, 0);
    ops->setSpacing(4);
    // 与 RubberDialog 同款扁平按钮；控件级 QSS 把 :hover/:pressed/:disabled 写全，
    // 免得被全局规则反超（硬规则 9）。
    const QString btnStyle = QStringLiteral(
        "QPushButton{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:3px 6px;min-height:20px;}"
        "QPushButton:hover{border-color:#2F6FEB;color:#1E5AD6;}"
        "QPushButton:pressed{background:#E9F0FE;}"
        "QPushButton:disabled{color:#9AA0A8;background:#F0F1F3;border-color:#E4E5E8;}");
    undoBtn_ = new QPushButton(StainDialog::tr("撤  销"), gb);
    undoBtn_->setObjectName(QStringLiteral("Btn_Undo"));
    undoBtn_->setToolTip(StainDialog::tr("撤销（Ctrl+Z）"));
    undoBtn_->setEnabled(false);
    undoBtn_->setStyleSheet(btnStyle);
    redoBtn_ = new QPushButton(StainDialog::tr("恢  复"), gb);
    redoBtn_->setObjectName(QStringLiteral("Btn_Redo"));
    redoBtn_->setToolTip(StainDialog::tr("恢复（Ctrl+Y）"));
    redoBtn_->setEnabled(false);
    redoBtn_->setStyleSheet(btnStyle);
    auto *reloadBtn = new QPushButton(StainDialog::tr("重  载"), gb);
    reloadBtn->setObjectName(QStringLiteral("Btn_Reload"));
    reloadBtn->setToolTip(StainDialog::tr("清空所有斑点，回到原图"));
    reloadBtn->setStyleSheet(btnStyle + QStringLiteral(
        "QPushButton#Btn_Reload{border-color:transparent;background:transparent;color:#5F646C;}"
        "QPushButton#Btn_Reload:hover{border-color:#D2D4D9;background:#FFFFFF;color:#1E5AD6;}"
        "QPushButton#Btn_Reload:pressed{background:#E9F0FE;}"
        "QPushButton#Btn_Reload:disabled{color:#9AA0A8;background:transparent;"
        "border-color:transparent;}"));
    ops->addWidget(undoBtn_);
    ops->addWidget(redoBtn_);
    ops->addWidget(reloadBtn);
    opsRow->addWidget(gb);
    opsRow->addStretch(1);
    auto *cancel = new QPushButton(StainDialog::tr("取  消"), this);
    cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    cancel->setStyleSheet(btnStyle);
    okBtn_ = new QPushButton(StainDialog::tr("确  定"), this);
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setStyleSheet(QStringLiteral(
        "QPushButton#Btn_Ok{background:#2F6FEB;color:#FFFFFF;border:1px solid #2F6FEB;"
        "border-radius:5px;padding:3px 12px;min-height:20px;font-weight:600;}"
        "QPushButton#Btn_Ok:hover{background:#1E5AD6;border-color:#1E5AD6;}"
        "QPushButton#Btn_Ok:pressed{background:#1747B0;border-color:#1747B0;}"
        "QPushButton#Btn_Ok:disabled{background:#E4E5E8;color:#9AA0A8;"
        "border-color:#E4E5E8;}"));
    okBtn_->setEnabled(false);
    okBtn_->setDefault(true);
    opsRow->addWidget(cancel);
    opsRow->addWidget(okBtn_);
    root->addLayout(opsRow);

    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(undoBtn_, &QPushButton::clicked, this, &StainDialog::onUndo);
    connect(redoBtn_, &QPushButton::clicked, this, &StainDialog::onRedo);
    connect(reloadBtn, &QPushButton::clicked, this, &StainDialog::onReload);
    auto *undoShortcut = new QShortcut(QKeySequence::Undo, this);
    connect(undoShortcut, &QShortcut::activated, this, &StainDialog::onUndo);
    auto *redoShortcut = new QShortcut(QKeySequence::Redo, this);
    connect(redoShortcut, &QShortcut::activated, this, &StainDialog::onRedo);

    syncRadius();
    syncButtons();
    resize(480, 640);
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
