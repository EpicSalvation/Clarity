// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SlideGridDelegate.h"
#include "AppStyle.h"
#include "PlaylistDelegate.h"
#include "Core/PresentationModel.h"
#include "Core/SlidePreviewRenderer.h"
#include <QPainter>
#include <QPainterPath>

namespace Clarity {

// Corner radius shared by the thumbnail clip and its indicator borders
static constexpr qreal kCornerRadius = 6.0;

// Below the thumbnail: slide number and section
static constexpr int kCaptionHeight = 22;

// Color palette for section types, derived from the label prefix.
// Duplicated sections share the same label → same color.
static QColor sectionColor(const QString& label)
{
    QString lower = label.toLower();
    if (lower.startsWith("verse"))      return QColor("#3b82f6"); // blue
    if (lower.startsWith("chorus"))     return QColor("#22c55e"); // green
    if (lower.startsWith("bridge"))     return QColor("#f59e0b"); // amber
    if (lower.startsWith("pre-chorus")) return QColor("#a855f7"); // purple
    if (lower.startsWith("tag"))        return QColor("#ec4899"); // pink
    if (lower.startsWith("intro"))      return QColor("#14b8a6"); // teal
    if (lower.startsWith("outro"))      return QColor("#a8a29e"); // stone: red is for what is live
    if (lower.startsWith("ending"))     return QColor("#a8a29e"); // stone
    if (lower.startsWith("interlude"))  return QColor("#8b5cf6"); // violet
    if (lower.startsWith("vamp"))       return QColor("#f97316"); // orange
    return QColor("#6b7280"); // gray fallback
}

SlideGridDelegate::SlideGridDelegate(QObject* parent)
    : QStyledItemDelegate(parent)
    , m_thumbnailSize(280, 157)  // 16:9 aspect ratio
    , m_currentSlideIndex(-1)
    , m_spacing(10)
    , m_redLetterColor("#cc0000")
{
}

void SlideGridDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                               const QModelIndex& index) const
{
    if (!index.isValid()) {
        return;
    }

    painter->save();

    // Get the slide from the model
    QVariant slideVar = index.data(PresentationModel::SlideObjectRole);
    if (!slideVar.isValid() || !slideVar.canConvert<Slide>()) {
        painter->restore();
        return;
    }

    Slide slide = slideVar.value<Slide>();

    // Get the flat index from the source model (works correctly with proxy models)
    QVariant flatIndexVar = index.data(PresentationModel::FlatIndexRole);
    int slideIndex = flatIndexVar.isValid() ? flatIndexVar.toInt() : index.row();

    // Calculate the thumbnail rect centered in the item rect
    QRect itemRect = option.rect;
    QRect thumbnailRect(
        itemRect.left() + (itemRect.width() - m_thumbnailSize.width()) / 2,
        itemRect.top() + m_spacing / 2,
        m_thumbnailSize.width(),
        m_thumbnailSize.height()
    );

    // Check cache for existing thumbnail (keyed by flat index). One made for
    // another screen has the wrong resolution.
    const qreal ratio = painter->device()->devicePixelRatioF();
    QPixmap thumbnail = m_thumbnailCache.value(slideIndex);
    if (thumbnail.isNull() || thumbnail.devicePixelRatio() != ratio) {
        // Render and cache the thumbnail
        SlidePreviewRenderer::RenderOptions renderOptions;
        renderOptions.devicePixelRatio = ratio;
        renderOptions.redLetterColor = m_redLetterColor;

        thumbnail = SlidePreviewRenderer::render(slide, m_thumbnailSize, renderOptions);
        m_thumbnailCache.insert(slideIndex, thumbnail);
    }

    // Draw the thumbnail with rounded corners
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        QPainterPath clip;
        clip.addRoundedRect(thumbnailRect, kCornerRadius, kCornerRadius);
        painter->setClipPath(clip);
        painter->drawPixmap(thumbnailRect, thumbnail);
        painter->restore();
    }

    // Caption: colored mark and name of the song section, and the slide number.
    // Below the thumbnail, because it must not cover the text of the slide.
    QRect caption(thumbnailRect.left() + 2, thumbnailRect.bottom() + 4,
                  thumbnailRect.width() - 4, kCaptionHeight);
    painter->setPen(AppStyle::mutedTextColor());
    const QString number = QString::number(slideIndex + 1);
    painter->drawText(caption, Qt::AlignRight | Qt::AlignVCenter, number);
    caption.setRight(caption.right() - painter->fontMetrics().horizontalAdvance(number) - 8);

    const QString groupLabel = index.data(PresentationModel::GroupLabelRole).toString();
    const int groupIndex = index.data(PresentationModel::GroupIndexRole).toInt();
    if (groupIndex >= 0 && !groupLabel.isEmpty()) {
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(sectionColor(groupLabel));
        painter->drawRoundedRect(QRectF(caption.left(), caption.center().y() - 6, 4, 13), 2, 2);

        // Muted if the section began on an earlier slide
        const QModelIndex previous = index.sibling(index.row() - 1, 0);
        const bool continued = previous.isValid()
            && previous.data(PresentationModel::GroupIndexRole).toInt() == groupIndex
            && previous.data(PresentationModel::GroupLabelRole).toString() == groupLabel;
        painter->setPen(continued ? AppStyle::mutedTextColor()
                                  : option.palette.color(QPalette::Text));
        caption.setLeft(caption.left() + 10);
        painter->drawText(caption, Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(groupLabel, Qt::ElideRight, caption.width()));
    }

    // Draw selection/current indicators on top (rounded to match thumbnail corners)
    bool isSelected = option.state & QStyle::State_Selected;
    bool isCurrentSlide = (slideIndex == m_currentSlideIndex);

    painter->setRenderHint(QPainter::Antialiasing, true);

    // The live slide and the selected slide can be two different ones or the
    // same, so the selection is a ring around the thumbnail that leaves room
    // for the border of the live slide inside it.
    if (isSelected) {
        painter->setPen(QPen(AppStyle::accentColor(), 3));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(thumbnailRect.adjusted(-2, -2, 2, 2), kCornerRadius + 2, kCornerRadius + 2);
    }
    if (isCurrentSlide) {
        // Without an audience it is only the slide that would be shown
        painter->setPen(QPen(m_liveBadgeShown ? LIVE_COLOR : AppStyle::mutedTextColor(), 3));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(thumbnailRect.adjusted(1, 1, -1, -1), kCornerRadius - 1, kCornerRadius - 1);
        if (m_liveBadgeShown)
            drawLiveBadge(painter, thumbnailRect, qBound(16, thumbnailRect.height() / 6, 28));
    } else if (!isSelected) {
        // Hairline outline keeps light slides from bleeding into the canvas
        painter->setPen(QPen(option.palette.color(QPalette::Mid)));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(QRectF(thumbnailRect).adjusted(0.5, 0.5, -0.5, -0.5),
                                 kCornerRadius, kCornerRadius);
    }

    painter->restore();
}

QSize SlideGridDelegate::sizeHint(const QStyleOptionViewItem& option,
                                   const QModelIndex& index) const
{
    Q_UNUSED(option);
    Q_UNUSED(index);

    // Return thumbnail size plus spacing
    return cellSize() - QSize(m_spacing, 0);
}

QSize SlideGridDelegate::cellSize() const
{
    return QSize(m_thumbnailSize.width() + 2 * m_spacing,
                 m_thumbnailSize.height() + m_spacing + kCaptionHeight + 6);
}

void SlideGridDelegate::setThumbnailSize(const QSize& size)
{
    if (m_thumbnailSize != size) {
        m_thumbnailSize = size;
        invalidateCache();
    }
}

void SlideGridDelegate::setCurrentSlideIndex(int index)
{
    if (m_currentSlideIndex != index) {
        int oldIndex = m_currentSlideIndex;
        m_currentSlideIndex = index;

        // We don't need to invalidate cache for current slide changes
        // since the indicator is drawn on top of the cached thumbnail
        Q_UNUSED(oldIndex);
    }
}

void SlideGridDelegate::invalidateCache()
{
    m_thumbnailCache.clear();
}

void SlideGridDelegate::invalidateCacheFor(int index)
{
    m_thumbnailCache.remove(index);
}

void SlideGridDelegate::setRedLetterColor(const QString& color)
{
    if (m_redLetterColor != color) {
        m_redLetterColor = color;
        invalidateCache();  // Re-render thumbnails with new color
    }
}

} // namespace Clarity
