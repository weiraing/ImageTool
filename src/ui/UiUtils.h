#pragma once

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QString>

#include <functional>

class QAbstractButton;
class QAbstractSpinBox;
class QComboBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QWidget;

namespace ui {

// 参数页竖排卡片 → 统一滚动容器：内容没超高时不出现滚动条，超高时纵向可滚到底。
// 调用方把返回的 QScrollArea 交给 QTabWidget/QStackedWidget，原 page 会变成它的子控件。
QScrollArea *wrapParamScroll(QWidget *page);

// 悬浮提示两行形态：第一行加粗极短名，第二行功能说明（如 tipNamed("多边形选区", "…")）。
// 两个参数都按纯文本处理（内部转义），不要传 HTML。简单控件仍用一行式 setToolTip("…")。
QString tipNamed(const QString &name, const QString &desc);

// 后台解一张缩略图，解完回界面线程交给 onReady（两处原各写一遍线程池样板，收敛到此）。
void requestThumbnail(const QString &path, const QSize &max, const QPointer<QObject> &owner,
                      std::function<void(const QImage &)> onReady);

// 「输出目录 / 素材目录」按钮的统一表现：文字只放目录名，全路径进 tooltip。
// dir 非空 → 「<prefix>：<目录名>」；空 → 回退 emptyText、tooltip 清空。不动 accessibleName（自动化定位用，各页自设）。
void syncDirButton(QPushButton *btn, const QString &dir, const QString &prefix,
                   const QString &emptyText = QString());

QString pickDirectory(QWidget *parent, const QString &title, const QString &startDir = QString());

// 输出目录的统一回退规则（三页共用）：选过 → 直接用；没选但有源图 → 源图目录下 <subdirName>；
// 都没有 → 软件运行目录下 <subdirName>（落 exe 同级符合「整包拷走」的便携约定，不用进程工作目录）。
QString defaultOutputDir(const QString &picked, const QString &sourcePath,
                         const QString &subdirName);

bool printImageCentered(QWidget *parent, const QImage &img, const QString &dialogTitle,
                        const QString &printerName = QString());

// 笔刷盖章（唯一实现）：from→to 之间按半径 1/4 步进补实心圆（快速拖动不断线）。
// ImageCanvas 的画布涂抹与 DocCleanPage 的橡皮遮罩共用 —— 两边必须逐字节同几何，
// 否则画布所见与遮罩贴回的保存结果会渐偏。
void stampBrushStroke(QPainter &p, const QPointF &from, const QPointF &to,
                      double radius, const QBrush &brush);

// 「框内右侧小字淡化单位」—— 全局规则：「数值 + 单位」的输入框，单位画在框内右侧（小字淡化、不可编辑），
// 建好后调一次，切单位用 setUnitSuffix()。⚠️ 必须在 hugEditableCombo()/hugSpin() 之后调（提前调被 setFixedWidth 覆盖）；⚠️ 数字框别再 setSuffix()（画两遍）。
QLabel *attachUnitSuffix(QComboBox *combo, const QString &unit);
QLabel *attachUnitSuffix(QAbstractSpinBox *spin, const QString &unit);

void setUnitSuffix(QLabel *label, const QString &unit);

void paintIconOnState(QAbstractButton *btn, const QString &glyph, int px,
                      const QColor &normal, const QColor &disabled,
                      const QColor &checked = QColor());

// 单色交互图标：常态灰、悬停加深、按下强调色、禁用淡化。QSS 接管绘制后 QIcon 各 Mode 不生效，
// 只能在状态事件里主动换图标。用于图片列表紧凑标题行的功能钮。
// offWhenChecked=true 时按钮 checked 表达关闭态：未选中=强调色启用态，选中=淡灰关闭态，悬停/按下仍有反馈。
// accentWhenChecked=true 时 checked 本身就用强调色（开关类钮：开着得有颜色，别只靠底色）。
void paintMonoIconOnInteraction(QPushButton *btn, const QString &glyph, int px,
                                bool offWhenChecked = false, bool accentWhenChecked = false);
// 换掉上面那套单色图标的字形（同一个按钮在两种语义间来回切，例如「切换视图」的 grid/list）。
// 颜色/交互状态仍由原过滤器接管；按钮没挂过滤器时什么都不做。
void setMonoIconGlyph(QPushButton *btn, const QString &glyph);

// 纯图标按钮的当前颜色色块：14×14 填充 + 淡描边，按 devicePixelRatioF() 出图（1.5× 屏描边不发虚）。
// hwsim 墨色 / mosaic 边框色 / seal 颜色行共用。⚠️ 按钮绝不能 setText —— setFixedSize(24,24) 会把文字裁成一条缝。
void setSwatchIcon(QPushButton *btn, const QColor &color, const QString &tip);

// 窄卡里的下拉：保留 hugContents 的「弹层按最长条目定宽」，控件本身可压缩。
// hugContents 的 Fixed 策略会顶出卡片右边界；setMinimumWidth 顶掉 minimumSizeHint，窄卡缩到 minW、拉宽跟着变宽。
void hugCombo(QComboBox *combo, int minWidth);

// 资源管理器定位文件（explorer /select,）；路径为空或不存在时不动。非 Windows 回退打开所在目录。
void revealInExplorer(const QString &path);

} // namespace ui
