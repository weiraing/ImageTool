#include "features/idphoto/ui/AdjustDialog.h"

#include <QCheckBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

namespace idui {

namespace {

// 数值标签的固定宽度（右对齐，避免拖动时整行左右跳动）。
constexpr int kValueWidth = 34;

QLabel *makeValueLabel()
{
    auto *l = new QLabel;
    l->setFixedWidth(kValueWidth);
    l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return l;
}

} // namespace

AdjustDialog::AdjustDialog(const algo::AdjustParams &initial, QWidget *parent)
    : QDialog(parent)
    , p_(initial)
{
    setWindowTitle(AdjustDialog::tr("图像增强"));
    buildUi();
    syncValues();
}

QSlider *AdjustDialog::addSliderRow(QGroupBox *group, const QString &objName, int min, int max,
                                    int value, bool withValue)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    auto *s = new QSlider(Qt::Horizontal);
    s->setObjectName(objName);
    s->setRange(min, max);
    s->setValue(value);
    s->setSingleStep(1);
    s->setPageStep(5);
    row->addWidget(s, 1);
    if (withValue) {
        auto *v = makeValueLabel();
        row->addWidget(v);
        valueLabels_ << v;
    }
    qobject_cast<QVBoxLayout *>(group->layout())->addLayout(row);
    connect(s, &QSlider::valueChanged, this, &AdjustDialog::onAnyChange);
    return s;
}

void AdjustDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *gbLight = new QGroupBox(AdjustDialog::tr("中调"));
    gbLight->setObjectName(QStringLiteral("GB_Light"));
    new QVBoxLayout(gbLight);
    light_ = addSliderRow(gbLight, QStringLiteral("TB_Light"), -64, 64, p_.midtone, true);
    light_->setToolTip(AdjustDialog::tr("中间调明暗，正提亮负压暗"));
    root->addWidget(gbLight);

    auto *gbContrast = new QGroupBox(AdjustDialog::tr("对比度"));
    gbContrast->setObjectName(QStringLiteral("Gb_Contrast"));
    new QVBoxLayout(gbContrast);
    contrast_ = addSliderRow(gbContrast, QStringLiteral("TB_Contrast"), -50, 50, p_.contrast, true);
    contrast_->setToolTip(AdjustDialog::tr("正数增强层次，负数变柔和"));
    {
        auto *gbParam = new QGroupBox(AdjustDialog::tr("选项"));
        gbParam->setObjectName(QStringLiteral("GB_Param"));
        auto *row = new QHBoxLayout(gbParam);
        row->setSpacing(8);
        dark_ = new QCheckBox(AdjustDialog::tr("暗部调节"));
        dark_->setObjectName(QStringLiteral("CheckBox_Dark"));
        dark_->setChecked(p_.darkAdjust);
        dark_->setToolTip(AdjustDialog::tr("对比度同时作用到暗部"));
        lightChk_ = new QCheckBox(AdjustDialog::tr("亮部调节"));
        lightChk_->setObjectName(QStringLiteral("CheckBox_Light"));
        lightChk_->setChecked(p_.lightAdjust);
        lightChk_->setToolTip(AdjustDialog::tr("对比度同时作用到亮部"));
        row->addWidget(dark_);
        row->addWidget(lightChk_);
        row->addStretch(1);
        connect(dark_, &QCheckBox::toggled, this, &AdjustDialog::onAnyChange);
        connect(lightChk_, &QCheckBox::toggled, this, &AdjustDialog::onAnyChange);
        qobject_cast<QVBoxLayout *>(gbContrast->layout())->addWidget(gbParam);
    }
    root->addWidget(gbContrast);

    auto *gbSat = new QGroupBox(AdjustDialog::tr("饱和度"));
    gbSat->setObjectName(QStringLiteral("GB_Saturation"));
    new QVBoxLayout(gbSat);
    saturation_ = addSliderRow(gbSat, QStringLiteral("TB_Saturation"), -50, 50, p_.saturation, true);
    saturation_->setToolTip(AdjustDialog::tr("色彩浓淡，正更艳负更淡"));
    root->addWidget(gbSat);

    auto *gbBal = new QGroupBox(AdjustDialog::tr("色彩平衡"));
    gbBal->setObjectName(QStringLiteral("GB_ColorBalance"));
    auto *balBox = new QVBoxLayout(gbBal);
    balBox->setSpacing(4);
    // 六个人工标签照 DFM：左端 青/洋红/黄，右端 红/绿/蓝。
    // objectName 沿用 DFM 的 Lbl_*（门禁与自动化脚本按它定位那六个端标签）。
    const struct {
        const char *left;
        const char *leftName;
        const char *right;
        const char *rightName;
        const char *objName;
        int value;
        QSlider **slot;
    } rows[3] = {
        {QT_TRANSLATE_NOOP("AdjustDialog", "青色"), "Lbl_Cyan",
         QT_TRANSLATE_NOOP("AdjustDialog", "红色"), "Lbl_Red",
         "TB_R", p_.balanceR, &balR_},
        {QT_TRANSLATE_NOOP("AdjustDialog", "洋红"), "Lbl_Magenta",
         QT_TRANSLATE_NOOP("AdjustDialog", "绿色"), "Lbl_Green",
         "TB_G", p_.balanceG, &balG_},
        {QT_TRANSLATE_NOOP("AdjustDialog", "黄色"), "Lbl_Yellow",
         QT_TRANSLATE_NOOP("AdjustDialog", "蓝色"), "Lbl_Blue",
         "TB_B", p_.balanceB, &balB_},
    };
    for (const auto &r : rows) {
        auto *row = new QHBoxLayout;
        row->setSpacing(4);
        auto *ll = new QLabel(AdjustDialog::tr(r.left));
        ll->setObjectName(QString::fromLatin1(r.leftName));
        ll->setFixedWidth(26);
        auto *rl = new QLabel(AdjustDialog::tr(r.right));
        rl->setObjectName(QString::fromLatin1(r.rightName));
        rl->setFixedWidth(26);
        rl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto *s = new QSlider(Qt::Horizontal);
        s->setObjectName(QString::fromLatin1(r.objName));
        s->setRange(-50, 50);
        s->setValue(r.value);
        s->setPageStep(5);
        s->setToolTip(AdjustDialog::tr("%1 ←→ %2（±50）")
                          .arg(AdjustDialog::tr(r.left), AdjustDialog::tr(r.right)));
        row->addWidget(ll);
        row->addWidget(s, 1);
        row->addWidget(rl);
        auto *v = makeValueLabel();
        row->addWidget(v);
        valueLabels_ << v;
        balBox->addLayout(row);
        *r.slot = s;
        connect(s, &QSlider::valueChanged, this, &AdjustDialog::onAnyChange);
    }
    root->addWidget(gbBal);

    auto *gbSharp = new QGroupBox(AdjustDialog::tr("锐度"));
    gbSharp->setObjectName(QStringLiteral("GB_Sharp"));
    new QVBoxLayout(gbSharp);
    sharp_ = addSliderRow(gbSharp, QStringLiteral("TB_Sharp"), 0, 200, p_.sharpen, true);
    sharp_->setToolTip(AdjustDialog::tr("锐化强度（0..200）"));
    root->addWidget(gbSharp);

    root->addStretch(1);

    auto *btnRow = new QHBoxLayout;
    btnRow->setSpacing(8);
    okBtn_ = new QPushButton(AdjustDialog::tr("确  定"));
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setDefault(true);
    okBtn_->setMinimumWidth(65);
    okBtn_->setEnabled(false);
    auto *cancelBtn = new QPushButton(AdjustDialog::tr("取  消"));
    cancelBtn->setObjectName(QStringLiteral("Btn_Cancel"));
    cancelBtn->setMinimumWidth(65);
    btnRow->addStretch(1);
    btnRow->addWidget(okBtn_);
    btnRow->addWidget(cancelBtn);
    btnRow->addStretch(1);
    root->addLayout(btnRow);
    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    resize(270, 462);
}

void AdjustDialog::syncValues()
{
    p_.midtone = light_->value();
    p_.contrast = contrast_->value();
    p_.darkAdjust = dark_->isChecked();
    p_.lightAdjust = lightChk_->isChecked();
    p_.saturation = saturation_->value();
    p_.balanceR = balR_->value();
    p_.balanceG = balG_->value();
    p_.balanceB = balB_->value();
    p_.sharpen = sharp_->value();

    const int vals[7] = {p_.midtone,   p_.contrast, p_.saturation, p_.balanceR,
                         p_.balanceG,  p_.balanceB, p_.sharpen};
    for (int i = 0; i < valueLabels_.size() && i < 7; ++i)
        valueLabels_.at(i)->setText(QString::number(vals[i]));
}

void AdjustDialog::onAnyChange()
{
    syncValues();
    if (!dirty_) {
        dirty_ = true;
        okBtn_->setEnabled(true);
    }
    emit paramsChanged(p_);
}

} // namespace idui
