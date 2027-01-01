// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SlideGridView.h"
#include "AppStyle.h"
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QPainter>
#include <QMimeData>
#include <QJsonDocument>
#include <QJsonObject>

namespace Clarity {

SlideGridView::SlideGridView(QWidget* parent)
    : QListView(parent)
{
}

void SlideGridView::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasFormat("application/x-clarity-slide-index")) {
        event->acceptProposedAction();
    } else if (event->mimeData()->hasFormat("application/x-clarity-media-path")) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void SlideGridView::dragMoveEvent(QDragMoveEvent* event)
{
    // Media drag: highlight the slide under the cursor
    if (event->mimeData()->hasFormat("application/x-clarity-media-path")) {
        QModelIndex idx = indexAt(event->position().toPoint());
        if (idx.isValid()) {
            event->acceptProposedAction();
        } else {
            event->ignore();
        }

        // Parse applyToGroup from the mime data
        QByteArray data = event->mimeData()->data("application/x-clarity-media-path");
        QJsonObject json = QJsonDocument::fromJson(data).object();
        m_mediaApplyToGroup = json.value("applyToGroup").toBool(false);

        if (m_mediaHighlightIndex != idx) {
            m_mediaHighlightIndex = idx;
            viewport()->update();
        }
        return;
    }

    // Slide reorder drag
    if (!event->mimeData()->hasFormat("application/x-clarity-slide-index")) {
        event->ignore();
        return;
    }

    int insertionIdx = insertionIndexAt(event->position().toPoint());

    // Validate with model's canDropMimeData using the insertion index
    // Map the proxy insertion index to a source row for validation
    if (model() && model()->canDropMimeData(
            event->mimeData(), event->dropAction(),
            insertionIdx, 0, QModelIndex())) {
        event->acceptProposedAction();
    } else {
        event->ignore();
        insertionIdx = -1;   // no line where it can't be dropped
    }

    if (m_dropIndicatorIndex != insertionIdx) {
        m_dropIndicatorIndex = insertionIdx;
        viewport()->update();
    }
}

void SlideGridView::dragLeaveEvent(QDragLeaveEvent* event)
{
    Q_UNUSED(event);
    m_dropIndicatorIndex = -1;
    m_mediaHighlightIndex = QModelIndex();
    viewport()->update();
}

void SlideGridView::dropEvent(QDropEvent* event)
{
    // Media drop: emit signal with target slide and media info
    if (event->mimeData()->hasFormat("application/x-clarity-media-path")) {
        QModelIndex idx = indexAt(event->position().toPoint());
        if (!idx.isValid()) {
            event->ignore();
            m_mediaHighlightIndex = QModelIndex();
            viewport()->update();
            return;
        }

        QByteArray data = event->mimeData()->data("application/x-clarity-media-path");
        QJsonObject json = QJsonDocument::fromJson(data).object();
        QString path = json.value("path").toString();
        QString mediaType = json.value("mediaType").toString();
        bool applyToGroup = json.value("applyToGroup").toBool(false);

        event->acceptProposedAction();
        m_mediaHighlightIndex = QModelIndex();
        viewport()->update();

        emit mediaDropped(idx, path, mediaType, applyToGroup);
        return;
    }

    // Slide reorder drop
    if (!event->mimeData()->hasFormat("application/x-clarity-slide-index")) {
        event->ignore();
        return;
    }

    int insertionIdx = insertionIndexAt(event->position().toPoint());

    // Perform the drop at the calculated insertion index
    if (model() && model()->dropMimeData(
            event->mimeData(), event->dropAction(),
            insertionIdx, 0, QModelIndex())) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }

    m_dropIndicatorIndex = -1;
    viewport()->update();
}

void SlideGridView::paintEvent(QPaintEvent* event)
{
    // Draw the base list view first
    QListView::paintEvent(event);

    // Draw media drop highlight around target slide
    if (m_mediaHighlightIndex.isValid()) {
        QRect rect = visualRect(m_mediaHighlightIndex);
        if (rect.isValid()) {
            QPainter painter(viewport());
            painter.setRenderHint(QPainter::Antialiasing, false);
            // Green border for single slide, accent blue for whole group
            QColor color = m_mediaApplyToGroup ? AppStyle::accentColor() : QColor("#22c55e");
            QPen pen(color, 3);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(rect.adjusted(1, 1, -1, -1));
        }
    }

    // Draw insertion indicator line
    int count = model() ? model()->rowCount() : 0;
    if (m_dropIndicatorIndex < 0 || m_dropIndicatorIndex > count) {
        return;
    }

    QRect itemRect;
    bool drawAtRightEdge = false;

    if (m_dropIndicatorIndex < count) {
        // Draw at the left edge of the item at this index
        itemRect = visualRect(model()->index(m_dropIndicatorIndex, 0));
    } else {
        // Insert after last item — draw at the right edge of the last item
        if (count > 0) {
            itemRect = visualRect(model()->index(count - 1, 0));
            drawAtRightEdge = true;
        } else {
            return;  // No items, nothing to draw
        }
    }

    if (!itemRect.isValid()) {
        return;
    }

    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing, false);

    QPen pen(AppStyle::accentColor(), 3);
    painter.setPen(pen);

    int x = drawAtRightEdge ? itemRect.right() + 1 : itemRect.left() - 1;
    painter.drawLine(x, itemRect.top(), x, itemRect.bottom());
}

int SlideGridView::insertionIndexAt(const QPoint& pos) const
{
    if (!model()) {
        return 0;
    }

    int count = model()->rowCount();
    if (count == 0) {
        return 0;
    }

    // Find the closest insertion gap by comparing cursor X against item centers.
    // For a wrapped grid, we first identify which row the cursor is on, then
    // find the gap within that row.

    // Collect the visual rects of all items
    int bestIndex = count;  // Default: after the last item
    int bestDistance = INT_MAX;
    int bestRowDistance = INT_MAX;   // vertical; 0 if the cursor is in the row

    for (int i = 0; i < count; i++) {
        QRect rect = visualRect(model()->index(i, 0));
        if (!rect.isValid()) {
            continue;
        }

        // Between two rows, the nearer one counts
        const int rowDistance = qMax(0, qMax(rect.top() - pos.y(), pos.y() - rect.bottom()));
        if (rowDistance < bestRowDistance) {
            bestRowDistance = rowDistance;
            bestDistance = INT_MAX;
        }
        if (rowDistance == bestRowDistance) {
            // Distance to the left edge (inserting before this item)
            int distLeft = qAbs(pos.x() - rect.left());
            if (distLeft < bestDistance) {
                bestDistance = distLeft;
                bestIndex = i;
            }

            // Distance to the right edge (inserting after this item)
            int distRight = qAbs(pos.x() - rect.right());
            if (distRight < bestDistance) {
                bestDistance = distRight;
                bestIndex = i + 1;
            }
        }
    }

    // If cursor is below all items, insert at the end
    const QRect lastRect = visualRect(model()->index(count - 1, 0));
    if (lastRect.isValid() && pos.y() > lastRect.bottom())
        return count;

    return bestIndex;
}

} // namespace Clarity
