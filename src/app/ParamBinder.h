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

// 「参数 ↔ 控件」的绑定表 + 统一持久化：参数进 defaults_（重置回出厂值），路径单独存（重置保留）。
// ⚠️ 出厂默认只有「控件构造时显式写死的值」一个来源；captureDefaults() 抓的就是那一刻的值。
class ParamBinder
{
public:
    explicit ParamBinder(QString module);

    void bind(const char *key, QComboBox *w);
    void bind(const char *key, QSpinBox *w);
    void bind(const char *key, QSlider *w);
    void bind(const char *key, QDoubleSpinBox *w);
    void bind(const char *key, QCheckBox *w);
    void bind(const char *key, QLineEdit *w);

    // 没有对应控件的参数（如文档漂白的背景色 QRgb、马赛克的某个开关）：
    // 用一对读写回调接入，语义与控件绑定完全一致（同样进出 defaults_、同样被重置）。
    void bindValue(const char *key, std::function<QVariant()> read,
                   std::function<void(const QVariant &)> write);

    // 类型安全版 bindValue：直接绑定成员（读写真源就是该成员），类型不符编译期报错。
    // 真源在别处（下拉当前项、枚举强转）的仍用 bindValue(get, set) 手写。
    template <class T>
    void bindValue(const char *key, T *member);

    // 路径类参数：不参与 defaults_，因此「参数重置」不会动它
    void bindPath(const char *key, const QString &def = QString());

    // 路径直接绑到页面的 QString 成员：save() 从成员现读（不会漏同步）。
    void bindPath(const char *key, QString *member, const QString &def = QString());

    void captureDefaults();
    QHash<QString, QVariant> load();                    // 读 ini（缺键回退默认值），并刷新路径
    QHash<QString, QVariant> current() const;
    void apply(const QHash<QString, QVariant> &state);
    void save();

    bool reset(QWidget *parent, const QString &moduleTitle,
               const QString &resets, const QString &keeps);

    bool isLoading() const { return loading_ > 0; }
    const QHash<QString, QVariant> &defaults() const { return defaults_; }

    // 模块键本身（页面把它转交给 WorkbenchPage::setShellModule，分隔比例才记得住）
    const QString &module() const { return module_; }

    QVector<QWidget *> boundWidgets() const;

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
        std::function<QVariant()> readFn;
        std::function<void(const QVariant &)> writeFn;
    };

    QVariant read(const Binding &b) const;
    void write(const Binding &b, const QVariant &value) const;

    QString module_;
    QVector<Binding> bindings_;
    QHash<QString, QVariant> defaults_;
    QHash<QString, QVariant> paths_;
    QHash<QString, QVariant> pathDefaults_;
    QHash<QString, QString *> pathMembers_;
    int loading_ = 0;
};

// 类型安全 bindValue：把成员直接挂成「读=*member / 写=*member=v」，复用 bindValue(get,set)。
// T 必须能被 QVariant 收纳 / 取出（int / double / bool / QString / QColor …）。
template <class T>
inline void ParamBinder::bindValue(const char *key, T *member)
{
    bindValue(key,
              [member]() -> QVariant { return QVariant::fromValue(*member); },
              [member](const QVariant &v) { *member = qvariant_cast<T>(v); });
}
