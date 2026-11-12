#include "features/shape/ui/ShapeAssets.h"

#include "app/ParamBinder.h"

namespace shapeui {

using shapecollage::BgKind;

void ShapeAssets::bindInto(ParamBinder &binder)
{
    binder.bindValue("textFontFamily", &text_.family);
    binder.bindValue("textBold", &text_.bold);
    binder.bindValue("textItalic", &text_.italic);
    binder.bindValue("textSpacing", &text_.spacing);
    binder.bindValue("textVertical", &text_.vertical);
    binder.bindPath("customShapePath", &customShapePath_);
    binder.bindValue("bgColor", &bgColor_);
    binder.bindPath("bgPhotoPath", &bgPhotoPath_);
    binder.bindValue("borderColor", &borderColor_);
}

// 三条 setter 都**不做变更检测**：从前的 picker 拿到对话框结果就直接赋值 + 刷界面 + 存盘，
// 重选同一个值也照样走一遍。这里保持同口径（少一个分支就少一处行为漂移）。

void ShapeAssets::setBgColor(const QColor &c)
{
    bgColor_ = c;
    if (hooks_.onAppearanceChanged)
        hooks_.onAppearanceChanged();
}

void ShapeAssets::setBorderColor(const QColor &c)
{
    borderColor_ = c;
    if (hooks_.onAppearanceChanged)
        hooks_.onAppearanceChanged();
}

void ShapeAssets::setBgPhoto(const QString &path)
{
    bgPhotoPath_ = path;
    if (hooks_.onAppearanceChanged)
        hooks_.onAppearanceChanged();
}

void ShapeAssets::setCustomShape(const QString &path)
{
    customShapePath_ = path;
    if (hooks_.onCustomShapeChanged)
        hooks_.onCustomShapeChanged();
}

void ShapeAssets::setTextShape(const TextShape &t)
{
    text_ = t;
    if (hooks_.onTextChanged)
        hooks_.onTextChanged();
}

QColor ShapeAssets::bgSwatchColor(BgKind bg, const QColor &bgColor)
{
    switch (bg) {
    case BgKind::Color:
        return bgColor;
    case BgKind::Transparent:
        return QColor(240, 240, 240);   // 示意「不用颜色」
    case BgKind::Photo:
        break;
    }
    return QColor(210, 210, 210);
}

} // namespace shapeui
