#include "ui/widgets/CanvasPane.h"

#include "ui/ImageCanvas.h"
#include "ui/Theme.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
// 标题行右端「适应窗口 / 1:1」两个按钮的高度（逻辑像素）。
// 标题行本身只有 ~14（11px 的 #PanelTitle），按钮按样式表的
// `QPushButton { min-height: 18px }` + 2px 边框落在 20 —— 正好与左侧「目录」行
// 那两个图标按钮（26 × 20）同高，两行表头因此天然对齐。
constexpr int kHeadButtonHeight = 20;
}   // namespace

CanvasPane::CanvasPane(const QString &title, ImageCanvas *canvas, QWidget *parent)
    : QWidget(parent)
    , canvas_(canvas)
{
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(4);

    title_ = new QLabel(title);
    title_->setObjectName(QStringLiteral("PanelTitle"));

    // 标题行右端的缩放入口 —— 从底部画布工具条搬上来的（用户要求，四个模块统一）。
    // 直接驱动**本窗格**的画布：文档漂白有两个窗格（原图 / 漂白结果），
    // 各自控制自己那张图，比原来「工具条上按一下两张一起动」更符合直觉。
    // ⚠️ 尺寸：高度必须显式钉住。Theme::iconButton 只 setFixedSize(26,26)，
    //    而样式表的 QPushButton min-height 会覆盖最小高度 —— 不钉住高度的话
    //    这个按钮会被标题行压到比 1:1 按钮矮一截（两个按钮不齐）。
    auto *fitBtn = Theme::iconButton(QStringLiteral("fit"), CanvasPane::tr("适应窗口"), 26);
    fitBtn->setFixedHeight(kHeadButtonHeight);

    auto *actualBtn = new QPushButton(QStringLiteral("1:1"));
    // 与「适应窗口」同款：带边框 + 底色（用户要求标题行的功能按键统一这个样式）。
    // compact：基础 QPushButton 规则的 padding 会让外框变成 24 高，比左边那个
    // iconOnly 的图标按钮（20）高一截 —— 见 Theme 里的 QPushButton[compact] 规则。
    actualBtn->setProperty("compact", true);
    actualBtn->setFixedWidth(36);
    actualBtn->setFixedHeight(kHeadButtonHeight);
    actualBtn->setCursor(Qt::PointingHandCursor);
    actualBtn->setToolTip(CanvasPane::tr("原始比例"));
    actualBtn->setAccessibleName(CanvasPane::tr("原始比例"));

    head_ = new QHBoxLayout;
    head_->setContentsMargins(0, 0, 0, 0);
    head_->setSpacing(6);
    head_->addWidget(title_);
    head_->addStretch(1);
    head_->addWidget(fitBtn);
    head_->addWidget(actualBtn);
    box->addLayout(head_);

    box->addWidget(canvas_, 1);

    // fitView / zoomTo 内部都挡了「没有图」的情况，这里不用再判 hasImage
    connect(fitBtn, &QPushButton::clicked, canvas_, &ImageCanvas::fitView);
    connect(actualBtn, &QPushButton::clicked, this,
            [this] { canvas_->zoomTo(1.0 / canvas_->zoom()); });
}

QProgressBar *CanvasPane::progressBar()
{
    if (progress_)
        return progress_;

    // 百分比数字：为什么不做成进度条自己的文字，见头文件里的说明。
    // 用 minimumWidth 而不是 fixedWidth —— 数字（0%…100%）长度会变，钉住最小宽
    // 保证整行不抖；而「已停止」这类稍长的文案能自己撑开，不会被省略号截掉。
    progressText_ = new QLabel;
    progressText_->setObjectName(QStringLiteral("HeadProgressText"));
    progressText_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    progressText_->setMinimumWidth(32);
    progressText_->setVisible(false);

    progress_ = new QProgressBar;
    progress_->setTextVisible(false);
    // 默认「确定进度」：页面 setValue 立刻生效（从前默认 (0,0)，见头文件里的坑）
    progress_->setRange(0, 100);
    progress_->setValue(0);
    // 高度贴着标题行（20，与「适应窗口 / 1:1」两个按钮同高）；宽度写死 140 ——
    // 用 Expanding 也长不大（左边的弹性项已经把余量全吃掉），写死反而好预期。
    // inHead 属性是给样式表的钩子：基础规则里 `QProgressBar { height: 6px }`
    // 会把 setFixedHeight 压掉，不覆盖的话进度条在这行里只剩细细一条。
    progress_->setProperty("inHead", true);
    progress_->setFixedHeight(kHeadButtonHeight);
    progress_->setFixedWidth(140);
    progress_->setAccessibleName(CanvasPane::tr("进度"));
    progress_->setVisible(false);
    progress_->installEventFilter(this);

    connect(progress_, &QProgressBar::valueChanged, this, [this] { syncProgressText(); });

    // 插在「适应窗口」之前：标题 / 弹性 / [百分比] [进度条] / 适应窗口 / 1:1
    head_->insertWidget(head_->count() - 2, progressText_);
    head_->insertWidget(head_->count() - 2, progress_);
    syncProgressText();
    return progress_;
}

bool CanvasPane::eventFilter(QObject *obj, QEvent *ev)
{
    if (obj == progress_ && progressText_) {
        if (ev->type() == QEvent::Show) {
            // 先同步再显示：range 变了不一定发 valueChanged，显示瞬间补一次最保险
            syncProgressText();
            progressText_->setVisible(true);
        } else if (ev->type() == QEvent::Hide) {
            progressText_->setVisible(false);
        }
    }
    return QWidget::eventFilter(obj, ev);
}

void CanvasPane::syncProgressText()
{
    if (!progressText_ || !progress_)
        return;

    // 忙碌态（min >= max）：Qt 画的是来回滑动的动画，没有可报的数字 → 只留条子。
    // 数字标签不隐藏（它最小宽是钉住的），清空文字即可，免得整行左右乱窜。
    if (progress_->minimum() >= progress_->maximum()) {
        progressText_->clear();
        return;
    }

    // 页面用 setFormat() 写了自定义文案（文档漂白中止时会写「已停止」）就照它显示；
    // ⚠️ 只认「当前格式不是默认的 %p%」这一条判据。页面必须在下一次开跑前把
    //    format 改回 "%p%"（见 DocCleanPage::onBatchRun），否则这个文案会一直粘着。
    const QString fmt = progress_->format();
    if (!fmt.isEmpty() && fmt != QLatin1String("%p%")) {
        progressText_->setText(fmt);
        return;
    }

    // ⚠️ 别用 value() 当百分比：压缩页 / 文档漂白的 range 是 (0, 张数)，不是 (0, 100)。
    const int span = progress_->maximum() - progress_->minimum();
    const int pct = span > 0 ? (progress_->value() - progress_->minimum()) * 100 / span : 0;
    progressText_->setText(QStringLiteral("%1%").arg(pct));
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
    // 与 progressBar() 插在同一段（「适应窗口」之前），顺序因此可预期：
    //   标题 / 弹性 / [进度条] / [自定义控件…] / 适应窗口 / 1:1
    head_->insertWidget(head_->count() - 2, w);
}
