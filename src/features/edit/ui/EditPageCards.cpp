// EditPage 的实现分片 ② —— 控制区的 5 张工具卡片（只摆控件 + 默认值，行为在别的分片）。
// ⚠️ 无障碍名（setAccessibleName）是外部自动化唯一的定位手段，改文字/改名会直接打断自动化。

#include "features/edit/ui/EditPageInternal.h"


using namespace editpage;

ParamCard *EditPage::makeCropCard()
{
    auto *card = new ParamCard(tr("裁剪"));

    cropRatio_ = new QComboBox;
    for (int i = 0; i < kCropRatioCount; ++i)
        cropRatio_->addItem(tr(kCropRatios[i].text));
    cropRatio_->setCurrentIndex(1);
    cropRatio_->setToolTip(tr("选定比例后到画布拖动裁剪框"));
    cropRatio_->setAccessibleName(tr("裁剪比例"));
    ParamCard::hugContents(cropRatio_);
    card->addRow(tr("比例"), cropRatio_);

    cropW_ = ParamCard::makeSpin(1, 20000, 100, tr("裁剪后的宽度（像素），改这里会带动高度"));
    cropH_ = ParamCard::makeSpin(1, 20000, 100, tr("裁剪后的高度（像素）"));
    cropW_->setAccessibleName(tr("新宽度"));
    cropH_->setAccessibleName(tr("新高度"));
    cropW_->setKeyboardTracking(false);
    cropH_->setKeyboardTracking(false);
    card->addPairRow(tr("新宽度"), cropW_, tr("新高度"), cropH_);

    card->addSeparator();

    cropApply_ = Theme::accentButton(QStringLiteral("crop"), tr("裁剪所选"),
                                     tr("按画布上的裁剪框裁掉其余部分"));
    cropApply_->setAccessibleName(tr("裁剪所选"));
    cropReset_ = Theme::glyphButton(QStringLiteral("refresh"), tr("重置"),
                                    tr("把裁剪框恢复到整张图"));
    cropReset_->setAccessibleName(tr("重置"));
    cropInvert_ = Theme::glyphButton(QStringLiteral("invert"), tr("反转比例"),
                                     tr("在横版与竖版之间切换当前比例"));
    cropInvert_->setAccessibleName(tr("反转比例"));
    connect(cropApply_, &QPushButton::clicked, this, &EditPage::onCropApply);
    connect(cropReset_, &QPushButton::clicked, this, &EditPage::onCropReset);
    connect(cropInvert_, &QPushButton::clicked, this, [this] {
        const QRectF r = canvas_->cropRect();
        if (r.isNull() || r.height() < 1)
            return;
        const double ratio = r.width() / r.height();
        if (ratio < 1e-6)
            return;
        const double want = 1.0 / ratio;
        int best = 0;
        double bestDiff = 1e9;
        for (int i = 0; i < kCropRatioCount; ++i) {
            const double v = kCropRatios[i].value;
            if (v <= 0)
                continue;
            const double d = qAbs(v - want);
            if (d < bestDiff) { bestDiff = d; best = i; }
        }
        if (best > 0 && best != cropRatio_->currentIndex()) {
            cropRatio_->setCurrentIndex(best);
        } else {
            QRectF flip = r;
            const double cx = r.center().x(), cy = r.center().y();
            flip.setWidth(r.height());
            flip.setHeight(r.width());
            flip.moveCenter(QPointF(cx, cy));
            canvas_->setCropRect(flip);
        }
    });
    card->addEvenRow({cropApply_});
    card->addEvenRow({cropReset_, cropInvert_});

    return card;
}
ParamCard *EditPage::makeRemoveCard()
{
    auto *card = new ParamCard(tr("抹除"));

    // ⚠️ 按钮文字一个都不动（自动化脚本按无障碍名定位）。
    card->addWidget(new QLabel(tr("去除模式")));
    removeGroup_ = new QButtonGroup(card);
    removeGroup_->setExclusive(true);
    // ⚠️ 裸 QWidget 必须挂 #ActionRow（QSS transparent），否则按钮缝里露出全局窗口灰底。
    auto *modeGrid = new QWidget;
    modeGrid->setObjectName(QStringLiteral("ActionRow"));
    auto *modeGridLay = new QGridLayout(modeGrid);
    modeGridLay->setContentsMargins(0, 0, 0, 0);
    modeGridLay->setHorizontalSpacing(4);
    modeGridLay->setVerticalSpacing(4);
    for (int i = 0; i < kRemoveModes; ++i) {
        const RemoveModeDef &d = kRemoveModeDefs[i];
        auto *b = new QPushButton(tr(d.name));
        b->setProperty("toolPick", true);
        b->setCheckable(true);
        b->setChecked(int(d.mode) == kDefaultRemoveMode);
        b->setToolTip(tr(d.tip));
        b->setAccessibleName(tr(d.name));
        b->setCursor(Qt::PointingHandCursor);
        removeGroup_->addButton(b, int(d.mode));   // id = 枚举值（不靠行序下标）
        modeGridLay->addWidget(b, i / 2, i % 2);
    }
    card->addWidget(modeGrid);

    // ⚠️ 会落盘（键 autoRemove）：用户勾过之后下次启动保持勾着，别按「每次启动都不勾」改回去。
    // ⚠️ 智能笔勾上后点一下就立刻抹掉，想用正/负点微调必须先取消勾选（tooltip 写清楚了）。
    autoRemove_ = ParamCard::makeCheck(
        tr("选择完成后自动去除水印"),
        tr("选区确定即自动移除；智能笔微调需先取消勾选"));
    // ⚠️ 不设 setAccessibleName()：无障碍名取可见文字，自动化按屏幕上那行字定位。
    autoRemove_->setChecked(false);
    connect(autoRemove_, &QCheckBox::toggled, this, [this](bool) { refreshRemoveEnabled(); });
    card->addWidget(autoRemove_);

    card->addSeparator();

    // ⚠️ 裸 QWidget 必须挂 #ActionRow（QSS transparent），否则白卡片上刷出一条窗口灰横带。
    auto *toolRow = new QWidget;
    toolRow->setObjectName(QStringLiteral("ActionRow"));
    auto *toolLay = new QHBoxLayout(toolRow);
    toolLay->setContentsMargins(0, 0, 0, 0);
    toolLay->setSpacing(4);

    // 「橡皮」靠右 + 竖分隔线（它与其余五个是两类操作）。⚠️ 布局随便调，按钮 id 一个不能动 ——
    // id 既是 config/edit.ini 里 selectTool 的契约，也是 EditCanvas::SelectTool 的序号。

    struct SelDef { const char *glyph; const char *tip; const char *name; };
    // ⚠️ 不要复用 brush/eraser/square 字形（另有用途），也别按名字猜形状（字形见 Theme）。
    //    无障碍名（画笔/橡皮/矩形/多边形/套索）一律不变 —— 自动化脚本按它定位。
    const SelDef selDefs[] = {
        {"selPen",     QT_TRANSLATE_NOOP("EditPage", "涂抹选出要抹掉的地方"),       QT_TRANSLATE_NOOP("EditPage", "画笔")},
        {"selEraser",  QT_TRANSLATE_NOOP("EditPage", "从选区里擦掉画错的部分"),     QT_TRANSLATE_NOOP("EditPage", "橡皮")},
        {"selRect",    QT_TRANSLATE_NOOP("EditPage", "拉一个矩形选区"),             QT_TRANSLATE_NOOP("EditPage", "矩形")},
        {"selPolygon", QT_TRANSLATE_NOOP("EditPage", "逐点点击画多边形，双击闭合"), QT_TRANSLATE_NOOP("EditPage", "多边形")},
        {"selLasso",   QT_TRANSLATE_NOOP("EditPage", "按住拖出自由选区"),           QT_TRANSLATE_NOOP("EditPage", "套索")},
        // ⚠️ 无障碍名「智能笔」是自动化定位的锚点，别改。
        {"selSmartPen", QT_TRANSLATE_NOOP("EditPage", "在主体上点一下自动圈出选区；右键点要去掉的地方"), QT_TRANSLATE_NOOP("EditPage", "智能笔")},
    };
    // 22px：与 QSS 的 toolPick { min-height: 22px } 对齐，按钮高度不用另调。
    constexpr int kSelectIconPx = 22;
    selectGroup_ = new QButtonGroup(card);
    selectGroup_->setExclusive(true);
    QPushButton *eraseBtn = nullptr;
    for (int i = 0; i < kSelectBrush + int(sizeof(selDefs) / sizeof(selDefs[0])); ++i) {
        const SelDef &d = selDefs[i];
        auto *b = new QPushButton;
        b->setProperty("toolPick", true);
        b->setCheckable(true);
        // ⚠️ 出厂默认 = 矩形。这一句就是 config/edit.ini 里 selectTool 出厂值的来源
        b->setChecked(i == kSelectRect);
        b->setIcon(Theme::icon(QString::fromLatin1(d.glyph), kSelectIconPx));
        b->setIconSize(QSize(kSelectIconPx, kSelectIconPx));
        b->setToolTip(tr(d.tip));
        b->setAccessibleName(tr(d.name));
        b->setCursor(Qt::PointingHandCursor);
        selectGroup_->addButton(b, i);
        if (i == kSelectEraser)
            eraseBtn = b;
        else
            toolLay->addWidget(b);
    }
    // 余量对半分给竖线两侧，竖线才居中。⚠️ 竖线必须挂 #ToolSep：裸 QWidget 会命中
    //    全局背景规则，在白卡片上刷出一小段灰条（同 toolRow 的坑）。
    toolLay->addStretch(1);
    auto *toolSep = new QWidget;
    toolSep->setObjectName(QStringLiteral("ToolSep"));
    toolSep->setFixedWidth(1);
    toolSep->setFixedHeight(20);   // 比按钮（22）略矮；竖向靠 AlignVCenter 居中，别顶满行高
    toolLay->addWidget(toolSep, 0, Qt::AlignVCenter);
    toolLay->addStretch(1);
    toolLay->addWidget(eraseBtn);
    card->addWidget(new QLabel(tr("选区工具")));
    card->addWidget(toolRow);

    // ⚠️ 界面值是**直径**，画布要的是半径（消费处 /2，见 wireSignals）。
    // ⚠️ 整行包在容器里整体 setVisible（只藏滑块会留一条空白）；挂 #ActionRow 同 toolRow。
    auto *brushRow = new QWidget;
    brushRow->setObjectName(QStringLiteral("ActionRow"));
    auto *brushLay = new QHBoxLayout(brushRow);
    brushLay->setContentsMargins(0, 0, 0, 0);
    brushLay->setSpacing(4);
    brushLay->addWidget(new QLabel(tr("画笔大小")));
    // onChange 传空：真正的 connect 一律放在 wireSignals()（本页惯例）。
    const ParamSliderRow brushSlider = card->appendSlider(brushLay, kBrushMin, kBrushMax,
                                                          kBrushDefault, {});
    brushSize_ = brushSlider.slider;
    // 无障碍名保持「画笔大小」不变 —— 外部自动化按它定位滑杆。
    brushSize_->setAccessibleName(tr("画笔大小"));
    brushSize_->setToolTip(tr("画笔 / 橡皮的直径（图像像素）"));
    brushSizeRow_ = brushRow;
    card->addWidget(brushRow);

    // ⚠️ 同 toolRow：裸 QWidget 必须挂 #ActionRow，否则又是灰横带。
    auto *maskClearRow = new QWidget;
    maskClearRow->setObjectName(QStringLiteral("ActionRow"));
    auto *maskClearLay = new QHBoxLayout(maskClearRow);
    maskClearLay->setContentsMargins(0, 0, 0, 0);
    maskClearLay->setSpacing(6);
    // ⚠️ 图标用 remove（垃圾桶）而不是 clear（扫帚）：扫帚在 15px 下像一只手掌。
    // ⚠️ 无障碍名「清除选区」保持不变（自动化脚本按它定位）。
    maskClear_ = Theme::glyphButton(QStringLiteral("remove"), tr("清除选区"),
                                    tr("把当前选区整个清掉，重新画"));
    maskClear_->setAccessibleName(tr("清除选区"));
    maskClearLay->addWidget(maskClear_);

    removeDilate_ = ParamCard::makeSpin(0, 64, 0, tr("选区向外扩若干像素，可去掉边缘光圈"));
    removeDilate_->setAccessibleName(tr("外扩像素"));
    removeDilate_->setSuffix(QStringLiteral(" px"));
    ParamCard::hugSpin(removeDilate_);
    maskClearLay->addWidget(new QLabel(tr("外扩")));
    maskClearLay->addWidget(removeDilate_);
    maskClearLay->addStretch(1);
    card->addWidget(maskClearRow);

    removeInfo_ = card->addHint(tr("先选出要抹掉的地方，再点「移除」。"));

    card->addSeparator();

    removeRun_ = Theme::accentButton(QStringLiteral("magic"), tr("移除"),
                                     tr("把选区内的内容用选定的方式填补回来"));
    removeRun_->setAccessibleName(tr("移除"));
    connect(removeRun_, &QPushButton::clicked, this, &EditPage::onRemoveRun);
    card->addWidget(removeRun_);

    return card;
}
ParamCard *EditPage::makeDrawCard()
{
    auto *card = new ParamCard(tr("绘制"));

    card->addWidget(new QLabel(tr("形状")));
    struct ShapeDef { const char *glyph; const char *name; const char *tip; };
    const ShapeDef defs[] = {
        {"line",      QT_TRANSLATE_NOOP("EditPage", "直线"), QT_TRANSLATE_NOOP("EditPage", "拖一条直线")},
        {"squiggle",  QT_TRANSLATE_NOOP("EditPage", "曲线"), QT_TRANSLATE_NOOP("EditPage", "按住自由画线")},
        {"square",    QT_TRANSLATE_NOOP("EditPage", "矩形"), QT_TRANSLATE_NOOP("EditPage", "拖一个空心矩形")},
        {"circle",    QT_TRANSLATE_NOOP("EditPage", "椭圆"), QT_TRANSLATE_NOOP("EditPage", "拖一个空心椭圆")},
        {"arrowRight",QT_TRANSLATE_NOOP("EditPage", "箭头"), QT_TRANSLATE_NOOP("EditPage", "拖一个带箭头的指示线")},
    };
    constexpr int defCount = int(sizeof(defs) / sizeof(defs[0]));

    drawGroup_ = new QButtonGroup(card);
    drawGroup_->setExclusive(true);
    // ⚠️ 裸 QWidget 挂 #ActionRow（同抹除页的 2×2 模式格）
    auto *grid = new QWidget;
    grid->setObjectName(QStringLiteral("ActionRow"));
    auto *gridLay = new QGridLayout(grid);
    gridLay->setContentsMargins(0, 0, 0, 0);
    gridLay->setHorizontalSpacing(4);
    gridLay->setVerticalSpacing(4);
    for (int i = 0; i < defCount; ++i) {
        auto *b = new QPushButton(tr(defs[i].name));
        b->setProperty("toolPick", true);
        b->setCheckable(true);
        b->setChecked(i == kDrawLine);
        b->setIcon(Theme::icon(QString::fromLatin1(defs[i].glyph), 15));
        b->setIconSize(QSize(15, 15));
        b->setToolTip(tr(defs[i].tip));
        b->setAccessibleName(tr(defs[i].name));
        b->setCursor(Qt::PointingHandCursor);
        drawGroup_->addButton(b, i);
        gridLay->addWidget(b, i / 2, i % 2);
    }
    card->addWidget(grid);

    drawColor_ = new QComboBox;
    for (int i = 0; i < kPresetColorCount; ++i)
        drawColor_->addItem(tr(kPresetColors[i].text));
    drawColor_->addItem(tr("自定义…"));
    drawColor_->setCurrentIndex(0);
    drawColor_->setAccessibleName(tr("线条颜色"));
    ParamCard::hugContents(drawColor_);

    drawColorSwatch_ = new QPushButton;
    drawColorSwatch_->setObjectName(QStringLiteral("EditColorSwatch"));
    drawColorSwatch_->setFixedSize(28, 24);
    drawColorSwatch_->setToolTip(tr("当前线条颜色，点击可自选"));
    drawColorSwatch_->setAccessibleName(tr("颜色色块"));
    drawColorSwatch_->setCursor(Qt::PointingHandCursor);
    drawColorSwatch_->setStyleSheet(QStringLiteral("background:%1;")
                                        .arg(QString::fromLatin1(kPresetColors[0].hex)));

    // ⚠️ 裸 QWidget 挂 #ActionRow：行尾有 addStretch，不标透明底就刷出一条灰带（同抹除页）。
    auto *colorRow = new QWidget;
    colorRow->setObjectName(QStringLiteral("ActionRow"));
    auto *colorLay = new QHBoxLayout(colorRow);
    colorLay->setContentsMargins(0, 0, 0, 0);
    colorLay->setSpacing(6);
    colorLay->addWidget(new QLabel(tr("颜色")));
    colorLay->addWidget(drawColor_);
    colorLay->addWidget(drawColorSwatch_);
    colorLay->addStretch(1);
    card->addWidget(colorRow);

    drawWidth_ = ParamCard::makeSpin(1, 80, 6, tr("线条粗细（图像像素）"));
    drawWidth_->setAccessibleName(tr("线条粗细"));
    drawWidth_->setSuffix(QStringLiteral(" px"));
    ParamCard::hugSpin(drawWidth_);
    card->addRow(tr("粗细"), drawWidth_);

    drawInfo_ = card->addHint(tr("在画布上拖出形状；画完的一笔立即落到图上，"
                                 "Ctrl+Z 可撤回一笔。"));

    return card;
}
ParamCard *EditPage::makeFilterCard()
{
    auto *card = new ParamCard(tr("滤镜"));

    filterCombo_ = new QComboBox;
    // 算法层给的是原文（原名就是中文，见 Filters.cpp 的 QT_TRANSLATE_NOOP 登记），
    // 界面层按上下文再翻一次：tr() 传变量时扫描器看不见，所以套一层 QCoreApplication。
    for (const algo::FilterInfo &f : algo::filters())
        filterCombo_->addItem(QCoreApplication::translate("EditPage", f.name.toUtf8().constData()),
                              f.id);
    filterCombo_->setCurrentIndex(0);
    filterCombo_->setAccessibleName(tr("滤镜"));
    filterCombo_->setToolTip(tr("选中即预览，点「应用滤镜」才生效"));
    ParamCard::hugContents(filterCombo_);
    card->addRow(tr("滤镜"), filterCombo_);

    // onChange 传空：真正的 connect 一律放在 wireSignals()（本页惯例）——
    ParamSliderRow row = card->addSlider(tr("强度"), 0, 100, 100, {});
    filterIntensity_ = row.slider;
    filterIntensityLabel_ = row.valueLabel;
    filterIntensity_->setAccessibleName(tr("滤镜强度"));

    autoEnhance_ = ParamCard::makeCheck(tr("自动优化"),
                                        tr("自动色阶 + 轻微提饱和 + 轻微锐化，一步完成"));
    autoEnhance_->setAccessibleName(tr("自动优化"));
    card->addWidget(autoEnhance_);

    card->addSeparator();

    filterApply_ = Theme::accentButton(QStringLiteral("check"), tr("应用滤镜"),
                                       tr("把当前预览的滤镜效果写进图片"));
    filterApply_->setAccessibleName(tr("应用滤镜"));
    connect(filterApply_, &QPushButton::clicked, this, &EditPage::onFilterApply);
    card->addWidget(filterApply_);

    return card;
}
ParamCard *EditPage::makeTextCard()
{
    auto *card = new ParamCard(tr("文字"));

    textInput_ = new QLineEdit;
    textInput_->setPlaceholderText(tr("输入要添加的文字…"));
    textInput_->setAccessibleName(tr("文字内容"));
    textInput_->setToolTip(tr("在原图上按住拖一个矩形，文字会填进这个矩形"));
    card->addWidget(new QLabel(tr("内容")));
    card->addWidget(textInput_);

    textFont_ = new QComboBox;
    // ⚠️ 每项带 userData（= 字体族名本身）：参数落盘存**名字**而不是序号，
    for (const QString &f : availableFonts())
        textFont_->addItem(f, f);
    textFont_->setAccessibleName(tr("字体"));
    ParamCard::hugContents(textFont_);
    card->addRow(tr("字体"), textFont_);

    textSize_ = ParamCard::makeSpin(8, 400, 48, tr("字号（像素）"));
    textSize_->setAccessibleName(tr("字号"));
    textSize_->setSuffix(QStringLiteral(" px"));
    ParamCard::hugSpin(textSize_);
    card->addRow(tr("字号"), textSize_);

    textColor_ = new QComboBox;
    for (int i = 0; i < kPresetColorCount; ++i)
        textColor_->addItem(tr(kPresetColors[i].text));
    textColor_->addItem(tr("自定义…"));
    textColor_->setCurrentIndex(kPresetColorCount - 2);
    textColor_->setAccessibleName(tr("文字颜色"));
    ParamCard::hugContents(textColor_);

    textColorSwatch_ = new QPushButton;
    textColorSwatch_->setObjectName(QStringLiteral("EditColorSwatch"));
    textColorSwatch_->setFixedSize(28, 24);
    textColorSwatch_->setToolTip(tr("当前文字颜色，点击可自选"));
    textColorSwatch_->setAccessibleName(tr("文字色块"));
    textColorSwatch_->setCursor(Qt::PointingHandCursor);
    textColorSwatch_->setStyleSheet(QStringLiteral("background:%1;")
                                        .arg(QString::fromLatin1(kPresetColors[kPresetColorCount - 2].hex)));

    // ⚠️ 裸 QWidget 挂 `#ActionRow`（同绘制页的颜色行）
    auto *colorRow = new QWidget;
    colorRow->setObjectName(QStringLiteral("ActionRow"));
    auto *colorLay = new QHBoxLayout(colorRow);
    colorLay->setContentsMargins(0, 0, 0, 0);
    colorLay->setSpacing(6);
    colorLay->addWidget(new QLabel(tr("颜色")));
    colorLay->addWidget(textColor_);
    colorLay->addWidget(textColorSwatch_);
    colorLay->addStretch(1);
    card->addWidget(colorRow);

    textShadow_ = ParamCard::makeCheck(tr("加阴影"),
                                       tr("文字背后画一层半透明黑影，浅色底上也能看清"));
    textShadow_->setAccessibleName(tr("加阴影"));
    card->addWidget(textShadow_);

    textInfo_ = card->addHint(tr("在上面填好内容与样式，再到画布上拖一个矩形。"));

    card->addSeparator();

    textApply_ = Theme::accentButton(QStringLiteral("text"), tr("添加文字"),
                                     tr("当前还没有在画布上框定位置"));
    textApply_->setAccessibleName(tr("添加文字"));
    textApply_->setEnabled(false);
    card->addWidget(textApply_);

    return card;
}
