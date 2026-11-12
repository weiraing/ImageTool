#pragma once

#include "features/idphoto/IdSpecs.h"

#include <QDialog>
#include <QStringList>
#include <QVector>

class QGroupBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTextEdit;

namespace idui {

// 「规格设置」对话框 —— 复刻 TFRM_SIZE，本模块规格数据的编辑入口：出厂 18 条（algo::allSpecs）只读，用户增/改/删落 <moduleDataDir>/presets/user/idphoto_sizes....
// ⚠️ 照原 DFM：毫米框与 DPI 任一改动即按 mm×dpi/25.4 重算四个像素框，像素框无 OnChange ⇒ 手填像素不被冲掉（裁切规格是独立权威值）；双击列表项 = 「选 择」。自定：「选 择」先保存再确认、「删 除」...
class SizeDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SizeDialog(const QString &moduleDataDir, QWidget *parent = nullptr);

    void setCurrentSpecId(const QString &id);
    QString selectedSpecId() const { return selectedId_; }
    // 当前编辑中的整张列表（未保存的改动也在里面）—— 门禁缝。
    const QVector<algo::IdSpec> &specs() const { return specs_; }

    // 解析不了的框按 0 计（与 readFields 同口径），所以它是**纯读**、不改状态。
    algo::IdSpec fieldSpec() const;
    // 控件契约的稳定文本：分组框标题 / 标签 / 按钮文字 / objectName，按布局顺序摊平。
    QString dumpContract() const;

private slots:
    void onListSelectionChanged();
    void onMmOrDpiChanged();
    void onAdd();
    void onModify();
    void onSaveToDisk();
    void onDelete();
    void onSearchWarehouse();
    void onAccept();

private:
    enum class Mode { Browse, Insert, Update };

    void buildUi();
    QGroupBox *makeMmGroup();
    QGroupBox *makePxGroup();
    void refreshList();
    void loadFieldsFrom(int row);
    void loadFields(const algo::IdSpec &spec);
    void loadEmptyFields();
    void applyMode();
    void parseFields(algo::IdSpec &out) const;
    // readFields：parseFields + 校验（名字非空、照片宽高 > 0）；不通过返回 false 并给出原因（err）。
    bool readFields(algo::IdSpec &out, QString *err) const;
    QStringList listNames() const;
    int currentRow() const;
    bool saveAll();

    QString moduleDataDir_;
    QVector<algo::IdSpec> specs_;
    QString selectedId_;
    bool loading_ = false;            // 载入字段期间挡住自动重算（否则会冲掉像素值）
    Mode mode_ = Mode::Browse;

    QListWidget *list_ = nullptr;
    QPushButton *searchBtn_ = nullptr;
    QLineEdit *name_ = nullptr;
    QLineEdit *mmH_ = nullptr;
    QLineEdit *mmW_ = nullptr;
    QLineEdit *mmFace_ = nullptr;
    QLineEdit *mmHead_ = nullptr;
    QSpinBox *dpi_ = nullptr;
    QLineEdit *pxH_ = nullptr;
    QLineEdit *pxW_ = nullptr;
    QLineEdit *pxFace_ = nullptr;
    QLineEdit *pxHead_ = nullptr;
    QPushButton *addBtn_ = nullptr;
    QPushButton *modifyBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    QPushButton *deleteBtn_ = nullptr;
    QPushButton *okBtn_ = nullptr;
    QPushButton *cancelBtn_ = nullptr;
    QTextEdit *tips_ = nullptr;
};

} // namespace idui
