// EditPage 的实现分片 ④ —— 参数持久化（config/edit.ini）。口径与 WorkbenchPage 子页一致：
// 连续改动走 300ms 防抖（kParamSaveMs），离散动作立即存。

#include "features/edit/ui/EditPageInternal.h"

#include "ui/WorkbenchPage.h"   // kParamSaveMs —— 全项目统一的落盘防抖间隔

#include <QSignalBlocker>

using namespace editpage;

// 键表 —— 这张表就是 config/edit.ini 的契约；加参数 = 加一行 bind/bindValue 并接上落盘信号
void EditPage::bindParams()
{
    drawColorValue_ = QColor(QString::fromLatin1(kPresetColors[0].hex));
    textColorValue_ = QColor(QString::fromLatin1(kPresetColors[kPresetColorCount - 2].hex));

    // 换序要当契约变更处理。
    binder_.bind("cropRatio", cropRatio_);

    // ⚠️ 写入一律 clamp：ini 被手改成越界值时不能把 checkedId 变成 -1（界面会一个都不亮）。
    binder_.bindValue(
        "removeMode", [this] { return removeGroup_->checkedId(); },
        [this](const QVariant &v) {
            const int id = qBound(0, v.toInt(), kRemoveModes - 1);
            if (auto *b = removeGroup_->button(id))
                b->setChecked(true);
        });
    binder_.bind("autoRemove", autoRemove_);
    // 选区工具**不恢复上次选择**：每次启动固定从「矩形选区」开始（用户定稿）。
    // 写入仍保留 —— editgate C-2 的盘面回读契约覆盖这个键；只是载入时不采用 ini 值。
    binder_.bindValue(
        "selectTool", [this] { return selectGroup_->checkedId(); },
        [this](const QVariant &v) {
            Q_UNUSED(v);
            if (auto *b = selectGroup_->button(kSelectRect))
                b->setChecked(true);
        });
    binder_.bind("brushSize", brushSize_);
    binder_.bind("removeDilate", removeDilate_);
    binder_.bind("auxHole", auxHole_);   // 修补时添加辅助选区（AI 四档共用，出厂勾选）

    binder_.bindValue(
        "drawShape", [this] { return drawGroup_->checkedId(); },
        [this](const QVariant &v) {
            const int id = qBound(kDrawLine, v.toInt(), kDrawArrow);
            if (auto *b = drawGroup_->button(id))
                b->setChecked(true);
        });
    // 颜色存 #AARRGGBB 字符串（QColor::HexArgb）：预设色与自定义色都落这一个键，
    // 载入时按「与哪个预设完全相等」决定下拉停在哪一项，否则停在「自定义…」。
    binder_.bindValue(
        "drawColor", [this] { return drawColorValue_.name(QColor::HexArgb); },
        [this](const QVariant &v) {
            const QColor c(v.toString());
            if (!c.isValid())
                return;
            drawColorValue_ = c;
            syncDrawColorUi(true);
        });
    binder_.bind("drawWidth", drawWidth_);

    // 滤镜下拉每项带 userData（滤镜 id）⇒ binder 存 id 而不是序号，滤镜表增删不会读串。
    binder_.bind("filter", filterCombo_);
    binder_.bind("filterIntensity", filterIntensity_);
    binder_.bind("autoEnhance", autoEnhance_);

    // 换一台机器装的字体不一样时，序号会指到别的字体上，名字不会。
    binder_.bind("textFont", textFont_);
    binder_.bind("textSize", textSize_);
    binder_.bindValue(
        "textColor", [this] { return textColorValue_.name(QColor::HexArgb); },
        [this](const QVariant &v) {
            const QColor c(v.toString());
            if (!c.isValid())
                return;
            textColorValue_ = c;
            syncTextColorUi(true);
        });
    binder_.bind("textShadow", textShadow_);
}


void EditPage::setupParamSaving()
{
    if (saveTimer_)
        return;
    saveTimer_ = new QTimer(this);
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(WorkbenchPage::kParamSaveMs);
    connect(saveTimer_, &QTimer::timeout, this, &EditPage::saveSettings);
}

void EditPage::touchParams()
{
    // 载入设置期间不动防抖：loadSettings() 会触发一堆 valueChanged。
    if (binder_.isLoading() || !saveTimer_)
        return;
    saveTimer_->start();
}

bool EditPage::takeParamSavePending()
{
    if (!saveTimer_)
        return false;
    const bool was = saveTimer_->isActive();
    saveTimer_->stop();
    return was;
}

void EditPage::saveSettings()
{
    if (binder_.isLoading())
        return;
    binder_.save();
    ++saveCount_;     // 门禁 B 段靠它判「离散型控件是不是也真的写了盘」
}

void EditPage::loadSettings()
{
    binder_.captureDefaults();
    binder_.apply(binder_.load());    // 读 ini（缺键回退出厂默认）并回写控件

    canvas_->setBrushRadius(qMax(1, brushSize_->value() / 2));
    canvas_->setDrawWidth(drawWidth_->value());
    syncDrawColorUi(false);
    syncTextColorUi(false);
    filterIntensityLabel_->setText(QStringLiteral("%1%").arg(filterIntensity_->value()));
}


int EditPage::presetColorIndex(const QColor &c) const
{
    for (int i = 0; i < kPresetColorCount; ++i)
        if (QColor(QString::fromLatin1(kPresetColors[i].hex)) == c)
            return i;
    return -1;
}

void EditPage::syncDrawColorUi(bool syncCombo)
{
    canvas_->setDrawColor(drawColorValue_);
    drawColorSwatch_->setStyleSheet(QStringLiteral("background:%1;").arg(drawColorValue_.name()));
    if (!syncCombo)
        return;
    // ⚠️ 必须挡住信号：不挡的话「切到自定义…」会再弹一次选色对话框（idx == kPresetColorCount
    const int preset = presetColorIndex(drawColorValue_);
    const int idx = preset >= 0 ? preset : kPresetColorCount;
    if (drawColor_->currentIndex() == idx)
        return;
    const QSignalBlocker block(drawColor_);
    drawColor_->setCurrentIndex(idx);
}

void EditPage::syncTextColorUi(bool syncCombo)
{
    textColorSwatch_->setStyleSheet(QStringLiteral("background:%1;").arg(textColorValue_.name()));
    if (!syncCombo)
        return;
    const int preset = presetColorIndex(textColorValue_);
    const int idx = preset >= 0 ? preset : kPresetColorCount;
    if (textColor_->currentIndex() == idx)
        return;
    const QSignalBlocker block(textColor_);
    textColor_->setCurrentIndex(idx);
}
