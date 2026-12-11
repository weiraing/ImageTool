#include "features/improcess/ui/ImProcessWatermarkDialog.h"

#include "features/improcess/ui/ImProcessDialogCommon.h"

#include "ui/Theme.h"
#include "ui/widgets/ColorPickerDialog.h"
#include "ui/widgets/ParamCard.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFont>
#include <QFontComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace improcess_ui {

namespace {

QString imTr(const char *text)
{
    return QCoreApplication::translate("ImProcessPage", text);
}

QIcon wmToolIcon(const QString &kind, const QColor &accent = QColor())
{
    QPixmap pm(24, 24);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QFont font(QStringLiteral("Arial"), 10, QFont::Bold);
    font.setPixelSize(18);
    p.setFont(font);
    const QRect box(0, 0, 24, 24);
    const QColor ink(QString::fromLatin1(theme::kText));
    if (kind == QStringLiteral("color")) {
        p.setPen(ink);
        p.drawText(box, Qt::AlignCenter, QStringLiteral("A"));
        p.fillRect(QRect(5, 20, 14, 2), accent.isValid() ? accent : QColor(Qt::yellow));
    } else if (kind == QStringLiteral("shadow")) {
        p.setPen(accent.isValid() ? accent : QColor(150, 150, 150, 190));
        p.drawText(box.adjusted(2, 2, 2, 2), Qt::AlignCenter, QStringLiteral("A"));
        p.setPen(ink);
        p.drawText(box, Qt::AlignCenter, QStringLiteral("A"));
    } else if (kind == QStringLiteral("glow")) {
        p.setPen(accent.isValid() ? accent : QColor(40, 40, 40));
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                if (dx || dy)
                    p.drawText(box.adjusted(dx, dy, dx, dy), Qt::AlignCenter,
                               QStringLiteral("A"));
            }
        }
        p.setPen(ink);
        p.drawText(box, Qt::AlignCenter, QStringLiteral("A"));
    }
    p.end();
    return QIcon(pm);
}

QPixmap checkerPixmap(int w, int h, int cell = 16)
{
    QPixmap pm(w, h);
    QPainter p(&pm);
    const int cols = (w + cell - 1) / cell;
    const int rows = (h + cell - 1) / cell;
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            p.fillRect(x * cell, y * cell, cell, cell,
                       ((x + y) % 2) ? theme::kCheckerDark : theme::kCheckerLight);
        }
    }
    p.end();
    return pm;
}

// 位置格里的黑方块按格位画在对应角/边，居中一个 ■ 看不出选的是哪一格。
class WmPosButton : public QToolButton
{
public:
    WmPosButton(int col, int row, QWidget *parent)
        : QToolButton(parent), col_(col), row_(row)
    {
    }

protected:
    void paintEvent(QPaintEvent *ev) override
    {
        QToolButton::paintEvent(ev);
        const int size = 6;
        const int inset = 5;
        int x = inset;
        if (col_ == 1)
            x = (width() - size) / 2;
        else if (col_ == 2)
            x = width() - size - inset;
        int y = inset;
        if (row_ == 1)
            y = (height() - size) / 2;
        else if (row_ == 2)
            y = height() - size - inset;
        QPainter p(this);
        p.fillRect(QRect(x, y, size, size),
                   QColor(QString::fromLatin1(theme::kText)));
    }

private:
    int col_ = 0;
    int row_ = 0;
};

// 对话框里的全部控件与颜色态：一次构建，接线与取值都读它。
struct WmUi {
    QDialog *dlg = nullptr;
    QTabWidget *tabs = nullptr;

    // 图片页
    QLineEdit *fileEdit = nullptr;
    QPushButton *pickBtn = nullptr;
    QComboBox *resizeCombo = nullptr;
    QSpinBox *scaleSpin = nullptr;
    QLabel *preview = nullptr;
    QToolButton *bgWhite = nullptr;
    QToolButton *bgBlack = nullptr;
    QToolButton *bgTransparent = nullptr;

    // 文字页
    QFontComboBox *fontCombo = nullptr;
    QComboBox *sizeCombo = nullptr;
    QToolButton *boldBtn = nullptr;
    QToolButton *italicBtn = nullptr;
    QToolButton *underlineBtn = nullptr;
    QToolButton *textColorBtn = nullptr;
    QToolButton *shadowBtn = nullptr;
    QToolButton *glowBtn = nullptr;
    QToolButton *tagBtn = nullptr;
    QTextEdit *textEdit = nullptr;
    QToolButton *bgSwatch = nullptr;
    QCheckBox *wrapCheck = nullptr;
    QCheckBox *reduceCheck = nullptr;
    QCheckBox *fontScaleCheck = nullptr;
    QSpinBox *fontScaleSpin = nullptr;

    // 页签勾选框
    QCheckBox *imageCheck = nullptr;
    QCheckBox *textCheck = nullptr;

    // 不透明度 / 位置 / 旋转 / 边界
    QSlider *alphaSlider = nullptr;
    QSpinBox *alphaSpin = nullptr;
    QButtonGroup *posGroup = nullptr;
    QDoubleSpinBox *angleSpin = nullptr;
    QSpinBox *offX = nullptr;
    QSpinBox *offY = nullptr;

    // 底部
    QPushButton *previewBtn = nullptr;
    QPushButton *okBtn = nullptr;
    QPushButton *cancelBtn = nullptr;

    // 颜色态
    QColor textColor;
    QColor wmBackground;
    QColor shadowColor;
    QColor glowColor;
    QColor previewBackdrop = QColor(Qt::transparent);
};

QWidget *buildImagePage(WmUi &ui, const algo::ImProcessParams &params)
{
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("WmImagePage"));
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(10, 10, 10, 10);
    box->setSpacing(8);

    auto *fileRow = new QHBoxLayout;
    fileRow->setSpacing(8);
    ui.fileEdit = new QLineEdit(params.watermarkFile, page);
    ui.fileEdit->setObjectName(QStringLiteral("WmFile"));
    ui.fileEdit->setPlaceholderText(imTr("水印图片路径"));
    ui.pickBtn = new QPushButton(imTr("选择…"), page);
    ui.pickBtn->setObjectName(QStringLiteral("WmPick"));
    fileRow->addWidget(new QLabel(imTr("文件"), page));
    fileRow->addWidget(ui.fileEdit, 1);
    fileRow->addWidget(ui.pickBtn);
    box->addLayout(fileRow);

    auto *resizeRow = new QHBoxLayout;
    resizeRow->setSpacing(8);
    ui.resizeCombo = new QComboBox(page);
    ui.resizeCombo->setObjectName(QStringLiteral("WmResize"));
    ui.resizeCombo->addItem(imTr("没有"), int(algo::ImWmResize::None));
    ui.resizeCombo->addItem(imTr("拉伸"), int(algo::ImWmResize::Stretch));
    ui.resizeCombo->addItem(imTr("按比例"), int(algo::ImWmResize::Proportional));
    ui.resizeCombo->addItem(imTr("平铺"), int(algo::ImWmResize::Tile));
    ui.resizeCombo->setCurrentIndex(ui.resizeCombo->findData(int(params.watermarkResize)));
    ui.scaleSpin = new QSpinBox(page);
    ui.scaleSpin->setObjectName(QStringLiteral("WmScale"));
    ui.scaleSpin->setRange(1, 1000);
    ui.scaleSpin->setValue(qMax(1, params.watermarkScale));
    ui.scaleSpin->setSuffix(QStringLiteral("%"));
    resizeRow->addWidget(new QLabel(imTr("调整大小"), page));
    resizeRow->addWidget(ui.resizeCombo);
    resizeRow->addSpacing(12);
    resizeRow->addWidget(new QLabel(imTr("缩放"), page));
    resizeRow->addWidget(ui.scaleSpin);
    resizeRow->addStretch(1);
    box->addLayout(resizeRow);

    ui.preview = new QLabel(page);
    ui.preview->setObjectName(QStringLiteral("WmPreviewArea"));
    ui.preview->setAlignment(Qt::AlignCenter);
    ui.preview->setMinimumSize(200, 140);
    ui.preview->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui.preview->setPixmap(checkerPixmap(291, 212, 16));

    auto *bgCol = new QVBoxLayout;
    bgCol->setSpacing(6);
    ui.bgWhite = new QToolButton(page);
    ui.bgWhite->setObjectName(QStringLiteral("WmBgWhite"));
    ui.bgWhite->setToolTip(imTr("白色预览底色"));
    ui.bgWhite->setCheckable(true);
    ui.bgWhite->setFixedSize(24, 24);
    ui.bgWhite->setStyleSheet(dialogSwatchStyle(QString::fromLatin1(theme::kSurface)));
    ui.bgBlack = new QToolButton(page);
    ui.bgBlack->setObjectName(QStringLiteral("WmBgBlack"));
    ui.bgBlack->setToolTip(imTr("黑色预览底色"));
    ui.bgBlack->setCheckable(true);
    ui.bgBlack->setFixedSize(24, 24);
    ui.bgBlack->setStyleSheet(dialogSwatchStyle(QStringLiteral("#000000")));
    ui.bgTransparent = new QToolButton(page);
    ui.bgTransparent->setObjectName(QStringLiteral("WmBgTransparent"));
    ui.bgTransparent->setToolTip(imTr("透明预览底色"));
    ui.bgTransparent->setCheckable(true);
    ui.bgTransparent->setFixedSize(24, 24);
    ui.bgTransparent->setIcon(QIcon(checkerPixmap(22, 22, 6)));
    ui.bgTransparent->setIconSize(QSize(22, 22));
    bgCol->addWidget(ui.bgWhite);
    bgCol->addWidget(ui.bgBlack);
    bgCol->addWidget(ui.bgTransparent);
    bgCol->addStretch(1);

    auto *previewRow = new QHBoxLayout;
    previewRow->setSpacing(8);
    previewRow->addWidget(ui.preview, 1);
    previewRow->addLayout(bgCol);
    box->addLayout(previewRow, 1);
    return page;
}

QWidget *buildTextPage(WmUi &ui, const algo::ImProcessParams &params)
{
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("WmTextPage"));
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(10, 10, 10, 10);
    box->setSpacing(8);

    auto *fontRow = new QHBoxLayout;
    fontRow->setSpacing(4);
    ui.fontCombo = new QFontComboBox(page);
    ui.fontCombo->setObjectName(QStringLiteral("WmFontFamily"));
    ui.fontCombo->setCurrentFont(QFont(params.watermarkFontFamily.isEmpty()
                                           ? QStringLiteral("Arial")
                                           : params.watermarkFontFamily));
    ui.fontCombo->setMinimumWidth(180);
    ui.fontCombo->setMaximumWidth(220);
    ui.sizeCombo = new QComboBox(page);
    ui.sizeCombo->setObjectName(QStringLiteral("WmFontSize"));
    for (int size = 8; size <= 96; ++size)
        ui.sizeCombo->addItem(QString::number(size), size);
    ui.sizeCombo->setEditable(true);
    ui.sizeCombo->setEditText(QString::number(params.watermarkFontSize));
    ui.sizeCombo->setFixedWidth(58);
    auto flatToolStyle = [](const QString &name) {
        const QString soft = QString::fromLatin1(theme::kAccentSoft);
        return QStringLiteral("#%1{background:transparent;border:0;padding:0;}"
                              "#%1:hover,#%1:checked{background:%2;border:0;}")
            .arg(name, soft);
    };
    auto baseToolButton = [page, flatToolStyle](const QString &name,
                                                const QString &tip) {
        auto *b = new QToolButton(page);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setFixedSize(24, 24);
        b->setStyleSheet(flatToolStyle(name));
        return b;
    };
    auto toggleToolButton = [baseToolButton](const QString &name, const QString &tip,
                                             bool on) {
        auto *b = baseToolButton(name, tip);
        b->setCheckable(true);
        b->setChecked(on);
        return b;
    };
    ui.boldBtn = toggleToolButton(QStringLiteral("WmBold"), imTr("粗体"),
                                  params.watermarkBold);
    ui.italicBtn = toggleToolButton(QStringLiteral("WmItalic"), imTr("斜体"),
                                    params.watermarkItalic);
    ui.underlineBtn = toggleToolButton(QStringLiteral("WmUnderline"), imTr("下划线"),
                                       params.watermarkUnderline);
    ui.boldBtn->setText(QStringLiteral("B"));
    ui.boldBtn->setStyleSheet(flatToolStyle(QStringLiteral("WmBold"))
                              + QStringLiteral("#WmBold{font-weight:700;}"));
    ui.italicBtn->setText(QStringLiteral("I"));
    ui.italicBtn->setStyleSheet(flatToolStyle(QStringLiteral("WmItalic"))
                                + QStringLiteral("#WmItalic{font-style:italic;}"));
    ui.underlineBtn->setText(QStringLiteral("U"));
    ui.underlineBtn->setStyleSheet(flatToolStyle(QStringLiteral("WmUnderline"))
                                   + QStringLiteral("#WmUnderline{text-decoration:underline;}"));
    ui.textColorBtn = baseToolButton(QStringLiteral("WmTextColor"), imTr("文字颜色"));
    ui.textColorBtn->setIcon(wmToolIcon(QStringLiteral("color"), QColor(Qt::yellow)));
    ui.textColorBtn->setIconSize(QSize(20, 20));
    ui.shadowBtn = toggleToolButton(QStringLiteral("WmShadow"), imTr("文字阴影"),
                                    params.watermarkShadow);
    ui.shadowColor = params.watermarkShadowColor.isValid()
                         ? params.watermarkShadowColor
                         : QColor(0, 0, 0);
    ui.shadowBtn->setIcon(wmToolIcon(QStringLiteral("shadow"), ui.shadowColor));
    ui.shadowBtn->setIconSize(QSize(20, 20));
    ui.glowBtn = toggleToolButton(QStringLiteral("WmGlow"), imTr("文字描边"),
                                  params.watermarkGlow);
    ui.glowColor = params.watermarkGlowColor.isValid()
                       ? params.watermarkGlowColor
                       : QColor(255, 214, 0);
    ui.glowBtn->setIcon(wmToolIcon(QStringLiteral("glow"), ui.glowColor));
    ui.glowBtn->setIconSize(QSize(20, 20));
    ui.tagBtn = new QToolButton(page);
    ui.tagBtn->setObjectName(QStringLiteral("WmTag"));
    ui.tagBtn->setIcon(theme::icon(QStringLiteral("tag"), 20, QColor(48, 176, 112)));
    ui.tagBtn->setIconSize(QSize(20, 20));
    ui.tagBtn->setToolTip(imTr("插入标签"));
    ui.tagBtn->setAccessibleName(imTr("标签"));
    ui.tagBtn->setPopupMode(QToolButton::MenuButtonPopup);
    ui.tagBtn->setFixedSize(35, 24);
    // 右侧留白把图标压向左边，箭头区收窄到 11px：图标与箭头之间才有呼吸，
    // 不加就是两个碎块贴一起。
    ui.tagBtn->setStyleSheet(flatToolStyle(QStringLiteral("WmTag"))
                             + QStringLiteral("#WmTag{padding:0 4px 0 0;color:%1;}"
                                              "#WmTag::menu-button{background:transparent;"
                                              "border:0;width:11px;}")
                                   .arg(QString::fromLatin1(theme::kText)));
    auto addToolSep = [fontRow, page](const QString &name) {
        auto *sep = new QFrame(page);
        sep->setObjectName(name);
        sep->setFixedSize(1, 18);
        sep->setStyleSheet(QStringLiteral("#%1{background:%2;border:0;}")
                               .arg(name, QString::fromLatin1(theme::kBorderStrong)));
        fontRow->addSpacing(6);
        fontRow->addWidget(sep);
        fontRow->addSpacing(6);
    };
    fontRow->addWidget(ui.fontCombo, 1);
    fontRow->addSpacing(10);
    fontRow->addWidget(ui.sizeCombo);
    fontRow->addSpacing(10);
    fontRow->addWidget(ui.boldBtn);
    fontRow->addWidget(ui.italicBtn);
    fontRow->addWidget(ui.underlineBtn);
    addToolSep(QStringLiteral("WmToolSep1"));
    fontRow->addWidget(ui.textColorBtn);
    fontRow->addWidget(ui.shadowBtn);
    fontRow->addWidget(ui.glowBtn);
    addToolSep(QStringLiteral("WmToolSep2"));
    fontRow->addWidget(ui.tagBtn);
    box->addLayout(fontRow);

    ui.textEdit = new QTextEdit(page);
    ui.textEdit->setObjectName(QStringLiteral("WmText"));
    ui.textEdit->setAcceptRichText(false);
    ui.textEdit->setPlainText(params.watermarkText);
    ui.textEdit->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    box->addWidget(ui.textEdit, 1);

    ui.bgSwatch = new QToolButton(page);
    ui.bgSwatch->setObjectName(QStringLiteral("WmBackground"));
    ui.bgSwatch->setToolTip(imTr("水印背景色（默认透明）"));
    ui.bgSwatch->setFixedWidth(34);

    ui.wrapCheck = new QCheckBox(imTr("自动换行"), page);
    ui.wrapCheck->setObjectName(QStringLiteral("WmWordWrap"));
    ui.wrapCheck->setChecked(params.watermarkWordWrap);
    auto *wrapRow = new QHBoxLayout;
    wrapRow->addWidget(ui.wrapCheck);
    wrapRow->addStretch(1);
    wrapRow->addWidget(new QLabel(imTr("背景:"), page));
    wrapRow->addWidget(ui.bgSwatch);
    box->addLayout(wrapRow);

    ui.reduceCheck = new QCheckBox(imTr("缩小字型到合适大小"), page);
    ui.reduceCheck->setObjectName(QStringLiteral("WmReduceFont"));
    ui.reduceCheck->setChecked(params.watermarkReduceFont);
    box->addWidget(ui.reduceCheck);

    auto *scaleRow = new QHBoxLayout;
    scaleRow->setSpacing(6);
    ui.fontScaleCheck = new QCheckBox(imTr("相对于图像缩放字体大小"), page);
    ui.fontScaleCheck->setObjectName(QStringLiteral("WmFontScaleCheck"));
    const bool fontScaleOn = params.watermarkFontScale > 0;
    ui.fontScaleCheck->setChecked(fontScaleOn);
    ui.fontScaleSpin = new QSpinBox(page);
    ui.fontScaleSpin->setObjectName(QStringLiteral("WmFontScale"));
    ui.fontScaleSpin->setRange(1, 1000);
    ui.fontScaleSpin->setValue(fontScaleOn ? params.watermarkFontScale : 50);
    ui.fontScaleSpin->setSuffix(QStringLiteral("%"));
    ParamCard::hugSpin(ui.fontScaleSpin);
    scaleRow->addWidget(ui.fontScaleCheck);
    scaleRow->addSpacing(8);
    scaleRow->addWidget(ui.fontScaleSpin);
    scaleRow->addStretch(1);
    box->addLayout(scaleRow);
    return page;
}

// 不透明度 / 位置 / 旋转 / 边界四组：都在页签下方，横排三列。
void buildGroups(WmUi &ui, const algo::ImProcessParams &params, QDialog *dlg,
                 QVBoxLayout *root)
{
    auto *groupsRow = new QHBoxLayout;
    groupsRow->setSpacing(10);

    auto *alphaBox = new QGroupBox(imTr("不透明度"), dlg);
    alphaBox->setObjectName(QStringLiteral("WmAlphaBox"));
    auto *alphaBoxLay = new QVBoxLayout(alphaBox);
    alphaBoxLay->setContentsMargins(0, 0, 0, 0);
    alphaBoxLay->setSpacing(4);
    ui.alphaSlider = new QSlider(Qt::Horizontal, alphaBox);
    ui.alphaSlider->setObjectName(QStringLiteral("WmAlphaSlider"));
    ui.alphaSlider->setRange(0, 100);
    ui.alphaSlider->setValue(qRound(params.watermarkAlpha * 100.0 / 255.0));
    auto *alphaTicks = new QHBoxLayout;
    alphaTicks->setContentsMargins(0, 0, 0, 0);
    alphaTicks->setSpacing(0);
    const int tickValues[5] = {0, 25, 50, 75, 100};
    for (int i = 0; i < 5; ++i) {
        auto *tick = new QLabel(QString::number(tickValues[i]), alphaBox);
        tick->setStyleSheet(QStringLiteral("color:%1; font-size:9px;")
                                .arg(QString::fromLatin1(theme::kTextMuted)));
        alphaTicks->addWidget(tick);
        if (i < 4)
            alphaTicks->addStretch(1);
    }
    ui.alphaSpin = new QSpinBox(alphaBox);
    ui.alphaSpin->setObjectName(QStringLiteral("WmAlphaSpin"));
    ui.alphaSpin->setRange(0, 100);
    ui.alphaSpin->setValue(ui.alphaSlider->value());
    ui.alphaSpin->setSuffix(QStringLiteral("%"));
    ParamCard::hugSpin(ui.alphaSpin);
    auto *alphaSpinRow = new QHBoxLayout;
    alphaSpinRow->addStretch(1);
    alphaSpinRow->addWidget(ui.alphaSpin);
    alphaSpinRow->addStretch(1);
    alphaBoxLay->addWidget(ui.alphaSlider);
    alphaBoxLay->addLayout(alphaTicks);
    alphaBoxLay->addLayout(alphaSpinRow);
    alphaBoxLay->addStretch(1);
    groupsRow->addWidget(alphaBox, 1);

    auto *posBox = new QGroupBox(imTr("位置"), dlg);
    posBox->setObjectName(QStringLiteral("WmPositionBox"));
    posBox->setFixedWidth(150);
    auto *posLay = new QGridLayout(posBox);
    posLay->setContentsMargins(0, 0, 0, 0);
    posLay->setSpacing(4);
    ui.posGroup = new QButtonGroup(dlg);
    ui.posGroup->setExclusive(true);
    const int posOrder[9] = {0, 1, 2, 7, 6, 8, 3, 4, 5};
    const QString posTips[9] = {imTr("左上"), imTr("顶部居中"),
                                imTr("右上"), imTr("左侧居中"),
                                imTr("画面居中"), imTr("右侧居中"),
                                imTr("左下"), imTr("底部居中"),
                                imTr("右下")};
    for (int cell = 0; cell < 9; ++cell) {
        const int pos = posOrder[cell];
        auto *b = new WmPosButton(cell % 3, cell / 3, posBox);
        b->setObjectName(QStringLiteral("WmPos%1").arg(pos));
        b->setToolTip(posTips[pos]);
        b->setCheckable(true);
        b->setFixedSize(40, 24);
        posLay->addWidget(b, cell / 3, cell % 3);
        ui.posGroup->addButton(b, pos);
    }
    if (QAbstractButton *b = ui.posGroup->button(int(params.watermarkPosition)))
        b->setChecked(true);
    groupsRow->addWidget(posBox);

    auto *rightCol = new QVBoxLayout;
    rightCol->setSpacing(6);
    auto *rotateBox = new QGroupBox(imTr("旋转"), dlg);
    rotateBox->setObjectName(QStringLiteral("WmRotateBox"));
    rotateBox->setFixedWidth(160);
    auto *rotateLay = new QHBoxLayout(rotateBox);
    rotateLay->setContentsMargins(0, 0, 0, 0);
    rotateLay->setSpacing(6);
    ui.angleSpin = new QDoubleSpinBox(rotateBox);
    ui.angleSpin->setObjectName(QStringLiteral("WmAngle"));
    ui.angleSpin->setRange(-360, 360);
    ui.angleSpin->setDecimals(1);
    ui.angleSpin->setSuffix(QStringLiteral("°"));
    ui.angleSpin->setValue(params.watermarkAngle);
    rotateLay->addWidget(new QLabel(imTr("角度"), rotateBox));
    rotateLay->addWidget(ui.angleSpin, 1);
    rightCol->addWidget(rotateBox);

    auto *boundsBox = new QGroupBox(imTr("边界"), dlg);
    boundsBox->setObjectName(QStringLiteral("WmBoundsBox"));
    boundsBox->setFixedWidth(160);
    auto *boundsLay = new QGridLayout(boundsBox);
    boundsLay->setContentsMargins(0, 0, 0, 0);
    boundsLay->setHorizontalSpacing(6);
    boundsLay->setVerticalSpacing(4);
    ui.offX = new QSpinBox(boundsBox);
    ui.offX->setObjectName(QStringLiteral("WmOffsetX"));
    ui.offX->setRange(-9999, 9999);
    ui.offX->setValue(params.watermarkOffsetX);
    ui.offY = new QSpinBox(boundsBox);
    ui.offY->setObjectName(QStringLiteral("WmOffsetY"));
    ui.offY->setRange(-9999, 9999);
    ui.offY->setValue(params.watermarkOffsetY);
    boundsLay->addWidget(new QLabel(imTr("水平"), boundsBox), 0, 0);
    boundsLay->addWidget(ui.offX, 0, 1);
    boundsLay->addWidget(new QLabel(imTr("垂直"), boundsBox), 1, 0);
    boundsLay->addWidget(ui.offY, 1, 1);
    boundsLay->setColumnStretch(1, 1);
    rightCol->addWidget(boundsBox);
    rightCol->addStretch(1);
    groupsRow->addLayout(rightCol);
    root->addLayout(groupsRow);
}

// 底部「预览 / 确定 / 取消」。
void buildButtons(WmUi &ui, QDialog *dlg, QVBoxLayout *root)
{
    auto *bottomRow = new QHBoxLayout;
    bottomRow->setSpacing(8);
    ui.previewBtn = new QPushButton(imTr("预览"), dlg);
    ui.previewBtn->setObjectName(QStringLiteral("WmPreview"));
    ui.previewBtn->setMinimumWidth(84);
    ui.okBtn = new QPushButton(imTr("确定"), dlg);
    ui.okBtn->setObjectName(QStringLiteral("WmOk"));
    ui.okBtn->setDefault(true);
    ui.okBtn->setProperty("accent", true);
    ui.okBtn->setMinimumWidth(92);
    ui.cancelBtn = new QPushButton(imTr("取消"), dlg);
    ui.cancelBtn->setObjectName(QStringLiteral("WmCancel"));
    ui.cancelBtn->setMinimumWidth(92);
    bottomRow->addWidget(ui.previewBtn);
    bottomRow->addStretch(1);
    bottomRow->addWidget(ui.okBtn);
    bottomRow->addWidget(ui.cancelBtn);
    root->addLayout(bottomRow);
}

void paintTextColor(WmUi &ui)
{
    ui.textColorBtn->setIcon(wmToolIcon(QStringLiteral("color"), ui.textColor));
}

void paintBackground(WmUi &ui)
{
    if (ui.wmBackground.alpha() == 0) {
        ui.bgSwatch->setIcon(QIcon(checkerPixmap(32, 20, 6)));
        ui.bgSwatch->setIconSize(QSize(32, 20));
        ui.bgSwatch->setStyleSheet(QString());
    } else {
        ui.bgSwatch->setIcon(QIcon());
        ui.bgSwatch->setStyleSheet(dialogSwatchStyle(ui.wmBackground.name()));
    }
}

// 图片页那三个色块是「预览衬底」，不是水印背景：透明 = 棋盘格。
void syncBackdrop(WmUi &ui)
{
    ui.bgWhite->setChecked(ui.previewBackdrop.alpha() > 0
                           && ui.previewBackdrop.name() == QColor(Qt::white).name());
    ui.bgBlack->setChecked(ui.previewBackdrop.alpha() > 0
                           && ui.previewBackdrop.name() == QColor(Qt::black).name());
    ui.bgTransparent->setChecked(ui.previewBackdrop.alpha() == 0);
}

QImage backdropImage(const WmUi &ui, int w, int h)
{
    if (ui.previewBackdrop.alpha() == 0)
        return checkerPixmap(w, h, 16).toImage();
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(ui.previewBackdrop);
    return img;
}

// 「插入标签」菜单：文件 / EXIF / IPTC 三档子菜单 + 序号/计数/环境变量/最值日期。
void buildTagMenu(WmUi &ui, QDialog *dlg)
{
    auto *tagMenu = new QMenu(ui.tagBtn);
    auto insertTagText = [&ui](const QString &text) {
        ui.textEdit->insertPlainText(text);
        ui.textEdit->setFocus();
    };
    auto addTag = [&ui, insertTagText](QMenu *menu, const QString &label,
                                      const QString &tag) {
        menu->addAction(label, ui.textEdit, [insertTagText, tag] { insertTagText(tag); });
    };
    auto addDateTag = [dlg, insertTagText](QMenu *menu, const QString &label,
                                           const QString &tag) {
        menu->addAction(label, dlg, [dlg, insertTagText, tag] {
            bool ok = false;
            const QString fmt = pickDateFormat(dlg, ok);
            if (!ok)
                return;
            insertTagText(tag + (fmt.isEmpty()
                                     ? QString()
                                     : QStringLiteral("[%1]").arg(fmt)));
        });
    };
    auto *fileMenu = tagMenu->addMenu(imTr("文件标签"));
    addTag(fileMenu, imTr("原始文件名"), QStringLiteral("%FILE"));
    addTag(fileMenu, imTr("原始标题 (不含扩展名)"), QStringLiteral("%F"));
    addTag(fileMenu, imTr("输出文件名"), QStringLiteral("%OUTFILE"));
    addTag(fileMenu, imTr("输出标题 (不含扩展名)"), QStringLiteral("%OUTF"));
    addDateTag(fileMenu, imTr("创建日期"), QStringLiteral("%F-CDate"));
    addDateTag(fileMenu, imTr("修改日期"), QStringLiteral("%F-Date"));
    addTag(fileMenu, imTr("完整路径"), QStringLiteral("%PATH"));
    addTag(fileMenu, imTr("文件夹名称"), QStringLiteral("%DIR"));

    // 项目顺序照原版 EXIF 子菜单；日期三项各自对 EXIF 的 0132 / 9003 / 9004。
    auto *exifMenu = tagMenu->addMenu(imTr("EXIF 标签"));
    addTag(exifMenu, imTr("作者"), QStringLiteral("%X-Artist"));
    addTag(exifMenu, imTr("版权"), QStringLiteral("%X-Copyright"));
    addDateTag(exifMenu, imTr("修改日期"), QStringLiteral("%X-DateModified"));
    addDateTag(exifMenu, imTr("录制日期"), QStringLiteral("%X-DateOriginal"));
    addDateTag(exifMenu, imTr("拍照日期"), QStringLiteral("%X-DateDigitized"));
    addTag(exifMenu, imTr("描述"), QStringLiteral("%X-Description"));
    addTag(exifMenu, imTr("软件"), QStringLiteral("%X-Software"));
    addTag(exifMenu, imTr("评级"), QStringLiteral("%X-Rating"));
    addTag(exifMenu, imTr("相机制造商"), QStringLiteral("%X-Make"));
    addTag(exifMenu, imTr("相机型号"), QStringLiteral("%X-Model"));
    addTag(exifMenu, imTr("相机所有者"), QStringLiteral("%X-Owner"));
    addTag(exifMenu, imTr("透镜模型"), QStringLiteral("%X-Lens"));
    addTag(exifMenu, imTr("光圈值"), QStringLiteral("%X-Aperture"));
    addTag(exifMenu, imTr("焦距"), QStringLiteral("%X-FocalLength"));
    addTag(exifMenu, imTr("孔径"), QStringLiteral("%X-FNumber"));
    addTag(exifMenu, imTr("曝光时间"), QStringLiteral("%X-ExposureTime"));
    addTag(exifMenu, imTr("曝光模式"), QStringLiteral("%X-ExposureMode"));
    addTag(exifMenu, imTr("曝光程序"), QStringLiteral("%X-ExposureProgram"));
    addTag(exifMenu, imTr("ISO 感光度"), QStringLiteral("%X-ISO"));
    addTag(exifMenu, imTr("快门速度"), QStringLiteral("%X-ShutterSpeed"));
    addTag(exifMenu, imTr("快门速度 (秒)"), QStringLiteral("%X-ShutterSeconds"));

    // IPTC 走 IIM 数据集号；标签名照原版 IPTC 子菜单。
    auto *iptcMenu = tagMenu->addMenu(imTr("IPTC 标签"));
    addTag(iptcMenu, imTr("参考主题"), QStringLiteral("%I-Subject"));
    addTag(iptcMenu, imTr("大标题"), QStringLiteral("%I-Headline"));
    addTag(iptcMenu, imTr("标题/摘要"), QStringLiteral("%I-Caption"));
    addTag(iptcMenu, imTr("关键词"), QStringLiteral("%I-Keywords"));
    addTag(iptcMenu, imTr("副题"), QStringLiteral("%I-Byline"));
    addTag(iptcMenu, imTr("副题(详细)"), QStringLiteral("%I-BylineTitle"));
    addTag(iptcMenu, imTr("版权所有"), QStringLiteral("%I-Copyright"));
    addTag(iptcMenu, imTr("信用"), QStringLiteral("%I-Credit"));
    addTag(iptcMenu, imTr("联系"), QStringLiteral("%I-Contact"));
    addTag(iptcMenu, imTr("对象名称"), QStringLiteral("%I-ObjectName"));
    addTag(iptcMenu, imTr("创建日期"), QStringLiteral("%I-DateCreated"));
    addTag(iptcMenu, imTr("数字创建日期"), QStringLiteral("%I-DigitalCreated"));
    addTag(iptcMenu, imTr("城市"), QStringLiteral("%I-City"));
    addTag(iptcMenu, imTr("子位址"), QStringLiteral("%I-SubLocation"));
    addTag(iptcMenu, imTr("省份/州"), QStringLiteral("%I-Province"));
    addTag(iptcMenu, imTr("国码"), QStringLiteral("%I-CountryCode"));
    addTag(iptcMenu, imTr("国名"), QStringLiteral("%I-CountryName"));
    addTag(iptcMenu, imTr("特别说明"), QStringLiteral("%I-Instructions"));
    addTag(iptcMenu, imTr("来源"), QStringLiteral("%I-Source"));
    addTag(iptcMenu, imTr("编辑状态"), QStringLiteral("%I-EditStatus"));
    addTag(iptcMenu, imTr("作者/编辑"), QStringLiteral("%I-CaptionWriter"));
    addTag(iptcMenu, imTr("原始传输参考"), QStringLiteral("%I-TransmissionRef"));

    tagMenu->addSeparator();
    addTag(tagMenu, imTr("序号"), QStringLiteral("%N"));
    tagMenu->addAction(imTr("设置起始序号…"), ui.textEdit, [ui, dlg, insertTagText] {
        const int start = QInputDialog::getInt(
            dlg, imTr("插入计数器"), imTr("从几开始计数："), 1, 0, 999999, 1);
        insertTagText(start == 0 ? QStringLiteral("%N")
                                 : QStringLiteral("%N=%1").arg(start));
    });
    addTag(tagMenu, imTr("图像计数"), QStringLiteral("%C"));
    tagMenu->addAction(imTr("环境变量"), ui.textEdit, [dlg, insertTagText] {
        bool ok = false;
        const QString name = QInputDialog::getText(
            dlg, imTr("环境变量"), imTr("变量名："), QLineEdit::Normal, QString(), &ok);
        if (ok && !name.trimmed().isEmpty())
            insertTagText(QStringLiteral("%ENV(%1)").arg(name.trimmed()));
    });
    addTag(tagMenu, QStringLiteral("Oldest Date"), QStringLiteral("%OLDEST"));
    addTag(tagMenu, QStringLiteral("Newest Date"), QStringLiteral("%NEWEST"));
    ui.tagBtn->setMenu(tagMenu);
    QObject::connect(ui.tagBtn, &QToolButton::clicked, ui.tagBtn, &QToolButton::showMenu);
}

} // namespace

bool editWatermarkParams(algo::ImProcessParams &params, bool enabledByCard,
                         const QString &previewSrc, QWidget *parent)
{
    WmUi ui;
    QDialog dlg(parent);
    ui.dlg = &dlg;
    dlg.setObjectName(QStringLiteral("WatermarkDlg"));
    dlg.setWindowTitle(imTr("水印"));
    dlg.setWindowModality(Qt::ApplicationModal);
    dlg.setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint
                       | Qt::WindowTitleHint | Qt::WindowCloseButtonHint
                       | Qt::MSWindowsFixedSizeDialogHint);
    dlg.setFixedSize(600, 520);
    dlg.setStyleSheet(projectDialogStyle(QStringLiteral("WatermarkDlg")));

    auto *root = new QVBoxLayout(&dlg);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    // 图片 / 文字两档改用参数页签样式（与右栏「处理设置 / 效果」同一套 QSS）。
    ui.tabs = new QTabWidget(&dlg);
    ui.tabs->setObjectName(QStringLiteral("WmModeTabs"));
    ui.tabs->tabBar()->setFixedHeight(theme::kSidebarTabBarHeight);
    root->addWidget(ui.tabs, 1);
    ui.tabs->addTab(buildImagePage(ui, params), imTr("图片"));
    ui.tabs->addTab(buildTextPage(ui, params), imTr("文字"));

    auto tabCheck = [&dlg, &ui](const QString &name, int index,
                                const QString &tip) {
        auto *wrap = new QWidget(&dlg);
        wrap->setObjectName(name + QStringLiteral("Wrap"));
        auto *lay = new QHBoxLayout(wrap);
        lay->setContentsMargins(8, 0, 0, 0);
        lay->setSpacing(0);
        auto *c = new QCheckBox(wrap);
        c->setObjectName(name);
        c->setAccessibleName(tip);
        c->setToolTip(tip);
        c->setStyleSheet(QStringLiteral(
            "#%1 { min-height:0px; max-height:16px; min-width:0px;"
            " max-width:16px; spacing:0px; }"
            "#%1::indicator { width:14px; height:14px; }").arg(name));
        lay->addWidget(c);
        ui.tabs->tabBar()->setTabButton(index, QTabBar::LeftSide, wrap);
        return c;
    };
    ui.imageCheck = tabCheck(QStringLiteral("WmImageCheck"), 0, imTr("图片水印"));
    ui.textCheck = tabCheck(QStringLiteral("WmTextCheck"), 1, imTr("文字水印"));
    const bool initText = params.watermarkTextOn;
    const bool initImage = params.watermarkImageOn && !initText;
    ui.imageCheck->setChecked(initImage);
    ui.textCheck->setChecked(initText);
    if (initText)
        ui.tabs->setCurrentIndex(1);

    buildGroups(ui, params, &dlg, root);
    buildButtons(ui, &dlg, root);

    ui.textColor = params.watermarkTextColor.isValid()
                       ? params.watermarkTextColor
                       : QColor(Qt::yellow);
    ui.wmBackground = params.watermarkBackground.isValid()
                          ? params.watermarkBackground
                          : QColor(Qt::transparent);
    paintTextColor(ui);
    paintBackground(ui);
    syncBackdrop(ui);
    QObject::connect(ui.textColorBtn, &QToolButton::clicked, &dlg, [&ui, &dlg] {
        const QColor c = ColorPickerDialog::getColor(ui.textColor, &dlg,
                                                     imTr("请选择文字色彩"));
        if (c.isValid()) {
            ui.textColor = c;
            paintTextColor(ui);
        }
    });
    // 原版后两个 A 是选色器：勾上即选色，取消选择就当没开（对应原版「没有」）。
    QObject::connect(ui.shadowBtn, &QToolButton::clicked, &dlg, [&ui, &dlg] {
        if (!ui.shadowBtn->isChecked())
            return;
        const QColor c = ColorPickerDialog::getColor(ui.shadowColor, &dlg,
                                                     imTr("请选择阴影色彩"));
        if (c.isValid()) {
            ui.shadowColor = c;
            ui.shadowBtn->setIcon(wmToolIcon(QStringLiteral("shadow"), ui.shadowColor));
        } else {
            ui.shadowBtn->setChecked(false);
        }
    });
    QObject::connect(ui.glowBtn, &QToolButton::clicked, &dlg, [&ui, &dlg] {
        if (!ui.glowBtn->isChecked())
            return;
        const QColor c = ColorPickerDialog::getColor(ui.glowColor, &dlg,
                                                     imTr("请选择描边色彩"));
        if (c.isValid()) {
            ui.glowColor = c;
            ui.glowBtn->setIcon(wmToolIcon(QStringLiteral("glow"), ui.glowColor));
        } else {
            ui.glowBtn->setChecked(false);
        }
    });
    QObject::connect(ui.bgSwatch, &QToolButton::clicked, &dlg, [&ui, &dlg] {
        const QColor c = ColorPickerDialog::getColor(ui.wmBackground, &dlg,
                                                     imTr("请选择背景色彩"));
        if (c.isValid()) {
            ui.wmBackground = c;
            paintBackground(ui);
        }
    });

    buildTagMenu(ui, &dlg);

    auto chooseBackdrop = [&ui](const QColor &c) {
        ui.previewBackdrop = c;
        syncBackdrop(ui);
    };
    QObject::connect(ui.bgWhite, &QToolButton::clicked, &dlg,
                     [chooseBackdrop] { chooseBackdrop(QColor(Qt::white)); });
    QObject::connect(ui.bgBlack, &QToolButton::clicked, &dlg,
                     [chooseBackdrop] { chooseBackdrop(QColor(Qt::black)); });
    QObject::connect(ui.bgTransparent, &QToolButton::clicked, &dlg,
                     [chooseBackdrop] { chooseBackdrop(QColor(Qt::transparent)); });

    auto collectParams = [&] {
        algo::ImProcessParams p = params;
        const bool imageOn = ui.imageCheck->isChecked();
        const bool textOn = ui.textCheck->isChecked();
        p.watermarkImageOn = imageOn;
        p.watermarkTextOn = textOn;
        p.watermarkEnabled = enabledByCard && (imageOn || textOn);
        p.watermarkMode = textOn ? algo::ImWatermarkMode::Text
                                 : algo::ImWatermarkMode::Image;
        p.watermarkFile = ui.fileEdit->text().trimmed();
        p.watermarkText = ui.textEdit->toPlainText();
        p.watermarkResize = algo::ImWmResize(ui.resizeCombo->currentData().toInt());
        p.watermarkScale = ui.scaleSpin->value();
        p.watermarkFontFamily = ui.fontCombo->currentFont().family();
        const int typedSize = ui.sizeCombo->currentText().toInt();
        p.watermarkFontSize = typedSize > 0 ? typedSize : params.watermarkFontSize;
        p.watermarkTextColor = ui.textColor;
        p.watermarkBackground = ui.wmBackground;
        p.watermarkBold = ui.boldBtn->isChecked();
        p.watermarkItalic = ui.italicBtn->isChecked();
        p.watermarkUnderline = ui.underlineBtn->isChecked();
        p.watermarkWordWrap = ui.wrapCheck->isChecked();
        p.watermarkReduceFont = ui.reduceCheck->isChecked();
        p.watermarkFontScale = ui.fontScaleCheck->isChecked() ? ui.fontScaleSpin->value() : 0;
        p.watermarkShadow = ui.shadowBtn->isChecked();
        p.watermarkGlow = ui.glowBtn->isChecked();
        p.watermarkShadowColor = ui.shadowColor;
        p.watermarkGlowColor = ui.glowColor;
        p.watermarkAlpha = qBound(0, qRound(ui.alphaSpin->value() * 255.0 / 100.0), 255);
        p.watermarkPosition = algo::ImWmPosition(ui.posGroup->checkedId() < 0
                                                     ? int(algo::ImWmPosition::Center)
                                                     : ui.posGroup->checkedId());
        p.watermarkAngle = ui.angleSpin->value();
        p.watermarkOffsetX = ui.offX->value();
        p.watermarkOffsetY = ui.offY->value();
        return p;
    };
    auto previewParams = [&] {
        algo::ImProcessParams p = collectParams();
        p.watermarkEnabled = p.watermarkImageOn || p.watermarkTextOn;
        p.grayscale = p.sepia = p.invert = p.autoEnhance = p.adjustLevels = false;
        p.rotateEnabled = p.flipHorizontal = p.flipVertical = false;
        p.borderEnabled = false;
        p.roundEdges = 0;
        return p;
    };
    auto *previewTimer = new QTimer(&dlg);
    previewTimer->setSingleShot(true);
    previewTimer->setInterval(80);
    auto schedulePreview = [previewTimer] { previewTimer->start(); };
    auto updatePreview = [&, previewSrc] {
        QSize area = ui.preview->contentsRect().size();
        if (area.width() < 60 || area.height() < 60)
            area = QSize(291, 212);
        QImage base = backdropImage(ui, area.width(), area.height());
        ui.preview->setPixmap(QPixmap::fromImage(
            algo::applyEffects(base, previewParams(), previewSrc)));
    };
    QObject::connect(previewTimer, &QTimer::timeout, &dlg, updatePreview);
    QObject::connect(ui.fileEdit, &QLineEdit::textChanged, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.resizeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     &dlg, [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.scaleSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.textEdit, &QTextEdit::textChanged, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.fontCombo, &QFontComboBox::currentFontChanged, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.sizeCombo, &QComboBox::currentTextChanged, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.boldBtn, &QToolButton::toggled, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.italicBtn, &QToolButton::toggled, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.underlineBtn, &QToolButton::toggled, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.wrapCheck, &QCheckBox::toggled, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.reduceCheck, &QCheckBox::toggled, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.fontScaleCheck, &QCheckBox::toggled, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.fontScaleSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.alphaSlider, &QSlider::valueChanged, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.alphaSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.posGroup, &QButtonGroup::idClicked, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.angleSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                     &dlg, [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.offX, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.offY, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.shadowBtn, &QToolButton::toggled, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.glowBtn, &QToolButton::toggled, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.textColorBtn, &QToolButton::clicked, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.bgWhite, &QToolButton::clicked, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.bgBlack, &QToolButton::clicked, &dlg,
                     [schedulePreview] { schedulePreview(); });
    QObject::connect(ui.bgTransparent, &QToolButton::clicked, &dlg,
                     [schedulePreview] { schedulePreview(); });
    auto wireTabCheck = [&](QCheckBox *self, QCheckBox *other, int index) {
        QObject::connect(self, &QCheckBox::toggled, &dlg,
                         [&ui, self, other, index, schedulePreview](bool on) {
            if (on) {
                if (other->isChecked()) {
                    const QSignalBlocker block(other);
                    other->setChecked(false);
                }
                if (ui.tabs->currentIndex() != index)
                    ui.tabs->setCurrentIndex(index);
            }
            schedulePreview();
        });
    };
    wireTabCheck(ui.imageCheck, ui.textCheck, 0);
    wireTabCheck(ui.textCheck, ui.imageCheck, 1);
    QObject::connect(ui.alphaSlider, &QSlider::valueChanged, &dlg,
                     [&ui](int v) { ui.alphaSpin->setValue(v); });
    QObject::connect(ui.alphaSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dlg,
                     [&ui](int v) { ui.alphaSlider->setValue(v); });

    auto syncMode = [&] {
        const bool textMode = ui.tabs->currentIndex() == 1;
        ui.scaleSpin->setEnabled(!textMode && ui.resizeCombo->currentIndex() > 0);
        ui.fontScaleSpin->setEnabled(textMode && ui.fontScaleCheck->isChecked());
        schedulePreview();
    };
    syncMode();
    QObject::connect(ui.tabs, &QTabWidget::currentChanged, &dlg, [&] { syncMode(); });
    QObject::connect(ui.resizeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     &dlg, [&] { syncMode(); });
    QObject::connect(ui.fontScaleCheck, &QCheckBox::toggled, &dlg, [&] { syncMode(); });

    QObject::connect(ui.pickBtn, &QPushButton::clicked, &dlg, [&ui, &dlg] {
        const QString path = QFileDialog::getOpenFileName(
            &dlg, imTr("选择水印图片"), QString(),
            imTr("图片 (*.png *.jpg *.jpeg *.bmp *.webp)"));
        if (!path.isEmpty())
            ui.fileEdit->setText(path);
    });
    QObject::connect(ui.okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    QObject::connect(ui.cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(ui.previewBtn, &QPushButton::clicked, &dlg, [&, previewSrc] {
        QImage base = backdropImage(ui, 320, 200);
        const QImage out = algo::applyEffects(base, previewParams(), previewSrc);
        QDialog pd(&dlg);
        pd.setWindowTitle(imTr("水印预览"));
        auto *lay = new QVBoxLayout(&pd);
        auto *view = new QLabel(&pd);
        view->setPixmap(QPixmap::fromImage(out).scaled(
            640, 400, Qt::KeepAspectRatio, Qt::FastTransformation));
        lay->addWidget(view);
        pd.exec();
    });

    if (dlg.exec() != QDialog::Accepted)
        return false;
    params = collectParams();
    return true;
}

} // namespace improcess_ui
