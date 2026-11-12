#pragma once

#include "features/idphoto/IdLayout.h"

#include <QDialog>
#include <QTimer>

class QImage;
class QLabel;
class QLineEdit;
class QListWidget;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QPushButton;
class QRadioButton;
class QSpinBox;

#include "features/idphoto/PrintStore.h"

namespace idui {

// 自定（CUT8 §2 / CUT23/24/25）：Btn_SetPrinter=QPrintDialog（选择经 printerName 持久化）；设计期禁用控件运行期一律可用、GB_Code 子控件按勾选门控；号码文本框自定（原版...
class PrintSetupDialog : public QDialog
{
    Q_OBJECT

public:
    PrintSetupDialog(const QString &moduleDataDir, const QString &specId,
                     const QString &specName, double specWMm, double specHMm,
                     const QImage &photo, int dpi, const algo::SheetParams &in,
                     const QString &printerName = QString(), QWidget *parent = nullptr);

    algo::SheetParams params() const;
    QString printerName() const { return printerName_; }

private:
    algo::SheetParams currentParams() const;
    void applyToWidgets(const algo::SheetParams &p);
    void updatePreview();                      // 防抖入口：起 100ms 单发表
    void renderPreviewNow();
    void markDirty();
    void refreshList(const QString &selectName = QString());
    void setCodeEnabled(bool on);
    void setManualCount(bool manual);
    void syncButtons();
    // 构造三段（构造函数 ~560 行拆出，行为不变）：buildUi 摆控件、wireHandlers/wirePlateMenu 接线
    void buildUi();
    void wireHandlers();
    void wirePlateMenu();

    QString moduleDataDir_;
    QString specId_;
    QString specName_;
    double specWMm_ = 0.0;
    double specHMm_ = 0.0;
    QString printerName_;
    QVector<algo::CustomPaper> customPapers_;
    QImage photo_;
    int dpi_ = 300;
    algo::SheetParams base_;
    QImage plateImg_;
    QString platePath_;
    QString codeFont_;
    bool dirty_ = false;
    bool loading_ = false;
    QTimer *previewTimer_ = nullptr;           // 预览防抖（连打字/拖动不逐键渲染纸面）

    QLabel *listLabel_ = nullptr;
    QListWidget *list_ = nullptr;
    QPushButton *printerBtn_ = nullptr;
    QPushButton *backPictureBtn_ = nullptr;
    // 排版组（objectName 照抄 DFM，门禁 sheetgate 按它定位）
    QComboBox *paperCombo_ = nullptr;
    QRadioButton *portrait_ = nullptr;
    QRadioButton *landScape_ = nullptr;
    QCheckBox *codeCheck_ = nullptr;
    QLineEdit *codeEdit_ = nullptr;
    QRadioButton *inner_ = nullptr;
    QRadioButton *outer_ = nullptr;
    QRadioButton *bottom_ = nullptr;
    QRadioButton *barCode_ = nullptr;
    QRadioButton *codeText_ = nullptr;
    QSpinBox *codeHeight_ = nullptr;
    QPushButton *fontBtn_ = nullptr;
    QSpinBox *gapXSpin_ = nullptr;
    QSpinBox *gapYSpin_ = nullptr;
    QRadioButton *full_ = nullptr;
    QRadioButton *manualCount_ = nullptr;
    QSpinBox *colsSpin_ = nullptr;
    QSpinBox *rowsSpin_ = nullptr;
    QRadioButton *center_ = nullptr;
    QRadioButton *manualPos_ = nullptr;
    QSpinBox *originXSpin_ = nullptr;
    QSpinBox *originYSpin_ = nullptr;
    QCheckBox *frameCheck_ = nullptr;
    QPushButton *reNameBtn_ = nullptr;
    QPushButton *newBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    QPushButton *deleteBtn_ = nullptr;
    QPushButton *okBtn_ = nullptr;
    QLabel *preview_ = nullptr;
};

} // namespace idui
