// SeamPage 的实现分片 ② —— 右栏三张参数卡（缩放尺寸 / 标注与保护 / 输出）。
// ⚠️ 无障碍名是外部自动化唯一的定位锚点；本页各名刻意与其它页错开（「应用缩放」类
// 同名控件在隐藏页会被 UIA 一并看见，见 matting 模块的 combo 三坑）。

#include "features/seam/ui/SeamPage.h"

#include "core/io/ImageIO.h"
#include "features/edit/ui/EditCanvas.h"
#include "features/seam/SeamCarve.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/CanvasInfoBar.h"
#include "ui/widgets/ParamCard.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

using namespace seam;

// 涂刷作用层序号（= layerGroup_ 按钮 id；页面状态不落盘）。
inline constexpr int kLayerProtect = 0, kLayerRemove = 1;
// 两层涂刷掩码的叠加色：保护 = 绿（沿用 add/check 语义绿），移除 = 红（同选区叠加）。
inline QColor layerTint(int id)
{
    return id == kLayerRemove ? QColor(255, 60, 60) : QColor(0x2E, 0x9E, 0x5B);
}

// 选区工具只列画笔/矩形；id = EditCanvas::SelectTool 序号，不能插入中间。
namespace {
struct SelDef { int id; const char *glyph; const char *tip; const char *name; };
constexpr SelDef kSelDefs[] = {
    {int(EditCanvas::SelectTool::Brush), "selPen",  "涂标注区域",          "画笔"},
    {int(EditCanvas::SelectTool::Rect),  "selRect", "Shift 方形，Esc 取消", "矩形"},
};
constexpr int kSelIconPx = 22;   // 与 QSS 的 toolPick { min-height: 22px } 对齐
} // namespace

ParamCard *SeamPage::buildScaleCard()
{
    auto *card = addCard(tr("缩放尺寸"));

    auto dimRow = [&](const QString &name, const QString &sliderAcc, const QString &spinAcc,
                      QSlider **slider, QSpinBox **spin) {
        auto *row = new QWidget;
        row->setObjectName(QStringLiteral("ActionRow"));
        auto *lay = new QHBoxLayout(row);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(4);
        auto *label = new QLabel(name);
        ParamCard::hugLabel(label);
        lay->addWidget(label);

        auto *s = new QSlider(Qt::Horizontal);
        s->setRange(kPercMin, kPercMax);
        s->setValue(kPercDefault);
        s->setAccessibleName(sliderAcc);
        lay->addWidget(s, 1);

        auto *box = new QSpinBox;
        box->setRange(kPercMin, kPercMax);
        box->setValue(kPercDefault);
        box->setAccessibleName(spinAcc);
        box->setToolTip(tr("可直接输入百分比"));
        ParamCard::hugSpinBare(box);
        ui::attachUnitSuffix(box, QStringLiteral("%"));
        lay->addWidget(box);

        *slider = s;
        *spin = box;
        card->addWidget(row);
    };
    dimRow(tr("宽度"), tr("宽度百分比"), tr("宽度百分比输入"), &percW_, &percSpinW_);
    dimRow(tr("高度"), tr("高度百分比"), tr("高度百分比输入"), &percH_, &percSpinH_);

    targetHint_ = card->addHint(tr("打开图片后显示目标尺寸。"));

    binder_.bind("seamPercW", percW_);
    binder_.bind("seamPercH", percH_);
    return card;
}

ParamCard *SeamPage::buildAnnotateCard()
{
    auto *card = addCard(tr("标注与保护"));

    faceProtect_ = ParamCard::makeCheck(
        tr("人脸保护"),
        tr("检测人脸并保护脸区，避免被压缩变形"));
    faceProtect_->setChecked(false);

    textDetect_ = ParamCard::makeCheck(
        tr("文字保护"),
        tr("检测文字区域并保护，避免字形被压缩变形"));
    textDetect_->setChecked(false);
    card->addEvenRow({faceProtect_, textDetect_});
    binder_.bind("seamFaceProtect", faceProtect_);
    binder_.bind("seamTextDetect", textDetect_);

    card->addSeparator();

    // 标注作用层与清除同排；页面状态，不落盘。
    layerGroup_ = new QButtonGroup(card);
    layerGroup_->setExclusive(true);
    auto *layerRow = new QWidget;
    layerRow->setObjectName(QStringLiteral("ActionRow"));
    auto *layerLay = new QHBoxLayout(layerRow);
    layerLay->setContentsMargins(0, 0, 0, 0);
    layerLay->setSpacing(4);
    auto *layerLabel = new QLabel(tr("标注"));
    ParamCard::hugLabel(layerLabel);
    layerLay->addWidget(layerLabel);
    struct LayerDef { const char *name; const char *tip; };
    const LayerDef layerDefs[] = {
        {"保护", "涂过的区域缝裁绕开，不变形"},
        {"移除", "涂过的区域优先被缝裁吃掉"},
    };
    for (int i = 0; i < 2; ++i) {
        auto *b = new QPushButton(tr(layerDefs[i].name));
        b->setProperty("toolPick", true);
        b->setCheckable(true);
        b->setChecked(false);
        b->setToolTip(ui::tipNamed(tr(layerDefs[i].name), tr(layerDefs[i].tip)));
        b->setAccessibleName(tr(layerDefs[i].name));
        b->setCursor(Qt::PointingHandCursor);
        layerGroup_->addButton(b, i);
        layerLay->addWidget(b);
    }
    layerLay->addStretch(1);
    clearAnnotBtn_ = theme::glyphButton(QStringLiteral("remove"), tr("清除"),
                                        tr("两层标注一起清"));
    clearAnnotBtn_->setAccessibleName(tr("清除涂刷"));
    layerLay->addWidget(clearAnnotBtn_);
    card->addWidget(layerRow);

    // 选区工具：id = EditCanvas::SelectTool 序号，canvas_->setSelectTool 直用。
    auto *toolRow = new QWidget;
    toolRow->setObjectName(QStringLiteral("ActionRow"));
    auto *toolLay = new QHBoxLayout(toolRow);
    toolLay->setContentsMargins(0, 0, 0, 0);
    toolLay->setSpacing(4);
    auto *toolLabel = new QLabel(tr("工具"));
    ParamCard::hugLabel(toolLabel);
    toolLay->addWidget(toolLabel);
    selectGroup_ = new QButtonGroup(card);
    selectGroup_->setExclusive(true);
    for (const SelDef &d : kSelDefs) {
        auto *b = new QPushButton;
        b->setProperty("toolPick", true);
        b->setCheckable(true);
        b->setChecked(d.id == int(EditCanvas::SelectTool::Rect));
        b->setIcon(theme::icon(QString::fromLatin1(d.glyph), kSelIconPx));
        b->setIconSize(QSize(kSelIconPx, kSelIconPx));
        b->setToolTip(ui::tipNamed(tr(d.name), tr(d.tip)));
        b->setAccessibleName(tr(d.name));
        b->setCursor(Qt::PointingHandCursor);
        selectGroup_->addButton(b, d.id);
        toolLay->addWidget(b);
    }
    toolLay->addStretch(1);
    card->addWidget(toolRow);

    // 「画笔大小」行（界面值 = 屏幕直径；消费处按画布 zoom 换算成图像半径）。
    brushRow_ = new QWidget;
    brushRow_->setObjectName(QStringLiteral("ActionRow"));
    auto *brushLay = new QHBoxLayout(brushRow_);
    brushLay->setContentsMargins(0, 0, 0, 0);
    brushLay->setSpacing(4);
    brushLay->addWidget(new QLabel(tr("画笔大小")));
    const ParamSliderRow brushSlider = card->appendSlider(brushLay, 2, 100, 50, {});
    brushSize_ = brushSlider.slider;
    brushSize_->setAccessibleName(tr("标注画笔大小"));
    brushSize_->setToolTip(tr("屏幕直径（像素）"));
    card->addWidget(brushRow_);
    binder_.bind("seamBrushSize", brushSize_);

    card->addHint(tr("绿=保护，红=优先移除；不涂也能缩放。"));

    return card;
}

ParamCard *SeamPage::buildOptionCard()
{
    auto *card = addCard(tr("处理选项"));

    fastMode_ = ParamCard::makeCheck(
        tr("快速模式（近似）"),
        tr("按梯度重要性分配宽度，全分辨率重采样，大图秒级完成；"
           "不是逐条缝求解，效果比精确档粗糙。"));
    fastMode_->setAccessibleName(tr("快速模式"));
    card->addWidget(fastMode_);
    binder_.bind("seamFastMode", fastMode_);

    sequentialMode_ = ParamCard::makeCheck(
        tr("先缩高度"),
        tr("宽高同时变化时先按高度那一轴求解（默认先按宽度）；"
           "轴向顺序会改变内容分配的结果。"));
    sequentialMode_->setAccessibleName(tr("先缩高度"));
    card->addWidget(sequentialMode_);
    binder_.bind("seamSequential", sequentialMode_);
    return card;
}
