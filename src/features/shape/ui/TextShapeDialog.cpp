#include "features/shape/ShapeMask.h"
#include "features/shape/ui/TextShapeDialog.h"

#include "ui/widgets/ParamCard.h"

#include <QCheckBox>
#include <QFontComboBox>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QTabWidget>
#include <QVBoxLayout>

namespace shapeui {

namespace limits = shapecollage::limits;

namespace {

// 预览区的默认宽高（逻辑像素）。原版是 335x400 物理像素的竖版白框，这里取同比例。
constexpr int kPreviewWidth = 300;
constexpr int kPreviewMinHeight = 240;

// 预览渲染上限：掩膜是二值的，按显示尺寸算最清晰；窗口拉太大时封顶，免得每敲一个字都重算大图。
constexpr int kPreviewRenderCap = 900;

// 「符号」页：格边长与条目字号（**逻辑**像素）。原版字符表实测格子 30x29 物理、字高 ≈18 物理；
// 与原版字高同大，带下伸部的字符（y / p / g）也不会被裁。
constexpr int kSymbolCellPx = 24;
constexpr int kSymbolFontPx = 18;

} // namespace


TextShapePreview::TextShapePreview(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(160, kPreviewMinHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QSize TextShapePreview::sizeHint() const
{
    return QSize(kPreviewWidth, 360);
}

void TextShapePreview::setParams(const shapecollage::Params &p)
{
    params_ = p;
    rebuild();
    update();
}

void TextShapePreview::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    rebuild();
}

void TextShapePreview::rebuild()
{
    if (width() < 8 || height() < 8) {
        mask_ = QImage();
        return;
    }
    const QSize target(qMin(width(), kPreviewRenderCap), qMin(height(), kPreviewRenderCap));
    mask_ = shapecollage::buildShapeMask(params_, target);
}

void TextShapePreview::paintEvent(QPaintEvent *)
{
    QPainter pt(this);
    pt.fillRect(rect(), Qt::white);
    if (mask_.isNull())
        return;

    // 掩膜里 255 = 形状内部 ⇒ 画成黑字白底（原版的预览就是这样）。
    // 掩膜是严格二值的（`buildShapeMask` 只产出 0 / 255）⇒ Grayscale8→RGB32（灰值复制到三通道）
    QImage out = mask_.convertToFormat(QImage::Format_RGB32);
    out.invertPixels();
    pt.drawImage(rect(), out);
}


TextShapeDialog::TextShapeDialog(const shapecollage::Params &p, QWidget *parent)
    : QDialog(parent)
    , params_(p)
{
    buildUi();
    refreshPreview();
}

QString TextShapeDialog::text() const { return textEdit_->text(); }
QString TextShapeDialog::fontFamily() const { return fontCombo_->currentFont().family(); }
bool TextShapeDialog::bold() const { return boldBtn_->isChecked(); }
bool TextShapeDialog::italic() const { return italicBtn_->isChecked(); }
int TextShapeDialog::spacing() const { return spacingSlider_->value(); }
bool TextShapeDialog::vertical() const { return verticalCheck_->isChecked(); }

void TextShapeDialog::buildUi()
{
    setWindowTitle(tr("文字形的拼贴形状"));
    setSizeGripEnabled(true);

    // 原版把这一行**居中**放、标签字号比别的字大一档、输入框只有 250 物理像素宽（不铺满整行）
    textEdit_ = new QLineEdit(params_.shapeText);
    textEdit_->setAccessibleName(tr("形状文字"));
    textEdit_->setToolTip(tr("要铺成形状的文字"));
    textEdit_->setFixedWidth(170);

    auto *topLabel = new QLabel(tr("文字："));
    // 字号放大一档：原版这一行明显比别处大。⚠️ **不能**用 setFont()：全局 QSS 会在 polish 时
    topLabel->setStyleSheet(QStringLiteral("font-size: 18px;"));

    auto *topRow = new QHBoxLayout;
    topRow->setSpacing(8);
    topRow->addStretch(1);
    topRow->addWidget(topLabel);
    topRow->addWidget(textEdit_);
    topRow->addStretch(1);

    preview_ = new TextShapePreview;
    preview_->setFixedWidth(kPreviewWidth);
    auto *previewBox = new QGroupBox(tr("预览"));
    {
        auto *v = new QVBoxLayout(previewBox);
        v->setContentsMargins(8, 8, 8, 8);
        auto *h = new QHBoxLayout;
        h->addStretch(1);
        h->addWidget(preview_);
        h->addStretch(1);
        v->addLayout(h, 1);
    }

    fontCombo_ = new QFontComboBox;
    fontCombo_->setAccessibleName(tr("文字字体"));
    fontCombo_->setToolTip(tr("文字形状用的字体"));
    ParamCard::hugContents(fontCombo_);
    {
        QFont f;
        // 原版出厂 = Arial（gui_factory.json）。空串（旧 ini）会显示系统默认字体，与原版对不上 ⇒ 兜到 Arial。
        f.setFamily(params_.textFontFamily.isEmpty() ? QStringLiteral("Arial")
                                                     : params_.textFontFamily);
        fontCombo_->setCurrentFont(f);
    }

    boldBtn_ = new QPushButton(tr("B"));
    boldBtn_->setCheckable(true);
    boldBtn_->setChecked(params_.textBold);
    boldBtn_->setFixedSize(30, 26);
    boldBtn_->setAccessibleName(tr("加粗"));
    {
        QFont f = boldBtn_->font();
        f.setBold(true);
        boldBtn_->setFont(f);
    }

    italicBtn_ = new QPushButton(tr("I"));
    italicBtn_->setCheckable(true);
    italicBtn_->setChecked(params_.textItalic);
    italicBtn_->setFixedSize(30, 26);
    italicBtn_->setAccessibleName(tr("斜体"));
    {
        QFont f = italicBtn_->font();
        f.setItalic(true);
        italicBtn_->setFont(f);
    }

    auto *fontRow = new QHBoxLayout;
    fontRow->setSpacing(6);
    fontRow->addWidget(fontCombo_);
    fontRow->addWidget(boldBtn_);
    fontRow->addWidget(italicBtn_);

    spacingSlider_ = new QSlider(Qt::Horizontal);
    spacingSlider_->setRange(0, limits::kTextSpacingMax);
    spacingSlider_->setValue(qBound(0, params_.textSpacing, int(limits::kTextSpacingMax)));
    spacingSlider_->setAccessibleName(tr("文字间距"));
    spacingSlider_->setToolTip(tr("字与字之间的空档（0 最紧、%1 最松）").arg(limits::kTextSpacingMax));

    spacingValueLabel_ = new QLabel;
    spacingValueLabel_->setObjectName(QStringLiteral("Hint"));
    spacingValueLabel_->setAccessibleName(tr("文字间距值"));
    // 宽度按量程上限「300 %」算，值变不变宽都不跳；滑块是唯一输入（原数值框已删）。
    spacingValueLabel_->setFixedWidth(QFontMetrics(spacingValueLabel_->font()).horizontalAdvance(tr("300 %")) + 2);
    spacingValueLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    spacingValueLabel_->setText(tr("%1 %").arg(spacingSlider_->value()));

    verticalCheck_ = new QCheckBox(tr("垂直文本"));
    verticalCheck_->setChecked(params_.textVertical);
    verticalCheck_->setAccessibleName(tr("垂直文本"));
    verticalCheck_->setToolTip(tr("文字竖着排：一个字一行，自上而下"));

    auto *optPage = new QWidget;
    {
        auto *v = new QVBoxLayout(optPage);
        v->setContentsMargins(10, 12, 10, 10);
        v->setSpacing(10);
        auto *r1 = new QHBoxLayout;
        r1->setSpacing(8);
        r1->addWidget(new QLabel(tr("文字间距：")));
        r1->addWidget(spacingSlider_, 1);
        r1->addWidget(spacingValueLabel_);
        v->addLayout(r1);
        v->addWidget(verticalCheck_);
        v->addStretch(1);
    }

    symbolList_ = new QListWidget;
    symbolList_->setObjectName(QStringLiteral("ShapeSymbolList"));
    symbolList_->setViewMode(QListView::IconMode);
    symbolList_->setFlow(QListView::LeftToRight);
    symbolList_->setWrapping(true);
    symbolList_->setResizeMode(QListView::Adjust);
    symbolList_->setMovement(QListView::Static);
    symbolList_->setUniformItemSizes(true);
    symbolList_->setGridSize(QSize(kSymbolCellPx, kSymbolCellPx));
    symbolList_->setSpacing(0);
    symbolList_->setSelectionMode(QAbstractItemView::SingleSelection);
    symbolList_->setAccessibleName(tr("符号表"));
    symbolList_->setToolTip(tr("双击字符加入文字"));

    auto *insertBtn = new QPushButton(tr("插入"));
    insertBtn->setMinimumWidth(96);
    insertBtn->setAccessibleName(tr("插入符号"));
    insertBtn->setToolTip(tr("把选中字符加进「文字」"));

    auto *symPage = new QWidget;
    {
        auto *v = new QVBoxLayout(symPage);
        v->setContentsMargins(10, 12, 10, 10);
        v->setSpacing(8);
        v->addWidget(symbolList_, 1);
        auto *h = new QHBoxLayout;
        h->addStretch(1);
        h->addWidget(insertBtn);
        v->addLayout(h);
    }

    auto *tabs = new QTabWidget;
    tabs->addTab(optPage, tr("选项"));
    tabs->addTab(symPage, tr("符号"));

    auto *right = new QVBoxLayout;
    right->setSpacing(8);
    right->addLayout(fontRow);
    right->addWidget(tabs, 1);

    auto *closeBtn = new QPushButton(tr("关闭"));
    closeBtn->setMinimumWidth(96);
    closeBtn->setAccessibleName(tr("关闭文字形状对话框"));
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    auto *bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(closeBtn);
    bottom->addStretch(1);

    auto *mid = new QHBoxLayout;
    mid->setSpacing(12);
    mid->addWidget(previewBox, 1);
    mid->addLayout(right, 1);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);
    root->addLayout(topRow);
    root->addLayout(mid, 1);
    root->addLayout(bottom);

    connect(textEdit_, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
    connect(fontCombo_, &QFontComboBox::currentFontChanged, this, [this] {
        rebuildSymbols();
        refreshPreview();
    });
    connect(boldBtn_, &QPushButton::toggled, this, [this] {
        rebuildSymbols();
        refreshPreview();
    });
    connect(italicBtn_, &QPushButton::toggled, this, [this] {
        rebuildSymbols();
        refreshPreview();
    });
    // 只读数值回显：滑块是唯一输入，标签只跟滑块走（原数值框的双向同步已删）。
    connect(spacingSlider_, &QSlider::valueChanged, this, [this](int v) {
        spacingValueLabel_->setText(tr("%1 %").arg(v));
        refreshPreview();
    });
    connect(verticalCheck_, &QCheckBox::toggled, this, [this] { refreshPreview(); });
    connect(insertBtn, &QPushButton::clicked, this, [this] {
        if (QListWidgetItem *it = symbolList_->currentItem())
            textEdit_->insert(it->text());
    });
    // ⚠️ 原版字符表是**双击即插入**（用户反馈），「插入」按钮只是备用入口。
    connect(symbolList_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *it) {
                if (it)
                    textEdit_->insert(it->text());
            });

    rebuildSymbols();
    resize(720, 500);
}

void TextShapeDialog::collect()
{
    params_.shape = shapecollage::ShapeKind::Text;
    params_.shapeText = textEdit_->text();
    params_.textFontFamily = fontCombo_->currentFont().family();
    params_.textBold = boldBtn_->isChecked();
    params_.textItalic = italicBtn_->isChecked();
    params_.textSpacing = spacingSlider_->value();
    params_.textVertical = verticalCheck_->isChecked();
}

void TextShapeDialog::refreshPreview()
{
    collect();
    preview_->setParams(params_);
}

void TextShapeDialog::rebuildSymbols()
{
    if (!symbolList_)
        return;
    const QString keep = symbolList_->currentItem() ? symbolList_->currentItem()->text() : QString();

    QFont f = fontCombo_->currentFont();
    f.setBold(boldBtn_->isChecked());
    f.setItalic(italicBtn_->isChecked());
    f.setPixelSize(kSymbolFontPx);   // 字号由这里定，别指望控件 QSS（见 kSymbolFontPx 注释）
    symbolList_->setFont(f);

    // 列出该字体里**真的画得出来**的可打印字符（原版那张字符表就是这么来的）。
    symbolList_->clear();
    const QFontMetricsF fm(f);
    for (uint c = 0x21; c <= 0xFF; ++c) {
        if (!fm.inFontUcs4(c))
            continue;
        auto *it = new QListWidgetItem(QString(QChar(c)));
        // ⚠️ 字号 / 字体族 / 粗斜**必须落在条目上**：控件字体会被全局 QSS 重算掉，条目字体不受影响。
        it->setFont(f);
        it->setTextAlignment(Qt::AlignCenter);
        it->setToolTip(QStringLiteral("U+%1").arg(c, 4, 16, QLatin1Char('0')).toUpper());
        symbolList_->addItem(it);
    }
    if (!keep.isEmpty()) {
        const QList<QListWidgetItem *> hit = symbolList_->findItems(keep, Qt::MatchExactly);
        if (!hit.isEmpty())
            symbolList_->setCurrentItem(hit.first());
    }
}

} // namespace shapeui
