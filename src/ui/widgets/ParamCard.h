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

struct ParamSliderRow {
    QSlider *slider = nullptr;
    QLabel *valueLabel = nullptr;
};

struct ParamSliderPair {
    QSlider *sliderA = nullptr;
    QLabel *valueA = nullptr;
    QSlider *sliderB = nullptr;
    QLabel *valueB = nullptr;
};

// 参数卡片：一列带标题的控件容器，提供「名称 + 控件」参数行的快捷构建方法。
// 横向并排、左对齐，宽度限制在 [kMinWidth, kMaxWidth]；实际宽度由 ParamTabs 统一算出。
class ParamCard : public QGroupBox
{
    Q_OBJECT

public:
    static constexpr int kMinWidth = 176;
    static constexpr int kMaxWidth = 380;
    // 卡片标题区高度：与样式表里 QGroupBox 的 margin-top 保持一致；操作区外套一层容器让出这么多，面板边框才能和卡片边框上下对齐。
    static constexpr int kTitleInset = 7;

    explicit ParamCard(const QString &title, QWidget *parent = nullptr);

    // 名称 + 滑块 + 当前值（同一行）；divisor 仅影响显示（如伽马存 10 显示 1.0）。
    ParamSliderRow addSlider(const QString &name, int min, int max, int value,
                             const std::function<void(int)> &onChange, double divisor = 1.0);

    // 本项目默认行式：一行两个「名称 + 滑块 + 当前值」，左右各占 50%（放不下才退回 addSlider）。
    // labelWidth < 0（默认）= 名称各按文字占位；显式给出才拉平（换两半滑块左缘对齐）。divisor 只影响显示。
    ParamSliderPair addSliderPair(const QString &nameA, int minA, int maxA, int valueA,
                                  const std::function<void(int)> &onChangeA,
                                  const QString &nameB, int minB, int maxB, int valueB,
                                  const std::function<void(int)> &onChangeB,
                                  double divisorA = 1.0, double divisorB = 1.0,
                                  int labelWidth = -1);

    // 同上，但两个前置控件由调用方给（通常是复选框，兼作标签与开关），左右各占 50%。
    // leadingWidth < 0（默认）= 前置控件按内容定宽、数值标签拉平（右缘对齐）；显式给出才连前置也拉平。
    ParamSliderPair addSliderPairWith(QWidget *leadingA, int minA, int maxA, int valueA,
                                      const std::function<void(int)> &onChangeA,
                                      QWidget *leadingB, int minB, int maxB, int valueB,
                                      const std::function<void(int)> &onChangeB,
                                      double divisorA = 1.0, double divisorB = 1.0,
                                      int leadingWidth = -1, int gap = 8);

    // 一行两组参数：左右两半严格各占 50%，返回两半的行布局供调用方塞控件。
    QPair<QHBoxLayout *, QHBoxLayout *> addHalfRow(int gap = 8);

    // 同上，但中缝可插一条竖分割线（#ToolSep，1px，hwsim「排版|方向」行）：线占宽后两半仍
    // 严格等分剩余宽（半栏是 Ignored 策略，与 addHalfRow 同口径）。
    QPair<QHBoxLayout *, QHBoxLayout *> addSplitHalfRow(bool withSep, int sepGap = 5);

    // 一行内 N 组「名称 + 控件」等分整行宽度（组内名称按内容定宽、控件紧贴，长大的控件填满本组）。
    // alignLabels = 行内名称取最宽拉平（hugLabel + setFixedWidth）—— 各组控件宽度才一致；
    // 等分行里控件跟随本格宽度时必须开（否则标签字数不同 ⇒ 有的控件放不下被裁、有的偏窄）。
    // ⚠️ 三个以上参数挤一行用这个，别用 addInlineRow —— 后者三组会全堆在左边、右边空一大片。
    void addEvenLabeledRow(const QStringList &names, const QList<QWidget *> &widgets,
                           int gap = 8, int spacing = 4, bool alignLabels = false);

    // 让数字框贴合取值域最长值的宽度（含 % / MB 前后缀）——不裁上限值也不过宽。
    // ⚠️ 必须在设完 range / decimals / suffix / specialValueText 之后调用。
    static void hugSpin(QAbstractSpinBox *spin);

    // 同上，但顺手去掉上下调节箭头（NoButtons）——箭头的 26px 省下来，
    // 给「一行塞多个控件」的挤行场景（如形状拼贴宽 × 高）。键盘上下键仍可调值。
    static void hugSpinBare(QAbstractSpinBox *spin);

    static QSpinBox *makeSpin(int min, int max, int value, const QString &tip = QString());
    static QCheckBox *makeCheck(const QString &text, const QString &tip = QString());

    ParamSliderRow appendSlider(QHBoxLayout *row, int min, int max, int value,
                                const std::function<void(int)> &onChange, double divisor = 1.0,
                                int valueWidth = -1);

    // [前置控件（通常是复选框）] + 滑块 + 当前值（同一行，省掉一整行）。
    // leadingWidth < 0（默认）= 前置控件按内容定宽；显式给出则拉平名称列（换滑块左缘对齐）。
    ParamSliderRow addSliderWith(QWidget *leading, int min, int max, int value,
                                 const std::function<void(int)> &onChange,
                                 double divisor = 1.0, int leadingWidth = -1);

    // 名称 + 下拉框（同一行）。下拉框**宽度贴合最长条目**，不随卡片拉伸。
    QComboBox *addComboRow(const QString &name, const QStringList &items);

    // 让下拉框贴合内容宽度（最长条目）且不拉伸 —— 页面自己拼行时调用；项目约定：下拉框默认按内容定宽，只有明确需要占满整行时才让它拉伸。
    static void hugContents(QComboBox *combo);

    // 名称标签贴自身文字定宽：短名称后不空一大段，输入框紧随其后。
    // ⚠️ 不能只靠布局自适应：QSS 字体在 polish 后才生效，QLabel 的 sizeHint 缓存按旧字体算窄 ~9px，
    // 会被同行的可拉伸输入框挤到裁字 —— 先 ensurePolished 拿到真字体量宽再钉死。
    static void hugLabel(QLabel *label);

    // 「名称 + 控件」行里控件该不该吃掉剩余宽度：能长大的（QLineEdit 等）填满行尾；
    // 长不大的（setFixedWidth 的数字框、hugContents 后的下拉框）不能给 stretch（stretch 变成控件左侧空档、被推到最右）。
    static bool canGrowHorizontally(const QWidget *w)
    {
        const_cast<QWidget *>(w)->ensurePolished();
        if (!(w->sizePolicy().horizontalPolicy() & QSizePolicy::GrowFlag))
            return false;
        return w->maximumWidth() != w->minimumWidth();
    }

    // 名称 + 任意控件（同一行）。名称列贴自身文字宽度（见 hugLabel）。
    template <typename W>
    W *addRow(const QString &name, W *widget)
    {
        auto *row = new QHBoxLayout;
        row->setSpacing(4);
        auto *label = new QLabel(name);
        hugLabel(label);
        row->addWidget(label);
        if (canGrowHorizontally(widget)) {
            row->addWidget(widget, 1);
        } else {
            row->addWidget(widget);
            row->addStretch(1);
        }
        box_->insertLayout(box_->count() - 1, row);
        return widget;
    }

    void addWidget(QWidget *widget);

    QHBoxLayout *addRowLayout(int spacing = 4);
    void addEvenRow(const QList<QWidget *> &widgets, int spacing = 4);
    // 一行内左对齐排布若干控件（末尾加弹性，不拉伸控件本身）。
    void addInlineRow(const QList<QWidget *> &widgets, int spacing = 4);

    // 一行内放两个「名称 + 控件」对（各占一半），把两个短设置挤到一行。
    // 名称列贴自身文字宽度（见 hugLabel）；控件一律紧贴名称（定宽补弹性、长大的撑满半栏）。
    void addPairRow(const QString &nameA, QWidget *a, const QString &nameB, QWidget *b,
                    int spacing = 6);

    // 同上，但两列按内容宽度分配（addPairRow 严格各 50%，定宽控件塞满卡时对半分会把左组挤出被裁）。
    // ⚠️ 第二列左边缘不保证与其它行对齐 —— 只在「这一行自己成对」时用。
    void addPairRowContent(const QString &nameA, QWidget *a, const QString &nameB, QWidget *b,
                           int gap = 6);

    // 把本卡所有 addPairRowContent() 行的第一列拉成同一宽度（取最大值），第二列才严格对齐；必须在全部 addPairRowContent() 之后调用一次。
    void alignPairColumns();

    // 一条水平细线，把卡片内的参数分成两组（线上下各留 4px 空隙）；用于「上面一组开关 / 下面一组配套参数」这类同卡内的语义分组。
    void addSeparator();

    // 说明文字。返回标签本身 —— 需要随参数状态换文案的调用方（如马赛克在蒙板模式下换掉「输出像素 = …」的口径）自己存下来改 setText。
    QLabel *addHint(const QString &text);

private:
    QVBoxLayout *box_ = nullptr;
    QList<QWidget *> contentRows_;
};
