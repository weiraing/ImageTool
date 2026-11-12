#include "features/idphoto/ui/ClothDialog.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace idui {

// 画布：等比缩放显示 + 十字光标 + 拖一条横线。故意不用 Q_OBJECT（std::function 回调，免 moc）。
// 交互同原软件 Img_Human 三段式：MouseDown 记起点；MouseMove 把 X 夹进 [0,Width-1]、Y 恒为按下时的 Y（所以是横线）；MouseUp 出 (neckX,neckY,mouthW) = ((...
class ClothCanvas : public QWidget
{
public:
    explicit ClothCanvas(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setMinimumSize(320, 300);
        setAutoFillBackground(true);
        QPalette pal = palette();
        pal.setColor(QPalette::Window, QColor(228, 229, 232));
        setPalette(pal);
    }

    void setImage(const QImage &img)
    {
        img_ = img;
        update();
    }

    std::function<void(int, int, int)> onLineDrawn;

    QSize sizeHint() const override { return QSize(484, 560); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), palette().window());
        if (img_.isNull())
            return;
        dst_ = imageRect();
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(dst_, img_);
        if (drawing_) {
            p.setPen(QPen(QColor(255, 0, 0), 2));
            p.drawLine(toWidget(startImg_), toWidget(curImg_));
        }
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton || img_.isNull())
            return;
        startImg_ = clampToImage(toImage(e->position()));
        curImg_ = startImg_;
        drawing_ = true;
        update();
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!drawing_)
            return;
        const QPointF p = toImage(e->position());
        curImg_ = QPointF(std::clamp(p.x(), 0.0, double(img_.width() - 1)), startImg_.y());
        update();
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (!drawing_ || e->button() != Qt::LeftButton)
            return;
        drawing_ = false;
        const int x0 = qRound(startImg_.x());
        const int x1 = qRound(curImg_.x());
        const int neckX = (x0 + x1) / 2;
        const int neckY = qRound(startImg_.y());
        const int mouthW = std::abs(x1 - x0) + 1;
        update();
        if (onLineDrawn)
            onLineDrawn(neckX, neckY, mouthW);
    }

private:
    QRectF imageRect() const
    {
        if (img_.isNull())
            return QRectF();
        const double s = std::min(double(width()) / img_.width(), double(height()) / img_.height());
        const double dw = img_.width() * s;
        const double dh = img_.height() * s;
        return QRectF((width() - dw) / 2.0, (height() - dh) / 2.0, dw, dh);
    }

    QPointF toImage(const QPointF &wp) const
    {
        const QRectF r = imageRect();
        if (r.isEmpty())
            return QPointF();
        return QPointF((wp.x() - r.left()) / r.width() * img_.width(),
                       (wp.y() - r.top()) / r.height() * img_.height());
    }

    QPointF toWidget(const QPointF &ip) const
    {
        const QRectF r = imageRect();
        if (r.isEmpty() || img_.isNull())
            return QPointF();
        return QPointF(r.left() + ip.x() / img_.width() * r.width(),
                       r.top() + ip.y() / img_.height() * r.height());
    }

    QPointF clampToImage(const QPointF &p) const
    {
        if (img_.isNull())
            return p;
        return QPointF(std::clamp(p.x(), 0.0, double(img_.width() - 1)),
                       std::clamp(p.y(), 0.0, double(img_.height() - 1)));
    }

    QImage img_;
    QRectF dst_;
    bool drawing_ = false;
    QPointF startImg_;
    QPointF curImg_;
};

namespace {

bool styleHasThumbs(const QString &rootDir, int tab, int style)
{
    for (int slot = 1; slot <= 15; ++slot) {
        const QString p = algo::clothThumbPath(rootDir, tab, style, slot);
        if (!p.isEmpty() && QFileInfo::exists(p))
            return true;
    }
    return false;
}

} // namespace

ClothDialog::ClothDialog(const QImage &image, const QString &rootDir, QWidget *parent)
    : QDialog(parent)
    , src_(image)
    , result_(image)
    , rootDir_(rootDir)
{
    setWindowTitle(ClothDialog::tr("衣服替换"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *topRow = new QHBoxLayout;
    auto *tip = new QLabel(ClothDialog::tr(
        "为保证衣服替换效果，请尽量保证颈部皮肤的裸露。建议穿圆领或低领的衣服拍摄！"));
    tip->setObjectName(QStringLiteral("Lbl_Tip"));
    tip->setStyleSheet(QStringLiteral(
        "background:#E9F0FE;color:#16181C;padding:3px 6px;border-radius:3px;"));
    loadBtn_ = new QPushButton(ClothDialog::tr("自定义"));
    loadBtn_->setObjectName(QStringLiteral("Btn_LoadCloth"));
    loadBtn_->setEnabled(false);
    topRow->addWidget(tip);
    topRow->addStretch(1);
    topRow->addWidget(loadBtn_);
    root->addLayout(topRow);

    auto *tip2 = new QLabel(ClothDialog::tr(
        "只需在脖子画一条横线，即可自动完成衣服替换。点击微调按钮对服装进行微调，并选择合适的服装。"));
    tip2->setObjectName(QStringLiteral("Lbl_Tip2"));
    tip2->setStyleSheet(QStringLiteral(
        "background:#E9F0FE;color:#16181C;padding:3px 6px;border-radius:3px;"));
    root->addWidget(tip2);

    auto *midRow = new QHBoxLayout;
    auto *scroll = new QScrollArea;
    scroll->setObjectName(QStringLiteral("ScrollBox"));
    scroll->setWidgetResizable(true);
    canvas_ = new ClothCanvas;
    canvas_->setObjectName(QStringLiteral("Img_Human"));
    canvas_->setImage(src_);
    canvas_->onLineDrawn = [this](int nx, int ny, int mw) { onLineDrawn(nx, ny, mw); };
    scroll->setWidget(canvas_);
    midRow->addWidget(scroll, 3);

    auto *rightCol = new QVBoxLayout;
    tabs_ = new QTabWidget;
    tabs_->setObjectName(QStringLiteral("TabControl_Cloth"));
    rightCol->addWidget(tabs_, 1);

    const QStringList tabNames{ClothDialog::tr("男士"), ClothDialog::tr("女士"),
                               ClothDialog::tr("男孩"), ClothDialog::tr("女孩")};
    const QStringList styleNames{ClothDialog::tr("职业装"), ClothDialog::tr("制服装"),
                                 ClothDialog::tr("学院风"), ClothDialog::tr("休闲风")};
    const QStringList styleObjects{QStringLiteral("sBtn_ZY"), QStringLiteral("sBtn_ZF"),
                                   QStringLiteral("sBtn_XY"), QStringLiteral("sBtn_XX")};

    for (int t = 0; t < 4; ++t) {
        auto *page = new QWidget;
        auto *grid = new QGridLayout(page);
        grid->setContentsMargins(8, 8, 8, 8);
        grid->setSpacing(4);
        for (int slot = 1; slot <= 15; ++slot) {
            const int idx = slot - 1;
            auto *panel = new QWidget;
            panel->setObjectName(QStringLiteral("Pnl_Cloth_%1").arg(slot, 2, 10, QLatin1Char('0')));
            panel->setFixedSize(118, 82);
            auto *lay = new QVBoxLayout(panel);
            lay->setContentsMargins(1, 1, 1, 1);
            auto *btn = new QToolButton;
            btn->setObjectName(QStringLiteral("Img_Cloth_%1").arg(slot, 2, 10, QLatin1Char('0')));
            btn->setIconSize(QSize(116, 80));
            btn->setFixedSize(116, 80);
            btn->setAutoRaise(true);
            btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setFocusPolicy(Qt::NoFocus);
            lay->addWidget(btn);
            connect(btn, &QToolButton::clicked, this, [this, slot]() { pickSlot(slot); });
            grid->addWidget(panel, idx / 3, idx % 3);
            slotPanels_[t] << panel;
            slotButtons_[t] << btn;
        }
        grid->setRowStretch(5, 1);
        tabs_->addTab(page, tabNames.value(t));
    }

    auto *styleRow = new QHBoxLayout;
    styleRow->setSpacing(2);
    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    for (int s = 0; s < 4; ++s) {
        auto *b = new QPushButton(styleNames.value(s));
        b->setObjectName(styleObjects.value(s));
        b->setCheckable(true);
        b->setChecked(s == 0);
        b->setFocusPolicy(Qt::NoFocus);
        group->addButton(b, s);
        connect(b, &QPushButton::clicked, this, [this, s]() { pickStyle(s); });
        styleRow->addWidget(b);
        styleBtns_[s] = b;
    }
    rightCol->addLayout(styleRow);
    midRow->addLayout(rightCol, 2);
    root->addLayout(midRow, 1);

    auto *bottom = new QHBoxLayout;
    bottom->setSpacing(4);
    const QStringList nudgeNames{QStringLiteral("Btn_ClothUp"), QStringLiteral("Btn_ClothDown"),
                                 QStringLiteral("Btn_ClothLeft"), QStringLiteral("Btn_ClothRight"),
                                 QStringLiteral("Btn_ClothZoomIn"), QStringLiteral("Btn_ClothZoomOut")};
    const QStringList nudgeTexts{ClothDialog::tr("↑"), ClothDialog::tr("↓"), ClothDialog::tr("←"),
                                 ClothDialog::tr("→"), ClothDialog::tr("+"), ClothDialog::tr("-")};
    const QStringList nudgeHints{ClothDialog::tr("服装上移"), ClothDialog::tr("服装下移"),
                                 ClothDialog::tr("服装左移"), ClothDialog::tr("服装右移"),
                                 ClothDialog::tr("服装放大"), ClothDialog::tr("服装缩小")};
    // ⚠️ 按钮屏幕顺序（↑↓←→ + −）与 algo::ClothNudge 枚举顺序不同 —— 必须显式映射。
    const algo::ClothNudge nudgeOps[6] = {algo::ClothNudge::Up,     algo::ClothNudge::Down,
                                          algo::ClothNudge::Left,   algo::ClothNudge::Right,
                                          algo::ClothNudge::ZoomIn, algo::ClothNudge::ZoomOut};
    for (int i = 0; i < 6; ++i) {
        auto *b = new QPushButton(nudgeTexts.value(i));
        b->setObjectName(nudgeNames.value(i));
        b->setToolTip(nudgeHints.value(i));
        b->setFixedSize(28, 24);
        b->setEnabled(false);
        b->setFocusPolicy(Qt::NoFocus);
        const algo::ClothNudge op = nudgeOps[i];
        connect(b, &QPushButton::clicked, this, [this, op]() { onNudge(op); });
        bottom->addWidget(b);
        nudgeBtns_[i] = b;
    }
    bottom->addStretch(1);
    okBtn_ = new QPushButton(ClothDialog::tr("确  定"));
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setEnabled(false);
    okBtn_->setDefault(true);
    auto *cancelBtn = new QPushButton(ClothDialog::tr("取  消"));
    cancelBtn->setObjectName(QStringLiteral("Btn_Cancel"));
    bottom->addWidget(okBtn_);
    bottom->addWidget(cancelBtn);
    root->addLayout(bottom);

    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(loadBtn_, &QPushButton::clicked, this, [this]() { onLoadCustom(); });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int t) { pickTab(t); });

    cloth_ = algo::loadClothFile(algo::clothFilePath(rootDir_, 0, 0, 3));
    pickTab(0);
    resize(860, 644);
}

void ClothDialog::refreshThumbs()
{
    const QVector<QWidget *> &panels = slotPanels_[tab_];
    const QVector<QToolButton *> &buttons = slotButtons_[tab_];
    for (int i = 0; i < panels.size(); ++i) {
        const QString tp = algo::clothThumbPath(rootDir_, tab_, style_, i + 1);
        QPixmap pm;
        if (!tp.isEmpty())
            pm.load(tp);
        if (pm.isNull()) {
            buttons[i]->setIcon(QIcon());
            panels[i]->setVisible(false);
        } else {
            buttons[i]->setIcon(QIcon(pm));
            panels[i]->setVisible(true);
        }
    }
}

void ClothDialog::render()
{
    if (!cloth_.valid())
        return;
    result_ = algo::applyCloth(src_, cloth_, fit_.neckX, fit_.neckY, fit_.mouthW);
    canvas_->setImage(result_);
}

void ClothDialog::setEditControlsEnabled(bool on)
{
    for (QPushButton *b : nudgeBtns_)
        b->setEnabled(on);
    loadBtn_->setEnabled(on);
    okBtn_->setEnabled(on);
}

void ClothDialog::pickSlot(int slot)
{
    clearMessage();
    const QString p = algo::clothFilePath(rootDir_, tab_, style_, slot);
    if (p.isEmpty() || !QFileInfo::exists(p))
        return;
    cloth_ = algo::loadClothFile(p);
    if (!drawn_) {
        showDrawFirst();
        return;
    }
    if (!cloth_.valid()) {
        showLoadFailed();
        return;
    }
    render();
}

void ClothDialog::pickStyle(int style)
{
    if (style < 0 || style > 3)
        return;
    clearMessage();
    style_ = style;
    for (int i = 0; i < 4; ++i)
        styleBtns_[i]->setChecked(i == style);
    refreshThumbs();
}

void ClothDialog::pickTab(int tab)
{
    if (tab < 0 || tab > 3)
        return;
    clearMessage();
    tab_ = tab;
    // 该 Tab 下当前风格没有素材（原软件按文件存在与否隐藏格子，这里再顺手切到有货的风格，
    // 免得多切一次 Tab 看到空白页；默认序 ZY -> ZF -> XY -> XX）。
    if (!styleHasThumbs(rootDir_, tab_, style_)) {
        for (int s = 0; s < 4; ++s) {
            if (styleHasThumbs(rootDir_, tab_, s)) {
                style_ = s;
                break;
            }
        }
        for (int i = 0; i < 4; ++i)
            styleBtns_[i]->setChecked(i == style_);
    }
    refreshThumbs();
}

void ClothDialog::onLoadCustom()
{
    clearMessage();
    const QString f = QFileDialog::getOpenFileName(this, ClothDialog::tr("自定义服装"), QString(),
                                                   ClothDialog::tr("Portable Network Graphics (*.png)"));
    if (f.isEmpty())
        return;
    cloth_ = algo::loadClothPng(f);
    if (!drawn_) {
        showDrawFirst();
        return;
    }
    if (!cloth_.valid()) {
        showLoadFailed();
        return;
    }
    render();
}

void ClothDialog::onNudge(algo::ClothNudge which)
{
    clearMessage();
    algo::nudgeCloth(fit_, which);
    render();
}

void ClothDialog::onLineDrawn(int neckX, int neckY, int mouthW)
{
    clearMessage();
    fit_.neckX = neckX;
    fit_.neckY = neckY;
    fit_.mouthW = mouthW;
    drawn_ = true;
    setEditControlsEnabled(true);
    if (cloth_.valid())
        render();
}

void ClothDialog::showLoadFailed()
{
    lastMessage_ = ClothDialog::tr("未能加载服装文件，请更换！");
    if (!suppressMessages_)
        QMessageBox::warning(this, windowTitle(), lastMessage_);
}

void ClothDialog::showDrawFirst()
{
    lastMessage_ = ClothDialog::tr("请先在脖子画一条横线，即可自动完成衣服替换！");
    if (!suppressMessages_)
        QMessageBox::information(this, windowTitle(), lastMessage_);
}

} // namespace idui
