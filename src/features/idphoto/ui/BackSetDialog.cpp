#include "features/idphoto/ui/BackSetDialog.h"

#include "features/idphoto/ui/SwatchStyle.h"
#include "ui/widgets/ColorPickerDialog.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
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
    // 不再 DFM 的 559 定宽 + adjustSize() —— 后者会在右下撑出大片空白。
}

void BackSetDialog::buildUi()
{
    // + 一条扁平操作栏。旧版 559 定宽里右栏只有 134px（渐变色值放不下）、右下近
    // 300px 高全是空白、确定在左且是灰按钮 —— 三处一并收掉；窗口锁到内容尺寸。
    auto *root = new QVBoxLayout(this);
    root->setObjectName(QStringLiteral("BackSetRoot"));
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);
    root->setSizeConstraint(QLayout::SetFixedSize);

    // 与 StainDialog / SkinRegionDialog / FrameCutDialog 同款扁平按钮；三个伪状态写全，
    // 免得被全局规则反超（硬规则 9）。
    const QString btnStyle = QStringLiteral(
        "QPushButton{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:3px 10px;min-height:20px;}"
        "QPushButton:hover{border-color:#2F6FEB;color:#1E5AD6;}"
        "QPushButton:pressed{background:#E9F0FE;}"
        "QPushButton:disabled{color:#9AA0A8;background:#F0F1F3;border-color:#E4E5E8;}");
    const QString okStyle = QStringLiteral(
        "QPushButton#Btn_Ok{background:#2F6FEB;color:#FFFFFF;border:1px solid #2F6FEB;"
        "border-radius:5px;padding:3px 14px;min-height:20px;font-weight:600;}"
        "QPushButton#Btn_Ok:hover{background:#1E5AD6;border-color:#1E5AD6;}"
        "QPushButton#Btn_Ok:pressed{background:#1747B0;border-color:#1747B0;}");

    auto *headRow = new QHBoxLayout;
    headRow->setObjectName(QStringLiteral("BackSetHeadRow"));
    headRow->setSpacing(8);
    auto *tip = new QLabel(tr("选择背景，左侧实时预览"), this);
    tip->setObjectName(QStringLiteral("Lbl_Tip"));
    tip->setStyleSheet(QStringLiteral("color:#5F646C;font-size:12px;"));
    headRow->addWidget(tip);
    headRow->addStretch(1);
    statusLbl_ = new QLabel(this);
    statusLbl_->setObjectName(QStringLiteral("Lbl_Status"));
    statusLbl_->setStyleSheet(QStringLiteral(
        "background:#E9F0FE;color:#2F6FEB;border-radius:4px;"
        "padding:2px 8px;font-size:11px;font-weight:600;"));
    headRow->addWidget(statusLbl_);
    root->addLayout(headRow);

    auto *columns = new QHBoxLayout;
    columns->setObjectName(QStringLiteral("BackSetColumns"));
    columns->setSpacing(10);

    constexpr int kSampleW = 288;
    constexpr int kSampleH = 354;
    auto *previewBox = new QWidget(this);
    previewBox->setObjectName(QStringLiteral("Pnl_New"));
    previewBox->setStyleSheet(QStringLiteral(
        "QWidget#Pnl_New{background:#F0F1F3;border:1px solid #D2D4D9;border-radius:6px;}"));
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
    panel->setStyleSheet(QStringLiteral(
        "QWidget#Pnl_Color{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:6px;}"));
    auto *pv2 = new QVBoxLayout(panel);
    pv2->setContentsMargins(10, 10, 10, 10);
    pv2->setSpacing(7);

    const QString secStyle = QStringLiteral("color:#9AA0A8;font-size:11px;");
    const QString sepStyle = QStringLiteral(
        "QFrame{background:#ECEDEF;border:0;min-height:1px;max-height:1px;}");
    auto addSec = [panel, pv2, &secStyle](const QString &text, const char *name) {
        auto *lb = new QLabel(text, panel);
        lb->setObjectName(QString::fromLatin1(name));
        lb->setStyleSheet(secStyle);
        pv2->addWidget(lb);
    };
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

    swatches_.reserve(presets_.size());
    for (int i = 0; i < presets_.size(); ++i) {
        const algo::BackgroundPreset &p = presets_.at(i);
        auto *sw = new QPushButton(panel);
        sw->setObjectName(QStringLiteral("Shape%1").arg(i + 1));
        sw->setAccessibleName(algo::backgroundPresetDisplayName(p));
        sw->setToolTip(algo::backgroundPresetDisplayName(p));
        sw->setCheckable(true);
        sw->setAutoExclusive(false);
        sw->setFocusPolicy(Qt::NoFocus);
        if (p.kind == 1) {
            sw->setFixedSize(39, 39);
            sw->setIconSize(QSize(35, 35));
            sw->setStyleSheet(swatchStyle(0, false));
            const QString img = algo::resolveBackgroundImage(specsDir_, p.imageName);
            if (!img.isEmpty())
                sw->setIcon(QIcon(img));
            imageRow->addWidget(sw);
        } else {
            sw->setFixedSize(22, 22);
            sw->setStyleSheet(swatchStyle(p.color, true));
            colorRow->addWidget(sw);
        }
        connect(sw, &QPushButton::clicked, this, [this, i] { selectPreset(i); });
        swatches_ << sw;
    }
    colorRow->addStretch(1);
    imageRow->addStretch(1);

    addSec(tr("纯色"), "Lbl_SecColor");
    pv2->addLayout(colorRow);
    addSep("SecSep1");

    addSec(tr("自定义"), "Lbl_SecCustom");
    colorBtn_ = new QPushButton(tr("背景颜色"), panel);
    colorBtn_->setObjectName(QStringLiteral("Btn_BackColor"));
    colorBtn_->setToolTip(tr("用取色器自选背景色"));
    colorBtn_->setStyleSheet(btnStyle);
    connect(colorBtn_, &QPushButton::clicked, this, &BackSetDialog::pickColor);
    pv2->addWidget(colorBtn_);

    fileBtn_ = new QPushButton(tr("背景图片"), panel);
    fileBtn_->setObjectName(QStringLiteral("Btn_BackFile"));
    fileBtn_->setToolTip(tr("自选背景图，等比铺满裁切"));
    fileBtn_->setStyleSheet(btnStyle);
    connect(fileBtn_, &QPushButton::clicked, this, &BackSetDialog::pickImage);
    pv2->addWidget(fileBtn_);
    addSep("SecSep2");

    addSec(tr("背景图"), "Lbl_SecImage");
    pv2->addLayout(imageRow);
    addSep("SecSep3");

    addSec(tr("渐变"), "Lbl_SecGradient");
    gradientBtn_ = new QPushButton(panel);
    gradientBtn_->setObjectName(QStringLiteral("Btn_GradientTo"));
    gradientBtn_->setToolTip(tr("渐变的另一端颜色"));
    gradientBtn_->setStyleSheet(btnStyle);
    connect(gradientBtn_, &QPushButton::clicked, this, &BackSetDialog::pickGradientTo);
    pv2->addWidget(gradientBtn_);

    horizontalBox_ = new QCheckBox(tr("横向"), panel);
    horizontalBox_->setObjectName(QStringLiteral("Chk_GradientHorizontal"));
    horizontalBox_->setToolTip(tr("不勾选则上下渐变"));
    horizontalBox_->setStyleSheet(QStringLiteral("color:#5F646C;font-size:11px;"));
    connect(horizontalBox_, &QCheckBox::toggled, this, [this](bool on) {
        gradientHorizontal_ = on;
        gradientActive_ = true;
        refresh();
    });
    pv2->addWidget(horizontalBox_);
    pv2->addStretch(1);
    columns->addWidget(panel, 0, Qt::AlignTop);
    root->addLayout(columns);

    // ⚠️ 旧版从未在构造时调 syncGradientUi() ⇒ Btn_GradientTo 初始是一枚没有文字的空按钮。
    syncGradientUi();

    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("OpsSep"));
    sep->setFrameShape(QFrame::HLine);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QStringLiteral(
        "QFrame#OpsSep{background:#E4E5E8;border:0;min-height:1px;max-height:1px;}"));
    root->addWidget(sep);

    auto *opsRow = new QHBoxLayout;
    opsRow->setObjectName(QStringLiteral("BackSetOpsRow"));
    opsRow->setSpacing(6);
    auto *foot = new QLabel(tr("改动即时预览"), this);
    foot->setObjectName(QStringLiteral("Lbl_Foot"));
    foot->setStyleSheet(QStringLiteral("color:#9AA0A8;font-size:11px;"));
    opsRow->addWidget(foot);
    opsRow->addStretch(1);

    auto *cancel = new QPushButton(tr("取  消"), this);
    cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    cancel->setStyleSheet(btnStyle);
    cancel->setAutoDefault(false);
    auto *ok = new QPushButton(tr("确  定"), this);
    ok->setObjectName(QStringLiteral("Btn_Ok"));
    ok->setStyleSheet(okStyle);
    ok->setDefault(true);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    opsRow->addWidget(cancel);
    opsRow->addWidget(ok);
    root->addLayout(opsRow);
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
                   : algo::composeBacksetSample(selected(), specsDir_));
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
