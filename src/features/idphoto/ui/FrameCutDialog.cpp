#include "features/idphoto/ui/FrameCutDialog.h"

#include "ui/ImageCanvas.h"

#include <QColor>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace idui {

namespace {
// 原版 FormShow 的三个常数：起始宽 200 屏幕像素、左上角 (10,10) 屏幕像素、
constexpr double kStartWidthPx = 200.0;
constexpr double kStartInsetPx = 10.0;
constexpr double kShrinkStepPx = 10.0;
}   // namespace

FrameCutDialog::FrameCutDialog(const QImage &image, double aspect,
                               const QRectF &initial, QWidget *parent)
    : QDialog(parent)
    , src_(image)
    , aspect_(aspect > 0 ? aspect : 1.0)
{
    setWindowTitle(FrameCutDialog::tr("套框裁切工具"));
    setModal(true);

    // 原版整宽 clSkyBlue 提示条与 3D 凸起的 Pnl_Zoom 面板一并撤掉。
    constexpr int kCanvasSide = 460;
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto *headRow = new QHBoxLayout;
    headRow->setObjectName(QStringLiteral("FrameCutHeadRow"));
    headRow->setSpacing(8);
    auto *tip = new QLabel(FrameCutDialog::tr("拖动裁切框，双击图像完成裁切"), this);
    tip->setObjectName(QStringLiteral("Lbl_Tip"));
    tip->setStyleSheet(QStringLiteral("color:#5F646C;font-size:12px;"));
    headRow->addWidget(tip);
    headRow->addStretch(1);
    auto *hint = new QLabel(FrameCutDialog::tr("双击完成"), this);
    hint->setObjectName(QStringLiteral("Lbl_Hint"));
    hint->setStyleSheet(QStringLiteral(
        "background:#E9F0FE;color:#2F6FEB;border-radius:4px;"
        "padding:2px 8px;font-size:11px;font-weight:600;"));
    headRow->addWidget(hint);
    root->addLayout(headRow);

    // ⚠️ 不插裸 QWidget：容器给 objectName + 控件级 QSS，免得吃全局 QWidget{background}（硬规则 7）。
    auto *frame = new QFrame(this);
    frame->setObjectName(QStringLiteral("FrameCanvasWrap"));
    frame->setStyleSheet(QStringLiteral(
        "QFrame#FrameCanvasWrap{border:1px solid #D2D4D9;border-radius:6px;"
        "background:#F0F1F3;}"));
    auto *frameLay = new QHBoxLayout(frame);
    frameLay->setContentsMargins(1, 1, 1, 1);
    canvas_ = new ImageCanvas(frame);
    canvas_->setObjectName(QStringLiteral("Img_FrameCut"));
    canvas_->setFixedSize(kCanvasSide, kCanvasSide);
    canvas_->setEditMode(ImageCanvas::EditMode::Crop);
    canvas_->setCropAspect(aspect_);
    canvas_->setFitMargin(0.0);        // 图像最长边正好贴合预览区（同证件照预览口径）
    canvas_->setDropZoneEnabled(false);
    canvas_->setImage(src_);
    canvas_->fitView();
    frameLay->addWidget(canvas_, 0, Qt::AlignCenter);
    root->addWidget(frame, 0, Qt::AlignCenter);
    root->addStretch(1);

    // 初始框：原版 = 200 屏幕像素宽，左上 (10,10)，装不下就每次减 10 重算。
    // 屏幕像素 → 图像像素要除以当前缩放（原版 Btn_OkClick 里也是这么除的）。
    if (!initial.isEmpty()) {
        canvas_->setCropRect(initial);
    } else if (!src_.isNull()) {
        const double zoom = canvas_->zoom() > 0 ? canvas_->zoom() : 1.0;
        double w = kStartWidthPx / zoom;
        double h = w / aspect_;
        const double inset = kStartInsetPx / zoom;
        const double step = kShrinkStepPx / zoom;
        // ⚠️ 「装得下」是相对框左上角位置说的：框从 (inset,inset) 起，可用宽高 =「图宽/高 − inset」。
        // 只看 w ≤ 图宽会让宽图（如 1000×100）的框从 y=inset 戳出图像下边界 —— cropRect() 一夹就变比例。
        const double availW = std::max(1.0, src_.width() - inset);
        const double availH = std::max(1.0, src_.height() - inset);
        while ((w > availW || h > availH) && w - step > 1.0) {
            w -= step;
            h = w / aspect_;
        }
        // 极小图 / 极端比例的兜底：先按高度收（保住比例），再按宽度收
        if (h > availH) {
            h = availH;
            w = h * aspect_;
        }
        if (w > availW) {
            w = availW;
            h = w / aspect_;
        }
        canvas_->setCropRect(QRectF(inset, inset, w, h));
    }

    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("OpsSep"));
    sep->setFrameShape(QFrame::HLine);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QStringLiteral(
        "QFrame#OpsSep{background:#E4E5E8;border:0;min-height:1px;max-height:1px;}"));
    root->addWidget(sep);

    auto *bottom = new QHBoxLayout;
    bottom->setObjectName(QStringLiteral("FrameCutOpsRow"));
    bottom->setSpacing(6);
    zoomLbl_ = new QLabel(this);
    zoomLbl_->setObjectName(QStringLiteral("Pnl_Zoom"));
    zoomLbl_->setStyleSheet(QStringLiteral(
        "QLabel#Pnl_Zoom{background:transparent;color:#5F646C;font-size:12px;border:0;}"));
    bottom->addWidget(zoomLbl_);
    bottom->addStretch(1);

    const QString btnStyle = QStringLiteral(
        "QPushButton{background:#FFFFFF;border:1px solid #D2D4D9;border-radius:5px;"
        "padding:3px 12px;min-height:20px;}"
        "QPushButton:hover{border-color:#2F6FEB;color:#1E5AD6;}"
        "QPushButton:pressed{background:#E9F0FE;}"
        "QPushButton:disabled{color:#9AA0A8;background:#F0F1F3;border-color:#E4E5E8;}");
    auto *cancel = new QPushButton(FrameCutDialog::tr("取  消"), this);
    cancel->setObjectName(QStringLiteral("Btn_Cancel"));
    cancel->setStyleSheet(btnStyle);
    okBtn_ = new QPushButton(FrameCutDialog::tr("确  定"), this);
    okBtn_->setObjectName(QStringLiteral("Btn_Ok"));
    okBtn_->setStyleSheet(QStringLiteral(
        "QPushButton#Btn_Ok{background:#2F6FEB;color:#FFFFFF;border:1px solid #2F6FEB;"
        "border-radius:5px;padding:3px 14px;min-height:20px;font-weight:600;}"
        "QPushButton#Btn_Ok:hover{background:#1E5AD6;border-color:#1E5AD6;}"
        "QPushButton#Btn_Ok:pressed{background:#1747B0;border-color:#1747B0;}"));
    okBtn_->setDefault(true);
    bottom->addWidget(cancel);
    bottom->addWidget(okBtn_);
    root->addLayout(bottom);

    connect(okBtn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    // 原版 DFM：`Img_FrameCut.OnDblClick = Btn_OkClick` ⇒ 双击图像即完成裁切
    connect(canvas_, &ImageCanvas::doubleClicked, this, &QDialog::accept);
    connect(canvas_, &ImageCanvas::zoomChanged, this, &FrameCutDialog::syncZoom);

    syncZoom();
    resize(484, 560);
}

void FrameCutDialog::syncZoom()
{
    if (!zoomLbl_ || !canvas_)
        return;
    // 原版 Pnl_Zoom 的 Caption 只有「缩放比例」四个字，数值由代码补在后面
    zoomLbl_->setText(FrameCutDialog::tr("缩放比例 %1%")
                          .arg(qRound(canvas_->zoom() * 100.0)));
}

QRect FrameCutDialog::cropRect() const
{
    if (!canvas_)
        return QRect();
    const QRectF r = canvas_->cropRect();
    if (r.isEmpty() || src_.isNull())
        return QRect();

    // 原版 Btn_OkClick：屏幕矩形 ÷ 缩放 ⇒ 图像坐标；宽 = right − left + 1；
    // 下边界**按框比例反算**（bottom = top + Round(宽 × 框高/框宽) − 1）。
    int left = qRound(r.left());
    int top = qRound(r.top());
    int w = qRound(r.width());
    int h = qRound(static_cast<double>(w) / aspect_);
    if (w < 1)
        w = 1;
    if (h < 1)
        h = 1;
    left = std::clamp(left, 0, std::max(0, src_.width() - 1));
    top = std::clamp(top, 0, std::max(0, src_.height() - 1));
    w = std::min(w, src_.width() - left);
    h = std::min(h, src_.height() - top);
    // 钳完再按比例收一次（否则贴边时比例会被破坏）
    if (h * aspect_ > w)
        h = std::max(1, static_cast<int>(std::floor(w / aspect_)));
    else
        w = std::max(1, static_cast<int>(std::floor(h * aspect_)));
    return QRect(left, top, w, h);
}

} // namespace idui
