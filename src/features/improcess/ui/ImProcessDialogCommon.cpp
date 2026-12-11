#include "features/improcess/ui/ImProcessDialogCommon.h"

#include "features/improcess/ImProcess.h"

#include "ui/Theme.h"

#include <QComboBox>
#include <QObject>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace {

QString imTr(const char *text)
{
    return QCoreApplication::translate("ImProcessPage", text);
}

} // namespace

namespace improcess_ui {

QString projectDialogStyle(const QString &id)
{
    // 占位符一律用 {} 包住：裸写 BG / SURFACE 之类会被 Qt 当成非法值整表丢弃。
    // 行高 / 字号一律交给全局 QSS（输入框与按钮外框 24px 的项目口径），这里只补主题没有的项。
    QString style = QStringLiteral(
        "#{ID} { background: {BG}; }"
        "#{ID} QLabel#WmPreviewArea { border: 1px solid {BORDER}; border-radius: 6px; }"
        "#{ID} QTabWidget::pane { background: {SURFACE}; border: 1px solid {BORDER};"
        " border-radius: 8px; }"
        "#{ID} QTabBar::tab { padding: 5px 8px 5px 2px; min-height: 16px; }"
        // 输入框钉死项目口径：内容 22 + 上下边框 2 = 外框 24，与同排按钮/勾选框齐平。
        "#{ID} QLineEdit, #{ID} QSpinBox, #{ID} QDoubleSpinBox, #{ID} QComboBox,"
        " #{ID} QFontComboBox { min-height: 22px; max-height: 22px; }"
        "#{ID} QToolButton { background: {SURFACE}; border: 1px solid {BORDER_STRONG};"
        " border-radius: 5px; color: {TEXT}; padding: 0px; }"
        "#{ID} QToolButton:hover { background: {ACCENT_SOFT}; border-color: {ACCENT}; }"
        "#{ID} QToolButton:checked { background: {ACCENT_SOFT}; border-color: {ACCENT};"
        " color: {ACCENT_HOVER}; }"
        "#{ID} QToolButton:disabled { color: {MUTED}; background: {BG};"
        " border-color: {BORDER}; }"
        "#{ID} QMenu::item:checked { background: {ACCENT_SOFT};"
        " color: {ACCENT_HOVER}; }");
    style.replace(QStringLiteral("{ID}"), id);
    style.replace(QStringLiteral("{BG}"), QString::fromLatin1(theme::kWindowBg));
    style.replace(QStringLiteral("{SURFACE}"), QString::fromLatin1(theme::kSurface));
    style.replace(QStringLiteral("{BORDER}"), QString::fromLatin1(theme::kBorder));
    style.replace(QStringLiteral("{BORDER_STRONG}"),
                  QString::fromLatin1(theme::kBorderStrong));
    style.replace(QStringLiteral("{TEXT}"), QString::fromLatin1(theme::kText));
    style.replace(QStringLiteral("{MUTED}"), QString::fromLatin1(theme::kTextMuted));
    style.replace(QStringLiteral("{ACCENT}"), QString::fromLatin1(theme::kAccent));
    style.replace(QStringLiteral("{ACCENT_HOVER}"),
                  QString::fromLatin1(theme::kAccentHover));
    style.replace(QStringLiteral("{ACCENT_SOFT}"),
                  QString::fromLatin1(theme::kAccentSoft));
    return style;
}

QString dialogSwatchStyle(const QString &background, const QString &foreground)
{
    QString style = QStringLiteral("background:%1; border:1px solid %2; border-radius:5px;")
                        .arg(background, QString::fromLatin1(theme::kBorderStrong));
    if (!foreground.isEmpty())
        style += QStringLiteral(" color:%1;").arg(foreground);
    return style;
}

QString pickDateFormat(QWidget *parent, bool &ok)
{
    ok = false;
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("DateTagDlg"));
    dlg.setWindowTitle(imTr("插入日期/时间"));
    dlg.setWindowModality(Qt::ApplicationModal);
    dlg.setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint
                       | Qt::WindowTitleHint | Qt::WindowCloseButtonHint
                       | Qt::MSWindowsFixedSizeDialogHint);
    auto *box = new QVBoxLayout(&dlg);
    box->setContentsMargins(22, 12, 22, 14);
    box->setSpacing(6);
    auto *hint = new QLabel(imTr("请选择一个日期格式："), &dlg);
    hint->setObjectName(QStringLiteral("DateTagHint"));
    box->addWidget(hint);

    auto *system = new QRadioButton(imTr("系统默认值"), &dlg);
    system->setObjectName(QStringLiteral("DateTagSystem"));
    auto *sysSample = new QLabel(&dlg);
    sysSample->setObjectName(QStringLiteral("DateTagSample"));
    sysSample->setWordWrap(true);
    sysSample->setText(imTr("样本：") + QDateTime::currentDateTime()
                           .toString(QStringLiteral("yyyy/M/d hh:mm:ss")));
    auto *sysCol = new QVBoxLayout;
    sysCol->setContentsMargins(20, 0, 0, 0);
    sysCol->setSpacing(2);
    sysCol->addWidget(system);
    sysCol->addWidget(sysSample);
    box->addLayout(sysCol);

    auto *custom = new QRadioButton(imTr("自定义格式"), &dlg);
    custom->setObjectName(QStringLiteral("DateTagCustom"));
    custom->setChecked(true);
    auto *fmtEdit = new QComboBox(&dlg);
    fmtEdit->setObjectName(QStringLiteral("DateTagFormat"));
    fmtEdit->setEditable(true);
    // 原版「插入日期/时间」下拉的七项预设（Delphi 语法：nn=分）。
    const QStringList presets{
        QStringLiteral("yyyy-mm-dd"),
        QStringLiteral("yyyy-mm-dd hh_nn_ss"),
        QStringLiteral("mm_dd_yyyy"),
        QStringLiteral("mm_dd_yyyy hh_nn_ss"),
        QStringLiteral("dd_mm_yyyy"),
        QStringLiteral("dd_mm_yyyy hh_nn_ss"),
        QStringLiteral("mm_dd_yy hh_nn_ss am/pm")};
    fmtEdit->addItems(presets);
    fmtEdit->setCurrentIndex(1);
    auto *fmtSample = new QLabel(&dlg);
    fmtSample->setObjectName(QStringLiteral("DateTagSample"));
    fmtSample->setWordWrap(true);
    auto updateSample = [fmtEdit, fmtSample] {
        const QString fmt = algo::dateFormatToQt(fmtEdit->currentText());
        fmtSample->setText(imTr("样本：")
                           + QDateTime::currentDateTime().toString(fmt));
    };
    updateSample();
    QObject::connect(fmtEdit->lineEdit(), &QLineEdit::textChanged, &dlg, updateSample);
    QObject::connect(custom, &QRadioButton::toggled, &dlg,
            [fmtEdit](bool on) { fmtEdit->setEnabled(on); });
    fmtEdit->setEnabled(custom->isChecked());
    auto *customCol = new QVBoxLayout;
    customCol->setContentsMargins(20, 0, 0, 0);
    customCol->setSpacing(4);
    customCol->addWidget(custom);
    customCol->addWidget(fmtEdit);
    customCol->addWidget(fmtSample);
    box->addLayout(customCol);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *okBtn = new QPushButton(imTr("确定"), &dlg);
    okBtn->setObjectName(QStringLiteral("DateTagOk"));
    okBtn->setDefault(true);
    auto *cancelBtn = new QPushButton(imTr("取消"), &dlg);
    cancelBtn->setObjectName(QStringLiteral("DateTagCancel"));
    buttons->addWidget(okBtn);
    buttons->addWidget(cancelBtn);
    box->addLayout(buttons);
    QObject::connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    dlg.setFixedSize(280, 236);
    fmtEdit->setFocus();
    fmtEdit->lineEdit()->selectAll();
    if (dlg.exec() != QDialog::Accepted)
        return QString();
    ok = true;
    if (system->isChecked())
        return QString();
    return fmtEdit->currentText().trimmed();
}

} // namespace improcess_ui
