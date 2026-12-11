#pragma once

#include "app/ParamBinder.h"
#include "features/edit/EditSession.h"
#include "features/edit/Filters.h"
#include "features/edit/ui/EditCanvas.h"

#include <QColor>
#include <QImage>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <memory>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QEvent;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

class CanvasInfoBar;
class ParamCard;

namespace edit { class SamEngine; }

class EditPage : public QWidget
{
    Q_OBJECT

public:
    // 顶部工具标签（= 控制区显示哪一套子功能）。
    // ⚠️ 枚举值 = toolGroup_ 的 id = controlStack_ 的页号 = defs[] 的下标，三处必须一起对齐。
    enum class Tool { Crop, Remove, Draw, Filter, Text };

    explicit EditPage(QWidget *parent = nullptr);
    ~EditPage() override;

    void loadInitialFiles(const QStringList &paths);

    // 连续改动走 300ms 防抖（touchParams），离散动作立即 saveSettings()，退出兜底见 closeEvent。
    void saveSettings();
    void flushParams() { saveSettings(); }
    void releaseTransientMemory();
    // AI 抹除跑完后起 15s 单次空闲定时：到点就还掉模型会话，避免几百 MB 常驻。
    void scheduleModelRelease();

    // 门禁探针用的口子：paramBinder 键表、takeParamSavePending（连续型接线判据）。
    ParamBinder &paramBinder() { return binder_; }
    const ParamBinder &paramBinder() const { return binder_; }
    bool takeParamSavePending();   // 返回「刚才是否在等」，并把防抖清掉（等价于它到期）
    int paramSaveCount() const { return saveCount_; }

signals:
    // 空态被点 → 主窗口去弹「打开图片」对话框（与六页同一条契约）
    void openImagesRequested();

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    // 撤销 / 重做快捷键（Ctrl+C / Ctrl+Z 撤销，Ctrl+Y 重做）。
    // ⚠️ 故意不用 QShortcut：那会把按键从焦点控件手里截走，QLineEdit 的 Ctrl+C 就复制不了。
    void keyPressEvent(QKeyEvent *event) override;
    // 全局过滤器，只为「按住空格临时平移」（见 .cpp 里 eventFilter 的注释）。
    // ⚠️ 装在 qApp 上、且自己判断「事件是不是本页子控件发的」—— 页面析构时必须摘掉。
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *buildToolBar();
    QWidget *buildCanvasArea();
    QWidget *buildControlArea();
    void buildControlPages();
    ParamCard *makeCropCard();
    ParamCard *makeRemoveCard();
    ParamCard *makeDrawCard();
    ParamCard *makeFilterCard();
    ParamCard *makeTextCard();
    void wireSignals();

    // binder 只登记「键 ↔ 控件」不负责存盘；接线在 wireSignals 末尾，口径同 saveSettings()。
    void bindParams();
    void setupParamSaving();    // 建 300ms 落盘防抖
    void touchParams();         // 连续改动 → 起防抖（载入设置期间自动跳过）
    void loadSettings();
    // 颜色的唯一真源是 drawColorValue_ / textColorValue_；下面两支把成员推给画布、色块、下拉。
    // syncCombo 恒用 QSignalBlocker，否则「切到自定义…」会再弹一次选色对话框。
    void syncDrawColorUi(bool syncCombo);
    void syncTextColorUi(bool syncCombo);
    int presetColorIndex(const QColor &c) const;

    void setTool(Tool t);
    Tool tool() const;
    void applyToolToCanvas();

    bool openImage(const QString &path);
    void refreshCanvas();
    void refreshInfoBar();
    void refreshHistoryState();
    void setBusy(bool busy);

    void onRemoveRun();
    void onCropApply();
    void onCropNewDrawFinished();
    void onRotate(int quarter);
    void onFlip(bool horizontal);
    void onFilterPreview();
    void clearFilterPreview();
    void onFilterApply();
    void onTextApply();
    void onUndo();
    void onRedo();
    void onSmartPromptChanged();
    void onOpenClicked();
    void onClearClicked();
    void onSaveClicked();
    void onSaveAsClicked();

    void onMaskChanged();
    void onMaskCommitted();
    // 勾了「选择完成后自动去除水印」时，一次选区确定就顺手跑一次移除。
    // 判据见 .cpp：只有**真的选出了东西**（mask 非空）才跑，免得橡皮在空白处蹭一下就弹提示框。
    void maybeAutoRemove();
    void onCropRectChanged(const QRectF &r);
    void onShapeFinished();
    void onTextBoxChanged(const QRectF &r);
    void onZoomChanged(double z);

    // 「移动」开关是否开着：开着 = 对图片只能平移，其余改图入口统一置灰。
    // ⚠️ 定义放在 .cpp：这里 QPushButton 只是前向声明，取不到 isChecked()。
    bool moveMode() const;
    // 裁剪框的初始取景：整图居中的 2/3。
    // ⚠️ 只用于「裁剪框重新出现」的场合；「重置」按钮是回到整张图，别把两件事混了。
    QRectF initialCropRect() const;
    // 把画布当前的选区记成一步可撤销的操作（没变化就不记，免得撤销栈里全是空步）
    void pushSelectionStep();
    void syncMaskFromSession();
    QImage renderShapeList(const QVector<EditCanvas::Shape> &shapes, const QSize &size) const;
    // 智能笔模型目录：models/sam/（沿用超分那套候选根目录，见 superres::defaultModelRoots）。
    // 找不到时返回空串，调用方负责报错。只在 GUI 线程调（纯路径查找，很快）。
    QString samModelDir() const;
    void refreshControlTitle();
    void refreshRemoveEnabled();
    // 「画笔大小」整行的显隐：抹除页 + 选中「画笔或橡皮」时出现（两种工具共用一个滑杆）。
    void refreshBrushSizeRow();
    void refreshCropFields();
    void syncZoomUi();
    // 把一步操作记进会话并刷新界面（旋转 / 翻转 / 裁剪 / 文字这类同步完成的步骤）。
    void commit(const edit::EditOp &op);
    double cropRatioValue(int index) const;

    QWidget *toolBar_ = nullptr;
    QButtonGroup *toolGroup_ = nullptr;

    EditCanvas *canvas_ = nullptr;

    QPushButton *miniUndo_ = nullptr;
    QPushButton *miniRedo_ = nullptr;
    QPushButton *miniMove_ = nullptr;
    QPushButton *miniRotL_ = nullptr;
    QPushButton *miniRotR_ = nullptr;
    QPushButton *miniFlipH_ = nullptr;
    QPushButton *miniFlipV_ = nullptr;
    QPushButton *miniFit_ = nullptr;
    QPushButton *miniOneToOne_ = nullptr;
    QSlider *zoomSlider_ = nullptr;
    QLabel *zoomLabel_ = nullptr;
    // 画布**下方**那一行的信息条（图名 · 尺寸 · 缩放 / 已抹除 · 用时 / 处理中）。
    // ⚠️ 必须是画布之外的独立一行，不能做成压在图片上的浮层。
    CanvasInfoBar *canvasBar_ = nullptr;

    QStackedWidget *controlStack_ = nullptr;
    QLabel *controlTitle_ = nullptr;
    QWidget *controlArea_ = nullptr;

    QComboBox *cropRatio_ = nullptr;
    QSpinBox *cropW_ = nullptr;
    QSpinBox *cropH_ = nullptr;
    QPushButton *cropApply_ = nullptr;

    QPushButton *clearImage_ = nullptr;
    QPushButton *saveImage_ = nullptr;

    QButtonGroup *removeGroup_ = nullptr;
    QButtonGroup *selectGroup_ = nullptr;
    // 画笔**直径**的滑杆（2..100，出厂 50）。⚠️ 画布要的是半径 → 消费处 /2。
    QSlider *brushSize_ = nullptr;
    QLabel *brushSizeLabel_ = nullptr;   // 「画笔大小/橡皮大小」随选中工具切换的文字
    // 「画笔大小」那**一整行**的容器（名称 + 滑杆 + 数值）。整体 setVisible 才能连行间距一起收掉。
    QWidget *brushSizeRow_ = nullptr;
    QSpinBox *removeDilate_ = nullptr;
    // 「修补时添加辅助选区」：AI 抹除四档共用的辅助洞开关（出厂勾选，落盘键 auxHole）。
    // ⚠️ 仅 AI 模式可勾，非 AI 置灰（见 refreshRemoveEnabled）。
    QCheckBox *auxHole_ = nullptr;
    // 「选择完成后自动去除水印」，出厂不勾选。
    // ⚠️ 这个勾选会落盘（键 autoRemove）：用户勾过之后下次启动保持勾着，别按「每次都不勾」改。
    QCheckBox *autoRemove_ = nullptr;
    QPushButton *removeRun_ = nullptr;
    QPushButton *maskClear_ = nullptr;
    QLabel *removeInfo_ = nullptr;

    QButtonGroup *drawGroup_ = nullptr;
    QComboBox *drawColor_ = nullptr;
    QPushButton *drawColorSwatch_ = nullptr;
    QSpinBox *drawWidth_ = nullptr;
    QLabel *drawInfo_ = nullptr;

    QComboBox *filterCombo_ = nullptr;
    QSlider *filterIntensity_ = nullptr;
    QLabel *filterIntensityLabel_ = nullptr;
    QCheckBox *autoEnhance_ = nullptr;
    QPushButton *filterApply_ = nullptr;

    QLineEdit *textInput_ = nullptr;
    QComboBox *textFont_ = nullptr;
    QSpinBox *textSize_ = nullptr;
    QComboBox *textColor_ = nullptr;
    QPushButton *textColorSwatch_ = nullptr;
    QCheckBox *textShadow_ = nullptr;
    QPushButton *textApply_ = nullptr;
    QLabel *textInfo_ = nullptr;

    // ⚠️ 工具标签故意不落盘：它是工作状态，外部自动化假设进来停在「裁剪」页。
    ParamBinder binder_{QStringLiteral("edit")};
    QTimer *saveTimer_ = nullptr;      // 300ms 落盘防抖（setupParamSaving 建）
    QTimer *modelIdleTimer_ = nullptr; // 模型会话空闲释放（scheduleModelRelease 懒建）
    int saveCount_ = 0;                // 真正写盘了几次（门禁 B 段的判据，见上面 paramSaveCount）
    // 颜色的唯一真源（预设色 / 自定义色都写这两个成员，不再从色块的 palette 里反读）
    QColor drawColorValue_;
    QColor textColorValue_;

    edit::EditSession session_;
    QString curPath_;
    // 智能笔引擎（MobileSAM）。shared_ptr：异步任务要跨线程持有，页面可能先析构。
    // ⚠️ 只在工作线程里创建 / 使用（SamEngine 不是线程安全的，靠 busy_ 保证同时只有一个任务）。
    std::shared_ptr<edit::SamEngine> sam_;
    bool busy_ = false;
    // 光标是否正被本页压着（set/restore 必须严格配对，见 setBusy）
    bool cursorOverridden_ = false;
    bool loading_ = false;
    bool ignoreCropFields_ = false;        // 代码回填裁剪宽高时，别把用户输入当改动
    bool ignoreCropRatioApply_ = false;    // 重新画框回落「自由」时，别让比例槽再改框
    bool ignoreFilterCombo_ = false;
    QImage filterPreview_;
    bool filterPreviewOn_ = false;
    // 滤镜预览防抖 + 序号过期丢弃：全图逐像素链（autoEnhance+applyFilter）拖滑杆逐 tick 重算
    // 会冻住界面 —— 预览统一 150ms 防抖 + 线程池计算，序号比对丢迟到结果（见 wireSignals/onFilterPreview）
    QTimer *filterPreviewTimer_ = nullptr;
    quint64 filterPreviewSeq_ = 0;
    QString openPending_;                  // 后台解码中的路径：迟到落地丢弃判据（openImage）
    QTimer *busyTimer_ = nullptr;
    qint64 busyStartMs_ = 0;
};

Q_DECLARE_METATYPE(EditCanvas::Shape)
