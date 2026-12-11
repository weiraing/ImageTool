#pragma once

#include "app/ParamBinder.h"
#include "features/improcess/ImProcess.h"
#include "ui/SidebarPage.h"

#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QSize>
#include <QStringList>

#include <memory>

class CanvasPane;
class CanvasInfoBar;
class CompareCanvas;
class ImageListPanel;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QResizeEvent;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTemporaryDir;
class QToolButton;
template<typename T> class QFutureWatcher;

// 图像处理：左列三段（照超分页版式）—— 预览标题行 / 列表⇄画布 / 图片列表标题行 + 信息展示区；右栏一张参数页签。
// 流程：加图 → 双击某张 → 按当前参数只算这一张（防抖 150ms）→ 画布出前后对比 → 「开始处理」一次成批。
// 参数全部同时生效（没有「选一个功能」的假页签）：尺寸 / 压缩 / 效果 / 定位 四组。
class ImProcessPage : public SidebarPage
{
    Q_OBJECT

public:
    explicit ImProcessPage(QWidget *parent = nullptr);
    ~ImProcessPage() override;

    void loadInitialFiles(const QStringList &paths) override;
    void onPageDeactivated() override;

    // 门禁读缝（tools/paramgate.cpp）：绑定表 + 控件当前值聚合出的参数。
    ParamBinder &paramBinder() { return binder_; }
    algo::ImProcessParams collectParams();

    // 六档操作的说明（原版表格右列）：下拉条目提示 / 收起态提示 / 帮助钮三处唯一源。
    static QString actionDescription(algo::ImAction act);

    struct PreviewResult {
        QString src;
        QString dst;
        QString error;
        QString archiveName;
        qint64 bytes = 0;
        qint64 beforeBytes = 0;
        QSize dims;
        int gen = 0;
    };

protected:
    void loadSettings();
    void saveSettings() override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();

    void applyParamsFromUi();
    void refreshEnabled();
    void refreshFormatHint();
    void refreshActionHelp();
    void refreshDestinationItems(const QString &keepText);
    void setDestinationText(const QString &text);
    void chooseDestination();
    void showMaskHelp();
    // 原版「效果」页的两颗参数钮：水印 / 边框对话框，直接改 params_ 对应字段。
    void showWatermarkDialog();
    void showBorderDialog();
    // 滑块搬到 v 但不发 valueChanged（「实际按 100 编码」的两档用它同步显示）
    void setQualitySilently(int v);
    // 两颗格式单选钮 → 枚举（applyParams / 置灰 / 说明三处共用）
    algo::ImFormat chosenFormat() const;
    // 保持宽高比：from 的值变了就按 srcSize_ 推 to（没有源图/未勾选/值为 0 时不动）
    void syncAspect(QSpinBox *from, QSpinBox *to, bool widthDriven);
    void requestPreview();
    void startPreview(const QString &path);
    void finishPreview();
    void onRun();
    void finishRun();
    void onCurrentImageChanged(const QString &path);
    void openPreview(const QString &path);
    void closePreview();
    void setPreviewOpen(bool on);
    void syncViewButtons();
    void refreshCurrentInfo();
    void showOutputInfo(const QString &detail);
    void showInfo(const QString &text, const QString &status = QString());

    ParamBinder binder_{QStringLiteral("improcess")};

    // 尺寸调节（百分比 / 像素 两档互斥，各带自己那档的控件）
    QRadioButton *unitPercent_ = nullptr;
    QRadioButton *unitPixel_ = nullptr;
    QButtonGroup *unitGroup_ = nullptr;
    QSpinBox *width_ = nullptr;
    QSpinBox *height_ = nullptr;
    // 宽高之间的「保持宽高比」钮（出厂勾上）：改一边，另一边按源图比例跟
    QPushButton *lockRatio_ = nullptr;
    QSize srcSize_;              // 当前选中图的原始尺寸，比例同步的基准；无图时无效
    bool ratioSync_ = false;     // 正在互推，挡住反向触发
    QSlider *scale_ = nullptr;
    QLabel *scaleValue_ = nullptr;
    QComboBox *fit_ = nullptr;
    QComboBox *policy_ = nullptr;
    QComboBox *filter_ = nullptr;

    // 压缩
    QRadioButton *formatJpeg_ = nullptr;
    QRadioButton *formatPng_ = nullptr;
    QButtonGroup *formatGroup_ = nullptr;
    QRadioButton *qualityRadio_ = nullptr;
    QRadioButton *sizeRadio_ = nullptr;
    QButtonGroup *qualityGroup_ = nullptr;
    QSlider *quality_ = nullptr;
    QLabel *qualityValue_ = nullptr;
    QSpinBox *targetKb_ = nullptr;
    QCheckBox *keepQuality_ = nullptr;
    QCheckBox *progressive_ = nullptr;
    // 落盘后的无损优化：PNG 走 OptiPNG（带档位），JPEG 重排 Huffman 表
    QCheckBox *pngOptimize_ = nullptr;
    QComboBox *pngOptimizeLevel_ = nullptr;
    QLabel *pngOptimizeLevelLabel_ = nullptr;
    QCheckBox *jpegOptimize_ = nullptr;
    QLabel *formatHint_ = nullptr;
    // 「保持原始品质」/ PNG 无损都按质量 100 编码：滑块临时搬到 100 并记住原值，退出该状态再搬回
    bool qualityForced_ = false;
    int qualityBeforeForce_ = -1;

    // 效果
    QCheckBox *grayscale_ = nullptr;
    QCheckBox *sepia_ = nullptr;
    QCheckBox *invert_ = nullptr;
    QCheckBox *autoEnhance_ = nullptr;
    QCheckBox *adjustLevels_ = nullptr;   // 原版「调整亮度/对比度」总开关
    QSlider *brightness_ = nullptr;
    QLabel *brightnessValue_ = nullptr;
    QSlider *contrast_ = nullptr;
    QLabel *contrastValue_ = nullptr;
    QCheckBox *watermarkCheck_ = nullptr; // 原版「添加水印」
    QPushButton *watermarkBtn_ = nullptr; // 原版水印参数钮
    QCheckBox *borderCheck_ = nullptr;    // 原版「边框效果（画布大小）」
    QPushButton *borderBtn_ = nullptr;    // 原版边框参数钮
    QCheckBox *roundCheck_ = nullptr;     // 原版「圆边」勾选
    QSpinBox *roundSpin_ = nullptr;       // 圆边像素
    QCheckBox *rotateEnabled_ = nullptr;  // 原版「旋转图像」
    QComboBox *rotate_ = nullptr;
    QCheckBox *flipH_ = nullptr;          // 原版「水平翻转图像」
    QCheckBox *flipV_ = nullptr;          // 原版「垂直翻转图像」

    // 定位（照原版「目标」卡：操作 + 输出目录 + 模板命名 + 帮助）
    QComboBox *action_ = nullptr;
    QComboBox *dest_ = nullptr;
    QToolButton *actionHelp_ = nullptr;
    // 原版「模板命名」：只在「重命名」时出现在定位卡里（其余动作原版把它放在高级页签）
    QWidget *maskRow_ = nullptr;
    QLabel *maskLabel_ = nullptr;
    QComboBox *mask_ = nullptr;
    QToolButton *maskHelp_ = nullptr;
    QCheckBox *keepDate_ = nullptr;
    QPointer<QDialog> maskHelpDialog_;
    QHash<QWidget *, QString> savedTips_;
    QHash<int, QString> maskByAction_;   // 每个动作各自记住模板命名
    int lastAction_ = -1;
    QVector<ParamCard *> processCards_;   // 尺寸调节 / 压缩 / 效果：重命名档整块禁用
    QString destination_;
    QString outDir_;   // 老 ini 的目录键，destination 为空时兜底

    // 工作区
    ImageListPanel *files_ = nullptr;
    CompareCanvas *canvas_ = nullptr;
    CanvasPane *previewPane_ = nullptr;   // 左列上段：预览标题行 + 列表⇄画布
    QWidget *viewRow_ = nullptr;          // 预览标题行里的透镜/滑块/分屏三钮
    QStackedWidget *leftStack_ = nullptr;
    QLabel *infoName_ = nullptr;
    QLabel *infoCurrent_ = nullptr;
    QLabel *infoOutput_ = nullptr;
    QLabel *infoResult_ = nullptr;
    QPushButton *closePreviewBtn_ = nullptr;
    QToolButton *lensBtn_ = nullptr;    // 透镜视图
    QToolButton *sliderBtn_ = nullptr;  // 滑块视图（出厂）
    QToolButton *sideBtn_ = nullptr;    // 分屏视图
    CanvasInfoBar *statusBar_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    bool previewOpen_ = false;

    algo::ImProcessParams params_;

    // 单图试算（选中即跑）
    std::unique_ptr<QTemporaryDir> previewDir_;
    QFutureWatcher<PreviewResult> *previewWatcher_ = nullptr;
    int previewGen_ = 0;
    QString previewPath_;
    QElapsedTimer previewClock_;

    // 批量
    QFutureWatcher<PreviewResult> *runWatcher_ = nullptr;
    bool runActive_ = false;
    bool archiveMode_ = false;
    algo::ImAction archiveAction_ = algo::ImAction::Zip;
    QString archivePath_;
    std::unique_ptr<QTemporaryDir> archiveDir_;
};
