#include "ui/widgets/OutputCard.h"

#include "core/config/AppConfig.h"
#include "ui/Theme.h"
#include "ui/UiUtils.h"
#include "ui/widgets/ParamTabs.h"

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStringList>

namespace ui {

OutputCard::OutputCard(ParamTabs *tabs, const OutputSpec &spec)
    : spec_(spec)
{
    Q_ASSERT(tabs);
    card_ = tabs->addCard(spec_.cardTitle, spec_.cardMinWidth);

    QStringList modeTexts;
    modeTexts.reserve(spec_.modes.size());
    for (const OutputMode &m : spec_.modes)
        modeTexts.append(m.text);
    mode_ = new QComboBox;
    mode_->addItems(modeTexts);
    ParamCard::hugContents(mode_);
    // 出厂默认档。必须在页面 bind() 之前设好 —— ParamBinder 的出厂默认 = build 结束时的控件值。
    mode_->setCurrentIndex(spec_.defaultMode);

    suffix_ = new QLineEdit(spec_.suffixDefault);
    suffix_->setAccessibleName(spec_.suffixAccessibleName);

    if (spec_.modeRowLayout) {
        spec_.modeRowLayout(card_, mode_, suffix_);
    } else {
        auto *row = card_->addRowLayout(4);
        row->addWidget(new QLabel(spec_.modeLabel));
        row->addWidget(mode_);
        row->addStretch(1);
        mode_->setAccessibleName(spec_.modeLabel);

        if (spec_.suffixRowLayout)
            spec_.suffixRowLayout(card_, suffix_);
        else
            card_->addRow(spec_.suffixLabel, suffix_);
    }

    if (spec_.extraRows)
        spec_.extraRows(card_);

    dirBtn_ = Theme::glyphButton(QStringLiteral("folder"), QString());
    dirBtn_->setAccessibleName(spec_.dirAccessibleName);
    if (spec_.dirRowLabel.isEmpty())
        card_->addWidget(dirBtn_);
    else
        card_->addRow(spec_.dirRowLabel, dirBtn_);

    hint_ = card_->addHint(QString());

    const auto settle = [this] {
        refresh();
        if (onChanged_)
            onChanged_();
    };
    connect(mode_, &QComboBox::currentIndexChanged, this, [settle](int) { settle(); });
    connect(suffix_, &QLineEdit::textChanged, this, [settle](const QString &) { settle(); });

    refresh();
}

void OutputCard::setOnChanged(std::function<void()> cb)
{
    onChanged_ = std::move(cb);
}

int OutputCard::modeIndex() const
{
    return mode_ ? mode_->currentIndex() : -1;
}

bool OutputCard::pickDir() const
{
    const int i = modeIndex();
    return i >= 0 && i < spec_.modes.size() && spec_.modes.at(i).pickDir;
}

void OutputCard::setPickedDir(const QString &dir)
{
    if (pickedDir_ == dir)
        return;
    pickedDir_ = dir;
    refresh();
}

void OutputCard::refresh()
{
    const bool pick = pickDir();

    // 目录按钮：只有「指定路径」档用得上，另几档的输出位置由方式本身决定。
    if (dirBtn_) {
        dirBtn_->setEnabled(pick);
        if (spec_.syncDirButton)
            spec_.syncDirButton(dirBtn_, pick, pickedDir_);
    }

    if (hint_ && spec_.hintText) {
        const QString raw = suffix_ ? suffix_->text() : QString();
        const QString sfx = spec_.suffixText ? spec_.suffixText(raw) : raw;
        hint_->setText(spec_.hintText(modeIndex(), sfx, !pickedDir_.isEmpty()));
    }
}

void OutputCard::migrateLegacyOutMode(const QString &module)
{
    QSettings st = AppConfig::settings(module);
    if (!st.contains(QStringLiteral("outMode")) && !pickedDir_.isEmpty())
        mode_->setCurrentIndex(1);
}

QString OutputCard::outputDir(const QString &sourcePath, const QString &fallbackSourcePath) const
{
    if (spec_.dirOverride)
        return spec_.dirOverride(sourcePath);

    if (!pickDir()) {
        if (sourcePath.isEmpty())
            return QDir::currentPath();
        return QFileInfo(sourcePath).absolutePath();
    }
    return defaultOutputDir(pickedDir_,
                            fallbackSourcePath.isEmpty() ? sourcePath : fallbackSourcePath,
                            spec_.dirFallbackName);
}

}   // namespace ui
