#pragma once

#include "app/ParamBinder.h"
#include "features/mosaic/Mosaic.h"
#include "ui/BackgroundJob.h"
#include "ui/SidebarPage.h"

#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QSharedPointer>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include <atomic>
#include <memory>

class CanvasInfoBar;
class ImageListPanel;
class ImageCanvas;
class ParamCard;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;
class QToolButton;
class QWidget;

class RunOverlay;

namespace ui { class OutputCard; }   // 五页共用的「输出卡」深模块（src/ui/widgets/OutputCard.h）

// 马赛克拼图页（复刻 AndreaMosaic）：SidebarPage 通用版式 —— 左列「上预览 / 下图片列表」+ 右参数区（3 个页签 + 卡片列）。
// 参数模型 1:1 对齐原版 AndreaMosaicSettings12x9.txt 的全部键。
class MosaicPage : public SidebarPage
{
    Q_OBJECT

public:
    explicit MosaicPage(QWidget *parent = nullptr);
    ~MosaicPage() override;

    // binder 表与 collect 是两条投影，加参数忘改下游没有任何东西会响；只读入口把投影冻成基线，运行期零影响。
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态
    algo::MosaicParams collectParams();

private slots:
    void onImageChanged(const QString &path);
    void onImagesChanged();
    void onRun();
    void onSaveResult();
    void onLibraryLoaded();
    void onBuildFinished();
    void onResetParams() override;
private:
    void buildParamPages();
    ParamCard *buildCanvasCard();
    ParamCard *buildTileCard();
    ParamCard *buildColorCard();
    ParamCard *buildVariantCard();
    ParamCard *buildMatchCard();
    ParamCard *buildOutputCard();
    ParamCard *buildExtraCard();
    ParamCard *buildPerfCard();
    ParamCard *buildPresetCard();
    void buildActions();
    void buildWorkArea();
    void wireSignals();

    void applyParamsFromUi();
    void syncEnabledState();
    void onPaperChanged();
    void onBorderColorChanged();
    void syncBorderSwatch();
    void pickBorderColor();
    QColor borderColorFromUi() const;
    void onSizeUnitChanged();
    void pickMask();
    void loadMask();
    void syncMaskButton();
    void analyzeMaskStats();
    void pickTileFolder();
    void setTileFolder(const QString &dir);
    void setOutDir(const QString &dir);
    void syncExcludeDirsButton();
    QString outputDir() const;
    QString outputPath() const;
    algo::MosaicParams previewParams() const;

    void refreshPresets();
    void savePreset();
    void loadPreset();             // 下拉选中即调用：把该预设套到界面上（选中占位项时静默返回）
    void deletePreset();
    static QString presetDir();
    static QString factoryPresetDir();
    static QString presetFile(const QString &name);

    void ensureLibrary();
    void wakeLibrary();
    void startLibraryLoad();
    bool buildAfterLibraryLoad(bool thenSave);

    void schedulePreview();
    void startBuild(bool full);

    void setBusy(bool busy);
    bool doSave();
    // 附加产物（对应原版的 IndividualTiles / SplitMosaic / CreateMaskFile）。
    QString saveIndividualTiles(const QString &dir);
    QString saveSplitPieces(const QString &dir);
    QString saveMaskFile(const QString &dir);
    // 把本次用到的素材清单写进素材目录（原版 TileListSave）
    void writeTileList();

    void updateInfo();
    void updateSourceView();
    // 把当前参数对应的「布局框架」画到预览图上（复刻参考软件：改参数即显示镶元格子）。
    void refreshOverlay();
    void syncGridToggle();
    void syncLiveToggle();

    // 绑定表 / 出厂默认 / loading 守卫 / 重置确认都交给 ParamBinder；这里只留「把快照写回界面」（顺带刷纸张与可用状态）。
    void loadSettings();
    void saveSettings() override;   // 基类统一落盘口径（见 WorkbenchPage.h）
    void applyState(const QHash<QString, QVariant> &state);

    ImageListPanel *files_ = nullptr;
    ImageCanvas *canvas_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;
    QLabel *infoLabel_ = nullptr;
    QComboBox *infoUnit_ = nullptr;
    algo::LenUnit infoUnitValue() const;
    QString fmtLen(int px) const;
    int resolutionValue() const;
    algo::ResUnit resolutionUnit() const;
    void refreshResUnit();


    QComboBox *sizeUnit_ = nullptr;
    QComboBox *paper_ = nullptr;
    QDoubleSpinBox *sizeW_ = nullptr;
    QDoubleSpinBox *sizeH_ = nullptr;
    QComboBox *resolution_ = nullptr;   // 原版 combo#2：档位只有数字，单位画在框内右侧
    QLabel *resUnitLabel_ = nullptr;
    algo::ResUnit resUnitSel_ = algo::ResUnit::Ppi;
    QComboBox *tileUnit_ = nullptr;
    QDoubleSpinBox *tileSize_ = nullptr;
    QComboBox *pattern_ = nullptr;
    QComboBox *tileAspect_ = nullptr;
    QPushButton *maskBtn_ = nullptr;
    QLabel *canvasHint_ = nullptr;      // 「画布尺寸」卡的底部提示（蒙板模式下换口径）
    QImage maskImage_;                  // 蒙板图缓存（改路径才重读）
    QString maskLoaded_;
    QSize maskAnalyzedFor_;
    QComboBox *halfTile_ = nullptr;
    QComboBox *quarterTile_ = nullptr;
    QComboBox *dupLimit_ = nullptr;
    QComboBox *dupSpacing_ = nullptr;
    QComboBox *colorChange_ = nullptr;
    QComboBox *colorPriority_ = nullptr;

    QCheckBox *vOriginal_ = nullptr;
    QCheckBox *vMirror_ = nullptr;
    QCheckBox *vFlipV_ = nullptr;
    QCheckBox *vRot90_ = nullptr;
    QCheckBox *vRot180_ = nullptr;
    QCheckBox *vRot270_ = nullptr;
    QCheckBox *vIntegral_ = nullptr;
    QComboBox *imageCompare_ = nullptr;
    QComboBox *imageDetail_ = nullptr;
    QComboBox *tileArea_ = nullptr;
    QComboBox *tileOrder_ = nullptr;
    QComboBox *processing_ = nullptr;
    QCheckBox *useAllImages_ = nullptr;
    QSpinBox *wRed_ = nullptr;
    QSpinBox *wGreen_ = nullptr;
    QSpinBox *wBlue_ = nullptr;
    QSpinBox *mediumDetail_ = nullptr;

    // Tab3 输出
    // 「输出位置与格式」整张卡（输出方式 / 后缀 / 格式 / 目录按钮 / 示例行）交给 ui::OutputCard。
    std::unique_ptr<ui::OutputCard> outCard_;
    QComboBox *fileFormat_ = nullptr;
    QComboBox *borderColor_ = nullptr;
    QPushButton *borderSwatch_ = nullptr;
    QColor borderCustom_ = QColor(120, 120, 120);
    QComboBox *borderUnit_ = nullptr;
    QDoubleSpinBox *borderSize_ = nullptr;
    QCheckBox *individualTiles_ = nullptr;
    QCheckBox *splitMosaic_ = nullptr;
    QComboBox *splitUnit_ = nullptr;    // 分割的宽高口径：像素 / 镶元数 / 行列数
    QSpinBox *splitW_ = nullptr;
    QSpinBox *splitH_ = nullptr;
    QCheckBox *createMaskFile_ = nullptr;

    QSpinBox *threadCount_ = nullptr;
    QSpinBox *memoryMax_ = nullptr;
    QComboBox *priority_ = nullptr;
    QCheckBox *tileListLoad_ = nullptr;
    QCheckBox *tileListSave_ = nullptr;
    QComboBox *tileDirMode_ = nullptr;
    QPushButton *excludeDirBtn_ = nullptr;
    QStringList excludeDirs_;

    QComboBox *preset_ = nullptr;
    QPushButton *presetSaveBtn_ = nullptr;
    QPushButton *presetDelBtn_ = nullptr;
    QCheckBox *autoSave_ = nullptr;     // 原版「Save Default Values」的自动化版本

    QPushButton *tileDirBtn_ = nullptr;

    QPushButton *runBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    // 处理进度走超分页同款的预览遮罩（RunOverlay），页头不再摆进度条。
    RunOverlay *runOverlay_ = nullptr;
    QToolButton *gridToggle_ = nullptr;
    bool showGrid_ = true;
    // 「实时预览」开关钮住在预览区标题行（2026-11-29 滑键改图标开关钮）；livePreview_ 是它的落盘值。
    QToolButton *liveToggle_ = nullptr;
    bool livePreview_ = false;

    // 所有参数登记在 ParamBinder（buildXxxCard 里逐项 bind），键名与 config/mosaic.ini、预设文件一一对应。
    ParamBinder binder_{QStringLiteral("mosaic")};

    algo::MosaicParams params_;
    QSharedPointer<algo::MosaicLibrary> lib_;
    QString tileDir_;
    QString curPath_;
    QImage srcImage_;
    QImage result_;
    bool resultIsFull_ = false;
    algo::MosaicParams builtParams_;
    // 正在跑的那次生成用的参数，跑完成功才提交给 builtParams_
    algo::MosaicParams buildParams_;
    QVector<algo::MosaicPlacement> placements_;
    // 最近一次落盘路径 —— saveXxx(dir) 的签名里只有目录，附加产物要靠它拼文件名
    QString lastSavedPath_;

    QSize libTileSize_;

    // 同一时刻只允许一个后台任务在跑，后来的请求排队 —— 避免旧任务的 finished 回来读新任务的结果（卡死 UI 线程）。
    bool libLoading_ = false;
    bool libReloadPending_ = false;
    bool building_ = false;
    bool fullBuild_ = false;
    bool saveAfterBuild_ = false;

    bool libWake_ = false;
    bool buildAfterLib_ = false;

    // 两个后台任务句柄（future + watcher + 「迟到的 finished」守卫 + 取消标志，见 ui/BackgroundJob.h）；
    // ⚠️ 两个后台 lambda 都**不捕获 this** ⇒ 页面析构只需置取消位，不必等收尾（等全尺寸生成会卡住界面）。
    ui::BackgroundJob<QSharedPointer<algo::MosaicLibrary>> libJob_;
    ui::BackgroundJob<algo::MosaicResult> buildJob_;

    QSharedPointer<std::atomic_int> progressVal_;
    QTimer *pollTimer_ = nullptr;
    QElapsedTimer timer_;
};
