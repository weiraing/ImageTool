#pragma once

#include "app/ParamBinder.h"
#include "features/hwsim/HwSim.h"
#include "ui/BackgroundJob.h"
#include "ui/WorkbenchPage.h"

#include <QColor>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QVariant>
#include <QVector>

#include <functional>

class ImageCanvas;
class PageStackView;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QSlider;
class QSpinBox;
class QTimer;

// 手写模拟：把文字用手写体渲染到纸张底图上（复刻 handright 手写模拟，界面按本项目四区骨架重排）。
// ⚠️ 每个 Tab 3 张卡不要加到 4 张（4 张时成对行会顶出卡片右边框）；扩展字段（gridLayout/layout/paragraphIndent/seed）不进 18 行预设格式，只落 config/hwsim.ini。
class HwSimPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit HwSimPage(QWidget *parent = nullptr);
    ~HwSimPage() override;

    void loadInitialFiles(const QStringList &paths);

    // binder 表与 collect 是两条投影，加参数忘改下游没有任何东西会响；这两个只读入口让探针把两条投影冻成基线。
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态
    hwsim::Params paramsFromUi() const;

private slots:
    void onRender();
    void onRenderFinished();
    void onResetParams() override;
    void onPickFont();
    void onPickBackground();
    void onPickInkColor();
    void onInkSwatchClicked(int index);
    void onFontComboChanged(int index);
    void onBgComboChanged(int index);
    void onPresetChanged(int index);
    void onPresetSave();
    void onPresetDelete();
    void onImportText();
    void onSaveResults();
    // 「保存结果」的高清/印刷级分支：按导出 DPI 放大重渲染完成后落盘
    void onExportRendered();

private:
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();
    // 「保存结果」的落盘段（预览页 / 导出重渲染页共用）：PNG/JPG 逐张写出，PDF 合写一个多页文件
    void writeExportFiles(const QVector<QImage> &pages, const QString &fmt, const QString &dir, int dpi);
    // 「保存结果」的 PDF 分支：全部页合成一个多页文件，成功返回 true
    bool writePdfResults(const QVector<QImage> &pages, const QString &file, int dpi);

    bool refreshFontFromPath();
    bool refreshBackgroundFromPath();
    void syncBackgroundPreview();
    void updateDerivedHints();
    void syncInkSwatches();
    void setInkColor(const QColor &c);

    // 两个下拉的改选逻辑逐行相同，只有「弹哪个对话框/失败话术/要不要刷预览」三处不同 ⇒ 骨架在 onAssetComboChanged()，差异填进 AssetSlot。
    struct AssetSlot {
        QComboBox *combo = nullptr;
        QString *path = nullptr;
        std::function<void()> pick;
        std::function<bool()> reload;
        QString failTitle;                      // 失败标题（调用方 tr() 好再传进来）
        QString failText;
        std::function<void()> afterReload;
    };
    void onAssetComboChanged(int index, const AssetSlot &slot);

    hwsim::TextLayout layoutMode() const;
    void setLayoutMode(hwsim::TextLayout m);
    void refreshDirectionEnabled();

    // 纸张方向（本项目扩展参数，不进 18 行预设，只落 ini）：false 竖版（默认）/ true 横版。
    bool paperLandscape() const;
    void setPaperLandscape(bool landscape);
    // 纸张方向应用后的纸：竖版 = 底图原样；横版 = 底图顺时针转 90°（预览/提示/渲染/校验统一走它）。
    QImage paperImage() const;

    void refreshAssetCombos();
    void syncAssetComboTips();

    // 启动内存优化：字体/底图解码（底图一张就是 ~100MB 级 RGBA）与预览/提示都压到首次
    // 显示本页才做 —— 页面构造完只是待在 QStackedWidget 里不可见，没必要为它先占着内存。
    void showEvent(QShowEvent *event) override;
    void deferredVisualInit();
    bool visualInitDone_ = false;

    QString presetDir() const;
    void refreshPresets();
    bool loadPresetFile(const QString &file);
    bool savePresetFile(const QString &file) const;

    // 骨架统一交给 ParamBinder（绑定表 + 缺省回退 + loading 守卫 + 重置确认框）
    void loadSettings();
    void saveSettings() override;   // 基类统一落盘口径（见 WorkbenchPage.h）
    // 把一份参数快照写回界面（预设加载也走这里，所以它同时要处理字体/底图/输出目录）
    void applyState(const QHash<QString, QVariant> &state);
    void applyPaths(const QHash<QString, QVariant> &state);

    void setBusy(bool busy);

    QComboBox *fontCombo_ = nullptr;
    // 注意：没有 fontBtn_ —— 「选择字体…」是 fontCombo_ 的**最后一项**（动作项，见 onFontComboChanged）
    QComboBox *bgCombo_ = nullptr;
    // 注意：没有 bgBtn_ —— 「选择底图…」是 bgCombo_ 的**最后一项**（动作项，见 onBgComboChanged）
    // 墨色平铺色块（前 kInkPresetCount 个是预设色，末位「自定义」开取色器）。
    QVector<QPushButton *> inkSwatches_;
    // 「纸张与页边距」卡：纸张方向单选（竖版/横版）与边距行中缝的「联动」开关。
    QButtonGroup *paperGroup_ = nullptr;
    QRadioButton *paperPortrait_ = nullptr;
    QRadioButton *paperLandscape_ = nullptr;
    QPushButton *linkUpDown_ = nullptr;      // 上⇄下边距联动（勾选时两边保持相等）
    QPushButton *linkLeftRight_ = nullptr;   // 左⇄右边距联动
    QButtonGroup *layoutGroup_ = nullptr;
    QButtonGroup *directionGroup_ = nullptr;
    QRadioButton *layoutHorizontal_ = nullptr;
    QRadioButton *layoutVertical_ = nullptr;
    QRadioButton *directionLeft_ = nullptr;
    QRadioButton *directionRight_ = nullptr;
    QLabel *directionLabel_ = nullptr;
    // 「排版」卡第三行：段落缩进（只缩每段首行；竖版缩列首）。0 = 不缩进。
    // 可见标签与无障碍名均为「段落缩进」（项目约定：契约名不动）。
    QSpinBox *paragraphIndent_ = nullptr;
    QSpinBox *fontSize_ = nullptr;
    QSpinBox *fontSizeSigma_ = nullptr;
    QSpinBox *lineGap_ = nullptr;
    QSpinBox *lineGapSigma_ = nullptr;
    QSpinBox *wordSpacing_ = nullptr;
    QSpinBox *wordSpacingSigma_ = nullptr;
    QDoubleSpinBox *marginUp_ = nullptr;    // UI 单位毫米（20 px/mm）；ini/预设仍存像素
    QDoubleSpinBox *marginDown_ = nullptr;
    QDoubleSpinBox *marginLeft_ = nullptr;
    QDoubleSpinBox *marginRight_ = nullptr;
    QSpinBox *perturbX_ = nullptr;
    QSpinBox *perturbY_ = nullptr;
    QDoubleSpinBox *perturbTheta_ = nullptr;
    QSlider *inkJitter_ = nullptr;
    QLabel *inkJitterValue_ = nullptr;
    QSpinBox *seed_ = nullptr;   // 随机种子：0 = 每次随机，非 0 = 可复现同一笔迹
    QCheckBox *gridLayout_ = nullptr;
    QLabel *hintLabel_ = nullptr;
    QComboBox *preset_ = nullptr;
    QComboBox *formatCombo_ = nullptr;   // 输出格式：png / jpg / pdf（「保存结果」落盘用）
    QComboBox *dpiCombo_ = nullptr;      // 导出清晰度：150/300/600 DPI（「保存结果」的重渲染密度）

    PageStackView *pageView_ = nullptr;   // 纵向滑动多页预览
    QPlainTextEdit *text_ = nullptr;
    QLabel *countLabel_ = nullptr;
    // 「文字内容」标题行右端三个按键：填入示例 / 导入 TXT / DOCX / 清空
    QPushButton *sampleBtn_ = nullptr;
    QPushButton *importBtn_ = nullptr;
    QPushButton *clearBtn_ = nullptr;

    QPushButton *runBtn_ = nullptr;
    QPushButton *saveResultBtn_ = nullptr;   // 保存结果：选目录 + 多页序号命名落盘

    ParamBinder binder_{QStringLiteral("hwsim")};

    QString fontPath_;
    QString bgPath_;
    QString outDir_;
    QFont renderFont_;
    QImage background_;
    // 当前字体颜色（墨色）。界面上是一排平铺色块，但**参数仍是 ini / 预设里的
    // red / green / blue 三个键**（18 行预设格式要和参考软件互通，不能改成枚举）。
    // 出厂默认 = 参考站 ommcmm 的首个墨色「深黑」#263141。
    QColor inkColor_ = QColor(0x26, 0x31, 0x41);
    QVector<QImage> pages_;
    bool hasRendered_ = false;

    // 换纸代次：底图一变就 +1。渲染是异步的，若用户在渲染途中换了纸，
    // 回来的结果是在**旧纸**上画的，必须丢弃（否则新纸上会冒出旧纸的字迹）。
    int bgGeneration_ = 0;
    int renderGeneration_ = 0;

    ui::BackgroundJob<hwsim::Result> renderJob_;
    bool renderRunning_ = false;
    bool renderPending_ = false;

    // 「保存结果」的高清/印刷级导出渲染（与预览渲染分开跑，完成后走 writeExportFiles 落盘）
    ui::BackgroundJob<hwsim::Result> exportJob_;
    bool exportRunning_ = false;
    int exportGeneration_ = 0;           // 发起导出时的换纸代次：期间换了纸/底图就丢弃结果
    QString exportFmt_;                  // 导出渲染进行中的落盘意图（格式/目录）
    QString exportDir_;
};
