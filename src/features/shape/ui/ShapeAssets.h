#pragma once

#include "features/shape/ShapeCollage.h"

#include <QColor>
#include <QString>

#include <functional>

class ParamBinder;

namespace shapeui {

// 形状页里**来自页面之外**的资源：两种颜色、两张图（背景照片 / 订制形状）、文字参数（字体/粗斜体/字距/竖排）。
// 漏抄一句没有东西会响）、ini 键散在 buildParamPages 里与状态隔 100 行。
// ⚠️ **本类不含任何用户可见文案**：tr() 一律留在页面（搬进来会换 .ts 上下文、丢译文，见 RULES）。
class ShapeAssets
{
public:
    // 变更之后的通知。与 `ShapeAnimPlayback::Hooks` 同一套做法：页面在构造期注入，
    struct Hooks {
        std::function<void()> onAppearanceChanged;
        std::function<void()> onCustomShapeChanged;
        std::function<void()> onTextChanged;
    };

    void setHooks(Hooks h) { hooks_ = std::move(h); }

    // 把本类这 9 个 ini 键登记进 binder。⚠️ 键名/键类型一字不差（bindValue 挂成员、两张图走 bindPath）——
    void bindInto(ParamBinder &binder);

    QColor bgColor() const { return bgColor_; }
    QColor borderColor() const { return borderColor_; }
    QString bgPhotoPath() const { return bgPhotoPath_; }
    QString customShapePath() const { return customShapePath_; }

    struct TextShape {
        QString family = QStringLiteral("Arial");   // 原版出厂 Arial（gui_factory.json）
        bool bold = false;                          // 原版出厂是 Arial 常规体（不是粗体）
        bool italic = false;
        int spacing = 100;                          // 字间距 0..300（原版出厂 100）
        bool vertical = false;                      // 竖排（原版 shape.font.vertical）
    };
    const TextShape &textShape() const { return text_; }

    void setBgColor(const QColor &c);
    void setBorderColor(const QColor &c);
    void setBgPhoto(const QString &path);
    void setCustomShape(const QString &path);
    void setTextShape(const TextShape &t);
    // 「参数重置」用：文字参数回出厂，**静默**（不喊 Hooks）—— 页面紧接着的 applyState() 自己会刷，
    void resetTextShape() { text_ = TextShape(); }

    // 「外观 · 预览」背景色块的颜色：颜色 → 用户背景色；透明 → 240 灰；照片 → 210 灰。
    // 纯函数（不碰控件、不读磁盘）⇒ assetsgate 直接逐值门禁。
    static QColor bgSwatchColor(shapecollage::BgKind bg, const QColor &bgColor);

private:
    QColor bgColor_ = QColor(255, 255, 255);
    // 原版出厂 #F3F3F3（不是纯白）—— 见 ShapeCollage.h 的 Params::borderColor
    QColor borderColor_ = QColor(0xF3, 0xF3, 0xF3);
    QString bgPhotoPath_;
    QString customShapePath_;
    TextShape text_;

    Hooks hooks_;
};

} // namespace shapeui
