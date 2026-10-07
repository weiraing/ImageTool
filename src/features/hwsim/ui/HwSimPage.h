#pragma once

#include "app/ParamBinder.h"
#include "features/hwsim/HwSim.h"
#include "ui/WorkbenchPage.h"

#include <QFont>
#include <QFuture>
#include <QFutureWatcher>   // 模板类，无法前置声明
#include <QHash>
#include <QImage>
#include <QVariant>
#include <QVector>

class ImageCanvas;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTimer;

// 手写模拟：把文字用手写体渲染到纸张底图上，模拟真人手写。
// 复刻自 F:\WinTools\X-效率文档\手写模拟（底层是 handright 库），界面按本项目四区骨架重排：
//
//   ┌──────────────────────────────────────────────────────────────┐
//   │ [字体与纸张][排版与笔迹]                          ┌─────────┐ │
//   │ ┌──────────┐┌──────────┐┌──────────┐              │生成预览 │ │
//   │ │ 卡片     ││ 卡片     ││ 卡片     │              │导出图片 │ │
//   │ └──────────┘└──────────┘└──────────┘              │参数重置 │ │
//   │                                                   │打开目录 │ │
//   ├───────────────────────────────────────────────────┴─────────┤
//   │        工作区：左 = 预览画布   │   右 = 文字输入            │
//   └──────────────────────────────────────────────────────────────┘
//
// ⚠️ **每个 Tab 3 张卡，不要加到 4 张**：卡片宽度 = 可用宽 / 卡数，4 张时每张只剩 ~224px，
//    成对行里「4 汉字标签 + 68px 数字框」会顶出卡片右边框（数字框的上下箭头被裁掉，Qt 不报错）。
//    3 张卡时每张 ~302px 才放得下。详见 buildParamPages() 顶部注释与 memory/MEMORY.md。
//
// 参数与参考软件一一对应（16 个数值字段 + 字体/背景两个路径），
// 参数预设文件沿用参考软件的 18 行纯文本格式，可直接互相读取。
class HwSimPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit HwSimPage(QWidget *parent = nullptr);
    ~HwSimPage() override;

    void loadInitialFiles(const QStringList &paths);

private slots:
    void onRender();
    void onRenderFinished();
    void onExport();
    void onResetParams() override;
    void onPickFont();
    void onPickBackground();
    void onPickInkColor();
    void onFontComboChanged(int index);
    void onBgComboChanged(int index);
    void onPresetChanged(int index);
    void onPresetSave();
    void onPresetDelete();

private:
    // ---- 构建：构造函数按「参数区 / 操作区 / 工作区 / 连接」四段拆开，便于定位 ----
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();

    // ---- 参数 ↔ 界面 ----
    hwsim::Params paramsFromUi() const;
    bool refreshFontFromPath();         // 按 fontPath_ 重新加载字体
    bool refreshBackgroundFromPath();   // 按 bgPath_ 重新读取底图
    void updateDerivedHints();          // 行距 / 可排行数等即时提示
    void syncInkSwatch();

    // ---- 内置素材（<exe>/data/hwsim 的 fonts / backgrounds，随软件分发）----
    // 重建「内置字体 / 内置底图」两个下拉，并把当前文件选中
    // （当前文件不在内置素材里时，会在首位插一条「（自选）」）
    void refreshAssetCombos();
    // 把「当前选中的素材全名」写进下拉框 tooltip —— 卡片窄时下拉会显示省略号
    void syncAssetComboTips();

    // ---- 参数预设（沿用参考软件的 18 行格式）----
    QString presetDir() const;
    void refreshPresets();
    QString resolveAssetPath(const QString &path) const;
    bool loadPresetFile(const QString &file);
    bool savePresetFile(const QString &file) const;

    // ---- 参数持久化 ----
    // 骨架统一交给 ParamBinder（绑定表 + 缺省回退 + loading 守卫 + 重置确认框）
    void loadSettings();
    void saveSettings();
    // 把一份参数快照写回界面（预设加载也走这里，所以它同时要处理字体/底图/输出目录）
    void applyState(const QHash<QString, QVariant> &state);
    // 单独处理三个路径类参数：字体、底图、导出目录
    void applyPaths(const QHash<QString, QVariant> &state);

    void setBusy(bool busy);
    void showPage(int index);

    // ---- 参数控件（容器由 WorkbenchPage 持有）----
    QComboBox *fontCombo_ = nullptr;
    QPushButton *fontBtn_ = nullptr;
    QComboBox *bgCombo_ = nullptr;
    QPushButton *bgBtn_ = nullptr;
    QSpinBox *inkR_ = nullptr;
    QSpinBox *inkG_ = nullptr;
    QSpinBox *inkB_ = nullptr;
    QPushButton *inkBtn_ = nullptr;
    QSpinBox *fontSize_ = nullptr;
    QSpinBox *fontSizeSigma_ = nullptr;
    QSpinBox *lineGap_ = nullptr;
    QSpinBox *lineGapSigma_ = nullptr;
    QSpinBox *wordSpacing_ = nullptr;
    QSpinBox *wordSpacingSigma_ = nullptr;
    QSpinBox *marginUp_ = nullptr;
    QSpinBox *marginDown_ = nullptr;
    QSpinBox *marginLeft_ = nullptr;
    QSpinBox *marginRight_ = nullptr;
    QSpinBox *perturbX_ = nullptr;
    QSpinBox *perturbY_ = nullptr;
    QDoubleSpinBox *perturbTheta_ = nullptr;
    QSpinBox *seed_ = nullptr;   // 随机种子：0 = 每次随机，非 0 = 可复现同一笔迹
    QCheckBox *gridLayout_ = nullptr;
    QLabel *hintLabel_ = nullptr;
    QComboBox *preset_ = nullptr;
    QPushButton *outDirBtn_ = nullptr;

    // ---- 工作区 ----
    ImageCanvas *canvas_ = nullptr;
    QPlainTextEdit *text_ = nullptr;
    QLabel *countLabel_ = nullptr;
    QWidget *pageRow_ = nullptr;    // 页码切换行（只在多页时显示）
    QComboBox *pageCombo_ = nullptr;

    // ---- 操作区 ----
    QPushButton *runBtn_ = nullptr;
    QPushButton *exportBtn_ = nullptr;

    // ---- 运行时状态 ----
    // 参数持久化（绑定表在 buildParamPages() 里填）
    ParamBinder binder_{QStringLiteral("hwsim")};

    QString fontPath_;      // 当前字体文件（绝对路径）
    QString bgPath_;        // 当前底图（绝对路径）
    QString outDir_;        // 导出目录（用户选的路径，参数重置时保留）
    QFont renderFont_;      // 已加载的字体（pixelSize 跟随字号）
    QImage background_;     // 底图原图
    QVector<QImage> pages_; // 最近一次渲染结果
    int previewPage_ = 0;
    bool hasRendered_ = false;

    QFuture<hwsim::Result> future_;
    QFutureWatcher<hwsim::Result> *watcher_ = nullptr;
    bool renderRunning_ = false;
    bool renderPending_ = false;
};
