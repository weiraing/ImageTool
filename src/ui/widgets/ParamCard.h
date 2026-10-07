#pragma once

#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QList>
#include <QPair>
#include <QStringList>

#include <functional>

class QAbstractSpinBox;
class QCheckBox;
class QComboBox;
class QSlider;
class QSpinBox;
class QVBoxLayout;
class QWidget;

// 「名称 + 滑块 + 当前值」一行中的两个控件，便于联动启用/禁用
struct ParamSliderRow {
    QSlider *slider = nullptr;
    QLabel *valueLabel = nullptr;
};

// 「一行两个滑动条」返回的两组控件（本项目默认行式）
struct ParamSliderPair {
    QSlider *sliderA = nullptr;
    QLabel *valueA = nullptr;
    QSlider *sliderB = nullptr;
    QLabel *valueB = nullptr;
};

// 参数卡片：一列带标题的控件容器，提供「名称 + 控件」参数行的快捷构建方法。
// 卡片横向并排、左对齐，宽度限制在 [kMinWidth, kMaxWidth]，不随窗口无限拉伸。
// 卡片的实际宽度由 ParamTabs 按「本页卡片数 + 操作区」统一算出（见 ParamTabs::relayoutPage）。
class ParamCard : public QGroupBox
{
    Q_OBJECT

public:
    // 卡片宽度区间：太窄放不下「标签 + 滑块 + 数值」，太宽则一行只放得下两张、显得空旷
    static constexpr int kMinWidth = 176;
    // 单张卡片的宽度上限（全站统一，没有「按页放宽」的接口）。
    // 想在某一页把卡片**压窄**（如「只有 2 张卡，但要和别的分页的 4 张卡等宽」）
    // 用 ParamTabs::setPageCardSlots()。
    static constexpr int kMaxWidth = 380;
    // 卡片标题区高度：与样式表里 QGroupBox 的 margin-top 保持一致。
    // 操作区外套一层容器让出这么多，面板边框才能和卡片边框上下对齐。
    static constexpr int kTitleInset = 7;

    explicit ParamCard(const QString &title, QWidget *parent = nullptr);

    // 名称 + 滑块 + 当前值（同一行）；divisor 仅影响显示（如伽马存 10 显示 1.0）。
    // **名称按自身文字宽度占位，滑块紧跟其后**（全项目约定，见 .cpp 顶部说明）。
    ParamSliderRow addSlider(const QString &name, int min, int max, int value,
                             const std::function<void(int)> &onChange, double divisor = 1.0);

    // **本项目默认行式**：一行两个「名称 + 滑块 + 当前值」，左右各占 50%。
    // 只有卡片窄到放不下两个滑块时才退回 addSlider。
    // labelWidth < 0（默认）时两个名称各自按文字宽度占位，滑块紧贴各自名称；
    // 显式给出 labelWidth 才会把两个名称拉平（换取两半滑块左边缘对齐）。
    // divisorA/B 各自只影响显示。
    ParamSliderPair addSliderPair(const QString &nameA, int minA, int maxA, int valueA,
                                  const std::function<void(int)> &onChangeA,
                                  const QString &nameB, int minB, int maxB, int valueB,
                                  const std::function<void(int)> &onChangeB,
                                  double divisorA = 1.0, double divisorB = 1.0,
                                  int labelWidth = -1);

    // 同上，但两个「前置控件」由调用方给（通常是复选框，兼作标签与开关），左右各占 50%。
    // leadingWidth < 0（默认）：两个前置控件各按自身内容定宽，滑块紧跟各自的名称；
    // 两个数值标签的宽度仍会被拉平 → 两半滑块的**右**边缘始终对齐。
    // 显式给出 leadingWidth 才会把两个前置控件拉平（换取左边缘也严格对齐）。
    ParamSliderPair addSliderPairWith(QWidget *leadingA, int minA, int maxA, int valueA,
                                      const std::function<void(int)> &onChangeA,
                                      QWidget *leadingB, int minB, int maxB, int valueB,
                                      const std::function<void(int)> &onChangeB,
                                      double divisorA = 1.0, double divisorB = 1.0,
                                      int leadingWidth = -1, int gap = 8);

    // 一行两组参数：左右两半**严格各占 50%**，返回两半的行布局供调用方塞控件。
    // 实现要点：两半各套一层容器（objectName = "RowHalf"）并把水平 sizePolicy 设为
    // Ignored —— 这样 Qt 不再参考两半各自的 sizeHint，而是把整行宽度对半分。
    // 若只是给两半相同的 stretch，Qt 只把「剩余空间」对半分，两半依旧一宽一窄
    // （典型：「规格 + 下拉框」对「横向 + 复选框」，两者 sizeHint 差 40px 以上）。
    QPair<QHBoxLayout *, QHBoxLayout *> addHalfRow(int gap = 8);

    // 一行内 N 组「名称 + 控件」，**等分整行宽度**（每组各占 1/N）。
    // 组内：名称按内容定宽，控件紧贴名称 —— 长不大的控件后面补弹性项，余量留在本组末尾；
    // 能长大的控件仍填满本组剩余宽度。例：通道权值「红 [1] 绿 [1] 蓝 [1]」。
    // ⚠️ 三个以上参数挤在一行时用这个，别用 addInlineRow —— 后者只在末尾补一个弹性项，
    //    三组会全部堆在左边、右边空出一大片（用户反馈「一行三个参数值应该等分」）。
    void addEvenLabeledRow(const QStringList &names, const QList<QWidget *> &widgets,
                           int gap = 8, int spacing = 4);

    // 让数字框**贴合取值域里最长的那个值**的宽度（含 % / MB 这类前后缀）。
    // 「带上下箭头调大小的输入不该太宽，也不该把上限值裁掉」就靠它。
    // ⚠️ 必须在设完 range / decimals / suffix / specialValueText **之后**再调用。
    static void hugSpin(QAbstractSpinBox *spin);

    // ---- 参数卡里最常见控件的统一构造 ----
    // 五个模块原本各写 4~5 行样板（new + setRange + setValue + setToolTip + hugSpin），
    // 顺序还经常写错（hugSpin 在 setSuffix 之前 → 宽度算少）。构造器把顺序固定下来。
    // 要另起无障碍名（脚本定位用）的调用方拿到返回值后自己 setAccessibleName。
    static QSpinBox *makeSpin(int min, int max, int value, const QString &tip = QString());
    static QCheckBox *makeCheck(const QString &text, const QString &tip = QString());

    // 往 row 里追加一个「滑块 + 当前值」。用于页面自己拼复杂行，
    // 例如「复选框（当标签兼开关）+ 滑块」两两成对时，先加控件再调本方法。
    // valueWidth > 0 时用指定宽度（拼两半时用来拉平两个数值标签）。
    ParamSliderRow appendSlider(QHBoxLayout *row, int min, int max, int value,
                                const std::function<void(int)> &onChange, double divisor = 1.0,
                                int valueWidth = -1);

    // [前置控件（通常是复选框）] + 滑块 + 当前值（同一行，省掉一整行）
    // leadingWidth < 0（默认）时前置控件按自身内容定宽，滑块紧跟其后；
    // 显式给出宽度则拉平名称列（换取同卡片内各行滑块左边缘对齐）。
    ParamSliderRow addSliderWith(QWidget *leading, int min, int max, int value,
                                 const std::function<void(int)> &onChange,
                                 double divisor = 1.0, int leadingWidth = -1);

    // 名称 + 下拉框（同一行）。下拉框**宽度贴合最长条目**，不随卡片拉伸。
    // labelWidth < 0（默认）时名称按文字宽度自适应。
    QComboBox *addComboRow(const QString &name, const QStringList &items, int labelWidth = -1);

    // 让下拉框贴合内容宽度（最长条目）且不拉伸 —— 页面自己拼行时调用。
    // 项目约定：下拉框默认按内容定宽，只有明确需要占满整行时才让它拉伸。
    static void hugContents(QComboBox *combo);

    // 「名称 + 控件」行里，控件该不该吃掉剩余宽度？
    // 能长大的（QLineEdit、没定宽的下拉框）→ 吃掉，填满行尾；
    // 长不大的（setFixedWidth 的数字框、hugContents 之后的下拉框）→ 不能给 stretch，
    // 否则 QBoxLayout 会把那点 stretch 变成控件**左侧**的空档，把控件推到行/半栏最右边，
    // 名称与控件之间空出一大截（用户反馈「输入框离左边的文字太远」）。
    // 判据要同时看策略与上下界：QSpinBox 的策略本就带 GrowFlag，真正钉死宽度的是 setFixedWidth；
    // 反过来 hugContents 是靠把策略设成 Fixed 来定宽的。
    // ⚠️ 定义必须留在这里（内联）：下面的 addRow() 是**模板**，实例化发生在各页面的 TU 里，
    //    若把它挪回 .cpp 的匿名命名空间，那些 TU 只会看到一个永不满足的声明 →
    //    链接期 undefined reference（踩过）。
    static bool canGrowHorizontally(const QWidget *w)
    {
        if (!(w->sizePolicy().horizontalPolicy() & QSizePolicy::GrowFlag))
            return false;
        return w->maximumWidth() != w->minimumWidth();
    }

    // 名称 + 任意控件（同一行）。labelWidth < 0（默认）时名称按文字宽度自适应。
    // 控件紧贴名称：固定宽度的（数字框、贴合内容的下拉框）后面补弹性项，余量甩到行末；
    // 能长大的（QLineEdit 等）仍占满整行剩余宽度。判据见 canGrowHorizontally()。
    template <typename W>
    W *addRow(const QString &name, W *widget, int labelWidth = -1)
    {
        auto *row = new QHBoxLayout;
        row->setSpacing(4);
        auto *label = new QLabel(name);
        if (labelWidth > 0)
            label->setFixedWidth(labelWidth);
        row->addWidget(label);
        if (canGrowHorizontally(widget)) {
            row->addWidget(widget, 1);
        } else {
            row->addWidget(widget);
            row->addStretch(1);
        }
        box_->insertLayout(box_->count() - 1, row);   // 末尾弹性项之前
        return widget;
    }

    // 整行控件
    void addWidget(QWidget *widget);

    // 一行内并排多个控件（等宽铺开）
    QHBoxLayout *addRowLayout(int spacing = 4);
    // 一行内等宽铺开若干按钮/控件
    void addEvenRow(const QList<QWidget *> &widgets, int spacing = 4);
    // 一行内左对齐排布若干控件（末尾加弹性，不拉伸控件本身）
    // spacing 默认 4 —— 与 addRow / addPairRow 半栏内的一致。
    // ⚠️ 原来默认 10，导致「内置 + 下拉框」「旋转 + 数字框」这类**名称 + 控件**行
    //    比同一张卡里的「字号 + 数字框」空出一截（实测 10 vs 4 逻辑像素），
    //    用户反馈「输入框离左边的文字太远」。多个控件成组时才显式传大一点的值。
    void addInlineRow(const QList<QWidget *> &widgets, int spacing = 4);

    // 一行内放两个「名称 + 控件」对（各占一半），用于把两个短设置挤到一行。
    // labelWidth < 0（默认）时两个名称各按文字宽度自适应。
    // **控件一律紧贴各自的名称**：固定宽度的（数字框、贴合内容的下拉框）后面补弹性项，
    // 余量甩到半栏末尾；能长大的（QLineEdit 等）仍撑满本半栏。
    void addPairRow(const QString &nameA, QWidget *a, const QString &nameB, QWidget *b,
                    int labelWidth = -1, int spacing = 6);

    // 同上，但两列**按内容宽度**分配（addPairRow 是严格各 50%）。
    // 用在「两组都是定宽控件、合起来刚好塞满卡片、对半分会把左边那组挤出半栏被父控件裁掉」的场合
    // （踩过：马赛克「分辨率 1800 PPI」+「单位 厘米」，左边那组 228 > 半栏 204）。
    // 组内间距 4（同 addRow），两组之间 gap。
    // ⚠️ 第二列的左边缘**不保证**与同卡其它行的第二列对齐 —— 只在「这一行自己成对」时用；
    //    要和别的行对齐就得让各组宽度接近，别指望它。
    void addPairRowContent(const QString &nameA, QWidget *a, const QString &nameB, QWidget *b,
                           int gap = 6);

    // 把本卡所有 addPairRowContent() 建的行**第一列拉成同一宽度**（取各行第一组的最大值），
    // 让第二列在所有行里严格对齐。必须在全部 addPairRowContent() 之后调用一次。
    // 不调用的话各行第一列各按自己内容定宽，第二列会参差不齐。
    void alignPairColumns();

    // 一条水平细线，把卡片内的参数分成两组（线上下各留 4px 空隙）。
    // 用于「上面一组开关 / 下面一组配套参数」这类同卡内的语义分组。
    void addSeparator();

    // 说明文字。返回标签本身 —— 需要随参数状态换文案的调用方（如马赛克在蒙板模式下
    // 换掉「输出像素 = …」的口径）自己存下来改 setText。
    QLabel *addHint(const QString &text);

private:
    QVBoxLayout *box_ = nullptr;
    QList<QWidget *> contentRows_;   // addPairRowContent() 建的行：第一列容器（供 alignPairColumns）
};
