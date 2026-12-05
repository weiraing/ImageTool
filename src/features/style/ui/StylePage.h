#pragma once

#include "app/ParamBinder.h"
#include "features/style/EdgeDetect.h"
#include "features/style/TriangleArt.h"
#include "ui/SidebarPage.h"

#include <QColor>
#include <QHash>
#include <QImage>
#include <QSharedPointer>
#include <QString>

#include <atomic>
#include <memory>

class CanvasInfoBar;
class CanvasPane;
class ImageCanvas;
class ImageListPanel;
class ParamBinder;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;
class QToolButton;
class QWidget;
class ParamCard;

class StylePage : public SidebarPage
{
    Q_OBJECT

public:
    enum class StyleType { None = -1, LineArt = 0, Triangle = 1 };

    explicit StylePage(QWidget *parent = nullptr);

    ParamBinder &paramBinder() { return binder_; }
    stylize::Params paramsFromUi() const;
    triangleart::Params triangleParamsFromUi() const;
    StyleType styleTypeFromUi() const;

    static QString saveFilterString();
    static QString saveFormatFor(const QString &path, const QString &selectedFilter);
    static QImage imageForSave(const QImage &src, const QString &format);

protected:
    void saveSettings() override;
    void onResetParams() override;

private:
    void buildParamPages();
    void buildActions();
    void buildWorkArea();
    void wireSignals();
    void selectStyleType(int id);
    void invalidatePreview();
    void syncTypeIcons();
    void syncTypeVisibility();
    QString resultSuffix() const;
    void syncMethodRows();
    void syncSwatches();
    void applyPreset(const QColor &edge, const QColor &bg, int edgeMode, int bgMode);
    void schedulePreview();
    void runPreview();
    void syncPreview(const QString &path);
    void onRun();
    void onSaveResult();
    void refreshActionLabels();

    ParamBinder binder_;
    ImageListPanel *files_ = nullptr;
    ImageCanvas *canvas_ = nullptr;
    CanvasPane *pane_ = nullptr;
    CanvasInfoBar *canvasBar_ = nullptr;

    ParamCard *methodCard_ = nullptr;
    ParamCard *thresholdCard_ = nullptr;
    ParamCard *styleCard_ = nullptr;
    ParamCard *triangleCard_ = nullptr;
    QButtonGroup *typeGroup_ = nullptr;
    QToolButton *lineArtTypeBtn_ = nullptr;
    QToolButton *triangleTypeBtn_ = nullptr;
    QLabel *typeHint_ = nullptr;

    QDoubleSpinBox *triBlurSpin_ = nullptr;
    QSlider *triBlurSlider_ = nullptr;
    QDoubleSpinBox *triSobelSpin_ = nullptr;
    QSlider *triSobelSlider_ = nullptr;
    QDoubleSpinBox *triPointsSpin_ = nullptr;
    QSlider *triPointsSlider_ = nullptr;
    QDoubleSpinBox *triRateSpin_ = nullptr;
    QSlider *triRateSlider_ = nullptr;
    QDoubleSpinBox *triBlurFactorSpin_ = nullptr;
    QSlider *triBlurFactorSlider_ = nullptr;
    QDoubleSpinBox *triEdgeFactorSpin_ = nullptr;
    QSlider *triEdgeFactorSlider_ = nullptr;
    QDoubleSpinBox *triMaxPointsSpin_ = nullptr;
    QSlider *triMaxPointsSlider_ = nullptr;
    QDoubleSpinBox *triNoiseSpin_ = nullptr;
    QSlider *triNoiseSlider_ = nullptr;
    QDoubleSpinBox *triStrokeSpin_ = nullptr;
    QSlider *triStrokeSlider_ = nullptr;
    QComboBox *triWireframeCombo_ = nullptr;
    QCheckBox *triSolidStroke_ = nullptr;
    QCheckBox *triGrayscale_ = nullptr;

    QButtonGroup *methodGroup_ = nullptr;
    QComboBox *operatorCombo_ = nullptr;
    QWidget *operatorRow_ = nullptr;
    QLabel *operatorLabel_ = nullptr;
    QSlider *blurSlider_ = nullptr;
    QDoubleSpinBox *blurSpin_ = nullptr;
    QLabel *blurLabel_ = nullptr;
    QCheckBox *colorEdges_ = nullptr;
    QCheckBox *autoThresholds_ = nullptr;
    QWidget *lowRow_ = nullptr;
    QSlider *lowSlider_ = nullptr;
    QDoubleSpinBox *lowSpin_ = nullptr;
    QLabel *lowLabel_ = nullptr;
    QWidget *highRow_ = nullptr;
    QSlider *highSlider_ = nullptr;
    QDoubleSpinBox *highSpin_ = nullptr;
    QLabel *highLabel_ = nullptr;
    QWidget *xdogStrengthRow_ = nullptr;
    QWidget *xdogShadingRow_ = nullptr;
    QWidget *xdogSharpnessRow_ = nullptr;
    QSlider *xdogStrength_ = nullptr;
    QDoubleSpinBox *xdogStrengthSpin_ = nullptr;
    QSlider *xdogShading_ = nullptr;
    QDoubleSpinBox *xdogShadingSpin_ = nullptr;
    QSlider *xdogSharpness_ = nullptr;
    QDoubleSpinBox *xdogSharpnessSpin_ = nullptr;
    QWidget *shortRow_ = nullptr;
    QSlider *shortSlider_ = nullptr;
    QDoubleSpinBox *shortSpin_ = nullptr;
    QSlider *thicknessSlider_ = nullptr;
    QDoubleSpinBox *thicknessSpin_ = nullptr;
    QComboBox *edgeModeCombo_ = nullptr;
    QComboBox *bgModeCombo_ = nullptr;
    QPushButton *edgeSwatch_ = nullptr;
    QPushButton *bgSwatch_ = nullptr;
    QColor edgeColor_ = QColor(Qt::white);
    QColor bgColor_ = QColor(Qt::black);
    QLabel *autoHint_ = nullptr;

    QPushButton *runBtn_ = nullptr;
    QPushButton *saveBtn_ = nullptr;
    QToolButton *sourceToggleBtn_ = nullptr;

    QHash<QString, QImage> results_;
    QString curPath_;
    QImage sourceOriginal_;
    bool currentProcessed_ = false;
    int previewGeneration_ = 0;
    QTimer *previewTimer_ = nullptr;
    QSharedPointer<std::atomic_bool> runCancel_;
};
