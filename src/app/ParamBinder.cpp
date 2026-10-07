#include <QCoreApplication>

#include "app/ParamBinder.h"

#include <QFile>

#include "core/config/AppConfig.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>

namespace {

// loading_ 的 RAII 守卫：即使中途 return / 抛异常也会把计数还原
class LoadingGuard
{
public:
    explicit LoadingGuard(int &counter) : counter_(counter) { ++counter_; }
    ~LoadingGuard() { --counter_; }
    LoadingGuard(const LoadingGuard &) = delete;
    LoadingGuard &operator=(const LoadingGuard &) = delete;

private:
    int &counter_;
};

// 「这个下拉框是按 userData 存值、还是按序号存值」的**唯一判据**：第 0 项有没有 userData。
// ⚠️ read() 与 write() 必须用同一个判据，否则会出现「按 data 找着写进去、按序号算着读出来」
//    这种错位（rangeCombo 建的下拉全带 data；addItems 建的全不带）。
bool comboUsesData(const QComboBox *c)
{
    return c->count() > 0 && c->itemData(0).isValid();
}

} // namespace

ParamBinder::ParamBinder(QString module)
    : module_(std::move(module))
{
}

// ---------------------------------------------------------------- 绑定

void ParamBinder::bind(const char *key, QComboBox *w)
{
    bindings_.append({QString::fromLatin1(key), Kind::Combo, w});
}

void ParamBinder::bind(const char *key, QSpinBox *w)
{
    bindings_.append({QString::fromLatin1(key), Kind::Spin, w});
}

void ParamBinder::bind(const char *key, QSlider *w)
{
    bindings_.append({QString::fromLatin1(key), Kind::Slider, w});
}

void ParamBinder::bind(const char *key, QDoubleSpinBox *w)
{
    bindings_.append({QString::fromLatin1(key), Kind::DSpin, w});
}

void ParamBinder::bind(const char *key, QCheckBox *w)
{
    bindings_.append({QString::fromLatin1(key), Kind::Check, w});
}

void ParamBinder::bind(const char *key, QLineEdit *w)
{
    bindings_.append({QString::fromLatin1(key), Kind::Text, w});
}

void ParamBinder::bindValue(const char *key, std::function<QVariant()> read,
                            std::function<void(const QVariant &)> write)
{
    bindings_.append({QString::fromLatin1(key), std::move(read), std::move(write)});
}

void ParamBinder::bindPath(const char *key, const QString &def)
{
    const QString k = QString::fromLatin1(key);
    pathDefaults_.insert(k, def);
    paths_.insert(k, def);
}

void ParamBinder::bindPath(const char *key, QString *member, const QString &def)
{
    bindPath(key, member ? *member : def);
    if (member)
        pathMembers_.insert(QString::fromLatin1(key), member);
}

// ---------------------------------------------------------------- 读写控件

QVariant ParamBinder::read(const Binding &b) const
{
    switch (b.kind) {
    case Kind::Combo: {
        auto *combo = static_cast<QComboBox *>(b.widget);
        // 有 userData 就存 data（下拉项顺序变了也不会读串）；只 addItems 过的下拉没有 data，退回存序号
        return comboUsesData(combo) ? combo->currentData() : QVariant(combo->currentIndex());
    }
    case Kind::Spin:
        return static_cast<QSpinBox *>(b.widget)->value();
    case Kind::Slider:
        return static_cast<QSlider *>(b.widget)->value();
    case Kind::DSpin:
        return static_cast<QDoubleSpinBox *>(b.widget)->value();
    case Kind::Check:
        return static_cast<QCheckBox *>(b.widget)->isChecked();
    case Kind::Text:
        return static_cast<QLineEdit *>(b.widget)->text();
    case Kind::Custom:
        return b.readFn ? b.readFn() : QVariant();
    }
    return {};
}

void ParamBinder::write(const Binding &b, const QVariant &value) const
{
    switch (b.kind) {
    case Kind::Combo: {
        auto *combo = static_cast<QComboBox *>(b.widget);
        if (comboUsesData(combo)) {
            const int i = combo->findData(value);
            if (i >= 0)
                combo->setCurrentIndex(i);
        } else {
            const int i = value.toInt();
            if (i >= 0 && i < combo->count())
                combo->setCurrentIndex(i);
        }
        break;
    }
    case Kind::Spin:
        static_cast<QSpinBox *>(b.widget)->setValue(value.toInt());
        break;
    case Kind::Slider:
        static_cast<QSlider *>(b.widget)->setValue(value.toInt());
        break;
    case Kind::DSpin:
        static_cast<QDoubleSpinBox *>(b.widget)->setValue(value.toDouble());
        break;
    case Kind::Check:
        static_cast<QCheckBox *>(b.widget)->setChecked(value.toBool());
        break;
    case Kind::Text:
        static_cast<QLineEdit *>(b.widget)->setText(value.toString());
        break;
    case Kind::Custom:
        if (b.writeFn)
            b.writeFn(value);
        break;
    }
}

// ---------------------------------------------------------------- 生命周期

void ParamBinder::captureDefaults()
{
    defaults_ = current();
}

QHash<QString, QVariant> ParamBinder::current() const
{
    QHash<QString, QVariant> state;
    for (const Binding &b : bindings_)
        state.insert(b.key, read(b));
    return state;
}

QVector<QWidget *> ParamBinder::boundWidgets() const
{
    QVector<QWidget *> out;
    out.reserve(bindings_.size());
    for (const Binding &b : bindings_) {
        if (b.widget)
            out.append(b.widget);
    }
    return out;
}

QHash<QString, QVariant> ParamBinder::load()
{
    QSettings s = AppConfig::settings(module_);
    s.beginGroup(module_);

    // 缺省一律回退到 defaults_（出厂默认），保证「首次运行（没有 ini）」与
    // 「参数重置」得到完全相同的初始状态。
    QHash<QString, QVariant> state = defaults_;
    for (auto it = defaults_.constBegin(); it != defaults_.constEnd(); ++it) {
        if (s.contains(it.key()))
            state.insert(it.key(), s.value(it.key()));
    }

    // 路径类：先收集再整体替换（不能在遍历 paths_ 的过程中改它）
    QHash<QString, QVariant> loadedPaths;
    for (auto it = paths_.constBegin(); it != paths_.constEnd(); ++it)
        loadedPaths.insert(it.key(), s.value(it.key(), it.value()));
    paths_ = loadedPaths;

    s.endGroup();

    // 成员绑定的路径：路径还在（或本来就是合法空值）才回填，否则保留出厂默认
    for (auto it = pathMembers_.constBegin(); it != pathMembers_.constEnd(); ++it) {
        const QString v = path(qPrintable(it.key()));
        if (v.isEmpty() || QFileInfo::exists(v))
            *it.value() = v;
    }
    return state;
}

void ParamBinder::apply(const QHash<QString, QVariant> &state)
{
    const LoadingGuard guard(loading_);
    for (const Binding &b : bindings_) {
        const QVariant fallback = defaults_.value(b.key);
        write(b, state.value(b.key, fallback));
    }
}

void ParamBinder::save()
{
    if (loading_ > 0)
        return;   // 正在读/套用设置，别把中间状态写回去

    // 成员绑定的路径：现读成员，页面不用自己 setPath
    for (auto it = pathMembers_.constBegin(); it != pathMembers_.constEnd(); ++it)
        paths_.insert(it.key(), *it.value());

    QSettings s = AppConfig::settings(module_);
    s.beginGroup(module_);
    for (const Binding &b : bindings_)
        s.setValue(b.key, read(b));
    for (auto it = paths_.constBegin(); it != paths_.constEnd(); ++it)
        s.setValue(it.key(), it.value());
    s.endGroup();
}

bool ParamBinder::reset(QWidget *parent, const QString &moduleTitle,
                        const QString &resets, const QString &keeps)
{
    // 两个从句各带自己的句号，不靠「；\n」「。」这种标点胶水拼接 ——
    // 标点顺序在不同语言里不成立，拼出来的英文会是「X will reset；Y will keep。」
    QString text = QCoreApplication::translate("ParamBinder", "确定把「%1」的全部参数恢复为软件初始值吗？\n\n")
                       .arg(moduleTitle);
    if (!resets.isEmpty())
        text += QCoreApplication::translate("ParamBinder", "%1都会重置。").arg(resets);
    if (!keeps.isEmpty())
        text += QCoreApplication::translate("ParamBinder", "%1会保留。").arg(keeps);

    if (QMessageBox::question(parent, QCoreApplication::translate("ParamBinder", "参数重置"), text,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes)
        return false;

    apply(defaults_);
    save();
    return true;
}

QString ParamBinder::path(const char *key) const
{
    const QString k = QString::fromLatin1(key);
    const QString v = paths_.value(k).toString();
    // ini 里残留的空串（历史上被写坏过）视为「没设置过」→ 回退到 bindPath 时的默认值。
    // 否则会出现「有字体下拉、却一个字体都加载不出来」这类状态。
    return v.isEmpty() ? pathDefaults_.value(k).toString() : v;
}

void ParamBinder::setPath(const char *key, const QString &value)
{
    paths_.insert(QString::fromLatin1(key), value);
}
