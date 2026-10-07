#pragma once

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QString>

#include <functional>

class QAbstractSpinBox;
class QComboBox;
class QLabel;
class QPushButton;
class QWidget;

namespace ui {

// 后台解一张缩略图，解完回到界面线程再交给 onReady。
// 目录树 / 文件列表 / 压缩预览三处原本各写一遍「QThreadPool::start + QPointer 守卫 +
// QMetaObject::invokeMethod 回主线程」，收敛到这里。
// · owner 已销毁 → 不回调；
// · 解码失败**也**回调（QImage 为空）：压缩页要靠这次回调给出「无法读取该图片」，
//   只关心成图的调用方自己在 onReady 里判 isNull()；
// · 「期间是否已经换了目标」只有调用方自己知道（各面板判的东西不同），同样放在 onReady 里判。
void requestThumbnail(const QString &path, const QSize &max, const QPointer<QObject> &owner,
                      std::function<void(const QImage &)> onReady);

// 「输出目录 / 素材目录」这类按钮的统一表现：按钮文字只放**目录名**（省地方），
// 全路径放 tooltip（鼠标一停就能看全）。
//
// 四个功能页原本各写一遍这两行，而且有的设 tooltip 有的不设 —— 收敛到这里保证一致。
//   · dir 非空 → 文字 = "<prefix>：<目录名>"，tooltip = 全路径
//   · dir 为空 → 文字回退到 emptyText（各页的出厂文案不同，如「输出目录：漂白输出」），tooltip 清空
// 注意：本函数**不动** accessibleName —— 那是自动化定位用的，各页在建控件时显式设好。
void syncDirButton(QPushButton *btn, const QString &dir, const QString &prefix,
                   const QString &emptyText = QString());

// 弹「选择目录」对话框。返回空串表示用户取消（调用方据此早退）。
// startDir 只作为对话框的起始位置，路径不存在也没关系。
QString pickDirectory(QWidget *parent, const QString &title, const QString &startDir = QString());

// 输出目录的统一回退规则（文档漂白 / 批量压缩 / 马赛克拼图共用）：
//   1) 用户选过目录   → 直接用
//   2) 没选、但有源图 → 源图所在目录下的 <subdirName>
//   3) 两者都没有     → 软件运行目录下的 <subdirName>
// 第 3 条以前三页各写各的：compress / mosaic 用 QDir::currentPath()（**进程工作目录**，
// 便携运行时未必等于 exe 目录），docclean 干脆用 QDir::homePath() 且不带子目录名 ——
// 落到 exe 同级才符合本项目「整包拷走」的便携约定（手写模拟一直就是这么做的）。
QString defaultOutputDir(const QString &picked, const QString &sourcePath,
                         const QString &subdirName);

// 居中打印一张图：弹打印对话框（标题 dialogTitle），确认后整图按 KeepAspectRatio
// 缩放到页面内居中打印。返回 false = 用户取消了对话框（调用方据此直接返回）。
// 文档漂白的「打印」与证件照排版对话框里的「打印」原本各写了一遍这段几何计算。
bool printImageCentered(QWidget *parent, const QImage &img, const QString &dialogTitle);

// 「框内右侧小字淡化单位」—— **全局规则**：凡是「数值 + 单位」的输入框，
// 单位一律画在输入框内部右侧（小字、淡化、不可编辑），不要写进输入内容里。
//
// 支持两种宿主：
//   · 可编辑 QComboBox —— 马赛克「分辨率」的 DPI / PPI 档位；
//   · QSpinBox / QDoubleSpinBox —— 马赛克「内存块 / 内存上限」的 MB。
//
// 为什么要单独画一个标签，而不是把单位写进控件自己的文字：
//   · QComboBox 的 addItem 只有 itemText 一套文字，没有「显示文字 / 值」的分离 ——
//     单位一旦写进 itemText，就会**跟着一起可编辑**（用户能删掉、能改成别的），
//     而且 currentText() 读回来还带着单位；
//   · QSpinBox 的 setSuffix() 同理：单位进的是输入框文本，和数字同一套字体/颜色，
//     看起来就是「1500 MB」一整串，单位既不淡化、也随数字一起被选中/删除。
//   把单位剥出来单独画在框内右侧，既符合「单位只是提示、不是输入内容」的语义，
//   又保证它改不掉，视觉上也与数值分开（小字 + 灰）。
//
// 用法：建好控件后调一次；需要切单位时用 setUnitSuffix()。
//   · 标签鼠标穿透，不挡下拉 / 输入，也不进焦点链；
//   · 会自动给输入区右侧留出单位宽度（lineEdit 的 textMargins），长数字不会压到单位下面；
//   · ⚠️ 必须在 hugEditableCombo() / hugSpin() **之后**调：它读控件的 maximumWidth()
//        作为基准再加宽，提前调会被它们的 setFixedWidth 覆盖掉。
//   · ⚠️ 数字框**不要**再 setSuffix()：单位已经由本函数接管，留着会画两遍。
// 返回标签指针（控件为空时返回 nullptr）。
QLabel *attachUnitSuffix(QComboBox *combo, const QString &unit);
QLabel *attachUnitSuffix(QAbstractSpinBox *spin, const QString &unit);

// 换掉已挂上的单位文字并立即重新定位（如马赛克「分辨率」在 DPI / PPI 之间切换）。
// label 为空时什么都不做。
void setUnitSuffix(QLabel *label, const QString &unit);

} // namespace ui
