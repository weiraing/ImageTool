#include "ui/widgets/ParamCard.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QResizeEvent>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QStyleOptionFrame>
#include <QStyleOptionSpinBox>
#include <QVBoxLayout>


// 参数行的名称列贴自身文字宽度、控件紧随其后（不用固定宽度 —— 短名称后会空一大段，见 hugLabel()）；
// 要滑块左缘对齐的调用方用 leadingWidth 显式指定；定宽控件贴名称、能长大的吃 stretch（见 canGrowHorizontally()）。


ParamCard::ParamCard(const QString &title, QWidget *parent)
    : QGroupBox(title, parent)
{
    setMinimumWidth(ParamCard::kMinWidth);
    box_ = new QVBoxLayout(this);
    // margins 上下对称（5/5，首/末行到边框各 10）——对称性只能由 margins 承担（QBoxLayout 不给弹性项两侧加 spacing）；
    // 上 5 兼作 QGroupBox 标题的让位，别压小。⚠️ 别调 QSS QGroupBox 的 padding 省高度：会连带所有 QGroupBox（ParamCard 已在 style.qss 单独压 4px）。
    box_->setContentsMargins(4, 5, 4, 5);
    box_->setSpacing(5);
    // 末尾一个弹性项：行一律贴着标题从上往下排，卡被拉高时多余高度留在底部。
    // ⚠️ 别加首部弹性项做垂直居中（用户两次否掉「内容从上排布」）；⚠️ 各行 insert 一律用 box_->count()-1（弹性项之前）。
    box_->addStretch(1);
}

namespace {
QString shownValue(int v, double divisor)
{
    return divisor == 1.0 ? QString::number(v) : QString::number(v / divisor, 'f', 1);
}

// 数值标签宽度按取值域里最长的字符串算，并左对齐贴住滑块（右对齐会让短数值离滑块很远）；
int valueTextWidth(const QFontMetrics &fm, int min, int max, double divisor)
{
    return qMax(fm.horizontalAdvance(shownValue(min, divisor)),
                fm.horizontalAdvance(shownValue(max, divisor))) + 2;
}

// 「一行切成 N 等份」的那份容器：水平策略 Ignored 是关键 —— sizeHint 按 0 参与布局，
// 各份才严格等分整行（否则 Qt 只均分剩余空间，各份一宽一窄）。
QHBoxLayout *appendColumn(QHBoxLayout *outer)
{
    auto *col = new QWidget;
    col->setObjectName(QStringLiteral("RowHalf"));
    col->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *lay = new QHBoxLayout(col);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    outer->addWidget(col, 1);
    return lay;
}

// 数字框要画得下的「最长显示串」的像素宽（min/max/specialValueText/当前值取最宽）。
// ⚠️ 不能用 sizeHint()（按当前值算，调到上限会静默裁末位）；⚠️ prefix/suffix 在子类上须 qobject_cast，且必须算进返回宽度。
int longestSpinWidth(const QAbstractSpinBox *spin)
{
    const QFontMetrics fm(spin->font());
    int bestW = 0;
    const auto consider = [&](const QString &s, int extra) {
        bestW = qMax(bestW, fm.horizontalAdvance(s) + extra);
    };

    if (const auto *si = qobject_cast<const QSpinBox *>(spin)) {
        const int affix = fm.horizontalAdvance(si->prefix() + si->suffix());
        consider(QString::number(si->minimum()), affix);
        consider(QString::number(si->maximum()), affix);
    } else if (const auto *sd = qobject_cast<const QDoubleSpinBox *>(spin)) {
        const int affix = fm.horizontalAdvance(sd->prefix() + sd->suffix());
        consider(QString::number(sd->minimum(), 'f', sd->decimals()), affix);
        consider(QString::number(sd->maximum(), 'f', sd->decimals()), affix);
    }
    if (!spin->specialValueText().isEmpty())
        consider(spin->specialValueText(), 0);
    consider(spin->text(), 0);

    return bestW;
}

// 数字框固定开销（不含文字）：两截内衬都得算。
//   ① 外圈：QSS 的 padding 5px + border 1px 落在 SE_SpinBoxEditField 之外；
//   ② 内圈：内部那个裸 QLineEdit 自己也是 QLineEdit，另有一份内衬。
// 曾经写死 16（只算了①），于是「颜色数 256」只剩 17px 可画、末位被静默裁成「25」。
// 内衬随 QSS 变，别再用常数猜 —— 下面按样式实测。
constexpr int kSpinWidthSlack = 2;
} // namespace

void ParamCard::hugSpin(QAbstractSpinBox *spin)
{
    hugSpinBare(spin);   // 箭头按钮已去掉，无箭头版就是唯一版
}

void ParamCard::hugSpinBare(QAbstractSpinBox *spin)
{
    if (!spin)
        return;
    spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin->ensurePolished();   // QSS 字体在 polish 后才生效，不先 polish 量出来的是默认字体

    const int textW = longestSpinWidth(spin);
    const int probe = textW + 96;
    spin->setFixedWidth(probe);
    spin->resize(probe, spin->height());

    QStyleOptionSpinBox so;
    so.initFrom(spin);
    so.rect = spin->rect();
    so.buttonSymbols = QAbstractSpinBox::NoButtons;
    so.frame = true;
    so.stepEnabled = QAbstractSpinBox::StepNone;
    const QRect field = spin->style()->subControlRect(QStyle::CC_SpinBox, &so,
                                                      QStyle::SC_SpinBoxEditField, spin);
    const int outer = qMax(0, probe - field.width());

    int inner = 0;
    if (auto *le = spin->findChild<QLineEdit *>()) {
        QStyleOptionFrame fo;
        fo.initFrom(le);
        fo.rect = QRect(0, 0, qMax(1, field.width()), qMax(1, field.height()));
        fo.lineWidth = 1;
        const QRect contents = le->style()->subElementRect(QStyle::SE_LineEditContents, &fo, le);
        inner = qMax(0, fo.rect.width() - contents.width());
    }

    spin->setFixedWidth(textW + outer + inner + kSpinWidthSlack);
}

QSpinBox *ParamCard::makeSpin(int min, int max, int value, const QString &tip)
{
    auto *spin = new QSpinBox;
    spin->setRange(min, max);
    spin->setValue(value);
    spin->setToolTip(tip);
    hugSpin(spin);   // 必须在 range 之后：宽度按「上限值有几个字」算
    return spin;
}

QCheckBox *ParamCard::makeCheck(const QString &text, const QString &tip)
{
    auto *check = new QCheckBox(text);
    check->setToolTip(tip);
    return check;
}

void ParamCard::hugContents(QComboBox *combo)
{
    if (!combo)
        return;
    combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    combo->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    // ⚠️ AdjustToContents 只管控件自身宽度，弹层仍跟控件走 —— 长条目展开时会被裁字；
    if (QAbstractItemView *v = combo->view()) {
        const QFontMetrics fm(combo->font());
        int w = 0;
        for (int i = 0; i < combo->count(); ++i)
            w = qMax(w, fm.horizontalAdvance(combo->itemText(i)));
        v->setMinimumWidth(w + 36);
    }
}

ParamSliderRow ParamCard::appendSlider(QHBoxLayout *row, int min, int max, int value,
                                       const std::function<void(int)> &onChange, double divisor,
                                       int valueWidth)
{
    auto *valueLabel = new QLabel(shownValue(value, divisor));
    valueLabel->setObjectName(QStringLiteral("Hint"));
    const int w = valueWidth > 0 ? valueWidth
                                 : valueTextWidth(QFontMetrics(valueLabel->font()), min, max, divisor);
    valueLabel->setFixedWidth(w);
    valueLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    auto *slider = new QSlider(Qt::Horizontal);
    slider->setRange(min, max);
    slider->setValue(value);

    row->addWidget(slider, 1);
    row->addWidget(valueLabel);

    connect(slider, &QSlider::valueChanged, this, [valueLabel, onChange, divisor](int v) {
        valueLabel->setText(shownValue(v, divisor));
        if (onChange)
            onChange(v);
    });
    return {slider, valueLabel};
}

ParamSliderRow ParamCard::addSlider(const QString &name, int min, int max, int value,
                                    const std::function<void(int)> &onChange, double divisor)
{
    auto *row = addRowLayout(4);
    auto *label = new QLabel(name);
    row->addWidget(label);

    auto res = appendSlider(row, min, max, value, onChange, divisor);
    res.slider->setAccessibleName(name);
    return res;
}

ParamSliderPair ParamCard::addSliderPair(const QString &nameA, int minA, int maxA, int valueA,
                                         const std::function<void(int)> &onChangeA,
                                         const QString &nameB, int minB, int maxB, int valueB,
                                         const std::function<void(int)> &onChangeB,
                                         double divisorA, double divisorB, int labelWidth)
{
    auto *la = new QLabel(nameA);
    auto *lb = new QLabel(nameB);

    const auto res = addSliderPairWith(la, minA, maxA, valueA, onChangeA,
                                       lb, minB, maxB, valueB, onChangeB,
                                       divisorA, divisorB, labelWidth);
    res.sliderA->setAccessibleName(nameA);
    res.sliderB->setAccessibleName(nameB);
    return res;
}

ParamSliderPair ParamCard::addSliderPairWith(QWidget *leadingA, int minA, int maxA, int valueA,
                                             const std::function<void(int)> &onChangeA,
                                             QWidget *leadingB, int minB, int maxB, int valueB,
                                             const std::function<void(int)> &onChangeB,
                                             double divisorA, double divisorB,
                                             int leadingWidth, int gap)
{
    const auto halves = addHalfRow(gap);

    // leadingWidth > 0：前置控件拉平 → 两半滑块左缘对齐。
    if (leadingWidth > 0) {
        leadingA->setFixedWidth(leadingWidth);
        leadingB->setFixedWidth(leadingWidth);
    }

    // 两个数值标签等宽 → 两半的滑块**右**边缘也对齐（否则 "0" 与 "1.0" 会差几个像素）
    const QFontMetrics fm(font());
    const int vw = qMax(valueTextWidth(fm, minA, maxA, divisorA),
                        valueTextWidth(fm, minB, maxB, divisorB));

    halves.first->addWidget(leadingA);
    const auto a = appendSlider(halves.first, minA, maxA, valueA, onChangeA, divisorA, vw);

    halves.second->addWidget(leadingB);
    const auto b = appendSlider(halves.second, minB, maxB, valueB, onChangeB, divisorB, vw);

    return {a.slider, a.valueLabel, b.slider, b.valueLabel};
}

QPair<QHBoxLayout *, QHBoxLayout *> ParamCard::addHalfRow(int gap)
{
    auto *row = addRowLayout(0);
    QHBoxLayout *left = appendColumn(row);
    if (gap > 0)
        row->addSpacing(gap);
    QHBoxLayout *right = appendColumn(row);
    return {left, right};
}

QPair<QHBoxLayout *, QHBoxLayout *> ParamCard::addSplitHalfRow(bool withSep, int sepGap)
{
    auto *row = addRowLayout(0);
    QHBoxLayout *left = appendColumn(row);
    if (withSep) {
        if (sepGap > 0)
            row->addSpacing(sepGap);
        auto *sep = new QWidget;
        sep->setObjectName(QStringLiteral("ToolSep"));
        sep->setFixedWidth(1);
        row->addWidget(sep);
        if (sepGap > 0)
            row->addSpacing(sepGap);
    }
    QHBoxLayout *right = appendColumn(row);
    return {left, right};
}

void ParamCard::addEvenLabeledRow(const QStringList &names, const QList<QWidget *> &widgets,
                                  int gap, int spacing, bool alignLabels)
{
    const int n = qMin(names.size(), widgets.size());
    Q_ASSERT(n > 0 && n == names.size() && n == widgets.size());

    auto *row = addRowLayout(gap);
    QList<QLabel *> labels;
    for (int i = 0; i < n; ++i) {
        QHBoxLayout *col = appendColumn(row);
        col->setSpacing(spacing);
        if (!names.at(i).isEmpty()) {
            auto *label = new QLabel(names.at(i));
            if (alignLabels)
                hugLabel(label);   // 先按内容定宽（polish 后真字体），下面统一拉平
            labels.append(label);
            col->addWidget(label);
        }

        QWidget *w = widgets.at(i);
        if (canGrowHorizontally(w)) {
            col->addWidget(w, 1);
        } else {
            // 固定宽度控件紧贴名称，余量留在本组末尾（各组左对齐、组间等距）。
            col->addWidget(w);
            col->addStretch(1);
        }
    }
    if (alignLabels) {
        int w = 0;
        for (QLabel *l : labels)
            w = qMax(w, l->sizeHint().width());
        for (QLabel *l : labels)
            l->setFixedWidth(w);
    }
}

void ParamCard::hugLabel(QLabel *label)
{
    if (!label || label->text().isEmpty())
        return;
    label->ensurePolished();
    // +2：抗 hinting/取整误差的防裁字余量。
    label->setFixedWidth(QFontMetrics(label->font()).horizontalAdvance(label->text()) + 2);
}

QComboBox *ParamCard::addComboRow(const QString &name, const QStringList &items)
{
    auto *combo = new QComboBox;
    combo->addItems(items);
    combo->setAccessibleName(name);
    hugContents(combo);

    auto *row = addRowLayout(4);
    auto *label = new QLabel(name);
    hugLabel(label);
    row->addWidget(label);
    row->addWidget(combo);
    row->addStretch(1);
    return combo;
}

ParamSliderRow ParamCard::addSliderWith(QWidget *leading, int min, int max, int value,
                                        const std::function<void(int)> &onChange,
                                        double divisor, int leadingWidth)
{
    auto *row = addRowLayout(4);
    if (leading) {
        if (leadingWidth > 0)
            leading->setFixedWidth(leadingWidth);
        row->addWidget(leading);
    }
    auto res = appendSlider(row, min, max, value, onChange, divisor);
    if (leading && !leading->accessibleName().isEmpty())
        res.slider->setAccessibleName(leading->accessibleName());
    return res;
}

void ParamCard::addWidget(QWidget *widget)
{
    box_->insertWidget(box_->count() - 1, widget);
}

QHBoxLayout *ParamCard::addRowLayout(int spacing)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(spacing);
    box_->insertLayout(box_->count() - 1, row);
    return row;
}

void ParamCard::addEvenRow(const QList<QWidget *> &widgets, int spacing)
{
    auto *row = addRowLayout(spacing);
    for (QWidget *w : widgets) {
        // 忽略 sizeHint → 每个控件都拿到等宽的一份；否则按各自 sizeHint 分，宽窄不一
        w->setSizePolicy(QSizePolicy::Ignored, w->sizePolicy().verticalPolicy());
        row->addWidget(w, 1);
    }
}

void ParamCard::addInlineRow(const QList<QWidget *> &widgets, int spacing)
{
    auto *row = addRowLayout(spacing);
    for (QWidget *w : widgets)
        row->addWidget(w);
    row->addStretch(1);
}

void ParamCard::addPairRow(const QString &nameA, QWidget *a, const QString &nameB, QWidget *b,
                           int spacing)
{
    // 每半栏 = 「名称 + 控件」。**控件紧贴名称**（见 canGrowHorizontally）：能长大的吃 stretch，定宽控件后面补弹性项把余量甩到半栏末尾。
    const auto put = [](QHBoxLayout *half, const QString &name, QWidget *w) {
        auto *label = new QLabel(name);
        hugLabel(label);
        half->addWidget(label);
        if (canGrowHorizontally(w)) {
            half->addWidget(w, 1);
        } else {
            half->addWidget(w);
            half->addStretch(1);
        }
    };
    const auto halves = addHalfRow(spacing);
    put(halves.first, nameA, a);
    put(halves.second, nameB, b);
}

void ParamCard::addPairRowContent(const QString &nameA, QWidget *a,
                                  const QString &nameB, QWidget *b, int gap)
{
    // ⚠️ 两组都套 Preferred 策略容器，不能用 appendColumn()（那是 Ignored，会强行拉成各 50%）；
    auto *row = addRowLayout(0);
    const auto put = [row](const QString &name, QWidget *w, int stretch) {
        auto *col = new QWidget;
        col->setObjectName(QStringLiteral("RowHalf"));
        col->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        auto *lay = new QHBoxLayout(col);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(4);
        lay->addWidget(new QLabel(name));
        if (canGrowHorizontally(w)) {
            lay->addWidget(w, 1);
        } else {
            lay->addWidget(w);
            lay->addStretch(1);
        }
        row->addWidget(col, stretch);
        return col;
    };
    QWidget *colA = put(nameA, a, 0);
    if (gap > 0)
        row->addSpacing(gap);
    put(nameB, b, 1);
    contentRows_.append(colA);
}

void ParamCard::alignPairColumns()
{
    // 第一列宽度 = 本卡所有「按内容分宽的双列行」第一组的最大宽度（用 Qt 的 sizeHint，不自己量字体）；必须在全部 addPairRowContent() 之后调用。
    int w = 0;
    for (const QWidget *c : contentRows_)
        w = qMax(w, c->sizeHint().width());
    for (QWidget *c : contentRows_)
        c->setFixedWidth(w);
}

QLabel *ParamCard::addHint(const QString &text)
{
    auto *label = new QLabel(text);
    label->setObjectName(QStringLiteral("Hint"));
    label->setWordWrap(true);
    box_->insertWidget(box_->count() - 1, label);
    return label;
}

void ParamCard::addSeparator()
{
    // 上下留白交给外套容器的 contentsMargins —— 直接给线设 margin 在 QSS 里不可靠。
    // ⚠️ 两层都要显式写背景：全局 QWidget{background} 会把外套刷成灰底，在白卡片上露灰带（#CardSepWrap/#CardSep）。
    auto *wrap = new QWidget;
    wrap->setObjectName(QStringLiteral("CardSepWrap"));
    auto *lay = new QVBoxLayout(wrap);
    lay->setContentsMargins(0, 4, 0, 4);
    lay->setSpacing(0);
    auto *line = new QWidget;
    line->setObjectName(QStringLiteral("CardSep"));
    line->setFixedHeight(1);
    lay->addWidget(line);
    box_->insertWidget(box_->count() - 1, wrap);
}