#pragma once

#include "app/ParamBinder.h"
#include "features/mosaic/Mosaic.h"
#include "ui/WorkbenchPage.h"

#include <QColor>
#include <QElapsedTimer>
#include <QFuture>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QSharedPointer>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include <atomic>

class CanvasInfoBar;
class FolderTreePanel;
class ImageCanvas;
class ParamCard;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;
class QWidget;

// 马赛克拼图（复刻 AndreaMosaic / 「图片以马赛克拼图生成」）
//   ┌───────────┬──────────────────────────────────────────┐
//   │           │ [画布与镶元][变形与匹配][输出][性能与高级]  │  ← 4 个 Tab，参数对齐原版设置文件
//   │ 目录树    ├──────────────────────────────────────────┤
//   │ (选源图)  │        预览画布（生成的马赛克）             │
//   │           ├──────────────────────────────────────────┤
//   │           │  马赛克图信息 + 画布工具条                  │
//   └───────────┴──────────────────────────────────────────┘
// 左侧目录树选「源图」（要被拼出来的那张大图）；素材库（一堆小照片）在参数卡片里选目录。
//
// 参数模型 1:1 对齐原版 `AndreaMosaicSettings12x9.txt` 的全部键（单位、样式 32 项、
// 变形位掩码、图像反差/细节、颜色权值、优先级、边框、输出与高级选项）。
//
// 生成分两档：
//   · **预览**（自动，参数改动停手 700ms 后触发）：把画布等比缩到长边 1600px 再拼，
//     调参数时能立刻看到结构变化，不占内存。
//   · **全尺寸**（点「生成马赛克」/「保存结果」）：按纸张 × 分辨率的真实像素生成。
// 两者用的是同一套算法与同一份素材库，只是画布尺寸不同。
class MosaicPage : public WorkbenchPage
{
    Q_OBJECT

public:
    explicit MosaicPage(QWidget *parent = nullptr);
    ~MosaicPage() override;

private slots:
    void onImageChanged(const QString &path);
    void onImagesChanged();
    void onRun();
    void onSaveResult();
    void onLibraryLoaded();
    void onBuildFinished();
    void onResetParams() override;   // 参数重置：确认后把本模块参数恢复为出厂默认
private:
    // ---- 构建：按「参数区 / 操作区 / 工作区 / 连接」四段拆开，便于定位 ----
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

    // ---- 参数 ----
    void applyParamsFromUi();
    void syncEnabledState();
    void onPaperChanged();
    void onBorderColorChanged();   // 选到「自定义」时弹取色器
    void syncBorderSwatch();       // 把当前生效的边框色画成「边框颜色」右边的色块
    void pickBorderColor();        // 点色块：弹取色器（选中即切到「自定义」）
    QColor borderColorFromUi() const;   // 当前界面选中的边框色（含「自定义」色）
    void onSizeUnitChanged();      // 选到「蒙板图」时提示选图
    void pickMask();               // 选蒙板图
    void loadMask();               // 读蒙板并算出尺寸/块数/最大区域
    void syncMaskButton();         // 按 params_.maskPath / maskImage_ 刷新蒙板按钮文案
    void analyzeMaskStats();       // 重新分割蒙板（画布裁剪变了才需要重跑）
    void pickTileFolder();
    void setTileFolder(const QString &dir);
    void setOutDir(const QString &dir);
    void syncExcludeDirsButton();   // 按 excludeDirs_ 刷新「排除目录…」按钮文案
    QString outputDir() const;
    QString outputPath() const;
    // 预览用的参数：画布等比缩小到长边 kPreviewMaxEdge，其余设置原样
    algo::MosaicParams previewParams() const;

    // ---- 参数预设（原版 Save Default Values / AndreaMosaicSettings*.txt）----
    // 出厂预设复刻参考软件「载入/保存设置」下拉的那几项，随软件分发放在 <exe>/data/<模块>/presets/system（只读）；
    // 用户「另存为…」的预设放在 data/ 里（可删）。下拉项的 userData = 预设文件绝对路径。
    void refreshPresets();         // 把出厂 + 用户预设刷进下拉
    void savePreset();             // 「另存为…」：给当前全部参数起个名字存下来
    void loadPreset();             // 下拉选中即调用：把该预设套到界面上（选中占位项时静默返回）
    void deletePreset();           // 删掉下拉里选中的预设（出厂预设拒绝）
    // 参数预设的存放目录：出厂 <exe>/data/mosaic/presets/system、用户 <exe>/data/mosaic/presets/user
    static QString presetDir();
    static QString factoryPresetDir();
    static QString presetFile(const QString &name);

    // ---- 素材库 ----
    void ensureLibrary();          // 镶元尺寸变了才重新载入
    void wakeLibrary();            // 用户真的要用素材库了（选源图 / 点生成…）才允许自动载
    void startLibraryLoad();
    // 库还没载好就点了生成 / 保存：先补载，载完自动接着跑这一次
    bool buildAfterLibraryLoad(bool thenSave);

    // ---- 生成 ----
    void schedulePreview();
    void startBuild(bool full);
    void setBusy(bool busy);
    bool doSave();
    // 附加产物（对应原版的 IndividualTiles / SplitMosaic / CreateMaskFile），
    // 返回生成物的简短描述，空串表示没生成
    QString saveIndividualTiles(const QString &dir);
    QString saveSplitPieces(const QString &dir);
    QString saveMaskFile(const QString &dir);
    // 把本次用到的素材清单写进素材目录（原版 TileListSave）
    void writeTileList();

    void updateInfo();
    void updateSourceView();
    // 把当前参数对应的「布局框架」画到预览图上（复刻参考软件：改参数即在图片上
    // 显示镶元的格子）。画布上显示的是成品 → 用生成它的那份参数；显示的是源图 →
    // 用当前参数。两个坐标系的换算见实现。
    void refreshOverlay();
    // 「网格」开关的控件在画布标题行（不是参数卡片），binder_ 只按值读写 showGrid_，
    // 所以读设置 / 载预设 / 参数重置之后要把控件状态补回来。
    void syncGridToggle();
    // 「实时预览」开关同理（也在画布标题行，按值读写 livePreview_）。
    void syncLiveToggle();

    // ---- 参数持久化 ----
    // 绑定表 / 出厂默认值 / loading 守卫 / 重置确认框都交给 ParamBinder；
    // 这里只保留「把一份参数快照写回界面」这一步（它还要顺带刷纸张与可用状态）。
    void loadSettings();
    void saveSettings();
    void applyState(const QHash<QString, QVariant> &state);

    // 左 / 中
    FolderTreePanel *files_ = nullptr;
    ImageCanvas *canvas_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;
    QLabel *infoLabel_ = nullptr;      // 马赛克图信息（富文本两列表格）
    QComboBox *infoUnit_ = nullptr;    // 信息面板的显示单位：像素 / 英寸 / 厘米 / 块镶元
    QString fmtLen(int px) const;      // 按 infoUnit_ 把像素格式化带单位
    // 「分辨率」是档位下拉（可自定义输入）：停在自定义/空输入框时读出来是 -1，
    // 这时回退到 params_.resolution（上一次生效的值）。
    int resolutionValue() const;
    // 单位由档位决定（档位自带 DPI / PPI 分组）—— 没有单独的「单位」控件。
    // 手输值不含单位时沿用 resUnitSel_（最后选中的那一组）。
    algo::ResUnit resolutionUnit() const;
    // 把「分辨率」框内右侧的小字单位刷成当前组的（DPI / PPI）。
    void refreshResUnit();

    // ---- 参数控件（分组顺序与左侧功能栏的分区一致）----

    // 分区① 画布与镶元
    QComboBox *sizeUnit_ = nullptr;
    QComboBox *paper_ = nullptr;
    QDoubleSpinBox *sizeW_ = nullptr;
    QDoubleSpinBox *sizeH_ = nullptr;
    QComboBox *resolution_ = nullptr;   // 原版 combo#2：档位只有数字，单位画在框内右侧
    QLabel *resUnitLabel_ = nullptr;    // 上面那个框内右侧的小字淡化单位（DPI / PPI）
    algo::ResUnit resUnitSel_ = algo::ResUnit::Ppi;   // 当前档位所在组的单位（手输时沿用）
    QComboBox *tileUnit_ = nullptr;
    QDoubleSpinBox *tileSize_ = nullptr;
    QComboBox *pattern_ = nullptr;
    QComboBox *tileAspect_ = nullptr;   // 4:3 / 3:2 / 16:9 / 1:1
    QPushButton *maskBtn_ = nullptr;    // 选蒙板图（sizeUnit == 蒙板文件 时启用）
    QLabel *canvasHint_ = nullptr;      // 「画布尺寸」卡的底部提示（蒙板模式下换口径）
    QImage maskImage_;                  // 蒙板图缓存（改路径才重读）
    QString maskLoaded_;                // maskImage_ 对应的路径
    QSize maskAnalyzedFor_;             // 上次分割用的画布尺寸（变了才重跑）
    // 下面五个是「档位下拉 + 可直接输入」的可编辑下拉框（见 MosaicPage.cpp 的 numCombo）
    QComboBox *halfTile_ = nullptr;
    QComboBox *quarterTile_ = nullptr;
    QComboBox *dupLimit_ = nullptr;
    QComboBox *dupSpacing_ = nullptr;
    QComboBox *colorChange_ = nullptr;
    QComboBox *colorPriority_ = nullptr;

    // Tab2 变形与匹配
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
    QCheckBox *useAllImages_ = nullptr;
    QSpinBox *wRed_ = nullptr;
    QSpinBox *wGreen_ = nullptr;
    QSpinBox *wBlue_ = nullptr;
    QSpinBox *mediumDetail_ = nullptr;

    // Tab3 输出
    QPushButton *outDirBtn_ = nullptr;
    QLineEdit *suffix_ = nullptr;
    QComboBox *fileFormat_ = nullptr;
    QComboBox *borderColor_ = nullptr;
    QPushButton *borderSwatch_ = nullptr;           // 「边框颜色」右边的实时色块
    QColor borderCustom_ = QColor(120, 120, 120);   // 「自定义」选出来的颜色
    QComboBox *borderUnit_ = nullptr;
    QDoubleSpinBox *borderSize_ = nullptr;
    QCheckBox *individualTiles_ = nullptr;
    QCheckBox *splitMosaic_ = nullptr;
    QComboBox *splitUnit_ = nullptr;    // 分割的宽高口径：像素 / 镶元数 / 行列数
    QSpinBox *splitW_ = nullptr;
    QSpinBox *splitH_ = nullptr;
    QCheckBox *createMaskFile_ = nullptr;

    // Tab3 输出与高级：性能
    QSpinBox *threadCount_ = nullptr;
    QSpinBox *memoryMax_ = nullptr;
    QComboBox *priority_ = nullptr;
    QCheckBox *tileListLoad_ = nullptr;
    QCheckBox *tileListSave_ = nullptr;
    QComboBox *tileDirMode_ = nullptr;  // 含子目录 / 仅本目录 / 排除指定
    QPushButton *excludeDirBtn_ = nullptr;
    QStringList excludeDirs_;

    // Tab1 画布与镶元：素材与预设（预设组自 2026-10-07 起在 Tab1）
    QComboBox *preset_ = nullptr;       // 选中即刻生效（原「载入」按钮已取消）
    QPushButton *presetSaveBtn_ = nullptr;
    QPushButton *presetDelBtn_ = nullptr;
    QCheckBox *autoSave_ = nullptr;     // 原版「Save Default Values」的自动化版本

    // Tab3 素材目录按钮（跟输出目录分开）
    QPushButton *tileDirBtn_ = nullptr;

    // 运行
    QPushButton *runBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    QProgressBar *progress_ = nullptr;   // 在「预览」标题行右端（CanvasPane::progressBar）
    QPushButton *gridToggle_ = nullptr;  // 预览图上「布局框架」的显示开关
    bool showGrid_ = true;               // 与 gridToggle_ 同步（binder_.bindValue 读写它）
    QPushButton *liveToggle_ = nullptr;  // 「实时预览」开关：关掉后改参数不自动出图
    bool livePreview_ = false;           // 与 liveToggle_ 同步（binder_.bindValue 读写它）

    // ---- 参数持久化绑定表 ----
    // 所有参数都登记在 ParamBinder 里（buildXxxCard() 里逐项 binder_.bind）。
    // 键名与 config/mosaic.ini、参数预设文件一一对应。
    ParamBinder binder_{QStringLiteral("mosaic")};

    algo::MosaicParams params_;
    QSharedPointer<algo::MosaicLibrary> lib_;
    QString tileDir_;
    QString outDir_;
    QString curPath_;
    QImage srcImage_;              // 源图（已按 2400 长边载入 —— 算法内部也只用到 2400）
    QImage result_;                // 最近一次生成的马赛克
    bool resultIsFull_ = false;    // result_ 是否是「按当前参数的全尺寸」结果
    // 生成 result_ 那次用的参数（预览档或全尺寸档）。预览图上的「布局框架」要按它算 ——
    // 预览会把画布等比缩小，用当前参数算出来的格子数和画面上那张图对不上。
    algo::MosaicParams builtParams_;
    // 正在跑的那次生成用的参数，跑完成功才提交给 builtParams_
    algo::MosaicParams buildParams_;
    // 最近一次生成的明细，供「保存独立镶元」使用
    QVector<algo::MosaicPlacement> placements_;
    // 最近一次落盘路径 —— saveXxx(dir) 的签名里只有目录，附加产物要靠它拼文件名
    QString lastSavedPath_;
    // 「输出位置与格式」卡底部的实时示例说明（子目录 / 文件名模式 / 后缀变了都跟着变）
    QComboBox *outMode_ = nullptr;      // 输出方式：0 原路径重命名 / 1 指定路径
    QLabel *outputHint_ = nullptr;
    int outMode() const;
    void refreshOutDirButton();   // 目录按钮跟随输出方式启用 / 改名（口径同批量压缩页）
    void updateOutputHint();

    QSize libTileSize_;            // 素材库当前按哪个镶元尺寸载入的

    // 同一时刻只允许一个后台任务在跑，后来的请求排队 —— 避免 QFutureWatcher
    // 被 setFuture 换掉之后，旧任务的 finished 又回来读新任务的结果（会卡住 UI 线程）。
    bool libLoading_ = false;
    bool libReloadPending_ = false;
    bool building_ = false;        // 有一次生成（预览或全尺寸）在跑
    bool fullBuild_ = false;       // 正在跑的那次是全尺寸
    bool saveAfterBuild_ = false;  // 生成完接着保存

    // 素材库不再在进模块时自动扫描（用户反馈：点进来就看到进度条在跑，像出了 bug）。
    // libWake_ = 用户已经明确要用素材库（选源图 / 选素材目录 / 开实时预览 / 点生成），
    // 之后 ensureLibrary() 才允许起载库任务。
    bool libWake_ = false;
    // 点「生成马赛克」/「保存结果」时库还没载好 → 先补载，载完自动把这一次补跑掉
    bool buildAfterLib_ = false;

    // 当前这次生成的 future。QFutureWatcher 被 setFuture 换成新任务后，
    // 旧任务的 finished 仍可能迟到；回调里必须先确认「它已经跑完」再读结果，
    // 否则 result() 会阻塞 UI 线程去等新任务结束。
    QFuture<algo::MosaicResult> buildFuture_;

    QSharedPointer<std::atomic_bool> libCancel_;
    QSharedPointer<std::atomic_bool> cancel_;   // 当前这次生成的取消标志
    QSharedPointer<std::atomic_int> progressVal_;
    QFutureWatcher<QSharedPointer<algo::MosaicLibrary>> *libWatcher_ = nullptr;
    QFutureWatcher<algo::MosaicResult> *buildWatcher_ = nullptr;
    QTimer *pollTimer_ = nullptr;
    QElapsedTimer timer_;
};
