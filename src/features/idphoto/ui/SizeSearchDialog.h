#pragma once

#include "features/idphoto/IdSpecs.h"

#include <QDialog>
#include <QString>

class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace idui {

// 「证照规格搜索」对话框 —— 复刻 TFRM_SIZESEARCH。数据源是规格仓库（原 warehouse.sz 496 条，逆向成 warehouse.tsv，运行时 algo::warehouseSpecs() 读）。原控件 o...
// ⚠️ 原搜索口径无法取证，本实现取全列包含匹配（不区分大小写）—— 搜「蓝」能找到蓝色背景的签证照；空搜索词 = 列出全部。
class SizeSearchDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SizeSearchDialog(const QString &moduleDataDir, QWidget *parent = nullptr);

    const algo::IdSpec &pickedSpec() const { return picked_; }
    bool hasPicked() const { return !picked_.id.isEmpty(); }

    // 等价于「在 Edt_Search 里输入 text 再按搜 索」；返回命中条数。
    int searchAndCount(const QString &text);
    QStringList visibleNames() const;
    void selectRow(int row);

private:
    void buildUi();
    void runSearch();
    void onSelectionChanged();
    void onPick();
    void fillRow(int row, const algo::IdSpec &spec, int whIndex);

    QString moduleDataDir_;
    QLineEdit *search_ = nullptr;
    QPushButton *searchBtn_ = nullptr;
    QTreeWidget *table_ = nullptr;
    QPushButton *getBtn_ = nullptr;
    QPushButton *closeBtn_ = nullptr;
    algo::IdSpec picked_;
};

} // namespace idui
