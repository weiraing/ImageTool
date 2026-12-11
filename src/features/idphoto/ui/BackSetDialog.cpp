#include "features/idphoto/ui/BackSetDialog.h"
#include "features/idphoto/ui/PresetSwatches.h"

#include "ui/widgets/DialogFooter.h"
#include "ui/widgets/DialogStyle.h"

#include "ui/SwatchStyle.h"
#include "ui/widgets/ColorPickerDialog.h"
#include "ui/widgets/DialogSize.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

namespace idui {

namespace {

} // namespace

BackSetDialog::BackSetDialog(const QString &specsDir, algo::IdBgKind kind, QRgb color,
                             const QString &imagePath, QWidget *parent)
    : QDialog(parent)
    , specsDir_(specsDir)
    , presets_(algo::defaultBackgroundPresets())
{
    setWindowTitle(tr("背景颜色设置"));
    setModal(true);

    // 初始选中：页面当前背景能对上色板就高亮它，否则不选（自定值）。
    const int idx = algo::matchBackgroundPreset(presets_, specsDir_, kind, color, imagePath);
    selected_ = idx >= 0 ? idx : 0;
    customActive_ = idx < 0;
    if (customActive_) {
        custom_.kind = kind == algo::IdBgKind::Image ? 1 : 0;
        custom_.color = color;
        custom_.imageName = imagePath;
    }

    gradientActive_ = kind == algo::IdBgKind::Gradient;
    buildUi();
    refresh();
    // 口径偏离 DFM：原版 559 定宽 + adjustSize() 会在右下撑出大片空白。
}

void BackSetDialog::buildUi()
{
    // 窗口锁到内容尺寸：旧版 559 定宽里右栏仅 134px（渐变色值放不下）、右下近 300px 空白。
    auto *root = new QVBoxLayout(this);
    root->setObjectName(QStringLiteral("BackSetRoot"));
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);
    root->setSizeConstraint(QLayout::SetFixedSize);
    ui::disableMaximize(this);

    auto *headRow = new QHBoxLayout;
    headRow->setObjectName(QStringLiteral("BackSetHeadRow"));
    headRow->setSpacing(8);
    auto *tip = new QLabel(tr("选择背景，左侧实时预览"), this);
    tip->setObjectName(QStringLiteral("Lbl_Tip"));
    tip->setStyleSheet(ui::dialogStyle::guide());
    headRow->addWidget(tip);
    headRow->addStretch(1);
    statusLbl_ = new QLabel(this);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    // 动态读数（当前背景）走与半径/工具名同一套强调胶囊；静态引导句才用素色。
    statusLbl_->setStyleSheet(ui::dialogStyle::badge());
    headRow->addWidget(statusLbl_);
    root->addLayout(headRow);

    auto *columns = new QHBoxLayout;
    columns->setObjectName(QStringLiteral("BackSetColumns"));
    columns->setSpacing(10);

    constexpr int kSampleW = 288;
    constexpr int kSampleH = 354;
    auto *previewBox = new QWidget(this);
    previewBox->setObjectName(QStringLiteral("Pnl_New"));
    previewBox->setStyleSheet(
        ui::dialogStyle::canvasFrame(QStringLiteral("QWidget#Pnl_New")));
    auto *pv = new QVBoxLayout(previewBox);
    pv->setContentsMargins(1, 1, 1, 1);
    pv->setSpacing(0);
    sample_ = new QLabel(previewBox);
    sample_->setObjectName(QStringLiteral("Img_Sample"));
    sample_->setFixedSize(kSampleW, kSampleH);
    sample_->setAlignment(Qt::AlignCenter);
    sample_->setStyleSheet(QStringLiteral("background:transparent;"));
    pv->addWidget(sample_);
    columns->addWidget(previewBox, 0, Qt::AlignTop);

    auto *panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("Pnl_Color"));
    panel->setFixedWidth(186);
    panel->setStyleSheet(ui::dialogStyle::panel(QStringLiteral("QWidget#Pnl_Color")));
    auto *pv2 = new QVBoxLayout(panel);
    pv2->setContentsMargins(10, 10, 10, 10);
    pv2->setSpacing(7);

    const QString sepStyle = ui::dialogStyle::separator();
    auto addSep = [panel, pv2, &sepStyle](const char *name) {
        auto *f = new QFrame(panel);
        f->setObjectName(QString::fromLatin1(name));
        f->setFrameShape(QFrame::HLine);
        f->setFixedHeight(1);
        f->setStyleSheet(sepStyle);
        pv2->addWidget(f);
    };

    // 先建两行容器，按 presets_ 顺序把 Shape1..5 / Shape6..8 分别塞进去；
    // swatches_ 的下标仍严格等于 Shape 编号 − 1（selectPreset 依赖它）。
    auto *colorRow = new QHBoxLayout;
    colorRow->setObjectName(QStringLiteral("SecColorRow"));
    colorRow->setSpacing(6);
    auto *imageRow = new QHBoxLayout;
    imageRow->setObjectName(QStringLiteral("SecImageRow"));
    imageRow->setSpacing(6);

    swatches_ = buildPresetSwatches(presets_, specsDir_, panel, colorRow, imageRow,
                                    [this](int i) { selectPreset(i); });

    pv2->addLayout(colorRow);
    addSep("SecSep1");

    colorBtn_ = new QPushButton(tr("背景颜色"), panel);
    colorBtn_->setObjectName(QStringLiteral("Btn_BackColor"));
    colorBtn_->setToolTip(tr("自选颜色"));
    colorBtn_->setStyleSheet(ui::dialogStyle::button());
    connect(colorBtn_, &QPushButton::clicked, this, &BackSetDialog::pickColor);
    pv2->addWidget(colorBtn_);

    fileBtn_ = new QPushButton(tr("背景图片"), panel);
    fileBtn_->setObjectName(QStringLiteral("Btn_BackFile"));
    fileBtn_->setToolTip(tr("自选背景图"));
    fileBtn_->setStyleSheet(ui::dialogStyle::button());
    connect(fileBtn_, &QPushButton::clicked, this, &BackSetDialog::pickImage);
    pv2->addWidget(fileBtn_);
    addSep("SecSep2");

    pv2->addLayout(imageRow);
    addSep("SecSep3");

    gradientBtn_ = new QPushButton(panel);
    gradientBtn_->setObjectName(QStringLiteral("Btn_GradientTo"));
    gradientBtn_->setToolTip(tr("另一端颜色"));
    gradientBtn_->setStyleSheet(ui::dialogStyle::button());
    connect(gradientBtn_, &QPushButton::clicked, this, &BackSetDialog::pickGradientTo);
    pv2->addWidget(gradientBtn_);

    horizontalBox_ = new QCheckBox(tr("横向"), panel);
    horizontalBox_->setObjectName(QStringLiteral("Chk_GradientHorizontal"));
    horizontalBox_->setToolTip(tr("不勾=上下渐变"));
    horizontalBox_->setStyleSheet(ui::dialogStyle::section());
    connect(horizontalBox_, &QCheckBox::toggled, this, [this](bool on) {
        gradientHorizontal_ = on;
        gradientActive_ = true;
        refresh();
    });
    pv2->addWidget(horizontalBox_);
    pv2->addStretch(1);
    columns->addWidget(panel, 0, Qt::AlignTop);
    root->addLayout(columns);

    syncGradientUi();

    // 底部操作排（OpsSep + 脚注 + 取消/确定）：公共件 ui::makeDialogFooter（原手抄 ~30 行，
    // 与 Stain/Rubber/SkinRegion/ColorPicker 同款；按钮样式串唯一拷贝在公共件里）。
    const ui::DialogFooter footer =
        ui::makeDialogFooter(QStringLiteral("BackSetOpsRow"), nullptr,
                             BackSetDialog::tr("改动即时预览"), true, this);
    connect(footer.ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(footer.cancel, &QPushButton::clicked, this, &QDialog::reject);
    root->addWidget(footer.sep);
    root->addLayout(footer.row);
}

void BackSetDialog::selectPreset(int index)
{
    if (index < 0 || index >= presets_.size())
        return;
    selected_ = index;
    customActive_ = false;
    gradientActive_ = false;
    refresh();
}

void BackSetDialog::applyCustomColor(QRgb color)
{
    custom_ = algo::BackgroundPreset{};
    custom_.name = tr("自定义颜色");
    custom_.kind = 0;
    custom_.color = color;
    customActive_ = true;
    gradientActive_ = false;
    refresh();
}

void BackSetDialog::applyCustomImage(const QString &path)
{
    if (path.isEmpty() || !QFileInfo::exists(path))
        return;
    custom_ = algo::BackgroundPreset{};
    custom_.name = tr("自定义图片");
    custom_.kind = 1;
    custom_.imageName = path;   // 绝对路径：resolveBackgroundImage 直接认，不再拼 backimage/
    customActive_ = true;
    gradientActive_ = false;
    refresh();
}

algo::BackgroundPreset BackSetDialog::selected() const
{
    if (customActive_)
        return custom_;
    if (selected_ >= 0 && selected_ < presets_.size())
        return presets_.at(selected_);
    return presets_.isEmpty() ? algo::BackgroundPreset{} : presets_.first();
}

void BackSetDialog::refresh()
{
    for (int i = 0; i < swatches_.size(); ++i)
        swatches_[i]->setChecked(!customActive_ && !gradientActive_ && i == selected_);
    setPreview(gradientActive_
                   ? algo::composeGradientSample(specsDir_, gradientFrom(), gradientTo_,
                                                gradientHorizontal_)
                   : algo::composeBackSetSample(selected(), specsDir_));
    syncStatus();
}

void BackSetDialog::syncStatus()
{
    if (statusLbl_)
        statusLbl_->setText(BackSetDialog::tr("当前：%1").arg(selected().name));
}

void BackSetDialog::setPreview(const QImage &img)
{
    preview_ = img;
    if (img.isNull()) {
        sample_->setPixmap(QPixmap());
        sample_->setText(tr("样例素材缺失"));
        return;
    }
    sample_->setText(QString());
    sample_->setPixmap(QPixmap::fromImage(img).scaled(
        sample_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void BackSetDialog::pickColor()
{
    const algo::BackgroundPreset cur = selected();
    const QColor init = cur.kind == 0 ? QColor::fromRgb(cur.color) : QColor(Qt::white);
    const QColor c = ColorPickerDialog::getColor(init, this, tr("背景颜色"));
    if (c.isValid())
        applyCustomColor(c.rgb());   // QColor::rgb() 的 alpha 恒为 0xff（= qRgb 语义）
}

void BackSetDialog::pickImage()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("背景图片"), QString(),
                                                      tr("图片文件 (*.jpg *.bmp)"));
    if (!path.isEmpty())
        applyCustomImage(path);
}

void BackSetDialog::pickGradientTo()
{
    const QColor c = ColorPickerDialog::getColor(gradientTo_, this, tr("渐变颜色"));
    if (!c.isValid())
        return;
    applyGradientTo(c.rgb());
}

void BackSetDialog::setGradient(QRgb to, bool horizontal, bool active)
{
    gradientTo_ = to;
    gradientHorizontal_ = horizontal;
    gradientActive_ = active;
    syncGradientUi();
    refresh();
}

void BackSetDialog::applyGradientTo(QRgb color)
{
    gradientTo_ = color;
    gradientActive_ = true;
    syncGradientUi();
    refresh();
}

QRgb BackSetDialog::gradientFrom() const
{
    const algo::BackgroundPreset p = selected();
    return p.kind == 1 ? qRgb(255, 255, 255) : p.color;
}

void BackSetDialog::syncGradientUi()
{
    gradientBtn_->setText(
        BackSetDialog::tr("渐变至 %1").arg(QColor(gradientTo_).name()));
    horizontalBox_->blockSignals(true);
    horizontalBox_->setChecked(gradientHorizontal_);
    horizontalBox_->blockSignals(false);
}

} // namespace idui
