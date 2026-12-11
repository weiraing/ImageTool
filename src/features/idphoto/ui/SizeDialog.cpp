#include "features/idphoto/ui/SizeDialog.h"

#include "features/idphoto/ui/SizeSearchDialog.h"
#include "ui/widgets/DialogSize.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QDoubleValidator>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTextEdit>
#include <QVBoxLayout>

namespace idui {

namespace {

constexpr int kEditWidth = 130;

// 毫米数值的显示：整数不带小数点（25 而不是 25.0），带小数保留两位内（40.6 / 45.1）。
QString numText(double v)
{
    if (v <= 0.0)
        return QString();
    const double rounded = qRound(v * 100.0) / 100.0;
    if (qFuzzyCompare(rounded, qRound(rounded)))
        return QString::number(qRound(rounded));
    return QString::number(rounded);
}

QLineEdit *makeMmEdit()
{
    auto *e = new QLineEdit;
    auto *v = new QDoubleValidator(0.0, 100000.0, 2, e);
    v->setNotation(QDoubleValidator::StandardNotation);
    v->setLocale(QLocale::c());
    e->setValidator(v);
    e->setFixedWidth(kEditWidth);
    return e;
}

QLineEdit *makePxEdit()
{
    auto *e = new QLineEdit;
    e->setValidator(new QIntValidator(0, 1000000, e));
    e->setFixedWidth(kEditWidth);
    return e;
}

QGroupBox *makeGroup(const QString &title)
{
    auto *g = new QGroupBox(title);
    auto *grid = new QGridLayout(g);
    grid->setContentsMargins(8, 4, 8, 6);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(4);
    grid->setColumnStretch(1, 1);
    return g;
}

void addGroupRow(QGroupBox *g, int row, const QString &label, const QString &objName, QWidget *edit)
{
    auto *grid = qobject_cast<QGridLayout *>(g->layout());
    auto *lbl = new QLabel(label);
    lbl->setObjectName(objName);
    grid->addWidget(lbl, row, 0);
    grid->addWidget(edit, row, 1);
}


QString widgetTag(const QWidget *w)
{
    const QString cls = QString::fromLatin1(w->metaObject()->className());
    QString extra;
    if (const auto *b = qobject_cast<const QAbstractButton *>(w))
        extra = b->text();
    else if (const auto *l = qobject_cast<const QLabel *>(w))
        extra = l->text();
    else if (const auto *e = qobject_cast<const QLineEdit *>(w))
        extra = e->text();
    else if (const auto *s = qobject_cast<const QAbstractSpinBox *>(w))
        extra = s->text();
    else if (const auto *t = qobject_cast<const QTextEdit *>(w))
        extra = t->toPlainText();
    else if (const auto *lw = qobject_cast<const QListWidget *>(w))
        extra = QStringLiteral("%1 items").arg(lw->count());
    extra.replace(QLatin1Char('\n'), QLatin1Char('/'));
    return QStringLiteral("%1#%2{%3}").arg(cls, w->objectName(), extra);
}

QString dumpItem(QLayoutItem *it);

QString dumpLayout(QLayout *l)
{
    QStringList parts;
    if (l) {
        for (int i = 0; i < l->count(); ++i)
            parts << dumpItem(l->itemAt(i));
    }
    return QLatin1Char('[') + parts.join(QLatin1Char(' ')) + QLatin1Char(']');
}

QString dumpItem(QLayoutItem *it)
{
    if (!it)
        return QStringLiteral("-");
    if (const QWidget *w = it->widget()) {
        if (QLayout *inner = w->layout())
            return widgetTag(w) + dumpLayout(inner);
        return widgetTag(w);
    }
    if (QLayout *l = it->layout())
        return dumpLayout(l);
    return QStringLiteral("-");
}

} // namespace

SizeDialog::SizeDialog(const QString &moduleDataDir, QWidget *parent)
    : QDialog(parent)
    , moduleDataDir_(moduleDataDir)
{
    setWindowTitle(SizeDialog::tr("规格设置"));
    specs_ = algo::specList(moduleDataDir_);
    buildUi();
    refreshList();
    if (!specs_.isEmpty())
        list_->setCurrentRow(0);
    applyMode();   // 初始 = 浏览态：字段禁用、保存禁用（原版打开即此态）
}

void SizeDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *top = new QHBoxLayout;
    top->setSpacing(7);

    auto *left = new QVBoxLayout;
    left->setSpacing(6);
    searchBtn_ = new QPushButton(SizeDialog::tr("进入规格仓库搜索"));
    searchBtn_->setObjectName(QStringLiteral("Btn_SizeWH"));
    searchBtn_->setAccessibleName(SizeDialog::tr("进入规格仓库搜索"));
    searchBtn_->setToolTip(SizeDialog::tr("加入左侧常用列表"));
    searchBtn_->setMinimumHeight(34);
    searchBtn_->setFixedWidth(225);
    connect(searchBtn_, &QPushButton::clicked, this, &SizeDialog::onSearchWarehouse);
    left->addWidget(searchBtn_);

    list_ = new QListWidget;
    list_->setObjectName(QStringLiteral("ListBox_Size"));
    list_->setAccessibleName(SizeDialog::tr("规格列表"));
    list_->setFixedWidth(225);
    list_->setDragDropMode(QAbstractItemView::InternalMove);
    list_->setDefaultDropAction(Qt::MoveAction);
    // ⚠️ InternalMove 只重排列表条目，不会动 specs_ —— 不同步的话行号与 specs_ 下标从第一拖起就错位，
    // 然后立刻把条目下标刷成本轮的新下标 —— 标签只在 refreshList 写一次的话，第二次拖动按旧标签取值会再错位。
    connect(list_->model(), &QAbstractItemModel::rowsMoved, this, [this] {
        QVector<algo::IdSpec> next;
        next.reserve(specs_.size());
        for (int i = 0; i < list_->count(); ++i) {
            const int old = list_->item(i)->data(Qt::UserRole).toInt();
            if (old >= 0 && old < specs_.size())
                next.append(specs_.at(old));
        }
        specs_ = next;
        for (int i = 0; i < list_->count(); ++i)
            list_->item(i)->setData(Qt::UserRole, i);
    });
    connect(list_, &QListWidget::currentRowChanged, this, &SizeDialog::onListSelectionChanged);
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] { onAccept(); });
    left->addWidget(list_, 1);
    top->addLayout(left);

    auto *right = new QVBoxLayout;
    right->setSpacing(6);

    auto *nameGroup = makeGroup(SizeDialog::tr("规格名称"));
    nameGroup->setObjectName(QStringLiteral("GB_Name"));
    name_ = new QLineEdit;
    name_->setObjectName(QStringLiteral("Edit_Name"));
    name_->setAccessibleName(SizeDialog::tr("规格名称"));
    // 原 DFM 里 GB_Name 内只有 Edit_Name（没有单独的标签，分组框标题就是它的说明）
    qobject_cast<QGridLayout *>(nameGroup->layout())->addWidget(name_, 0, 0, 1, 2);
    right->addWidget(nameGroup);

    // ⚠️ DPI 数字框必须先建好：makeMmGroup() 要把它接进「毫米/DPI → 像素」自动换算链
    dpi_ = new QSpinBox;
    dpi_->setObjectName(QStringLiteral("Spin_Dpi"));
    dpi_->setAccessibleName(SizeDialog::tr("分辨率(像素/英寸)"));
    dpi_->setRange(1, 100000);
    dpi_->setValue(300);
    dpi_->setFixedWidth(94);

    auto *mmGroup = makeMmGroup();
    mmGroup->setObjectName(QStringLiteral("GB_PrintSize"));
    right->addWidget(mmGroup);

    auto *dpiRow = new QHBoxLayout;
    dpiRow->setSpacing(6);
    auto *dpiLbl = new QLabel(SizeDialog::tr("分辨率(像素/英寸)："));
    dpiLbl->setObjectName(QStringLiteral("Lbl_Dpi"));
    dpiRow->addWidget(dpiLbl);
    dpiRow->addStretch(1);
    dpiRow->addWidget(dpi_);
    right->addLayout(dpiRow);

    auto *pxGroup = makePxGroup();
    pxGroup->setObjectName(QStringLiteral("GB_CurSize"));
    right->addWidget(pxGroup);
    right->addStretch(1);
    top->addLayout(right, 1);

    root->addLayout(top, 1);

    auto *btnRow = new QHBoxLayout;
    btnRow->setSpacing(0);
    auto *btnBox = new QWidget;
    btnBox->setObjectName(QStringLiteral("GB_Button"));
    auto *btnLay = new QHBoxLayout(btnBox);
    btnLay->setContentsMargins(10, 0, 10, 0);
    btnLay->setSpacing(0);
    const auto addOp = [&](const QString &text, const char *objName) {
        auto *b = new QPushButton(text);
        b->setObjectName(QString::fromLatin1(objName));
        b->setMinimumWidth(70);
        btnLay->addWidget(b);
        btnLay->addStretch(1);
        return b;
    };
    addBtn_ = addOp(SizeDialog::tr("增  加"), "Btn_Add");
    modifyBtn_ = addOp(SizeDialog::tr("更  改"), "Btn_Modify");
    saveBtn_ = addOp(SizeDialog::tr("保 存"), "Btn_Save");
    deleteBtn_ = addOp(SizeDialog::tr("删 除"), "Btn_Delete");
    btnLay->addStretch(2);
    connect(addBtn_, &QPushButton::clicked, this, &SizeDialog::onAdd);
    connect(modifyBtn_, &QPushButton::clicked, this, &SizeDialog::onModify);
    connect(saveBtn_, &QPushButton::clicked, this, &SizeDialog::onSaveToDisk);
    connect(deleteBtn_, &QPushButton::clicked, this, &SizeDialog::onDelete);
    btnRow->addWidget(btnBox);
    root->addLayout(btnRow);

    auto *okRow = new QHBoxLayout;
    okRow->setSpacing(8);
    okBtn_ = new QPushButton(SizeDialog::tr("选   择"));
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setDefault(true);
    okBtn_->setMinimumWidth(75);
    cancelBtn_ = new QPushButton(SizeDialog::tr("取  消"));
    cancelBtn_->setObjectName(QStringLiteral("Btn_Cancel"));
    cancelBtn_->setMinimumWidth(75);
    okRow->addStretch(1);
    okRow->addWidget(okBtn_);
    okRow->addWidget(cancelBtn_);
    okRow->addStretch(1);
    root->addLayout(okRow);
    connect(okBtn_, &QPushButton::clicked, this, &SizeDialog::onAccept);
    connect(cancelBtn_, &QPushButton::clicked, this, &QDialog::reject);

    auto *line = new QFrame;
    line->setObjectName(QStringLiteral("Shape"));
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Plain);
    root->addWidget(line);

    tips_ = new QTextEdit;
    tips_->setObjectName(QStringLiteral("RichEdit"));
    tips_->setAccessibleName(SizeDialog::tr("重要提示"));
    tips_->setReadOnly(true);
    tips_->setFixedHeight(96);
    tips_->setPlainText(
        SizeDialog::tr("重要提示：\n"
                       "1. 在某些规范的证件照中，例如驾驶证照片、港澳通行证、出入境护照等。常常以头宽作为人脸宽度的标准。"
                       "由于头宽的标准通常很难统一界定，本系统中还是统一为脸宽，即两脸颊(耳根)之间的宽度。"
                       "那么其标准的换算公式为：脸宽 = 头宽 * 0.8。例如驾驶证照片的头宽标准为15mm，那么脸颊宽度可以换算成12mm。\n"
                       "2. 除此之外还有一些可能会出现的参数，例如头部的长度，眼睛的高度等，"
                       "一般我们只要保证两脸颊的宽度以及头顶距离位置符合标准，那么其他参数都会符合标准。"
                       "除非极少数人脸特别长，头发发结特别高的情况。\n"
                       "3. 对于国家和当地相关行政部门没有明确规范的证件照片，其参数设置则以美观为主要原则。"));
    root->addWidget(tips_);

    ui::fixDialogSize(this, 456, 533);
}

QGroupBox *SizeDialog::makeMmGroup()
{
    auto *g = makeGroup(SizeDialog::tr("打印尺寸(毫米)"));
    mmH_ = makeMmEdit();
    mmH_->setObjectName(QStringLiteral("Edit_PictureHeight"));
    mmW_ = makeMmEdit();
    mmW_->setObjectName(QStringLiteral("Edit_PictureWidth"));
    mmFace_ = makeMmEdit();
    mmFace_->setObjectName(QStringLiteral("Edit_FaceWidthmm"));
    mmHead_ = makeMmEdit();
    mmHead_->setObjectName(QStringLiteral("Edit_HeadTopmm"));
    addGroupRow(g, 0, SizeDialog::tr("照片高度："), QStringLiteral("Lbl_PictureHeight"), mmH_);
    addGroupRow(g, 1, SizeDialog::tr("照片宽度："), QStringLiteral("Lbl__PictureWidth"), mmW_);
    addGroupRow(g, 2, SizeDialog::tr("脸颊宽度："), QStringLiteral("Lbl_FaceWidthmm"), mmFace_);
    addGroupRow(g, 3, SizeDialog::tr("头顶距离："), QStringLiteral("Lbl_HeadTopmm"), mmHead_);
    for (QLineEdit *e : {mmH_, mmW_, mmFace_, mmHead_})
        connect(e, &QLineEdit::textChanged, this, &SizeDialog::onMmOrDpiChanged);
    connect(dpi_, &QSpinBox::valueChanged, this, &SizeDialog::onMmOrDpiChanged);
    return g;
}

QGroupBox *SizeDialog::makePxGroup()
{
    auto *g = makeGroup(SizeDialog::tr("裁切规格(像素)"));
    pxH_ = makePxEdit();
    pxH_->setObjectName(QStringLiteral("Edit_PhotoHeight"));
    pxW_ = makePxEdit();
    pxW_->setObjectName(QStringLiteral("Edit_PhotoWidth"));
    pxFace_ = makePxEdit();
    pxFace_->setObjectName(QStringLiteral("Edit_FaceWidthPix"));
    pxHead_ = makePxEdit();
    pxHead_->setObjectName(QStringLiteral("Edit_HeadTopPix"));
    addGroupRow(g, 0, SizeDialog::tr("图像高度："), QStringLiteral("Lbl_PhotoHeight"), pxH_);
    addGroupRow(g, 1, SizeDialog::tr("图像宽度："), QStringLiteral("Lbl_PhotoWidth"), pxW_);
    addGroupRow(g, 2, SizeDialog::tr("脸颊宽度："), QStringLiteral("Lbl__FaceWidthPix"), pxFace_);
    addGroupRow(g, 3, SizeDialog::tr("头顶距离："), QStringLiteral("Lbl_HeadTopPix"), pxHead_);
    // ⚠️ 像素框**不挂** OnChange（照 DFM）：手填的裁切像素是权威值，不能被毫米/DPI 冲掉。
    return g;
}


int SizeDialog::currentRow() const
{
    return list_ ? list_->currentRow() : -1;
}

QStringList SizeDialog::listNames() const
{
    QStringList out;
    if (!list_)
        return out;
    for (int i = 0; i < list_->count(); ++i)
        out << list_->item(i)->text();
    return out;
}

void SizeDialog::refreshList()
{
    const int keep = currentRow();
    list_->clear();
    for (int i = 0; i < specs_.size(); ++i) {
        QListWidgetItem *it = new QListWidgetItem(algo::specDisplayName(specs_.at(i)), list_);
        it->setData(Qt::UserRole, i);
    }
    if (keep >= 0 && keep < list_->count())
        list_->setCurrentRow(keep);
    else if (list_->count() > 0)
        list_->setCurrentRow(0);
}

void SizeDialog::loadFields(const algo::IdSpec &spec)
{
    loading_ = true;   // 载入期间挡住自动重算（否则会把规格自带的裁切像素冲成换算值）
    name_->setText(spec.name);
    mmH_->setText(numText(spec.mmH));
    mmW_->setText(numText(spec.mmW));
    mmFace_->setText(numText(spec.faceMm));
    mmHead_->setText(numText(spec.headMm));
    dpi_->setValue(spec.dpi > 0 ? spec.dpi : 300);
    // 像素框显示**生效值**（pxXxx 优先，否则 mm/dpi 换算）—— 原软件这里总能看到数字。
    const QSize px = algo::specPixelSize(spec);
    pxH_->setText(QString::number(px.height()));
    pxW_->setText(QString::number(px.width()));
    const int facePx = algo::specFacePx(spec);
    const int headPx = algo::specHeadPx(spec);
    pxFace_->setText(facePx > 0 ? QString::number(facePx) : QString());
    pxHead_->setText(headPx > 0 ? QString::number(headPx) : QString());
    loading_ = false;
}

void SizeDialog::loadFieldsFrom(int row)
{
    if (row < 0 || row >= specs_.size())
        return;
    loadFields(specs_.at(row));
}

void SizeDialog::setCurrentSpecId(const QString &id)
{
    for (int i = 0; i < specs_.size(); ++i) {
        if (specs_.at(i).id == id) {
            list_->setCurrentRow(i);
            return;
        }
    }
    if (!specs_.isEmpty())
        list_->setCurrentRow(0);
}

void SizeDialog::onListSelectionChanged()
{
    loadFieldsFrom(currentRow());
}

void SizeDialog::onMmOrDpiChanged()
{
    if (loading_)
        return;
    const int dpi = dpi_->value();
    const auto recalc = [dpi](QLineEdit *mm, QLineEdit *px) {
        const QString t = mm->text().trimmed();
        if (t.isEmpty()) {
            px->clear();
            return;
        }
        const double v = t.toDouble();
        px->setText(v > 0.0 ? QString::number(qRound(v * dpi / 25.4)) : QString());
    };
    recalc(mmH_, pxH_);
    recalc(mmW_, pxW_);
    recalc(mmFace_, pxFace_);
    recalc(mmHead_, pxHead_);
}

void SizeDialog::parseFields(algo::IdSpec &out) const
{
    out.name = name_->text().trimmed();
    out.mmW = mmW_->text().trimmed().toDouble();
    out.mmH = mmH_->text().trimmed().toDouble();
    out.faceMm = mmFace_->text().trimmed().toDouble();
    out.headMm = mmHead_->text().trimmed().toDouble();
    out.dpi = dpi_->value();
    out.pxW = pxW_->text().trimmed().toInt();
    out.pxH = pxH_->text().trimmed().toInt();
    out.pxFace = pxFace_->text().trimmed().toInt();
    out.pxHead = pxHead_->text().trimmed().toInt();
}

bool SizeDialog::readFields(algo::IdSpec &out, QString *err) const
{
    parseFields(out);
    if (out.name.isEmpty()) {
        if (err)
            *err = SizeDialog::tr("请先填写「规格名称」。");
        return false;
    }
    if (out.mmW <= 0.0 || out.mmH <= 0.0) {
        if (err)
            *err = SizeDialog::tr("「打印尺寸(毫米)」里的照片宽度与照片高度必须大于 0。");
        return false;
    }
    return true;
}

algo::IdSpec SizeDialog::fieldSpec() const
{
    algo::IdSpec s;
    parseFields(s);
    s.id = currentRow() >= 0 && currentRow() < specs_.size() ? specs_.at(currentRow()).id : QString();
    return s;
}

// 编辑态点「保存」校验提交 + 落盘并回浏览态。无放弃出口 —— 反悔只能「取 消」关窗，未提交内容随之丢弃。

void SizeDialog::onAdd()
{
    loadEmptyFields();
    mode_ = Mode::Insert;
    applyMode();
    name_->setFocus();
}

void SizeDialog::onModify()
{
    const int row = currentRow();
    if (row < 0) {
        QMessageBox::warning(this, SizeDialog::tr("规格设置"),
                             SizeDialog::tr("请先在左侧列表里选择要更改的规格。"));
        return;
    }
    // 载入当前行（字段此时仍禁用，载入只为显示）→ 解锁进修改态
    loadFieldsFrom(row);
    mode_ = Mode::Update;
    applyMode();
    name_->setFocus();
}

void SizeDialog::onSaveToDisk()
{
    if (mode_ != Mode::Insert && mode_ != Mode::Update)
        return;
    algo::IdSpec s;
    QString err;
    if (!readFields(s, &err)) {
        QMessageBox::warning(this, SizeDialog::tr("规格设置"), err);
        return;
    }
    if (mode_ == Mode::Insert) {
        for (const algo::IdSpec &e : specs_) {
            if (e.name == s.name) {
                QMessageBox::warning(this, SizeDialog::tr("规格设置"),
                                     SizeDialog::tr("「%1」已经存在，请换个名称。").arg(s.name));
                return;
            }
        }
        s.id = algo::makeSpecId(specs_);
        s.category = QStringLiteral("common");
        specs_ << s;
        mode_ = Mode::Browse;
        applyMode();            // 先回浏览态，再刷新列表（否则选中信号被编辑态拦住）
        refreshList();
        list_->setCurrentRow(specs_.size() - 1);
    } else {
        const int row = currentRow();
        if (row < 0 || row >= specs_.size()) {
            mode_ = Mode::Browse;
            applyMode();
            return;
        }
        for (int i = 0; i < specs_.size(); ++i) {
            if (i != row && specs_.at(i).name == s.name) {
                QMessageBox::warning(this, SizeDialog::tr("规格设置"),
                                     SizeDialog::tr("「%1」已经存在，请换个名称。").arg(s.name));
                return;
            }
        }
        s.id = specs_.at(row).id;
        s.category = specs_.at(row).category.isEmpty() ? QStringLiteral("common") : specs_.at(row).category;
        s.bgColors = specs_.at(row).bgColors;
        s.sizeLimit = specs_.at(row).sizeLimit;
        specs_[row] = s;
        mode_ = Mode::Browse;
        applyMode();
        refreshList();
        list_->setCurrentRow(row);
    }
    if (!saveAll())
        return;
    QMessageBox::information(this, SizeDialog::tr("规格设置"),
                             SizeDialog::tr("已保存 %1 条规格。").arg(specs_.size()));
}

void SizeDialog::onDelete()
{
    const int row = currentRow();
    if (row < 0) {
        QMessageBox::warning(this, SizeDialog::tr("规格设置"),
                             SizeDialog::tr("请先在左侧列表里选择要删除的规格。"));
        return;
    }
    const QString name = specs_.at(row).name;
    if (QMessageBox::question(this, SizeDialog::tr("规格设置"),
                              SizeDialog::tr("确定删除规格「%1」？").arg(name))
        != QMessageBox::Yes) {
        return;
    }
    specs_.removeAt(row);
    refreshList();
    if (!specs_.isEmpty())
        list_->setCurrentRow(qMin(row, specs_.size() - 1));
    saveAll();   // 删除即时落盘：确认框已是明确意图，「取 消」不该把它吞回来
}

void SizeDialog::onSearchWarehouse()
{
    SizeSearchDialog dlg(moduleDataDir_, this);
    if (dlg.exec() != QDialog::Accepted || !dlg.hasPicked())
        return;
    algo::IdSpec s = dlg.pickedSpec();
    for (const algo::IdSpec &e : specs_) {
        if (e.name == s.name) {
            QMessageBox::information(this, SizeDialog::tr("规格设置"),
                                     SizeDialog::tr("「%1」已经在常用列表里了。").arg(s.name));
            return;
        }
    }
    s.id = algo::makeSpecId(specs_);
    specs_ << s;
    refreshList();
    list_->setCurrentRow(specs_.size() - 1);
    saveAll();   // 「放入常用列表」是持久语义：同删除口径，即时落盘
}

void SizeDialog::onAccept()
{
    const int row = currentRow();
    if (row < 0) {
        QMessageBox::warning(this, SizeDialog::tr("规格设置"),
                             SizeDialog::tr("请先在左侧列表里选择一个规格。"));
        return;
    }
    if (!saveAll()) {
        return;
    }
    selectedId_ = specs_.at(row).id;
    accept();
}


void SizeDialog::applyMode()
{
    // 编辑态：字段解锁、保存可用；增/改/删/选择/列表/仓库搜索全禁用
    const bool edit = mode_ != Mode::Browse;
    for (QLineEdit *e : {name_, mmH_, mmW_, mmFace_, mmHead_, pxH_, pxW_, pxFace_, pxHead_})
        if (e)
            e->setEnabled(edit);
    if (dpi_)
        dpi_->setEnabled(edit);
    if (list_)
        list_->setEnabled(!edit);
    if (searchBtn_)
        searchBtn_->setEnabled(!edit);
    if (addBtn_)
        addBtn_->setEnabled(!edit);
    if (modifyBtn_)
        modifyBtn_->setEnabled(!edit);
    if (deleteBtn_)
        deleteBtn_->setEnabled(!edit);
    if (okBtn_)
        okBtn_->setEnabled(!edit);
    if (saveBtn_)
        saveBtn_->setEnabled(edit);
}

void SizeDialog::loadEmptyFields()
{
    name_->clear();
    for (QLineEdit *e : {mmH_, mmW_, mmFace_, mmHead_, pxH_, pxW_, pxFace_, pxHead_})
        if (e)
            e->clear();
    const QSignalBlocker b2(dpi_);
    if (dpi_)
        dpi_->setValue(300);
}

bool SizeDialog::saveAll()
{
    if (!algo::saveSpecList(moduleDataDir_, specs_)) {
        QMessageBox::warning(this, SizeDialog::tr("规格设置"),
                             SizeDialog::tr("保存失败，请检查数据目录是否可写。"));
        return false;
    }
    return true;
}

QString SizeDialog::dumpContract() const
{
    QStringList lines;
    lines << QStringLiteral("title=%1").arg(windowTitle());
    lines << QStringLiteral("list=[%1]").arg(listNames().join(QLatin1Char('|')));
    lines << QStringLiteral("layout=%1").arg(dumpLayout(layout()));
    return lines.join(QLatin1Char('\n'));
}

} // namespace idui
