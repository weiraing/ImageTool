#pragma once

// 超分页「设备下拉」共享件：置灰委托 + 角色常量由卡片装配（建下拉）与设备域（填项/刷态）两处共用，
// 单独一个头文件（SealPageKit 同款范式）。makeParamRow 只服务卡片片，留在 SuperResPageCards.cpp。

#include "features/superres/ui/SuperResPage.h"

#include "ui/Theme.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QPainter>
#include <QStyleOptionViewItem>
#include <QToolTip>

// 「推理设备」下拉里不可用的项：置灰 + 悬停给出原因。
class DeviceItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        QStyleOptionViewItem o = opt;
        initStyleOption(&o, idx);
        if (!(idx.flags() & Qt::ItemIsEnabled)) {
            // 清掉 Enabled：否则鼠标划过时样式还会画高亮，看着像「能选」
            o.state &= ~QStyle::State_Enabled;
            const QColor muted(theme::kTextMuted);
            o.palette.setColor(QPalette::Disabled, QPalette::Text, muted);
            o.palette.setColor(QPalette::Disabled, QPalette::HighlightedText, muted);
        }
        QStyle *st = o.widget ? o.widget->style() : QApplication::style();
        st->drawControl(QStyle::CE_ItemViewItem, &o, p, o.widget);
    }

    // 禁用项的原因写在 Qt::ToolTipRole 里（见 refreshDeviceUi）
    bool helpEvent(QHelpEvent *event, QAbstractItemView *view, const QStyleOptionViewItem &opt,
                   const QModelIndex &idx) override
    {
        const QString tip = idx.data(Qt::ToolTipRole).toString();
        if (!tip.isEmpty()) {
            QToolTip::showText(event->globalPos(), tip, view);
            return true;
        }
        return QStyledItemDelegate::helpEvent(event, view, opt, idx);
    }
};

// 「推理设备」下拉里存「点名设备串」的角色。
// ⚠️ 不能用 Qt::UserRole：addItem(text, data) 存的就是它，再存一份会覆盖设备串（findData/回填失效）。
constexpr int kDeviceProbeRole = Qt::UserRole + 1;

// 收起态下拉的省略宽度：右栏 300 减去边距 24、行标签与下拉框箭头后，可见文字区约 180。
constexpr int kDeviceLabelPx = 180;

