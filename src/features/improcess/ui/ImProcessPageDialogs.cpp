#include "features/improcess/ui/ImProcessPage.h"

#include "features/improcess/ui/ImProcessDialogCommon.h"

#include "ui/Theme.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QEvent>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPair>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSize>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QVector>

using improcess_ui::dialogSwatchStyle;
using improcess_ui::pickDateFormat;
using improcess_ui::projectDialogStyle;

namespace {

QString borderDialogStyle()
{
    QString style = projectDialogStyle(QStringLiteral("BorderDlg"));
    style += QStringLiteral(
                 "#BorderDlg { background: %1; }"
                 "#BorderDlg QLabel { color: %2; }"
                 "#BorderDlg QFrame#BorderPanel { background: %1;"
                 " border: 1px solid %3; border-radius: 8px; }"
                 "#BorderDlg QFrame#BorderSeparator { background: %3;"
                 " border: 0px; max-height: 1px; }")
                 .arg(QString::fromLatin1(theme::kSurface),
                      QString::fromLatin1(theme::kTextSecondary),
                      QString::fromLatin1(theme::kBorder));
    return style;
}

class HelpTitleDrag : public QObject
{
public:
    using QObject::QObject;
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        auto *w = qobject_cast<QWidget *>(obj);
        if (!w)
            return false;
        if (ev->type() == QEvent::MouseButtonPress) {
            auto *e = static_cast<QMouseEvent *>(ev);
            if (e->button() == Qt::LeftButton) {
                drag_ = true;
                offset_ = e->globalPosition().toPoint() - w->window()->pos();
                return true;
            }
        } else if (ev->type() == QEvent::MouseMove && drag_) {
            auto *e = static_cast<QMouseEvent *>(ev);
            w->window()->move(e->globalPosition().toPoint() - offset_);
            return true;
        } else if (ev->type() == QEvent::MouseButtonRelease && drag_) {
            drag_ = false;
            return true;
        }
        return false;
    }
private:
    bool drag_ = false;
    QPoint offset_;
};

} // namespace

void ImProcessPage::showBorderDialog()
{
    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("BorderDlg"));
    dlg.setWindowTitle(ImProcessPage::tr("加入边框（画布大小）"));
    dlg.setWindowModality(Qt::ApplicationModal);
    dlg.setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint
                       | Qt::WindowTitleHint | Qt::WindowCloseButtonHint
                       | Qt::MSWindowsFixedSizeDialogHint);
    dlg.setFixedSize(420, 206);
    dlg.setStyleSheet(borderDialogStyle());

    auto *root = new QVBoxLayout(&dlg);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(8);

    auto *panel = new QFrame(&dlg);
    panel->setObjectName(QStringLiteral("BorderPanel"));
    auto *panelBox = new QVBoxLayout(panel);
    panelBox->setContentsMargins(10, 8, 10, 8);
    panelBox->setSpacing(6);

    auto spin = [panel](int value, const QString &name, int width) {
        auto *s = new QSpinBox(panel);
        s->setObjectName(name);
        s->setRange(0, 9999);
        s->setValue(value);
        s->setFixedWidth(width);
        return s;
    };
    auto centeredRow = [panel](const QString &text, QWidget *field) {
        auto *row = new QHBoxLayout;
        row->setSpacing(8);
        row->addStretch(1);
        row->addWidget(new QLabel(text, panel));
        row->addWidget(field);
        row->addStretch(1);
        return row;
    };

    auto *topSpin = spin(params_.borderTop, QStringLiteral("BorderTop"), 96);
    panelBox->addLayout(centeredRow(ImProcessPage::tr("上"), topSpin));

    auto *leftSpin = spin(params_.borderLeft, QStringLiteral("BorderLeft"), 88);
    auto *rightSpin = spin(params_.borderRight, QStringLiteral("BorderRight"), 88);
    auto *unitCombo = new QComboBox(panel);
    unitCombo->setObjectName(QStringLiteral("BorderUnit"));
    unitCombo->addItem(ImProcessPage::tr("像素"), int(algo::ImBorderUnit::Pixel));
    unitCombo->addItem(ImProcessPage::tr("%"), int(algo::ImBorderUnit::Percent));
    unitCombo->setCurrentIndex(unitCombo->findData(int(params_.borderUnit)));
    unitCombo->setFixedWidth(90);
    auto *midRow = new QHBoxLayout;
    midRow->setSpacing(8);
    midRow->addWidget(new QLabel(ImProcessPage::tr("左"), panel));
    midRow->addWidget(leftSpin);
    midRow->addSpacing(6);
    midRow->addWidget(new QLabel(ImProcessPage::tr("单位"), panel));
    midRow->addWidget(unitCombo);
    midRow->addSpacing(6);
    midRow->addWidget(new QLabel(ImProcessPage::tr("右"), panel));
    midRow->addWidget(rightSpin);
    panelBox->addLayout(midRow);

    auto *bottomSpin = spin(params_.borderBottom, QStringLiteral("BorderBottom"), 96);
    panelBox->addLayout(centeredRow(ImProcessPage::tr("下"), bottomSpin));
    root->addWidget(panel);

    auto *separator = new QFrame(&dlg);
    separator->setObjectName(QStringLiteral("BorderSeparator"));
    separator->setFrameShape(QFrame::NoFrame);
    separator->setFixedHeight(1);
    root->addWidget(separator);

    auto *colorRow = new QHBoxLayout;
    colorRow->setSpacing(8);
    auto *colorSwatch = new QPushButton(&dlg);
    colorSwatch->setObjectName(QStringLiteral("BorderColor"));
    colorSwatch->setFixedSize(56, 24);
    colorSwatch->setCursor(Qt::PointingHandCursor);
    colorSwatch->setToolTip(ImProcessPage::tr("边框颜色"));
    QString pickedColor = params_.borderColor;
    auto applySwatch = [colorSwatch, &pickedColor] {
        colorSwatch->setStyleSheet(dialogSwatchStyle(pickedColor));
    };
    applySwatch();
    auto *syncCheck = new QCheckBox(ImProcessPage::tr("同步调整"), &dlg);
    syncCheck->setObjectName(QStringLiteral("BorderSync"));
    syncCheck->setChecked(params_.borderSync);
    colorRow->addWidget(new QLabel(ImProcessPage::tr("颜色"), &dlg));
    colorRow->addWidget(colorSwatch);
    colorRow->addStretch(1);
    colorRow->addWidget(syncCheck);
    root->addLayout(colorRow);

    connect(colorSwatch, &QPushButton::clicked, &dlg, [&dlg, applySwatch, &pickedColor] {
        const QColor c = ColorPickerDialog::getColor(QColor(pickedColor), &dlg,
                                                ImProcessPage::tr("请选择边框色彩"));
        if (c.isValid()) {
            pickedColor = c.name();
            applySwatch();
        }
    });
    auto syncOthers = [&](QSpinBox *changed) {
        if (!syncCheck->isChecked())
            return;
        const int v = changed->value();
        for (QSpinBox *s : {topSpin, leftSpin, rightSpin, bottomSpin}) {
            if (s == changed)
                continue;
            QSignalBlocker blocker(s);
            s->setValue(v);
        }
    };
    connect(topSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
            [&](int) { syncOthers(topSpin); });
    connect(leftSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
            [&](int) { syncOthers(leftSpin); });
    connect(rightSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
            [&](int) { syncOthers(rightSpin); });
    connect(bottomSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
            [&](int) { syncOthers(bottomSpin); });

    root->addStretch(1);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setSpacing(8);
    auto *okBtn = new QPushButton(ImProcessPage::tr("确定"), &dlg);
    okBtn->setObjectName(QStringLiteral("BorderOk"));
    okBtn->setDefault(true);
    okBtn->setProperty("accent", true);
    okBtn->setMinimumWidth(88);
    auto *cancelBtn = new QPushButton(ImProcessPage::tr("取消"), &dlg);
    cancelBtn->setObjectName(QStringLiteral("BorderCancel"));
    cancelBtn->setMinimumWidth(88);
    buttonRow->addStretch(1);
    buttonRow->addWidget(okBtn);
    buttonRow->addWidget(cancelBtn);
    root->addLayout(buttonRow);
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted)
        return;
    params_.borderTop = topSpin->value();
    params_.borderLeft = leftSpin->value();
    params_.borderRight = rightSpin->value();
    params_.borderBottom = bottomSpin->value();
    params_.borderUnit = algo::ImBorderUnit(unitCombo->currentData().toInt());
    params_.borderColor = pickedColor;
    params_.borderSync = syncCheck->isChecked();
    touchParams();
    requestPreview();
}

void ImProcessPage::showMaskHelp()
{
    if (maskHelpDialog_) {
        if (!maskHelpDialog_->isVisible())
            maskHelpDialog_->show();
        maskHelpDialog_->raise();
        maskHelpDialog_->activateWindow();
        return;
    }
    auto *dlg = new QDialog(this);
    maskHelpDialog_ = dlg;
    dlg->setObjectName(QStringLiteral("MaskHelpDlg"));
    dlg->setWindowTitle(ImProcessPage::tr("帮助"));
    dlg->setWindowModality(Qt::NonModal);
    dlg->setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    dlg->setAttribute(Qt::WA_TranslucentBackground);

    auto *outer = new QVBoxLayout(dlg);
    outer->setContentsMargins(10, 10, 10, 10);
    auto *frame = new QFrame(dlg);
    frame->setObjectName(QStringLiteral("MaskHelpFrame"));
    auto *shadow = new QGraphicsDropShadowEffect(frame);
    shadow->setBlurRadius(18);
    shadow->setOffset(0, 4);
    shadow->setColor(QColor(0, 0, 0, 38));
    frame->setGraphicsEffect(shadow);
    outer->addWidget(frame);
    auto *box = new QVBoxLayout(frame);
    box->setContentsMargins(16, 0, 16, 12);
    box->setSpacing(6);

    auto *bar = new QWidget(frame);
    bar->setObjectName(QStringLiteral("MaskHelpTitleBar"));
    bar->setFixedHeight(40);
    bar->installEventFilter(new HelpTitleDrag(bar));
    auto *barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(2, 0, 0, 0);
    barLayout->setSpacing(4);
    auto *barTitle = new QLabel(ImProcessPage::tr("帮助"), bar);
    barTitle->setObjectName(QStringLiteral("MaskHelpBarTitle"));
    barLayout->addWidget(barTitle, 1);
    auto *closeBtn = new QToolButton(bar);
    closeBtn->setObjectName(QStringLiteral("MaskHelpClose"));
    closeBtn->setAccessibleName(ImProcessPage::tr("关闭帮助"));
    closeBtn->setIcon(theme::icon(QStringLiteral("closeBold"), 16, QColor(theme::kText)));
    closeBtn->setIconSize(QSize(16, 16));
    closeBtn->setFixedSize(28, 28);
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setToolTip(ImProcessPage::tr("关闭"));
    connect(closeBtn, &QToolButton::clicked, dlg, &QDialog::close);
    barLayout->addWidget(closeBtn);
    box->addWidget(bar);
    auto *title = new QLabel(ImProcessPage::tr("模板命名："), dlg);
    title->setObjectName(QStringLiteral("MaskHelpTitle"));
    box->addWidget(title);
    auto *topLine = new QFrame(dlg);
    topLine->setFrameShape(QFrame::HLine);
    box->addWidget(topLine);
    auto *sub = new QLabel(ImProcessPage::tr("使用这些标签构建输出文件名"), dlg);
    sub->setObjectName(QStringLiteral("MaskHelpSub"));
    box->addWidget(sub);

    const QVector<QPair<QString, QString>> rows{
        {QStringLiteral("%F"), ImProcessPage::tr("原始的文件名")},
        {QStringLiteral("%FUP"), ImProcessPage::tr("Original filename (upper case)")},
        {QStringLiteral("%FLO"), ImProcessPage::tr("Original filename (lower case)")},
        {QStringLiteral("%E"), ImProcessPage::tr("原始文件扩展名")},
        {QStringLiteral("%DIR"), ImProcessPage::tr("原始文件夹名称")},
        {QStringLiteral("%F-Date"), ImProcessPage::tr("Original file date")},
        {QStringLiteral("%P"), ImProcessPage::tr("选择的配置文件")},
        {QStringLiteral("%W"), ImProcessPage::tr("输出图片宽度")},
        {QStringLiteral("%H"), ImProcessPage::tr("输出图片高度")},
        {QStringLiteral("%N"), ImProcessPage::tr("连续的数字 (1-0)\nN 位数字的长度定义方式：\n%NN = 01, %NNN = 001, 依此类推")},
        {QStringLiteral("%N=x"), ImProcessPage::tr("从 x 开始编号，此处的 x 为一数字")},
        {QStringLiteral("%D"), ImProcessPage::tr("当前日 (01-31)")},
        {QStringLiteral("%M"), ImProcessPage::tr("当前月 (01-12)")},
        {QStringLiteral("%YY"), ImProcessPage::tr("当前年 (2 位数)")},
        {QStringLiteral("%YYYY"), ImProcessPage::tr("当前年 (4 位数)")},
        {QStringLiteral("%X-Artist"), ImProcessPage::tr("EXIF 艺术家信息")},
        {QStringLiteral("%X-Camera"), ImProcessPage::tr("EXIF 相机信息")},
        {QStringLiteral("%X-Copyright"), ImProcessPage::tr("EXIF 版权信息")},
        {QStringLiteral("%X-Date"), ImProcessPage::tr("EXIF 日期")},
        {QStringLiteral("%X-Description"), ImProcessPage::tr("EXIF 描述")},
        {QStringLiteral("%X-Software"), ImProcessPage::tr("EXIF 软件信息")},
    };
    auto *table = new QTableWidget(rows.size(), 2, dlg);
    table->setObjectName(QStringLiteral("MaskHelpTable"));
    table->setHorizontalHeaderLabels({ImProcessPage::tr("标签:"), ImProcessPage::tr("替换:")});
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setToolTip(ImProcessPage::tr("点击标签插入到模板命名"));
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    table->horizontalHeader()->setFixedHeight(26);
    table->setColumnWidth(0, 160);
    table->setColumnWidth(1, 326);
    table->setMaximumWidth(496);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->verticalHeader()->setDefaultSectionSize(26);
    table->setWordWrap(true);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setMouseTracking(true);
    table->viewport()->setCursor(Qt::PointingHandCursor);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    for (int i = 0; i < rows.size(); ++i) {
        auto *tag = new QTableWidgetItem(rows.at(i).first);
        tag->setForeground(QColor(theme::kAccent));
        table->setItem(i, 0, tag);
        table->setItem(i, 1, new QTableWidgetItem(rows.at(i).second));
    }
    table->setRowHeight(9, 64);
    connect(table, &QTableWidget::itemClicked, this,
            [this, rows](QTableWidgetItem *item) {
        if (!mask_ || !item)
            return;
        const int row = item->row();
        if (row < 0 || row >= rows.size())
            return;
        QLineEdit *edit = mask_->lineEdit();
        const int at = edit->selectionStart() >= 0 ? edit->selectionStart()
                                                   : edit->cursorPosition();
        QString tag = rows.at(row).first;
        // 原版点 %N=x 弹「Start counting from:」输入框，再插入 %N=起始值。
        if (tag == QStringLiteral("%N=x")) {
            const int start = QInputDialog::getInt(
                this, ImProcessPage::tr("插入计数器"),
                ImProcessPage::tr("从几开始计数："), 1, 0, 999999, 1);
            tag = start == 0 ? QStringLiteral("%N")
                             : QStringLiteral("%N=%1").arg(start);
        } else if (tag == QStringLiteral("%F-Date")
                   || tag == QStringLiteral("%X-Date")) {
            bool ok = false;
            const QString fmt = pickDateFormat(this, ok);
            if (!ok)
                return;
            if (!fmt.isEmpty())
                tag += QStringLiteral("[%1]").arg(fmt);
        }
        edit->insert(tag);
        edit->setFocus();
        edit->setCursorPosition(at + tag.size());
    });
    box->addWidget(table, 1);

    auto *bottomLine = new QFrame(dlg);
    bottomLine->setFrameShape(QFrame::HLine);
    box->addWidget(bottomLine);
    auto *autoHelp = new QCheckBox(ImProcessPage::tr("自动显示帮助某些选项"), dlg);
    autoHelp->setChecked(true);
    connect(autoHelp, &QCheckBox::toggled, this, [this](bool on) {
        for (QWidget *w : {static_cast<QWidget *>(action_),
                           static_cast<QWidget *>(dest_),
                           static_cast<QWidget *>(actionHelp_),
                           static_cast<QWidget *>(mask_),
                           static_cast<QWidget *>(maskHelp_)}) {
            if (!w)
                continue;
            if (on) {
                if (savedTips_.contains(w))
                    w->setToolTip(savedTips_.value(w));
            } else {
                if (!savedTips_.contains(w))
                    savedTips_.insert(w, w->toolTip());
                w->setToolTip(QString());
            }
        }
        if (!on)
            QToolTip::hideText();
    });
    box->addWidget(autoHelp);
    auto *hint = new QLabel(ImProcessPage::tr("把鼠标放在某个选项上稍候按F1会显示帮助"), dlg);
    hint->setObjectName(QStringLiteral("MaskHelpHint"));
    box->addWidget(hint);

    dlg->resize(548, 820);
    dlg->show();
}
