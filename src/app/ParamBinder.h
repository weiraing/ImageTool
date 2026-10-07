#pragma once

#include <QHash>
#include <QString>
#include <QVariant>
#include <QVector>

#include <functional>
#include <utility>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QSlider;
class QSpinBox;
class QWidget;

// 「参数 ↔ 控件」的绑定表 + 统一持久化。
//
// 背景：四个功能页原本各写一套 captureDefaults / currentState / applyState /
// loadSettings / saveSettings / onResetParams（合计约 500 行），而且语义并不一致：
//   · 缺省值回退：docclean / hwsim 回退到 defaults_，compress / mosaic 回退到
//     「控件当前值」—— 后者在「参数重置」时会把旧值当成默认值，行为是错的；
//   · loading_ 标志：compress 置 true 后直接置 false（不恢复原值），docclean 用
//     wasLoading 手工保存恢复，mosaic / hwsim 各写各的 —— 这正是
//     「改 SpinBox 触发 valueChanged → saveSettings，把 ini 里的路径清空」那个坑的来源。
//
// 本类把骨架收敛成一份实现，并把两类参数分开对待：
//   · **参数**：进 defaults_，重置时回到出厂默认；
//   · **路径**（输出目录 / 素材目录 / 蒙板图…）：单独存，重置时保留。
//
// 典型用法：
//     // 1) 建控件时绑定（buildParamTabs 里逐项写）
//     binder_.bind("format",  format_);
//     binder_.bind("quality", quality_);
//     binder_.bindPath("outDir", AppConfig::rootDir() + "/output");
//
//     // 2) 构造末尾走一遍
//     binder_.captureDefaults();   // 记住出厂默认值
//     binder_.load();              // 读 ini 并回写控件
//
//     // 3) 控件变化时
//     connect(quality_, &QSpinBox::valueChanged, this, [this] { binder_.save(); });
//
//     // 4) 「参数重置」按钮
//     if (binder_.reset(this, "批量压缩", "压缩参数 / 缩放 / 编码选项 / 输出", "输出目录"))
//         onParamChanged();        // 页面自己的后处理
//
// ⚠️ **出厂默认值只有一个来源**：控件构造时必须把默认值显式写死
//    （setValue / setChecked / setCurrentIndex），captureDefaults() 抓的就是那一刻的值。
//    只在 bind() 里写默认值、控件却不设，首次运行（没有 ini）会落空。
class ParamBinder
{
public:
    // module 同时用作文件名与组名：config/<module>.ini 的 [<module>] 组
    explicit ParamBinder(QString module);

    // ---- 绑定（重载按第二个参数的类型分派）----
    // ⚠️ 下拉框有 userData 时按 data 存（下拉项顺序变了也不会读串）；
    //    没设 userData 的（如 addItems 只给文字的）自动按 currentIndex 存。
    void bind(const char *key, QComboBox *w);
    void bind(const char *key, QSpinBox *w);
    void bind(const char *key, QSlider *w);   // 「名称+滑块+数值」行里的滑块
    void bind(const char *key, QDoubleSpinBox *w);
    void bind(const char *key, QCheckBox *w);
    void bind(const char *key, QLineEdit *w);

    // 没有对应控件的参数（如文档漂白的背景色 QRgb、马赛克的某个开关）：
    // 用一对读写回调接入，语义与控件绑定完全一致（同样进出 defaults_、同样被重置）。
    void bindValue(const char *key, std::function<QVariant()> read,
                   std::function<void(const QVariant &)> write);

    // 路径类参数：不参与 defaults_，因此「参数重置」不会动它
    void bindPath(const char *key, const QString &def = QString());

    // 同上，但把路径直接绑到页面的 QString 成员（outDir_ / fontPath_ …）：
    //   · save() 从成员现读 —— 页面不用再在 saveSettings() 里逐个 setPath()，
    //     也不会出现「成员已改、binder 还是旧值」这种漏同步；
    //   · load() 把 ini 里的值写回成员，**但路径已经不存在时保留成员当前值**
    //     （构造时填好的出厂默认），于是「目录被删 / 移动盘没插」不会清空用户设置。
    // 页面在 load() 之后仍要自己把成员值回填到按钮文字上（binder 不认识控件）。
    void bindPath(const char *key, QString *member, const QString &def = QString());

    // ---- 生命周期 ----
    void captureDefaults();                             // 构造末尾调一次
    QHash<QString, QVariant> load();                    // 读 ini（缺键回退默认值），并刷新路径
    QHash<QString, QVariant> current() const;           // 读一遍所有绑定的控件（存预设用）
    void apply(const QHash<QString, QVariant> &state);  // 回写控件（期间屏蔽 save）
    void save();                                        // 写 ini（loading_ 期间自动跳过）

    // 弹确认框 → 应用出厂默认 → 保存。标题固定为「参数重置」（自动化脚本按它找窗口）。
    // resets / keeps 只用于拼文案，例如「压缩参数 / 编码选项」/「输出目录」。
    // 返回 true 表示用户确认并已重置，调用方随后自行跑刷新链路。
    bool reset(QWidget *parent, const QString &moduleTitle,
               const QString &resets, const QString &keeps);

    bool isLoading() const { return loading_ > 0; }
    const QHash<QString, QVariant> &defaults() const { return defaults_; }

    // 模块键本身（页面把它转交给 WorkbenchPage::setShellModule，分隔比例才记得住）
    const QString &module() const { return module_; }

    // 已绑定的控件（不含 bindValue 的自定义项）。
    // 页面常用它把「任何一项变了就重算」的信号统一接起来。
    QVector<QWidget *> boundWidgets() const;

    // 页面自己读写路径类参数（需要在 load 之后做特殊处理时用）
    QString path(const char *key) const;
    void setPath(const char *key, const QString &value);

private:
    enum class Kind { Combo, Spin, Slider, DSpin, Check, Text, Custom };

    struct Binding {
        Binding(QString k, Kind kd, QWidget *w)
            : key(std::move(k)), kind(kd), widget(w) {}
        Binding(QString k, std::function<QVariant()> r, std::function<void(const QVariant &)> w)
            : key(std::move(k)), kind(Kind::Custom), readFn(std::move(r)), writeFn(std::move(w)) {}

        QString key;
        Kind kind = Kind::Check;
        QWidget *widget = nullptr;
        std::function<QVariant()> readFn;               // 仅 Kind::Custom
        std::function<void(const QVariant &)> writeFn;  // 仅 Kind::Custom
    };

    QVariant read(const Binding &b) const;
    void write(const Binding &b, const QVariant &value) const;

    QString module_;
    QVector<Binding> bindings_;
    QHash<QString, QVariant> defaults_;
    QHash<QString, QVariant> paths_;
    QHash<QString, QVariant> pathDefaults_;   // bindPath 时登记的默认值（空串自愈用）
    QHash<QString, QString *> pathMembers_;   // bindPath(key, &member) 登记的成员指针
    int loading_ = 0;   // 计数式：apply() 可嵌套，不会互相把标志清掉
};
