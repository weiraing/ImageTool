#pragma once

#include "app/ParamBinder.h"
#include "features/seam/SeamCarve.h"
#include "ui/SidebarPage.h"

#include <QColor>
#include <QHash>
#include <QImage>
#include <QSharedPointer>
#include <QString>
#include <QVector>

#include <atomic>

class CanvasInfoBar;
class CanvasPane;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;
class EditCanvas;
class ImageListPanel;
class ParamCard;

// 内容感知缩放页（seam carving，引擎 = liblqr 0.4.0 网格形变，见 LqrCarver.h）。
// 版式 = SidebarPage 标准骨架（左列上预览/下列表 + 右参数区）；涂刷画布宿主 EditCanvas
// （掩码涂刷/圆环光标/局部重铺全套复用编辑页基础设施，画布泛化重载见 CanvasPane.h:22）。
// 处理形态 = 逐张只预览不写盘：结果按路径缓存，点「保存结果」才落盘；精确档逐帧把这张图本身换成求解中间态。
class SeamPage : public SidebarPage
{
    Q_OBJECT

public:
    explicit SeamPage(QWidget *parent = nullptr);

    // 门禁/外部读缝：当前 UI 值的引擎参数直通车（paramgate 契约；像素框无图时保持占位值）。
    seam::Params paramsFromUi() const;
    const ParamBinder &paramBinder() const { return binder_; }
    ParamBinder &paramBinder() { return binder_; }   // 探针要跑 apply(defaults()) 压回出厂态

protected:
    void saveSettings() override;
    void onResetParams() override;

private:
    // ═══ 装配（节律照 SidebarPage 子类：setShellModule → build* → captureDefaults →
    // wireSignals → apply(load)）═══
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();
    ParamCard *buildScaleCard();
    ParamCard *buildAnnotateCard();
    ParamCard *buildOptionCard();

    // ═══ 状态刷新 ═══
    // 百分比/像素两组行显隐 + 像素框随当前图重摆 + 目标尺寸提示行。
    void syncScaleRows();
    // 滑杆值 = 屏幕直径；按画布 zoom 换算成图像半径，保证不同尺寸图片视觉直径一致。
    void syncBrushRadius();
    // 画布装载：切图后台解码全分辨率 ARGB32（涂刷掩码必须原尺寸；迟到落地按路径丢弃）。
    void syncPreview(const QString &path);
    // 涂刷层 ↔ 画布掩码（含着色：保护绿/移除红）。层是页面工作状态，不落盘、无撤销。
    void storeMaskToLayer();
    void syncMaskToCanvas();
    void setActiveLayer(int id);
    void clearCurrentMasks();
    void refreshAnnotActions();
    // 批量运行 / 落地
    void onRun();
    void showLiveFrame(const QImage &frame);
    void onSaveResult();
    void syncRunStopButton();

    // 涂刷掩码对（Grayscale8，与图同尺寸；空 QImage = 该层没画过）。
    struct MaskPair {
        QImage protect;
        QImage remove;
    };

    ParamBinder binder_{QStringLiteral("seam")};

    // ═══ 工作区 ═══
    ImageListPanel *files_ = nullptr;
    EditCanvas *canvas_ = nullptr;
    CanvasPane *pane_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;
    QToolButton *fitBtn_ = nullptr;
    QToolButton *oneToOneBtn_ = nullptr;
    QToolButton *sourceToggleBtn_ = nullptr;
    QToolButton *showSeamsBtn_ = nullptr;

    // ═══ 卡片控件 ═══
    QButtonGroup *layerGroup_ = nullptr;   // 涂刷作用层（页面状态）
    QButtonGroup *selectGroup_ = nullptr;  // 选区工具（id 与 EditCanvas::SelectTool 同表，只列画笔/矩形）
    QWidget *brushRow_ = nullptr;
    QLabel *targetHint_ = nullptr;
    QSlider *percW_ = nullptr;
    QSlider *percH_ = nullptr;
    QSlider *brushSize_ = nullptr;
    QSpinBox *percSpinW_ = nullptr;
    QSpinBox *percSpinH_ = nullptr;
    QCheckBox *faceProtect_ = nullptr;
    QCheckBox *textDetect_ = nullptr;
    QCheckBox *fastMode_ = nullptr;
    QCheckBox *sequentialMode_ = nullptr;
    QPushButton *clearAnnotBtn_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;

    // ═══ 文档状态 ═══
    QString curPath_;                       // 当前预览路径（迟到解码丢弃判据）
    bool currentProcessed_ = false;         // 画布当前显示的是否为处理结果（保存钮门控）
    QHash<QString, MaskPair> masks_;        // 按图片路径的两层涂刷标注
    QHash<QString, QImage> results_;        // 处理结果缓存：只预览不写盘，按路径随列表切换
    QImage sourceOriginal_;                 // 最近一次处理前的原图（切换钮勾选态显示）
    QImage resultImage_;                    // 最近一次处理结果（切换钮常态显示）
    int activeLayer_ = -1;                  // -1 = 未选 / 0 = 保护 / 1 = 移除
    bool lastHasLayer_ = true;              // 光标同步哨兵：强制首次刷新

    // ═══ 批量运行态 ═══
    QSharedPointer<std::atomic_bool> runCancel_; // UI 停止 → 工作线程 → 缝裁循环
    QString runPath_;                            // 本轮起跑时的工作图，切图后不再回贴
    QImage preRunImage_;                         // 起跑前画布图（取消/失败时回原位）
    bool preRunProcessed_ = false;
    bool preRunSourceChecked_ = false;
    bool liveFrameShown_ = false;                // 本轮是否把中间帧贴上了画布
};
