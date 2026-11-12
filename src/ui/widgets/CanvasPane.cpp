#include "ui/widgets/CanvasPane.h"

#include "ui/ImageCanvas.h"
#include "ui/Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QStyle>
#include <QStyleOptionProgressBar>
#include <QStylePainter>
#include <QVBoxLayout>

namespace {
// 标题行的行高 = 行内控件的高度（Theme::kHeadButtonHeight）。标题本身只有 ~14（11px 的
// #PanelTitle），行高实际由控件决定；两个窗格都用这一个值，两行表头才天然对齐。
constexpr int kHeadButtonHeight = Theme::kHeadButtonHeight;

// 进度值画在**条内居中**（2026-11-08 用户要求，替代原先条外的 #HeadProgressText 标签）。
// ⚠️ 不能交给 QProgressBar 自己画：样式只给文字一种颜色 —— 白字在浅轨道上、深字在蓝色
//    填充块上总有一头看不清（style.qss 里当年挪出条外的注记就是这个问题）。
//    这里分两遍裁剪绘制：chunk 覆盖到的左段画白字，剩下右段画深字，两头都可读。
class HeadProgressBar : public QProgressBar
{
public:
    using QProgressBar::QProgressBar;

protected:
    void paintEvent(QPaintEvent *) override
    {
        // 1) 轨道 + chunk 照常交给样式画（QSS 的圆角/渐变/inHead 高度都走原规则），
        //    但不让样式顺手画单色文字。
        QStyleOptionProgressBar opt;
        initStyleOption(&opt);
        opt.textVisible = false;
        opt.text.clear();
        QStylePainter sp(this);
        sp.drawControl(QStyle::CE_ProgressBar, opt);

        // 2) 忙碌态（min >= max）：没有可报的数字，只画来回滑动的动画条。
        if (minimum() >= maximum())
            return;
        const QString t = text();   // 已按 format() 解析（%p% / 页面自定义文案）
        if (t.isEmpty())
            return;

        const QRect contents =
            style()->subElementRect(QStyle::SE_ProgressBarContents, &opt, this);
        const double span = double(maximum()) - double(minimum());
        const double frac = qBound(0.0, (double(value()) - double(minimum())) / span, 1.0);
        const int split = qRound(contents.x() + contents.width() * frac);

        QPainter p(this);
        p.setFont(font());
        p.drawText(rect(), Qt::AlignCenter, t);              // 深字打底（轨道段可读）
        if (split > rect().x()) {
            p.save();                                        // 填充段盖白字
            p.setClipRect(QRect(rect().x(), rect().y(), split - rect().x(), rect().height()));
            p.setPen(Qt::white);
            p.drawText(rect(), Qt::AlignCenter, t);
            p.restore();
        }
    }
};
}   // namespace

CanvasPane::CanvasPane(const QString &title, ImageCanvas *canvas, QWidget *parent)
    : QWidget(parent)
    , canvas_(canvas)
{
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    // 标题行 → 画布 的间距走 Theme::kPaneSpacing：左栏图片列表用的是同一个值，
    // 两边内容才会从同一条水平线开始（改这个值要连 ImageListPanel 一起改，见 Theme.h）。
    box->setSpacing(Theme::kPaneSpacing);

    title_ = new QLabel(title);
    title_->setObjectName(QStringLiteral("PanelTitle"));
    // 标题自己也要钉高度：行的实际高度 = 行内**最高**那一项，只要有一项超过 24（比如漏了
    // inHead 的文字按钮），整行就会被顶高、标题墨迹跟着下移。钉住之后行高恒为 24。
    title_->setFixedHeight(kHeadButtonHeight);

    // 标题行右端的缩放入口，直接驱动本窗格的画布（双窗格页各自控制自己那张图）。
    // ⚠️ 高度必须显式钉住：iconButton 只 setFixedSize(26,26)，样式表 min-height 会覆盖最小高度，不钉会被压矮不齐。
    auto *fitBtn = Theme::iconButton(QStringLiteral("fitFrame"), CanvasPane::tr("适应窗口"), 26);
    fitBtn_ = fitBtn;
    fitBtn->setFixedHeight(kHeadButtonHeight);

    // accessibleName 仍是「原始比例」（iconButton 取 tip）—— 自动化脚本按它定位，别改成「1:1」。
    actualBtn_ = Theme::iconButton(QStringLiteral("actualSize"), CanvasPane::tr("原始比例"), 26);
    actualBtn_->setFixedHeight(kHeadButtonHeight);
    // ⚠️ inHead 不只是样式钩子：QPushButton[inHead] 用 min/max-height 钉死高度，
    fitBtn->setProperty("inHead", true);
    actualBtn_->setProperty("inHead", true);

    head_ = new QHBoxLayout;
    head_->setContentsMargins(0, 0, 0, 0);
    head_->setSpacing(6);
    head_->addWidget(title_);
    head_->addStretch(1);
    head_->addWidget(fitBtn);
    head_->addWidget(actualBtn_);
    box->addLayout(head_);

    box->addWidget(canvas_, 1);

    // fitView / zoomTo 内部都挡了「没有图」的情况，这里不用再判 hasImage
    connect(fitBtn, &QPushButton::clicked, canvas_, &ImageCanvas::fitView);
    connect(actualBtn_, &QPushButton::clicked, this,
            [this] { canvas_->zoomTo(1.0 / canvas_->zoom()); });
}

// 泛化内容重载：没有 ImageCanvas 就没有缩放联动，标题行只留标题（hwsim 的滑动多页预览）。
CanvasPane::CanvasPane(const QString &title, QWidget *content, QWidget *parent)
    : QWidget(parent)
{
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(Theme::kPaneSpacing);

    title_ = new QLabel(title);
    title_->setObjectName(QStringLiteral("PanelTitle"));
    title_->setFixedHeight(kHeadButtonHeight);

    head_ = new QHBoxLayout;
    head_->setContentsMargins(0, 0, 0, 0);
    head_->setSpacing(6);
    head_->addWidget(title_);
    head_->addStretch(1);
    box->addLayout(head_);

    box->addWidget(content, 1);
}

void CanvasPane::setZoomControlsVisible(bool on)
{
    if (fitBtn_)
        fitBtn_->setVisible(on);
    if (actualBtn_)
        actualBtn_->setVisible(on);
}

QProgressBar *CanvasPane::progressBar()
{
    if (progress_)
        return progress_;

    // 进度值画在条内居中（HeadProgressBar 双色分段文字），条外不再摆标签。
    progress_ = new HeadProgressBar(this);
    progress_->setTextVisible(false);   // 文字由 paintEvent 自己画（setText() 只喂 text() 的解析）
    // 默认「确定进度」：页面 setValue 立刻生效（从前默认 (0,0)，见头文件里的坑）
    progress_->setRange(0, 100);
    progress_->setValue(0);
    // 高度贴标题行（24）；宽度写死 140（Expanding 长不大，写死好预期）。inHead 是样式钩子（QProgressBar{height:6px} 会压掉 setFixedHeight）；
    // ⚠️ style.qss 里 QProgressBar[inHead] 的 height 必须与本常量相等，改一个要改另一个。
    progress_->setProperty("inHead", true);
    progress_->setFixedHeight(kHeadButtonHeight);
    progress_->setFixedWidth(140);
    progress_->setAccessibleName(CanvasPane::tr("进度"));
    // 恒显：空条 + 0% 也是状态的一部分，不再等有活干才冒出来。
    // ⚠️ 只在有父对象时才是「标记可见」；父对象为空 = show()，会开顶层窗口。
    progress_->setVisible(true);

    head_->insertWidget(2, progress_);
    return progress_;
}

void CanvasPane::setTitle(const QString &title)
{
    title_->setText(title);
}

void CanvasPane::addHeadWidget(QWidget *w)
{
    if (!w)
        return;
    // 标题行内的功能开关统一走「边框 + 底色」chip 样式（QCheckBox[inHead]，
    // 与「适应窗口」按钮同款）—— 进入这一行的控件自动获得，页面不用自己管
    w->setProperty("inHead", true);
    // ⚠️ 高度也一并钉住：QCheckBox 算出 20、普通 QPushButton 算出 24，不钉则同一行两种高度、
    //    行高跟着「谁更高」变。钉成同一常量后行高 = kHeadButtonHeight 确定，不再依赖 QSS padding。
    w->setFixedHeight(kHeadButtonHeight);
    // 插在「适应窗口」之前、**进度条之后**（进度条恒在 2/3 位，见 progressBar()）：
    head_->insertWidget(head_->count() - 2, w);
}
