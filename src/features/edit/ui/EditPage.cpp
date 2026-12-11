
#include "features/edit/ui/EditPageInternal.h"


using namespace editpage;


EditPage::EditPage(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("EditPage"));
    setAcceptDrops(true);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(buildToolBar());

    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(buildCanvasArea(), 1);
    body->addWidget(buildControlArea());
    root->addLayout(body, 1);

    buildControlPages();
    // bindParams 登记「键 ↔ 控件」表（末尾的落盘接线要遍历它），setupParamSaving 建 300ms 防抖。
    // ⚠️ 必须在 wireSignals() 之前、setTool() 之前：顺序反了会用出厂值覆盖掉用户的设置。
    bindParams();
    setupParamSaving();
    wireSignals();
    loadSettings();

    setTool(Tool::Crop);
    refreshHistoryState();
    refreshControlTitle();

    // 全局过滤器：只为「按住空格临时平移」。
    // ⚠️ 必须装在 qApp 上（空格会被有焦点的按钮吃掉当「按下」），且只处理本页子控件的事件。
    qApp->installEventFilter(this);
}
EditPage::~EditPage()
{
    // ⚠️ 必须摘掉：过滤器挂在 qApp 上，页面被销毁后它还会继续被调用 → 野指针。
    if (qApp)
        qApp->removeEventFilter(this);
}
QWidget *EditPage::buildToolBar()
{
    toolBar_ = new QWidget;
    toolBar_->setObjectName(QStringLiteral("EditToolBar"));

    auto *row = new QHBoxLayout(toolBar_);
    row->setContentsMargins(10, 8, 10, 8);
    row->setSpacing(6);

    // ⚠️ 顺序 = Tool 枚举顺序 = controlStack_ 的页号 = refreshControlTitle() 里 defs[] 的下标。
    // ⚠️ 文字、顺序、无障碍名、Tool 枚举值都不能动 —— 自动化脚本按无障碍名定位。
    struct TabDef { Tool tool; const char *glyph; const char *text; };
    const TabDef tabs[] = {
        {Tool::Crop,   "tabCrop",   "裁剪"},
        {Tool::Remove, "tabRemove", "抹除"},
        {Tool::Draw,   "tabDraw",   "绘制"},
        {Tool::Filter, "tabFilter", "滤镜"},
        {Tool::Text,   "tabText",   "文字"},
    };

    toolGroup_ = new QButtonGroup(toolBar_);
    toolGroup_->setExclusive(true);

    bool first = true;
    for (const TabDef &def : tabs) {
        auto *btn = new QPushButton(tr(def.text));
        btn->setCheckable(true);
        btn->setChecked(first);
        first = false;
        btn->setProperty("toolTab", true);
        btn->setIconSize(QSize(20, 20));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QString());   // 外观交给 QSS（toolTab）
        btn->setAccessibleName(tr(def.text));
        const QString glyph = QString::fromLatin1(def.glyph);
        // 彩色图标（语义色表见 Theme autoIconColor）；选中态不换色，toolTab 的勾选高亮足够表意
        btn->setIcon(theme::icon(glyph, 20));

        toolGroup_->addButton(btn, int(def.tool));
        row->addWidget(btn);
    }
    row->addStretch(1);

    // 「清除图片」：保存按钮左邻的次级操作 —— 清空编辑区（关闭当前图、丢弃全部编辑），行为见 onClearClicked。
    // ⚠️ barAction 必须赶在第一次 polish 之前（构造期）设好；外观走 QSS 的非 accent barAction（同套几何）。
    clearImage_ = new QPushButton(tr("清除图片"), toolBar_);
    clearImage_->setObjectName(QStringLiteral("ClearImageBtn"));
    clearImage_->setIcon(theme::iconDual(QStringLiteral("close"), 15,
                                         QColor(theme::kDanger), QColor(theme::kTextMuted)));
    clearImage_->setCursor(Qt::PointingHandCursor);
    clearImage_->setAccessibleName(tr("清除图片"));
    clearImage_->setToolTip(tr("关闭并丢弃全部编辑"));
    clearImage_->setProperty("barAction", true);
    connect(clearImage_, &QPushButton::clicked, this, &EditPage::onClearClicked);
    row->addWidget(clearImage_);

    // ⚠️ 不放进 controlStack_；setProperty("barAction") 必须赶在第一次 polish 之前（构造期）设好。
    saveImage_ = theme::accentButton(QStringLiteral("save"), tr("保存图片"),
                                     tr("到源图目录另存"));
    // 透明底之下 accentButton 的「白图标」看不见 ⇒ 换成强调蓝图标（iconDual 口径）。
    saveImage_->setIcon(theme::iconDual(QStringLiteral("save"), 15, QColor(),
                                        QColor(theme::kTextMuted)));
    saveImage_->setAccessibleName(tr("保存图片"));
    saveImage_->setProperty("barAction", true);
    connect(saveImage_, &QPushButton::clicked, this, &EditPage::onSaveClicked);
    row->addWidget(saveImage_);

    // ⚠️ 标签栏右端不放「打开图片」按钮；换图入口 = 空态点画布 / 直接拖图进窗口。
    toolGroup_->setExclusive(true);
    connect(toolGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        setTool(Tool(id));
    });
    return toolBar_;
}
QWidget *EditPage::buildCanvasArea()
{
    auto *area = new QWidget;
    auto *box = new QVBoxLayout(area);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(0);

    auto *mini = new QWidget;
    mini->setObjectName(QStringLiteral("EditMiniBar"));
    // 高度显式钉死，右栏参数区的标题行用同一个常量（见 EditPageInternal.h 的 kMiniBarHeight）。
    mini->setFixedHeight(kMiniBarHeight);
    auto *miniRow = new QHBoxLayout(mini);
    // ⚠️ 条高 = 按钮 27 + margin 5+5 = kMiniBarHeight；改尺寸时与 QSS 的 miniTool(27×27) 一起算。
    miniRow->setContentsMargins(8, 5, 8, 5);
    miniRow->setSpacing(3);

    auto makeMini = [&](const char *glyph, const QString &tip, const QString &accName,
                        const QColor &checkedColor = QColor()) {
        auto *b = new QPushButton;
        b->setProperty("miniTool", true);
        b->setIconSize(QSize(20, 20));
        // ⚠️ 禁用态必须主动换图标：QSS 下取图标固定走 QIcon::Normal，Disabled 画不出来，
        //    ui::paintIconOnState 才真的会换图。normal 传无效色 = 语义色表自动取色。
        ui::paintIconOnState(b, QString::fromLatin1(glyph), 20,
                             QColor(), QColor(theme::kTextMuted),
                             checkedColor);
        b->setToolTip(tip);
        b->setAccessibleName(accName);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    auto addMini = [&](const char *glyph, const char *tip, const char *accName,
                       const QColor &checkedColor = QColor()) {
        auto *b = makeMini(glyph, tr(tip), tr(accName), checkedColor);
        miniRow->addWidget(b);
        return b;
    };

    // ⚠️ 不能用 "move"：它的 path 与 text.svg 是同一个「T」形，渲染出来是字母 T。
    miniMove_   = addMini("moveAll", "拖动平移；按住空格或中键也可拖动",
                                    "移动",
                                    QColor(theme::kAccentHover));
    miniRotL_   = addMini("rotateL", "逆时针旋转 90°",
                                    "左转 90°");
    miniRotR_   = addMini("rotateR", "顺时针旋转 90°",
                                    "右转 90°");
    miniFlipH_  = addMini("flipH",   "左右镜像",
                                    "水平翻转");
    miniFlipV_  = addMini("flipV",   "上下镜像",
                                    "垂直翻转");
    miniRow->addSpacing(6);
    // ⚠️ 撤销/重做必须用带弧度的 undoArc/redoArc：undo2 是直箭头、redo 像时钟，观感不对。
    miniUndo_   = addMini("undoArc", "撤销上一步操作",
                                    "撤销");
    miniRedo_   = addMini("redoArc", "重做被撤销的操作",
                                    "重做");

    miniRow->addStretch(1);

    // 缩放栏（右端常驻）：适应窗口 / 1:1 / 滑杆 / 百分比。
    // ⚠️ 无障碍名（「适应窗口」/「1:1」）保持不变 —— 自动化脚本按它定位控件。
    miniFit_      = makeMini("fitFrame", tr("缩放到放进画布"), tr("适应窗口"));
    miniOneToOne_ = makeMini("actualSize", tr("按原始像素显示"), QStringLiteral("1:1"));

    zoomSlider_ = new QSlider(Qt::Horizontal);
    zoomSlider_->setFixedWidth(120);
    zoomSlider_->setRange(0, 1000);
    zoomSlider_->setAccessibleName(tr("缩放"));

    zoomLabel_ = new QLabel(QStringLiteral("100%"));
    zoomLabel_->setObjectName(QStringLiteral("EditZoomLabel"));

    auto *zoomBar = new QWidget;
    zoomBar->setObjectName(QStringLiteral("EditZoomBar"));
    auto *zoomRow = new QHBoxLayout(zoomBar);
    zoomRow->setContentsMargins(0, 0, 0, 0);
    zoomRow->setSpacing(6);
    zoomRow->addWidget(miniFit_);
    zoomRow->addWidget(miniOneToOne_);
    zoomRow->addWidget(zoomSlider_);
    zoomRow->addWidget(zoomLabel_);
    miniRow->addWidget(zoomBar);

    box->addWidget(mini);

    canvas_ = new EditCanvas;
    box->addWidget(canvas_, 1);

    // ⚠️ 必须是画布之外的独立一行，不能做成压在图片上的浮层。空态措辞不与状态栏/投放块重复。
    canvasBar_ = new CanvasInfoBar(tr("还没有打开图片"));
    box->addSpacing(8);
    box->addWidget(canvasBar_);
    box->addSpacing(6);

    return area;
}
QWidget *EditPage::buildControlArea()
{
    // ⚠️ 存成成员：进入「移动」模式时整片要 setEnabled(false)（见 wireSignals 里
    auto *area = new QWidget;
    controlArea_ = area;
    area->setObjectName(QStringLiteral("EditControlArea"));
    area->setFixedWidth(300);   // 与 WorkbenchPage 的操作列思路一致：固定宽，别让画布被挤

    auto *box = new QVBoxLayout(area);
    // ⚠️ 上边距 0 + 间距 0：两栏第一条横带必须等高（37），卡片顶边与画布顶边才齐平。
    box->setContentsMargins(12, 0, 12, 10);
    box->setSpacing(0);

    controlTitle_ = new QLabel(tr("裁剪"));
    controlTitle_->setObjectName(QStringLiteral("EditControlTitle"));
    controlTitle_->setFixedHeight(kMiniBarHeight);
    box->addWidget(controlTitle_);

    controlStack_ = new QStackedWidget;
    box->addWidget(controlStack_, 1);


    return area;
}

void EditPage::buildControlPages()
{
    // 每个工具一页，页里是一张 ParamCard。
    // ⚠️ 顺序必须与 Tool 枚举逐项对齐 —— 切工具就是切 controlStack_ 的当前页，错一项就串页。
    const Tool order[] = {Tool::Crop, Tool::Remove, Tool::Draw, Tool::Filter, Tool::Text};
    for (Tool t : order) {
        ParamCard *card = nullptr;
        switch (t) {
        case Tool::Crop:   card = makeCropCard();   break;
        case Tool::Remove: card = makeRemoveCard(); break;
        case Tool::Draw:   card = makeDrawCard();   break;
        case Tool::Filter: card = makeFilterCard(); break;
        case Tool::Text:   card = makeTextCard();   break;
        }
        // ⚠️ 卡片外面必须再套一层带 stretch 的页：QStackedWidget 会把每页拉到所有页
        auto *page = new QWidget;
        // ⚠️ 必须给 objectName：裸 QWidget 会命中全局 QWidget 背景规则刷成灰底。
        page->setObjectName(QStringLiteral("EditControlPage"));
        auto *pv = new QVBoxLayout(page);
        pv->setContentsMargins(0, 0, 0, 0);
        pv->setSpacing(0);
        card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        pv->addWidget(card);
        pv->addStretch(1);
        controlStack_->addWidget(page);
    }
    controlStack_->setCurrentIndex(0);
}

EditPage::Tool EditPage::tool() const
{
    return Tool(toolGroup_ ? toolGroup_->checkedId() : int(Tool::Crop));
}
void EditPage::setTool(Tool t)
{
    if (auto *btn = toolGroup_->button(int(t)))
        btn->setChecked(true);

    controlStack_->setCurrentIndex(int(t));
    refreshControlTitle();
    applyToolToCanvas();
    refreshHistoryState();
}
void EditPage::applyToolToCanvas()
{
    const Tool t = tool();

    canvas_->setCropping(t == Tool::Crop);
    canvas_->setTextBoxMode(t == Tool::Text);
    canvas_->setDrawTool(t == Tool::Draw ? canvas_->drawTool() : EditCanvas::DrawTool::None);
    // ⚠️ 进绘制页时若画布还没定形状，按左侧按钮里选中的那个来（不是写死 Line）；
    if (t == Tool::Draw && canvas_->drawTool() == EditCanvas::DrawTool::None)
        canvas_->setDrawTool(EditCanvas::DrawTool(drawGroup_->checkedId() + 1));

    canvas_->setNavTool(miniMove_->isChecked() ? EditCanvas::NavTool::Pan
                                               : EditCanvas::NavTool::None);

    if (t == Tool::Remove) {
        canvas_->setSelectTool(EditCanvas::SelectTool(selectGroup_->checkedId()));
        canvas_->setMaskVisible(true);
    }

    // 光标：涂抹/绘制/框选都是十字，浏览类工具用箭头，平移由画布自己切成抓手。
    // ⚠️ 必须走 setIdleCursor（不是 setCursor）—— 松空格时画布要按记下的形状恢复。
    const bool cross = (t == Tool::Remove || t == Tool::Draw || t == Tool::Text);
    canvas_->setIdleCursor(cross ? Qt::CrossCursor : Qt::ArrowCursor);

    if (t == Tool::Crop) {
        // 进裁剪页 = 裁剪框重新出现，每次都给「整图居中 2/3」的初始取景。
        // ⚠️ 不能写成「只在框为空时设」：切页回来时框非空，就再也不会回到 2/3 了。
        canvas_->setCropRect(initialCropRect());
    } else if (!canvas_->cropRect().isNull()) {
        canvas_->setCropRect(QRectF());
    }

    if (t != Tool::Filter)
        clearFilterPreview();

    refreshBrushSizeRow();
    refreshRemoveEnabled();
    refreshCropFields();
}

void EditPage::loadInitialFiles(const QStringList &paths)
{
    if (!paths.isEmpty())
        openImage(paths.first());
}
bool EditPage::openImage(const QString &path)
{
    if (path.isEmpty())
        return false;

    // 后台解码（DocCleanPage 同口径）：全分辨率原图同步解码要 0.5~2s，点一下图就冻住不可接受；
    // 解码期间画布先空着（空态由 EditCanvas::setImage → syncDropZone 自己摆出），完成后回主线程摆图。
    // 返回值语义变为「已受理」（四个调用方都不消费返回值）；读取失败在落地段以弹窗报告。
    openPending_ = path;
    curPath_ = path;
    canvas_->clearMask();
    clearFilterPreview();
    session_.setBaseImage(QImage());
    refreshCanvas();

    const QPointer<EditPage> self(this);
    QThreadPool::globalInstance()->start([self, path] {
        QImage img = algo::loadImage(path);
        if (!img.isNull()) {
            // 统一成 ARGB32：编辑链路（掩码叠加、滤镜逐像素、绘制合成）都按它写，提前转一次。
            img = img.convertToFormat(QImage::Format_ARGB32);
        }
        // 投递给 qApp 而不是 self：QPointer 判空之后、传参之前对象仍可能刚好析构，post 给必死的接收者是 UB（DocCleanPage 同口径）。
        QMetaObject::invokeMethod(qApp, [self, path, img] {
            if (!self)
                return;
            if (self->openPending_ == path)
                self->openPending_.clear();
            if (self->curPath_ != path)
                return;   // 期间用户已经点了别的图，迟到的这份作废
            if (img.isNull()) {
                QMessageBox::warning(self, EditPage::tr("打开失败"),
                                     EditPage::tr("读不出这张图片：\n%1").arg(path));
                return;
            }
            self->session_.setBaseImage(img);
            self->refreshCanvas();
            self->canvas_->fitView();
            self->canvas_->setCropRect(self->initialCropRect());
            self->refreshCropFields();
            self->refreshRemoveEnabled();
            self->refreshHistoryState();
            self->refreshControlTitle();
        }, Qt::QueuedConnection);
    });
    return true;
}
