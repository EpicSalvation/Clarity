// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "PlaylistDelegate.h"

#include <QAbstractScrollArea>
#include <QCoreApplication>
#include <QPainter>

namespace Clarity {

QRect drawLiveBadge(QPainter* painter, const QRect& rect, int height)
{
    const QString text = QCoreApplication::translate("PlaylistDelegate", "LIVE");
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    QFont font = painter->font();
    font.setBold(true);
    font.setPixelSize(height * 2 / 3);
    painter->setFont(font);

    const int width = painter->fontMetrics().horizontalAdvance(text) + height * 2 / 3;
    const QRect badge(rect.right() - width - 3, rect.top() + 4, width, height);
    painter->setPen(Qt::NoPen);
    painter->setBrush(LIVE_COLOR);
    painter->drawRoundedRect(badge, 3, 3);
    painter->setPen(Qt::white);
    painter->drawText(badge, Qt::AlignCenter, text);
    painter->restore();
    return badge;
}

void PlaylistDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                             const QModelIndex& index) const
{
    QStyledItemDelegate::paint(painter, option, index);
    if (!m_liveBadgeShown || index.row() != m_liveItem) return;

    // Vertically centered. It covers the end of a long name; the full name is
    // in the tooltip.
    const int height = qMin(18, option.rect.height() - 4);
    QRect area = option.rect;
    // Entries are as wide as the longest name, which can be wider than the list
    if (auto* view = qobject_cast<const QAbstractScrollArea*>(option.widget))
        area = area.intersected(view->viewport()->rect());
    area.setTop(option.rect.center().y() - height / 2 - 4);
    drawLiveBadge(painter, area, height);
}

} // namespace Clarity
