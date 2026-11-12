#include "features/idphoto/ui/PrintSetupDialog.h"

#include "features/idphoto/PrintStore.h"
#include "ui/Theme.h"

#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFontDialog>
#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace idui {

namespace {

// 输入打印设置名称（复刻 TFRM_CODE：385×117；DFM 无 Caption ⇒ 无标题栏文字）。
class NameDialog : public QDialog
{
    Q_OBJECT

public:
    explicit NameDialog(const QString &name, QWidget *parent)
        : QDialog(parent)
    {
        setObjectName(QStringLiteral("Frm_Code"));
        auto *lay = new QVBoxLayout(this);
        lay->setContentsMargins(8, 6, 8, 8);
        lay->setSpacing(3);
        lay->addWidget(new QLabel(tr("输入打印设置名称：")));

        auto *group = new QGroupBox;
        auto *glay = new QHBoxLayout(group);
        glay->setContentsMargins(6, 6, 6, 6);
        edit_ = new QLineEdit(name);
        edit_->setObjectName(QStringLiteral("Edit_Code"));
        glay->addWidget(edit_);
        lay->addWidget(group);

        auto *btns = new QDialogButtonBox;
        ok_ = btns->addButton(tr("确  定"), QDialogButtonBox::AcceptRole);
        auto *cancel = btns->addButton(tr("取  消"), QDialogButtonBox::RejectRole);
        ok_->setDefault(true);
        ok_->setAutoDefault(true);
        ok_->setEnabled(!name.trimmed().isEmpty());
        cancel->setAutoDefault(false);
        connect(btns, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(btns, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(edit_, &QLineEdit::textChanged, this,
                [this](const QString &t) { ok_->setEnabled(!t.trimmed().isEmpty()); });
        lay->addWidget(btns);

        setFixedWidth(385);
        adjustSize();
    }

    QString name() const { return edit_->text().trimmed(); }

private:
    QLineEdit *edit_ = nullptr;
    QPushButton *ok_ = nullptr;
};

} // namespace

PrintSetupDialog::PrintSetupDialog(const QString &moduleDataDir, const QString &specId,
                                   const QString &specName, double specWMm, double specHMm,
                                   const QImage &photo, int dpi,
                                   const algo::SheetParams &in, const QString &printerName,
                                   QWidget *parent)
    : QDialog(parent)
    , moduleDataDir_(moduleDataDir)
    , specId_(specId)
    , specName_(specName)
    , specWMm_(specWMm)
    , specHMm_(specHMm)
    , printerName_(printerName)
    , customPapers_(algo::customPapers(moduleDataDir))
    , photo_(photo)
    , dpi_(dpi > 0 ? dpi : 300)
    , base_(in)
    , plateImg_(in.backPlate)
    , platePath_(in.backPlatePath)
    , codeFont_(in.codeFont)
{
    setObjectName(QStringLiteral("Frm_PrintSetup"));
    setWindowTitle(tr("打印排版设置---照片规格: %1(%2mm * %3mm)")
                       .arg(specName_).arg(specWMm_).arg(specHMm_));
    setModal(true);

    // 预览防抖（updatePreview 只负责起表，真正渲染在 renderPreviewNow）
    previewTimer_ = new QTimer(this);
    previewTimer_->setSingleShot(true);
    previewTimer_->setInterval(100);
    connect(previewTimer_, &QTimer::timeout, this, &PrintSetupDialog::renderPreviewNow);

    buildUi();
    wireHandlers();
    wirePlateMenu();

    applyToWidgets(in);
    refreshList();
    dirty_ = false;
    okBtn_->setEnabled(false);
    syncButtons();
    updatePreview();
    setFixedWidth(890);
    resize(890, 654);
    setFixedWidth(890);
    resize(890, 654);
}

void PrintSetupDialog::buildUi()
{    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *top = new QHBoxLayout;
    top->setSpacing(8);
    root->addLayout(top, 1);

    // ⚠️ 左列宽度有硬上限 ~276（890−16−8−590）⇒ 参数行一律收窄紧凑（spin 定宽 54、边距压缩、同类群组合并）。
    auto *leftBox = new QWidget;
    leftBox->setObjectName(QStringLiteral("Pnl_PaibanLeft"));
    leftBox->setFixedWidth(272);
    auto *left = new QVBoxLayout(leftBox);
    left->setContentsMargins(0, 0, 0, 0);
    left->setSpacing(4);
    top->addWidget(leftBox);

    listLabel_ = new QLabel(tr("当前规格已保存的打印设置"));
    listLabel_->setObjectName(QStringLiteral("Lbl_PrintSet"));
    QFont bold = listLabel_->font();
    bold.setBold(true);
    listLabel_->setFont(bold);
    left->addWidget(listLabel_);

    list_ = new QListWidget;
    list_->setObjectName(QStringLiteral("ListBox_PrintSet"));
    list_->setFixedHeight(53);
    left->addWidget(list_);

    // DFM：Btn_SetPrinter(8,83) 与 Btn_BackPicture(152,83) 同在列表下方一行；
    // 两者设计期 Enabled=False，运行期一律可用（CUT8 §2 先例）。
    auto *btnRow = new QHBoxLayout;
    printerBtn_ = new QPushButton(tr("更改打印机设置"));
    printerBtn_->setObjectName(QStringLiteral("Btn_SetPrinter"));
    printerBtn_->setAccessibleName(tr("更改打印机设置"));
    backPictureBtn_ = new QPushButton(tr("导入底版图片▼"));
    backPictureBtn_->setObjectName(QStringLiteral("Btn_BackPicture"));
    backPictureBtn_->setAccessibleName(tr("导入底版图片"));
    btnRow->addWidget(printerBtn_);
    btnRow->addStretch(1);
    btnRow->addWidget(backPictureBtn_);
    left->addLayout(btnRow);

    // 「更改打印机设置...」：Delphi TPrinterSetupDialog ⇒ QPrintDialog（选打印机+属性）。
    connect(printerBtn_, &QPushButton::clicked, this, [this] {
        QPrinter printer(QPrinter::HighResolution);
        if (!printerName_.isEmpty())
            printer.setPrinterName(printerName_);
        QPrintDialog dlg(&printer, this);
        dlg.setWindowTitle(tr("更改打印机设置"));
        if (dlg.exec() == QDialog::Accepted)
            printerName_ = printer.printerName();
    });

    auto *group = new QGroupBox(tr("排版"));
    group->setObjectName(QStringLiteral("GB_PaibanSet"));
    // 只压左列宽不够（硬上限 ~276），必须同时压内衬 —— 控件级样式表只作用本对话框的后代群组框；左右内衬压 0 回收 48px。
    group->setStyleSheet(QStringLiteral("QGroupBox{padding:4px 0px 4px 0px;}"));
    auto *glay = new QVBoxLayout(group);
    glay->setContentsMargins(4, 4, 4, 4);
    glay->setSpacing(2);
    left->addWidget(group, 1);

    auto *orient = new QGroupBox(tr("纸张与方向"));
    orient->setObjectName(QStringLiteral("GB_PhotoOrient"));
    auto *oLay = new QVBoxLayout(orient);
    oLay->setContentsMargins(4, 4, 4, 4);
    oLay->setSpacing(2);

    // 纸张行（条目 data 口径同 IdPhotoPage 旧「纸张」下拉：内置 = int 枚举，自建 = "custom:<名>"）
    auto *paperRow = new QHBoxLayout;
    paperRow->setSpacing(4);
    auto *paperLabel = new QLabel(tr("纸张："));
    paperLabel->setObjectName(QStringLiteral("Lbl_Paper"));
    paperCombo_ = new QComboBox;
    paperCombo_->setObjectName(QStringLiteral("CB_Paper"));
    paperCombo_->addItem(tr("六寸相纸"), int(algo::SheetPaper::Photo6in));
    paperCombo_->addItem(QStringLiteral("A4"), int(algo::SheetPaper::A4));
    paperCombo_->addItem(QStringLiteral("A5"), int(algo::SheetPaper::A5));
    for (const algo::CustomPaper &p : customPapers_)
        paperCombo_->addItem(p.name, QStringLiteral("custom:") + p.name);
    paperRow->addWidget(paperLabel);
    paperRow->addWidget(paperCombo_, 1);
    oLay->addLayout(paperRow);

    auto *dirRow = new QHBoxLayout;
    portrait_ = new QRadioButton(tr("纵向"));
    portrait_->setObjectName(QStringLiteral("RB_Portrait"));
    landScape_ = new QRadioButton(tr("横向"));
    landScape_->setObjectName(QStringLiteral("RB_LandScape"));
    dirRow->addWidget(portrait_);
    dirRow->addStretch(1);
    dirRow->addWidget(landScape_);
    oLay->addLayout(dirRow);
    glay->addWidget(orient);

    codeCheck_ = new QCheckBox(tr("打印证件号码"));
    codeCheck_->setObjectName(QStringLiteral("CB_Code"));
    connect(codeCheck_, &QCheckBox::toggled, this, [this](bool on) {
        setCodeEnabled(on);
        markDirty();
    });
    glay->addWidget(codeCheck_);

    auto *codeBox = new QGroupBox(tr("证件号码打印设置"));
    codeBox->setObjectName(QStringLiteral("GB_Code"));
    auto *cLay = new QVBoxLayout(codeBox);
    cLay->setContentsMargins(4, 4, 4, 4);
    cLay->setSpacing(2);

    // ⚠️ 自定：原版全程序无号码文本框 ⇒ 不在这里补框「打印证件号码」将无可印内容，故收进 GB_Code 组顶部。
    auto *codeRow = new QHBoxLayout;
    auto *codeLabel = new QLabel(tr("证件号码："));
    codeLabel->setObjectName(QStringLiteral("Lbl_Code"));
    codeEdit_ = new QLineEdit;
    codeEdit_->setObjectName(QStringLiteral("Edit_Code"));
    codeEdit_->setPlaceholderText(tr("证件号码（如 110101199001011234）"));
    codeEdit_->setClearButtonEnabled(true);
    codeRow->addWidget(codeLabel);
    codeRow->addWidget(codeEdit_);
    cLay->addLayout(codeRow);

    // 子控件 objectName 一律不变，门禁与 setCodeEnabled 都按它们定位 ⇒ 合并零影响。）
    auto *posBox = new QGroupBox(tr("显示位置与形式"));
    posBox->setObjectName(QStringLiteral("GB_CodePostion"));
    auto *pLay = new QVBoxLayout(posBox);
    pLay->setContentsMargins(4, 4, 4, 4);
    pLay->setSpacing(2);
    auto *codePosRow = new QHBoxLayout;
    codePosRow->setSpacing(4);
    inner_ = new QRadioButton(tr("照片里面"));
    inner_->setObjectName(QStringLiteral("RB_Inner"));
    outer_ = new QRadioButton(tr("照片外面"));
    outer_->setObjectName(QStringLiteral("RB_Outer"));
    bottom_ = new QRadioButton(tr("相纸底部"));
    bottom_->setObjectName(QStringLiteral("RB_Bottom"));
    codePosRow->addWidget(inner_);
    codePosRow->addWidget(outer_);
    codePosRow->addWidget(bottom_);
    codePosRow->addStretch(1);
    pLay->addLayout(codePosRow);

    auto *codeTypeRow = new QHBoxLayout;
    codeTypeRow->setSpacing(4);
    auto *typeLabel = new QLabel(tr("显示形式："));
    typeLabel->setObjectName(QStringLiteral("Lbl_CodeType"));
    barCode_ = new QRadioButton(tr("条形码形式"));
    barCode_->setObjectName(QStringLiteral("RB_BarCode"));
    codeText_ = new QRadioButton(tr("字符形式"));
    codeText_->setObjectName(QStringLiteral("RB_Code"));
    codeTypeRow->addWidget(typeLabel);
    codeTypeRow->addWidget(barCode_);
    codeTypeRow->addWidget(codeText_);
    codeTypeRow->addStretch(1);
    pLay->addLayout(codeTypeRow);

    // 修法 = 两个 QButtonGroup 显式分组（入组按钮不再走同父互斥），两组各自互斥、外观仍是一张框；⚠️ 这 5 个单选都成对赋值，「互斥组不能 setChecked(false) 落掉已选中项」的限制踩不到。
    auto *posGroup = new QButtonGroup(this);
    posGroup->addButton(inner_);
    posGroup->addButton(outer_);
    posGroup->addButton(bottom_);
    auto *codeStyleGroup = new QButtonGroup(this);
    codeStyleGroup->addButton(barCode_);
    codeStyleGroup->addButton(codeText_);

    cLay->addWidget(posBox);

    auto *heightRow = new QHBoxLayout;
    auto *heightLabel = new QLabel(tr("显示高度(mm)："));
    heightLabel->setObjectName(QStringLiteral("Lbl_CodeHeight"));
    codeHeight_ = new QSpinBox;
    codeHeight_->setObjectName(QStringLiteral("SE_CodeHeight"));
    codeHeight_->setRange(3, 50);
    codeHeight_->setValue(4);
    codeHeight_->setFixedWidth(54);
    fontBtn_ = new QPushButton(tr("字体设置"));
    fontBtn_->setObjectName(QStringLiteral("Btn_Font"));
    heightRow->addWidget(heightLabel);
    heightRow->addWidget(codeHeight_);
    heightRow->addStretch(1);
    heightRow->addWidget(fontBtn_);
    cLay->addLayout(heightRow);
    glay->addWidget(codeBox);

    // 子控件 objectName 一律不变，门禁与 setManualCount 都按它们定位 ⇒ 合并零影响。）
    auto *numBox = new QGroupBox(tr("照片间距与数量"));
    numBox->setObjectName(QStringLiteral("GB_PaibanMode"));
    auto *nLay = new QVBoxLayout(numBox);
    nLay->setContentsMargins(4, 4, 4, 4);
    nLay->setSpacing(2);

    auto *invRow = new QHBoxLayout;
    invRow->setSpacing(4);
    auto *hInvLabel = new QLabel(tr("横向(mm)："));
    hInvLabel->setObjectName(QStringLiteral("Lbl_Hinv"));
    gapXSpin_ = new QSpinBox;
    gapXSpin_->setObjectName(QStringLiteral("SE_Hinv"));
    gapXSpin_->setRange(0, 50);
    gapXSpin_->setValue(1);
    gapXSpin_->setFixedWidth(54);
    auto *vInvLabel = new QLabel(tr("纵向(mm)："));
    vInvLabel->setObjectName(QStringLiteral("Lbl_Vinv"));
    gapYSpin_ = new QSpinBox;
    gapYSpin_->setObjectName(QStringLiteral("SE_Vinv"));
    gapYSpin_->setRange(0, 50);
    gapYSpin_->setValue(1);
    gapYSpin_->setFixedWidth(54);
    invRow->addWidget(hInvLabel);
    invRow->addWidget(gapXSpin_);
    invRow->addSpacing(4);
    invRow->addWidget(vInvLabel);
    invRow->addWidget(gapYSpin_);
    invRow->addStretch(1);
    nLay->addLayout(invRow);

    full_ = new QRadioButton(tr("排满整页"));
    full_->setObjectName(QStringLiteral("RB_Full"));
    manualCount_ = new QRadioButton(tr("自定义张数"));
    manualCount_->setObjectName(QStringLiteral("RB_ManualCount"));
    auto *modeRow = new QHBoxLayout;
    modeRow->setSpacing(8);
    modeRow->addWidget(full_);
    modeRow->addWidget(manualCount_);
    modeRow->addStretch(1);
    nLay->addLayout(modeRow);

    auto *numRow = new QHBoxLayout;
    numRow->setSpacing(4);
    auto *hNumLabel = new QLabel(tr("横向张数："));
    hNumLabel->setObjectName(QStringLiteral("Lbl_Hnum"));
    colsSpin_ = new QSpinBox;
    colsSpin_->setObjectName(QStringLiteral("SE_Hnum"));
    colsSpin_->setRange(1, 50);
    colsSpin_->setFixedWidth(54);
    auto *vNumLabel = new QLabel(tr("纵向张数："));
    vNumLabel->setObjectName(QStringLiteral("Lbl_Vnum"));
    rowsSpin_ = new QSpinBox;
    rowsSpin_->setObjectName(QStringLiteral("SE_Vnum"));
    rowsSpin_->setRange(1, 50);
    rowsSpin_->setFixedWidth(54);
    numRow->addWidget(hNumLabel);
    numRow->addWidget(colsSpin_);
    numRow->addSpacing(4);
    numRow->addWidget(vNumLabel);
    numRow->addWidget(rowsSpin_);
    numRow->addStretch(1);
    nLay->addLayout(numRow);
    glay->addWidget(numBox);

    auto *posGroupBox = new QGroupBox(tr("打印位置"));
    posGroupBox->setObjectName(QStringLiteral("GB_Pos"));
    auto *pgLay = new QVBoxLayout(posGroupBox);
    pgLay->setContentsMargins(4, 4, 4, 4);
    pgLay->setSpacing(2);
    center_ = new QRadioButton(tr("居中打印"));
    center_->setObjectName(QStringLiteral("RB_Center"));
    manualPos_ = new QRadioButton(tr("自定义起始坐标(单位mm)"));
    manualPos_->setObjectName(QStringLiteral("RB_ManualPos"));
    // ⚠️ 这两个单选各占一行：原版 DFM 里本就是上下两行（RB_Center Top=19、RB_ManualPos Top=41）—— 忠实复刻。
    pgLay->addWidget(center_);
    pgLay->addWidget(manualPos_);
    auto *posRow = new QHBoxLayout;
    auto *hPosLabel = new QLabel(tr("左边距："));
    hPosLabel->setObjectName(QStringLiteral("Lbl_Hpos"));
    originXSpin_ = new QSpinBox;
    originXSpin_->setObjectName(QStringLiteral("SE_Hpos"));
    originXSpin_->setRange(-500, 500);
    originXSpin_->setValue(1);
    originXSpin_->setFixedWidth(54);
    auto *vPosLabel = new QLabel(tr("顶边距："));
    vPosLabel->setObjectName(QStringLiteral("Lbl_Vpos"));
    originYSpin_ = new QSpinBox;
    originYSpin_->setObjectName(QStringLiteral("SE_Vpos"));
    originYSpin_->setRange(-500, 500);
    originYSpin_->setValue(1);
    originYSpin_->setFixedWidth(54);
    posRow->addWidget(hPosLabel);
    posRow->addWidget(originXSpin_);
    posRow->addSpacing(4);
    posRow->addWidget(vPosLabel);
    posRow->addWidget(originYSpin_);
    posRow->addStretch(1);
    pgLay->addLayout(posRow);
    glay->addWidget(posGroupBox);

    frameCheck_ = new QCheckBox(tr("打印时显示照片裁切线"));
    frameCheck_->setObjectName(QStringLiteral("CB_Frame"));
    connect(frameCheck_, &QCheckBox::toggled, this, &PrintSetupDialog::markDirty);
    glay->addWidget(frameCheck_);
    glay->addStretch(1);

    auto *paperFrame = new QFrame;
    paperFrame->setObjectName(QStringLiteral("SP_Paper"));
    paperFrame->setFixedSize(590, 590);
    paperFrame->setStyleSheet(QStringLiteral("QFrame#SP_Paper{background:%1;border:1px solid %2;}")
                                 .arg(QString::fromLatin1(Theme::kCanvasBg),
                                      QString::fromLatin1(Theme::kBorderStrong)));
    auto *fLay = new QVBoxLayout(paperFrame);
    fLay->setContentsMargins(4, 4, 4, 4);
    preview_ = new QLabel;
    preview_->setObjectName(QStringLiteral("Img_Paper"));
    preview_->setAlignment(Qt::AlignCenter);
    fLay->addWidget(preview_);
    top->addWidget(paperFrame);

    auto *bottomRow = new QHBoxLayout;
    auto *pnl = new QFrame;
    pnl->setObjectName(QStringLiteral("Pnl_Button"));
    pnl->setStyleSheet(QStringLiteral("QFrame#Pnl_Button{border:1px solid %1;}")
                           .arg(QString::fromLatin1(Theme::kBorderStrong)));
    auto *pLay2 = new QHBoxLayout(pnl);
    pLay2->setContentsMargins(8, 6, 8, 6);
    reNameBtn_ = new QPushButton(tr("重命名"));
    reNameBtn_->setObjectName(QStringLiteral("Btn_ReName"));
    newBtn_ = new QPushButton(tr("新  建"));
    newBtn_->setObjectName(QStringLiteral("Btn_New"));
    saveBtn_ = new QPushButton(tr("保  存"));
    saveBtn_->setObjectName(QStringLiteral("Btn_Save"));
    deleteBtn_ = new QPushButton(tr("删  除"));
    deleteBtn_->setObjectName(QStringLiteral("Btn_Delete"));
    saveBtn_->setEnabled(false);
    deleteBtn_->setEnabled(false);
    for (QPushButton *b : {reNameBtn_, newBtn_, saveBtn_, deleteBtn_})
        b->setFixedWidth(80);
    pLay2->addWidget(reNameBtn_);
    pLay2->addWidget(newBtn_);
    pLay2->addWidget(saveBtn_);
    pLay2->addWidget(deleteBtn_);
    bottomRow->addWidget(pnl);
    bottomRow->addStretch(1);

    okBtn_ = new QPushButton(tr("选  择"));
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setDefault(true);
    okBtn_->setEnabled(false);
    auto *cancelBtn = new QPushButton(tr("取  消"));
    cancelBtn->setObjectName(QStringLiteral("Btn_Cancel"));
    okBtn_->setFixedWidth(80);
    cancelBtn->setFixedWidth(80);
    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    bottomRow->addWidget(okBtn_);
    bottomRow->addWidget(cancelBtn);
    root->addLayout(bottomRow);

}

void PrintSetupDialog::wireHandlers()
{
    auto dirtySignal = [this](auto) { markDirty(); };
    connect(paperCombo_, &QComboBox::currentIndexChanged, this, dirtySignal);
    connect(portrait_, &QRadioButton::toggled, this, dirtySignal);
    connect(landScape_, &QRadioButton::toggled, this, dirtySignal);
    connect(codeEdit_, &QLineEdit::textChanged, this, dirtySignal);
    connect(inner_, &QRadioButton::toggled, this, dirtySignal);
    connect(outer_, &QRadioButton::toggled, this, dirtySignal);
    connect(bottom_, &QRadioButton::toggled, this, dirtySignal);
    connect(barCode_, &QRadioButton::toggled, this, dirtySignal);
    connect(codeText_, &QRadioButton::toggled, this, dirtySignal);
    connect(full_, &QRadioButton::toggled, this, [this](bool on) {
        setManualCount(!on);
        markDirty();
    });
    connect(manualCount_, &QRadioButton::toggled, this, [this](bool on) {
        setManualCount(on);
        markDirty();
    });
    connect(center_, &QRadioButton::toggled, this, dirtySignal);
    connect(manualPos_, &QRadioButton::toggled, this, dirtySignal);
    for (QSpinBox *s : {codeHeight_, gapXSpin_, gapYSpin_, colsSpin_, rowsSpin_,
                        originXSpin_, originYSpin_})
        connect(s, &QSpinBox::valueChanged, this, dirtySignal);

    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || loading_)
            return;
        algo::SheetParams p;
        if (!algo::loadPrintSet(moduleDataDir_, specId_, list_->item(row)->text(), &p))
            return;
        base_ = p;
        platePath_ = p.backPlatePath;
        plateImg_ = p.backPlatePath.isEmpty() ? QImage() : QImage(p.backPlatePath);
        codeFont_ = p.codeFont;
        applyToWidgets(p);
        dirty_ = true;
        okBtn_->setEnabled(true);
        syncButtons();
        updatePreview();
    });
    connect(newBtn_, &QPushButton::clicked, this, [this] {
        NameDialog dlg(QString(), this);
        if (dlg.exec() != Accepted || dlg.name().isEmpty())
            return;
        if (!algo::savePrintSet(moduleDataDir_, specId_, dlg.name(), currentParams())) {
            QMessageBox::warning(this, tr("打印排版设置"), tr("保存失败"));
            return;
        }
        refreshList(dlg.name());
        dirty_ = false;
        okBtn_->setEnabled(true);
        syncButtons();
    });
    connect(saveBtn_, &QPushButton::clicked, this, [this] {
        const int row = list_->currentRow();
        if (row < 0)
            return;
        if (!algo::savePrintSet(moduleDataDir_, specId_, list_->item(row)->text(),
                                currentParams())) {
            QMessageBox::warning(this, tr("打印排版设置"), tr("保存失败"));
            return;
        }
        dirty_ = false;
        syncButtons();
    });
    connect(reNameBtn_, &QPushButton::clicked, this, [this] {
        const int row = list_->currentRow();
        if (row < 0)
            return;
        const QString oldName = list_->item(row)->text();
        algo::SheetParams stored;
        if (!algo::loadPrintSet(moduleDataDir_, specId_, oldName, &stored))
            return;
        NameDialog dlg(oldName, this);
        if (dlg.exec() != Accepted || dlg.name().isEmpty() || dlg.name() == oldName)
            return;
        if (!algo::savePrintSet(moduleDataDir_, specId_, dlg.name(), stored)) {
            QMessageBox::warning(this, tr("打印排版设置"), tr("保存失败"));
            return;
        }
        algo::removePrintSet(moduleDataDir_, specId_, oldName);
        refreshList(dlg.name());
        syncButtons();
    });
    connect(deleteBtn_, &QPushButton::clicked, this, [this] {
        const int row = list_->currentRow();
        if (row < 0)
            return;
        algo::removePrintSet(moduleDataDir_, specId_, list_->item(row)->text());
        refreshList();
        syncButtons();
    });
    connect(fontBtn_, &QPushButton::clicked, this, [this] {
        QFont start;
        if (!codeFont_.isEmpty())
            start.fromString(codeFont_);
        bool ok = false;
        const QFont picked = QFontDialog::getFont(&ok, start, this);
        if (!ok)
            return;
        codeFont_ = picked.toString();
        markDirty();
        updatePreview();
    });
}

// 底版菜单（PM_PageBack）：导出空白底版 / 导入完成的底版 / 清除。菜单随本函数创建，
// 只在这里被引用，不必挂成员；弹出锚点 backPictureBtn_ 由 buildUi 先建好。
void PrintSetupDialog::wirePlateMenu()
{    auto *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("PM_PageBack"));
    auto *itemExport = menu->addAction(tr("导出空白底版图片"));
    itemExport->setObjectName(QStringLiteral("Item_Export"));
    auto *itemImport = menu->addAction(tr("导入编辑完成的底版图片"));
    itemImport->setObjectName(QStringLiteral("Item_Import"));
    auto *itemClear = menu->addAction(tr("清除底版图片"));
    itemClear->setObjectName(QStringLiteral("Item_Clear"));
    connect(backPictureBtn_, &QPushButton::clicked, this, [this, menu] {
        menu->popup(backPictureBtn_->mapToGlobal(QPoint(0, backPictureBtn_->height())));
    });
    connect(itemImport, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("导入编辑完成的底版图片"), platePath_,
            tr("JPG 图片 (*.jpg)"));
        if (path.isEmpty())
            return;
        const QImage img(path);
        if (img.isNull()) {
            QMessageBox::warning(this, tr("打印排版设置"), tr("图片加载失败：%1").arg(path));
            return;
        }
        plateImg_ = img;
        platePath_ = path;
        markDirty();
        updatePreview();
    });
    connect(itemClear, &QAction::triggered, this, [this] {
        plateImg_ = {};
        platePath_.clear();
        markDirty();
        updatePreview();
    });
    connect(itemExport, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getSaveFileName(
            this, tr("导出空白底版图片"),
            QDir::toNativeSeparators(tr("底版图片.jpg")), tr("JPG 图片 (*.jpg)"));
        if (path.isEmpty())
            return;
        const QImage plate =
            algo::layoutSheet(photo_, currentParams(), dpi_, /*blankPlate=*/true);
        if (plate.isNull() || !plate.save(path))
            QMessageBox::warning(this, tr("打印排版设置"), tr("保存失败：%1").arg(path));
    });
}

algo::SheetParams PrintSetupDialog::params() const
{
    return currentParams();
}

algo::SheetParams PrintSetupDialog::currentParams() const
{
    algo::SheetParams p = base_;
    const QVariant pd = paperCombo_->currentData();
    if (pd.typeId() == QMetaType::QString) {
        const QString name = pd.toString().mid(QStringLiteral("custom:").size());
        for (const algo::CustomPaper &cp : customPapers_) {
            if (cp.name == name) {
                p.paper = algo::SheetPaper::Custom;
                p.customMM = QSizeF(cp.wmm, cp.hmm);
                break;
            }
        }
        // 快照里没有（纸刚被删）→ 保持入参的纸张，不静默改纸
    } else {
        switch (pd.toInt()) {
        case int(algo::SheetPaper::A4): p.paper = algo::SheetPaper::A4; break;
        case int(algo::SheetPaper::A5): p.paper = algo::SheetPaper::A5; break;
        default: p.paper = algo::SheetPaper::Photo6in; break;
        }
    }
    p.landscape = landScape_->isChecked();
    p.codeOn = codeCheck_->isChecked();
    p.codePos = inner_->isChecked()   ? algo::CodePos::Inside
                : bottom_->isChecked() ? algo::CodePos::Bottom
                                       : algo::CodePos::Outside;
    p.codeStyle = codeText_->isChecked() ? algo::CodeStyle::Text : algo::CodeStyle::Bar;
    p.codeHeightMm = codeHeight_->value();
    p.gapXMm = gapXSpin_->value();
    p.gapYMm = gapYSpin_->value();
    p.autoFill = full_->isChecked();
    p.cols = colsSpin_->value();
    p.rows = rowsSpin_->value();
    p.centered = center_->isChecked();
    p.originXMm = originXSpin_->value();
    p.originYMm = originYSpin_->value();
    p.cutLines = frameCheck_->isChecked();
    p.backPlate = plateImg_;
    p.backPlatePath = platePath_;
    p.codeFont = codeFont_;
    p.caption = codeEdit_->text().trimmed();
    return p;
}

void PrintSetupDialog::applyToWidgets(const algo::SheetParams &p)
{
    loading_ = true;
    {
        int idx = -1;
        if (p.paper == algo::SheetPaper::Custom) {
            for (int i = 3; i < paperCombo_->count(); ++i) {
                const QString name = paperCombo_->itemData(i).toString();
                for (const algo::CustomPaper &cp : customPapers_) {
                    if (QStringLiteral("custom:") + cp.name == name
                        && qFuzzyCompare(cp.wmm + 1.0, p.customMM.width() + 1.0)
                        && qFuzzyCompare(cp.hmm + 1.0, p.customMM.height() + 1.0)) {
                        idx = i;
                        break;
                    }
                }
                if (idx >= 0)
                    break;
            }
        } else {
            idx = paperCombo_->findData(int(p.paper));
        }
        if (idx >= 0)
            paperCombo_->setCurrentIndex(idx);   // 找不到就保持现选（自建纸被删时的兜底）
    }
    landScape_->setChecked(p.landscape);
    portrait_->setChecked(!p.landscape);
    codeEdit_->setText(p.caption);
    codeCheck_->setChecked(p.codeOn);
    inner_->setChecked(p.codePos == algo::CodePos::Inside);
    bottom_->setChecked(p.codePos == algo::CodePos::Bottom);
    outer_->setChecked(p.codePos == algo::CodePos::Outside);
    barCode_->setChecked(p.codeStyle == algo::CodeStyle::Bar);
    codeText_->setChecked(p.codeStyle == algo::CodeStyle::Text);
    codeHeight_->setValue(int(p.codeHeightMm));
    gapXSpin_->setValue(p.gapXMm);
    gapYSpin_->setValue(p.gapYMm);
    full_->setChecked(p.autoFill);
    manualCount_->setChecked(!p.autoFill);
    colsSpin_->setValue(p.cols);
    rowsSpin_->setValue(p.rows);
    center_->setChecked(p.centered);
    manualPos_->setChecked(!p.centered);
    originXSpin_->setValue(int(p.originXMm));
    originYSpin_->setValue(int(p.originYMm));
    frameCheck_->setChecked(p.cutLines);
    setCodeEnabled(p.codeOn);
    setManualCount(!p.autoFill);
    loading_ = false;
}

void PrintSetupDialog::updatePreview()
{
    // 防抖：连打字/拖动不逐 keystroke 渲染整张 300dpi 纸面；停手 100ms 后真正重渲染
    previewTimer_->start();
}

void PrintSetupDialog::renderPreviewNow()
{
    const QImage sheet = algo::layoutSheet(photo_, currentParams(), dpi_);
    if (sheet.isNull()) {
        preview_->clear();
        return;
    }
    preview_->setPixmap(QPixmap::fromImage(sheet).scaled(
        578, 578, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void PrintSetupDialog::markDirty()
{
    if (loading_)
        return;
    dirty_ = true;
    okBtn_->setEnabled(true);
    syncButtons();
    updatePreview();
}

void PrintSetupDialog::refreshList(const QString &selectName)
{
    const QSignalBlocker blocker(list_);
    list_->clear();
    const QStringList names = algo::printSetNames(moduleDataDir_, specId_);
    for (const QString &n : names)
        list_->addItem(n);
    if (!selectName.isEmpty()) {
        const QList<QListWidgetItem *> hits = list_->findItems(selectName, Qt::MatchExactly);
        if (!hits.isEmpty())
            list_->setCurrentItem(hits.first());
    }
    syncButtons();
}

void PrintSetupDialog::setCodeEnabled(bool on)
{
    for (QWidget *w : std::initializer_list<QWidget *>{
             codeEdit_, findChild<QWidget *>(QStringLiteral("Lbl_Code")),
             inner_, outer_, bottom_, barCode_, codeText_, codeHeight_, fontBtn_,
             findChild<QWidget *>(QStringLiteral("Lbl_CodeHeight"))})
        if (w)
            w->setEnabled(on);
}

void PrintSetupDialog::setManualCount(bool manual)
{
    for (QWidget *w : std::initializer_list<QWidget *>{
             findChild<QWidget *>(QStringLiteral("Lbl_Hnum")),
             findChild<QWidget *>(QStringLiteral("Lbl_Vnum")), colsSpin_, rowsSpin_})
        if (w)
            w->setEnabled(manual);
}

void PrintSetupDialog::syncButtons()
{
    const bool hasSel = list_->currentRow() >= 0;
    reNameBtn_->setEnabled(hasSel);
    deleteBtn_->setEnabled(hasSel);
    saveBtn_->setEnabled(hasSel && dirty_);
}

} // namespace idui

#include "PrintSetupDialog.moc"
