#pragma once

#include "features/docclean/Bleach.h"
#include "features/docclean/PaperOutput.h"

#include <QImage>

namespace algo {

enum class CropMode {
    Clip,
    LeaveBlank,
};

struct DocParams {
    int contrast = 0;
    double gamma = 1.0;
    bool autoQuantize = false;
    bool sharpenOn = false;
    bool grayEnhanceOn = false;
    int grayEnhanceStrength = 50;
    bool reduceNoiseOn = false;
    int reduceNoiseStrength = 30;

    bool bleachOn = true;
    BleachMode bleachMode = BleachMode::BlackWhite;
    BleachAlgo bleachAlgo = BleachAlgo::Realtime;
    int strength = 60;
    int depth = 60;
    int colorThreshold = 35;

    CropMode cropMode = CropMode::Clip;

    bool despeckleOn = false;
    int despeckleRadius = 2;
    bool transparentOn = false;
    int transparentThreshold = 240;

    PaperSize paper = PaperSize::Original;
    bool landscape = false;
    int dpi = 300;
};

QImage runDocPipeline(const QImage &src, const DocParams &p);

}
