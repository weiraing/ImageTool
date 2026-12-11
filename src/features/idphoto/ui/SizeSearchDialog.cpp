#include "features/idphoto/ui/SizeSearchDialog.h"

#include "ui/widgets/DialogSize.h"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace idui {

namespace {

// 列序号（与 DFM 的 Columns 顺序一一对应）。
enum Col {
    kColName = 0,
    kColPrint,
    kColCrop,
    kColDpi,
    kColBg,
    kColLimit,
    kColCount,
};

constexpr int kColWidths[kColCount] = {220, 100, 100, 60, 270, 100};

constexpr int kRoleWhIndex = Qt::UserRole;

// 毫米数值的显示：整数不带小数点（25 而不是 25.0），带小数保留两位内（40.6 / 45.1）。
QString mmText(double v)
{
    const double rounded = qRound(v * 100.0) / 100.0;
    if (qFuzzyCompare(rounded, qRound(rounded)))
        return QString::number(qRound(rounded));
    return QString::number(rounded);
}

QString haystack(const algo::IdSpec &s)
{
    const QSize px = algo::specPixelSize(s);
    return QStringList{s.name, s.bgColors, s.sizeLimit,
                       QString::number(s.mmW), QString::number(s.mmH),
                       QString::number(px.width()), QString::number(px.height()),
                       QString::number(s.dpi)}
        .join(QLatin1Char('\n'));
}

} // namespace

SizeSearchDialog::SizeSearchDialog(const QString &moduleDataDir, QWidget *parent)
    : QDialog(parent)
    , moduleDataDir_(moduleDataDir)
{
    setWindowTitle(SizeSearchDialog::tr("证照规格搜索"));
    buildUi();
    runSearch();
}

void SizeSearchDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(6);
    search_ = new QLineEdit;
    search_->setObjectName(QStringLiteral("Edt_Search"));
    search_->setAccessibleName(SizeSearchDialog::tr("规格名称"));
    search_->setPlaceholderText(SizeSearchDialog::tr("输入关键字（规格名称 / 背景颜色 / 尺寸）"));
    search_->setClearButtonEnabled(true);
    searchRow->addStretch(1);
    searchRow->addWidget(search_, 3);
    searchBtn_ = new QPushButton(SizeSearchDialog::tr("搜 索"));
    searchBtn_->setObjectName(QStringLiteral("Btn_Search"));
    searchBtn_->setDefault(true);
    searchRow->addWidget(searchBtn_);
    searchRow->addStretch(1);
    root->addLayout(searchRow);

    table_ = new QTreeWidget;
    table_->setObjectName(QStringLiteral("LV_search"));
    table_->setAccessibleName(SizeSearchDialog::tr("规格搜索结果"));
    table_->setColumnCount(kColCount);
    table_->setHeaderLabels({SizeSearchDialog::tr("规格名称"), SizeSearchDialog::tr("打印尺寸"),
                             SizeSearchDialog::tr("裁切规格"), QStringLiteral("DPI"),
                             SizeSearchDialog::tr("背景颜色"), SizeSearchDialog::tr("文件大小限制")});
    table_->setRootIsDecorated(false);
    table_->setUniformRowHeights(true);
    table_->setAlternatingRowColors(true);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (int c = 0; c < kColCount; ++c)
        table_->setColumnWidth(c, kColWidths[c]);
    // 列宽按 DFM 定死，但窗口拉宽时让「背景颜色」吃掉多出来的宽度（原列表里它最宽、
    // 内容最长），其余列保持定宽 —— 否则拉宽后右边会空出一条无主的白带。
    table_->header()->setStretchLastSection(false);
    for (int c = 0; c < kColCount; ++c)
        table_->header()->setSectionResizeMode(c, c == kColBg ? QHeaderView::Stretch
                                                              : QHeaderView::Fixed);
    root->addWidget(table_, 1);

    auto *btnRow = new QHBoxLayout;
    btnRow->setSpacing(8);
    getBtn_ = new QPushButton(SizeSearchDialog::tr("放入常用列表"));
    getBtn_->setObjectName(QStringLiteral("Btn_Get"));
    getBtn_->setEnabled(false);
    closeBtn_ = new QPushButton(SizeSearchDialog::tr("关 闭"));
    closeBtn_->setObjectName(QStringLiteral("Btn_Close"));
    btnRow->addStretch(1);
    btnRow->addWidget(getBtn_);
    btnRow->addWidget(closeBtn_);
    btnRow->addStretch(1);
    root->addLayout(btnRow);

    ui::fixDialogSize(this, 912, 479);

    // 输入即过滤,实时出结果;按钮/回车保留(空敲回车重刷无副作用)。
    connect(search_, &QLineEdit::textChanged, this, &SizeSearchDialog::runSearch);
    connect(search_, &QLineEdit::returnPressed, this, &SizeSearchDialog::runSearch);
    connect(searchBtn_, &QPushButton::clicked, this, &SizeSearchDialog::runSearch);
    connect(table_, &QTreeWidget::itemSelectionChanged, this, &SizeSearchDialog::onSelectionChanged);
    connect(table_, &QTreeWidget::itemDoubleClicked, this, [this] { onPick(); });
    connect(getBtn_, &QPushButton::clicked, this, &SizeSearchDialog::onPick);
    connect(closeBtn_, &QPushButton::clicked, this, &QDialog::reject);
}

void SizeSearchDialog::fillRow(int row, const algo::IdSpec &spec, int whIndex)
{
    auto *item = table_->topLevelItem(row);
    if (!item)
        return;
    const QSize px = algo::specPixelSize(spec);
    item->setData(kColName, kRoleWhIndex, whIndex);
    item->setText(kColName, spec.name);
    item->setText(kColPrint, SizeSearchDialog::tr("%1 × %2 mm").arg(mmText(spec.mmW), mmText(spec.mmH)));
    item->setText(kColCrop, SizeSearchDialog::tr("%1 × %2 px").arg(px.width()).arg(px.height()));
    item->setText(kColDpi, QString::number(spec.dpi));
    item->setText(kColBg, spec.bgColors);
    item->setText(kColLimit, spec.sizeLimit);
    // 对齐照 DFM：名称左；打印尺寸/裁切规格/DPI/大小限制右；背景颜色居中。
    item->setTextAlignment(kColName, Qt::AlignLeft | Qt::AlignVCenter);
    for (int c : {kColPrint, kColCrop, kColDpi, kColLimit})
        item->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
    item->setTextAlignment(kColBg, Qt::AlignHCenter | Qt::AlignVCenter);
}

void SizeSearchDialog::runSearch()
{
    const QString q = search_->text().trimmed();
    // 仓库按 moduleDataDir 缓存（只读一次）；这个引用在本对话框生命周期内一直有效。
    const QVector<algo::IdSpec> &all = algo::warehouseSpecs(moduleDataDir_);

    table_->setUpdatesEnabled(false);
    table_->clear();
    for (int i = 0; i < all.size(); ++i) {
        if (!q.isEmpty() && !haystack(all.at(i)).contains(q, Qt::CaseInsensitive))
            continue;
        table_->addTopLevelItem(new QTreeWidgetItem);
        fillRow(table_->topLevelItemCount() - 1, all.at(i), i);
    }
    table_->setUpdatesEnabled(true);
    onSelectionChanged();
}

int SizeSearchDialog::searchAndCount(const QString &text)
{
    search_->setText(text);
    runSearch();
    return table_->topLevelItemCount();
}

QStringList SizeSearchDialog::visibleNames() const
{
    QStringList out;
    for (int i = 0; i < table_->topLevelItemCount(); ++i)
        out << table_->topLevelItem(i)->text(kColName);
    return out;
}

void SizeSearchDialog::selectRow(int row)
{
    if (row < 0 || row >= table_->topLevelItemCount()) {
        table_->clearSelection();
        return;
    }
    table_->setCurrentItem(table_->topLevelItem(row));
}

void SizeSearchDialog::onSelectionChanged()
{
    getBtn_->setEnabled(table_->currentItem() != nullptr);
}

void SizeSearchDialog::onPick()
{
    QTreeWidgetItem *item = table_->currentItem();
    if (!item)
        return;
    const int whIndex = item->data(kColName, kRoleWhIndex).toInt();
    const QVector<algo::IdSpec> &all = algo::warehouseSpecs(moduleDataDir_);
    if (whIndex < 0 || whIndex >= all.size())
        return;
    picked_ = all.at(whIndex);
    picked_.category = QStringLiteral("common");
    accept();
}

} // namespace idui
