// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QStyledItemDelegate>

namespace Clarity {

/// The color of everything that says "this is on screen now"
inline const QColor LIVE_COLOR{"#dc2626"};

/// Draws a red "LIVE" badge into the top right corner of @p rect.
/// Returns the space it takes.
QRect drawLiveBadge(QPainter* painter, const QRect& rect, int height);

/**
 * @brief The usual playlist entry, plus a badge on the item that is live.
 *
 * The selection only says what the operator is looking at, so the live item
 * needs a mark of its own.
 */
class PlaylistDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void setLiveItem(int row) { m_liveItem = row; }   ///< -1 for none
    void setLiveBadgeShown(bool shown) { m_liveBadgeShown = shown; }   ///< Off if there is no output

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;

private:
    int m_liveItem = -1;
    bool m_liveBadgeShown = false;
};

} // namespace Clarity
