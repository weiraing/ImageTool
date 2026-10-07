#pragma once

#include "features/docclean/Bleach.h"
#include "features/docclean/PaperOutput.h"

#include <QImage>
#include <QRgb>

namespace algo {

// 裁切方式（对应参考软件的 ClipFilter / LeaveBlank）
enum class CropMode {
    Clip,       // 切除：直接裁掉选区外的部分，尺寸变小
    LeaveBlank, // 留白：保持原尺寸，选区外涂成背景色
};

// 参数化处理：预处理滑条 -> 漂白 -> 后处理 -> 规格化。
// 旋转/反色/透视校正/裁切为即时破坏性操作，由界面直接调用各单项函数。
struct DocParams {
    // 预处理（非破坏性滑条）
    int contrast = 0;          // -100..100
    double gamma = 1.0;        // 0.2..5
    bool autoQuantize = false;
    bool sharpenOn = false;
    bool grayEnhanceOn = false;    // 灰度增强
    int grayEnhanceStrength = 50;  // 0..100
    bool reduceNoiseOn = false;    // 降噪
    int reduceNoiseStrength = 30;  // 0..100

    // 漂白
    bool bleachOn = true;
    BleachMode bleachMode = BleachMode::BlackWhite;
    BleachAlgo bleachAlgo = BleachAlgo::Realtime;
    int strength = 60;         // 0..100
    int depth = 60;            // 0..100
    int colorThreshold = 35;   // 0..100 彩色保留阈值

    // 几何（界面侧生效）
    bool autoDetectCorners = true;   // 处理时若未指定四点则自动检测
    bool autoTransform = false;      // 自动透视校正
    bool fastCornerDetect = true;    // 快速四角检测（缩小后再检测）
    double cornerSigma = 1.8;        // 四角检测前的平滑强度 0.5..3.0
    CropMode cropMode = CropMode::Clip;

    // 后处理
    bool despeckleOn = false;
    int despeckleRadius = 2;   // 1..4 去麻点半径/阈值
    int darken = 0;            // 灰度加黑 0..100
    bool replaceBgOn = false;
    QRgb bgColor = qRgb(255, 255, 255);
    int bgTolerance = 20;
    bool transparentOn = false;
    int transparentThreshold = 240;

    // 输出
    PaperSize paper = PaperSize::Original;
    bool landscape = false;
    int dpi = 300;
    bool snapDpi = false;      // 把分辨率对齐到标准 DPI
    int outputQuality = 92;    // JPEG 质量 1..100
};

QImage runDocPipeline(const QImage &src, const DocParams &p);

}
