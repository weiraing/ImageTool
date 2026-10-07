#include "ui/widgets/ParamCard.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QResizeEvent>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>


// 参数行的名称列**不再用固定宽度**：名称按自身文字宽度自适应，滑块紧跟其后。
// 早期为了「各行滑块左边缘严格对齐」把名称列钉死成 72px，代价是短名称
// （「强度」「伽马」「降噪」）后面空出一大段 —— 用户反馈「滑动条离参数文字太远」。
// 同理，一行两个参数时也不再取两者中较宽的拉平：那会让短的那半凭空多出一截空白
// （实测「降噪」被拉平到「灰度增强」的宽度后，文字到滑块之间有 44 物理像素的缝）。
// 现在的规则：**名称/复选框一律按自身内容定宽，控件紧随其后，间距就是行内 spacing**。
// 需要「两行滑块左边缘对齐」的调用方仍可通过 labelWidth/leadingWidth 显式指定。
// 成对行（addPairRow）同理 —— 见 canGrowHorizontally()：固定宽度的控件紧贴名称，
// 只有能长大的控件才吃 stretch。

// ---------------------------------------------------------------- ParamCard

ParamCard::ParamCard(const QString &title, QWidget *parent)
    : QGroupBox(title, parent)
{
    // 具体宽度由 ParamTabs::relayoutPage 按可用宽度统一设置
    setMinimumWidth(ParamCard::kMinWidth);
    box_ = new QVBoxLayout(this);
    // margins「上 5 / 下 0」：卡片高度 = 本模块**最高那张卡**的内容 + 上下留白 + 边框内衬，
    // 所以上下留白直接决定卡高（用户 2026-10-08 要求「每个模块的卡片高度尽可能的低」）。
    // 底下给 0 是 2026-10-08 改的：用户报「字距与行距」卡「第一行离顶部近、最后一行离底部远」，
    // 想让两处一样小。底留白 = 下 margin + QSS padding-bottom + 边框，实测下 margin 6 时
    // 底留白 15px、顶留白 9px；把下 margin 压到 0 后底留白 11px，与顶留白基本齐平，
    // 卡片同时矮了 6px（更符合「尽可能低」）。上留白保持 5 —— 它是**顶距**的来源，别动。
    // ⚠️ 别靠调 QSS `QGroupBox` 的 padding 来省高度：那会连带所有 QGroupBox（含非 ParamCard 的）；
    //    ParamCard 自己的 padding 已经在 style.qss 里单独压成上下对称的 4px。
    box_->setContentsMargins(4, 5, 4, 0);
    box_->setSpacing(5);
    // 末尾弹性：卡片高度由「操作区 / 最高的那张卡片」决定，行数少的卡片会被拉高。
    // 若不兜住这部分空间，Qt 会把它摊到各行之间 —— 行距随卡片高度变化，
    // 单行卡片会出现「控件飘在卡片正中间、上下各留一大块空白」的怪现象。
    // 兜住之后：行一律贴着卡片标题、按 5px 间距紧密排列，多余空间留在卡片底部。
    // ⚠️⚠️ **不要改成「上下各一个弹性项」做垂直居中**（2026-10-08 试过，用户当场否掉：
    //   「我不要垂直居中……只需要每个卡片里的内容从上到下排列，但是每个模块的卡片高度
    //     应该尽可能的低」）。居中除了不合用户口径，还会逼着把 marginBottom 撑大
    //   （当时调到 10）→ 卡高跟着变大 6px，与「尽可能低」直接冲突。
    // 验收判据（`docs/_cardcenter.py`）：**同一模块内所有卡片的「顶距」一致** ——
    //   卡高统一 + 内容顶对齐 ⇒ 顶距只由 margins 与边框内衬决定，与卡内有几行无关。
    //   2026-10-08 全站 11 页 34 张卡实测顶距一律相同（显示缩放 1.0 时 = 10 物理像素）、极差 0。
    //   末行的「底距」另用 `docs/_cardpix.py` 从截图按墨迹量（UIA 矩形基准随控件类型变，不可靠）。
    // ⚠️ 各行的 insert 一律用 `box_->count() - 1`（末尾弹性项之前），顺序按调用顺序。
    box_->addStretch(1);
}

namespace {
QString shownValue(int v, double divisor)
{
    return divisor == 1.0 ? QString::number(v) : QString::number(v / divisor, 'f', 1);
}

// 数值标签的宽度按取值域里「最长的那个字符串」算，并左对齐贴住滑动条。
// 固定 28px + 右对齐时，短数值（如 "0"）右边会空出一大截，看起来离滑块很远；
// 左对齐则数字紧跟滑块，同时宽度固定住，数值变宽变窄时滑块都不会抖。
int valueTextWidth(const QFontMetrics &fm, int min, int max, double divisor)
{
    return qMax(fm.horizontalAdvance(shownValue(min, divisor)),
                fm.horizontalAdvance(shownValue(max, divisor))) + 2;
}

// 「一行切成 N 等份」里的那一份容器。水平 sizePolicy 设为 Ignored 是**关键**：
// 这样 QWidgetItem 的 sizeHint / minimumSize 宽度都按 0 参与布局计算，
// 各份才严格等分整行；否则 Qt 只把「剩余空间」对半分，各份仍按各自 sizeHint 一宽一窄。
QHBoxLayout *appendColumn(QHBoxLayout *outer)
{
    auto *col = new QWidget;
    col->setObjectName(QStringLiteral("RowHalf"));   // 样式表里刷成透明底（等分栏通用）
    col->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *lay = new QHBoxLayout(col);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    outer->addWidget(col, 1);
    return lay;
}

// 数字框要画得下的「最长那个显示串」的像素宽。取 min / max / specialValueText / 当前值 里最宽的。
// ⚠️ 不能直接用 QAbstractSpinBox::sizeHint() —— 它按**当前值**算宽度，
//    一旦用户把值调到上限（4800 / 200000.00 / 10 位种子）末位就被裁掉，而且 Qt 不报错。
// ⚠️ prefix()/suffix() 在 QSpinBox / QDoubleSpinBox 上，QAbstractSpinBox 没有 → 必须 qobject_cast。
// ⚠️ 前后缀必须**算进返回的宽度**里（"4000" 和 "4000 MB" 差一截）——
//    只在比较时加、返回值里忘加，带后缀的数字框照样裁字。
int longestSpinWidth(const QAbstractSpinBox *spin)
{
    const QFontMetrics fm(spin->font());
    int bestW = 0;
    // extra = 前后缀占的像素（min/max 是裸数值，要额外算上前后缀）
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
    // specialValueText 顶替整个文本显示，**不带**前后缀
    if (!spin->specialValueText().isEmpty())
        consider(spin->specialValueText(), 0);
    consider(spin->text(), 0);   // 当前文本已经含前后缀

    return bestW;
}

// 数字框的固定开销（不含文字）：边框 + QSS padding 5×2 + 上下箭头 15 + 几像素余量。
// 对照实验（同一行三个框都显示「100」，9pt 微软雅黑 UI，物理像素 ÷1.5 = 逻辑）：
//   宽 48 → 只画出「10」（末位被裁）✗
//   宽 56 → 完整 ✓（但文字紧贴箭头）
//   宽 64 → 完整 ✓（舒服）
// 即 3 位数的临界值落在 48～56 之间。取 42 让 3 位数正好落到 62 ——
// 与项目此前实测的「62 刚好」吻合，比「宽 − 27」的历史口径多留几像素，避免别的 DPI 下临界裁字。
constexpr int kSpinChrome = 42;

// 半栏里摆「名称 + 控件」时，控件该不该吃 stretch？
// 能吃 stretch 的（QLineEdit、没定宽的下拉框）让它填满本半栏；
// **长不大的（setFixedWidth 的数字框、hugContents 之后的下拉框）绝不能给 stretch** ——
// QBoxLayout 会把那点 stretch 变成控件**左侧**的空档，把控件推到半栏最右边，
// 名称与控件之间就空出一大截（实测「字号」到数字框空了 46 逻辑像素，用户反馈「输入框离文字太远」）。
// ⚠️ 判据 canGrowHorizontally() 定义在 ParamCard.h —— addRow() 是模板，
//    其实例化发生在各页面的 TU 里，定义必须对它们可见（放这里会 undefined reference）。
} // namespace

void ParamCard::hugSpin(QAbstractSpinBox *spin)
{
    if (!spin)
        return;
    // 注意用 spin->font()：主题字体是 QApplication::setFont() 设的，
    // 构造期就已经生效，所以这里量到的 metrics 和运行时一致。
    spin->setFixedWidth(longestSpinWidth(spin) + kSpinChrome);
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
    // 宽度贴合最长条目，且不随父容器拉伸
    combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    combo->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    // ⚠️ AdjustToContents 只管控件自身宽度，**弹层宽度仍跟控件走** ——
    // 于是「横版（5行）」「TIFF（JPEG 100%）（本机不支持）」这类长条目在展开时会被裁字。
    // 显式把弹层撑到最长条目 + 箭头/内边距的宽度。
    if (QAbstractItemView *v = combo->view()) {
        const QFontMetrics fm(combo->font());
        int w = 0;
        for (int i = 0; i < combo->count(); ++i)
            w = qMax(w, fm.horizontalAdvance(combo->itemText(i)));
        // 36 = 下拉箭头 + 左右内边距 + 弹层自身边框的余量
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
    auto *label = new QLabel(name);   // 按自身文字宽度占位，滑块紧跟其后
    row->addWidget(label);

    auto res = appendSlider(row, min, max, value, onChange, divisor);
    res.slider->setAccessibleName(name);
    return res;
}

// 一行两个「名称 + 滑块 + 当前值」——本项目默认行式，左右各占 50%。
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

    // leadingWidth > 0：两个前置控件拉平到同一宽度 → 两半的滑块左边缘对齐。
    // 默认（<0）不拉平：各自按自身内容定宽，滑块紧跟自己的名称/复选框
    // —— 拉平会把短的那半撑出空白（「降噪」对「灰度增强」就是这样）。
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

void ParamCard::addEvenLabeledRow(const QStringList &names, const QList<QWidget *> &widgets,
                                  int gap, int spacing)
{
    const int n = qMin(names.size(), widgets.size());
    Q_ASSERT(n > 0 && n == names.size() && n == widgets.size());

    auto *row = addRowLayout(gap);
    for (int i = 0; i < n; ++i) {
        QHBoxLayout *col = appendColumn(row);
        col->setSpacing(spacing);
        // 名称为空时不建标签 —— 允许「复选框自己兼作名称」这类组直接打头（如漂白行的「启用漂白」）
        if (!names.at(i).isEmpty())
            col->addWidget(new QLabel(names.at(i)));

        QWidget *w = widgets.at(i);
        if (canGrowHorizontally(w)) {
            col->addWidget(w, 1);
        } else {
            // 固定宽度的控件紧贴名称，余量留在**本组末尾** —— 这样各组内容左对齐、
            // 组与组之间等距，而不是被推到自己那一份的最右边。
            col->addWidget(w);
            col->addStretch(1);
        }
    }
}

QComboBox *ParamCard::addComboRow(const QString &name, const QStringList &items, int labelWidth)
{
    auto *combo = new QComboBox;
    combo->addItems(items);
    combo->setAccessibleName(name);
    hugContents(combo);

    auto *row = addRowLayout(4);
    auto *label = new QLabel(name);
    if (labelWidth > 0)   // 默认按文字宽度自适应，不钉死列宽
        label->setFixedWidth(labelWidth);
    row->addWidget(label);
    row->addWidget(combo);
    row->addStretch(1);   // 下拉框贴合名称，右侧留白
    return combo;
}

ParamSliderRow ParamCard::addSliderWith(QWidget *leading, int min, int max, int value,
                                        const std::function<void(int)> &onChange,
                                        double divisor, int leadingWidth)
{
    auto *row = addRowLayout(4);
    if (leading) {
        // 默认按控件自身内容定宽（滑块紧跟名称）；显式给了宽度才拉平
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
    // 插到末尾弹性项之前，让控件紧跟在上一行下面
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
                           int labelWidth, int spacing)
{
    // 每半栏 = 「名称 + 控件」。**控件紧贴名称**（见 canGrowHorizontally 的说明）：
    // 只有能长大的控件才吃 stretch，固定宽度的控件后面补一个弹性项把余量甩到半栏末尾。
    const auto put = [](QHBoxLayout *half, const QString &name, QWidget *w, int labelWidth) {
        auto *label = new QLabel(name);
        if (labelWidth > 0)
            label->setFixedWidth(labelWidth);
        half->addWidget(label);
        if (canGrowHorizontally(w)) {
            half->addWidget(w, 1);
        } else {
            half->addWidget(w);
            half->addStretch(1);
        }
    };
    const auto halves = addHalfRow(spacing);
    put(halves.first, nameA, a, labelWidth);
    put(halves.second, nameB, b, labelWidth);
}

void ParamCard::addPairRowContent(const QString &nameA, QWidget *a,
                                  const QString &nameB, QWidget *b, int gap)
{
    // ⚠️ 两组都套一层 Preferred 策略的容器，**不能**用 appendColumn()（那是 Ignored，
    //    会把两列强行拉成各 50%）；第一列按自身内容取宽。
    //    第二列吃行内余量（stretch=1）：定宽控件靠组内的弹性项仍然贴左，
    //    能长大的控件（可编辑下拉等）则一直铺到卡片右边缘 —— 与 addPairRow 的观感一致，
    //    同一张卡里两种行混排时右边缘才不会出现参差不齐的空隙。
    auto *row = addRowLayout(0);
    const auto put = [row](const QString &name, QWidget *w, int stretch) {
        auto *col = new QWidget;
        col->setObjectName(QStringLiteral("RowHalf"));   // 样式表里刷成透明底
        col->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        auto *lay = new QHBoxLayout(col);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(4);                              // 组内间距 4，同 addRow
        lay->addWidget(new QLabel(name));
        if (canGrowHorizontally(w)) {
            lay->addWidget(w, 1);
        } else {
            lay->addWidget(w);
            // 组内余量留在末尾 —— alignPairColumns() 把第一列拉宽后，多出来的空间
            // 也会落在这一列右侧，而不是把「名称 + 控件」推散。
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
    // 第一列宽度 = 本卡所有「按内容分宽的双列行」第一组的最大宽度（用 Qt 自己算的
    // sizeHint，不自己量字体）。必须在全部 addPairRowContent() 之后调用。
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
    // 上下留白交给外套容器的 contentsMargins —— 直接给线本身设 margin 在 QSS 里不可靠。
    // ⚠️ 两层都要显式写背景：全局 `QWidget { background: {{window}} }` 会把外套刷成灰底，
    //    在白卡片上露出一条灰带（样式表里给 #CardSepWrap / #CardSep 各写了一条）。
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