#pragma once

#include "ui/widgets/ParamCard.h"

#include <QObject>
#include <QString>
#include <QVector>

#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace ui {

// 输出卡（「结果写到哪里」）—— 压缩/马赛克/文档漂白/证件照四页共用的深模块：装配 + 刷按钮/示例行 + 目录口径全在此；
// 档位表与措辞是数据由页面经 OutputSpec 传入（本模块不含文案）；输出方式按下拉下标理解。
// （超分页 2026-11-20 起输出卡自建，不再走本模块。）

struct OutputMode {
    QString text;
    bool pickDir = false;      // 是否「指定路径」：决定目录按钮可用性与 outputDir() 的口径
};

struct OutputSpec {
    // 卡片标题：页面建卡时取用（addCard(spec.cardTitle)）。
    QString cardTitle;

    QString modeLabel;
    QVector<OutputMode> modes;
    int defaultMode = 0;

    QString suffixLabel;
    QString suffixDefault;
    QString suffixAccessibleName;

    QString dirAccessibleName;
    QString dirRowLabel;
    std::function<void(QPushButton *, bool pick, const QString &dir)> syncDirButton;
    // 目录回退子目录名（「压缩输出」/「马赛克输出」…）。空 = 不回退到子目录。
    QString dirFallbackName;

    std::function<QString(int mode, const QString &suffix, bool dirSet)> hintText;
    std::function<QString(const QString &raw)> suffixText;

    // modeRowLayout：方式行 + 后缀行一次摆好（证件照两行两列用）；设了它就不再走 suffixRowLayout。
    std::function<void(ParamCard *, QComboBox *, QLineEdit *)> modeRowLayout;
    // 后缀行：默认 addRow(suffixLabel, edit)。文档漂白要在同一行放「自动保存」复选框 → 自己摆。
    std::function<void(ParamCard *, QLineEdit *)> suffixRowLayout;
    std::function<void(ParamCard *)> extraRows;

    // 目录口径的完全覆盖。默认实现 = 非「指定路径」档取源图所在目录。
    std::function<QString(const QString &sourcePath)> dirOverride;
};

// 一张输出卡。不是 QWidget —— 卡片本体由页面建好传入（标题取 spec.cardTitle，宽度页面自理），本模块只管铺行与联动；
// QObject 只为给内部 connect 生命周期宿主。
// ⚠️⚠️ OutputSpec 回调在构造期间就会被调一次（构造末尾 refresh()），而页面 outCard_ 赋值在构造之后 ⇒ 回调里绝不能解引用页面持有的成员。
class OutputCard : public QObject
{
    Q_OBJECT

public:
    // 在这张空卡里铺好各行，并接好「方式/后缀 变了 → 刷按钮与示例行」。
    // 卡片的生命周期必须长于本对象（页面把它交给布局即可）。
    OutputCard(ParamCard *card, const OutputSpec &spec);

    // 本卡（页面要往同一张卡里补自己的行时用）
    ParamCard *card() const { return card_; }

    QComboBox *modeCombo() const { return mode_; }
    QLineEdit *suffixEdit() const { return suffix_; }
    QPushButton *dirButton() const { return dirBtn_; }
    QLabel *hintLabel() const { return hint_; }

    int modeIndex() const;
    bool pickDir() const;
    const QString &pickedDir() const { return pickedDir_; }
    QString *pickedDirPtr() { return &pickedDir_; }
    void setPickedDir(const QString &dir);

    void refresh();

    // 旧 ini 迁移：outMode 键出现之前「pickedDir 非空 = 指定路径」语义，别让升级把输出悄悄改走。
    void migrateLegacyOutMode(const QString &module);

    // 「结果写到哪个目录」：sourcePath = 非「指定路径」档取它所在目录（空 → 进程工作目录）；
    // fallbackSourcePath = 「指定路径」档没选目录时的回退基准。⚠️ 两入参不同值（压缩页两支基准不同），合成一个会静默改行为。
    QString outputDir(const QString &sourcePath,
                      const QString &fallbackSourcePath = QString()) const;

    void setOnChanged(std::function<void()> cb);

private:
    void init(ParamCard *card);   // 两个构造的公共尾部（铺行 + 接线 + 首刷）

    ParamCard *card_ = nullptr;
    OutputSpec spec_;
    QComboBox *mode_ = nullptr;
    QLineEdit *suffix_ = nullptr;
    QPushButton *dirBtn_ = nullptr;
    QLabel *hint_ = nullptr;
    QString pickedDir_;
    std::function<void()> onChanged_;
};

}   // namespace ui
