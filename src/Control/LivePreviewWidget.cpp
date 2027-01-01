// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "LivePreviewWidget.h"
#include "PlaylistDelegate.h"
#include "Core/SlidePreviewRenderer.h"
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>

namespace Clarity {

static constexpr int TITLE_HEIGHT = 20;

LivePreviewWidget::LivePreviewWidget(const QString& title, QWidget* parent)
    : QWidget(parent)
    , m_title(title)
    , m_hasSlide(false)
    , m_active(false)
    , m_cacheValid(false)
{
    // Set a default minimum size maintaining 16:9 aspect ratio
    setMinimumSize(160, 110);  // 160x90 preview + 20 for title
}

int LivePreviewWidget::heightForSlide(int width)
{
    return TITLE_HEIGHT + width * 9 / 16;
}

void LivePreviewWidget::setSlide(const Slide& slide)
{
    m_currentSlide = slide;
    m_hasSlide = true;
    m_cacheValid = false;
    update();
}

void LivePreviewWidget::setRedLetterColor(const QString& color)
{
    m_redLetterColor = color;
    m_cacheValid = false;
    update();
}

void LivePreviewWidget::setActive(bool active)
{
    m_active = active;
    update();
}

void LivePreviewWidget::clear()
{
    m_hasSlide = false;
    m_cacheValid = false;
    update();
}

QSize LivePreviewWidget::sizeHint() const
{
    // Preferred size: 180x120 (16:9 preview + title)
    return QSize(180, 125);
}

QSize LivePreviewWidget::minimumSizeHint() const
{
    return QSize(120, 90);
}

void LivePreviewWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);

    const QRect titleRect(0, 0, width(), TITLE_HEIGHT);
    const QRect area(0, TITLE_HEIGHT, width(), height() - TITLE_HEIGHT);
    QRect previewRect(QPoint(), previewSize());
    previewRect.moveCenter(area.center());
    painter.fillRect(area, Qt::black);

    // Draw title text
    QFont titleFont = font();
    titleFont.setBold(true);
    painter.setFont(titleFont);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter, m_title);

    // Draw preview area
    if (m_hasSlide) {
        // Update cache if needed
        if (!m_cacheValid || m_cachedPreview.devicePixelRatio() != devicePixelRatioF()) {
            updateCachedPreview();
        }

        if (!m_cachedPreview.isNull()) {
            painter.drawPixmap(previewRect.topLeft(), m_cachedPreview);
        }
    } else {
        QFont noSignalFont("Arial", 10);
        painter.setFont(noSignalFont);
        painter.setPen(QColor("#6b7280"));  // Gray text
        painter.drawText(previewRect, Qt::AlignCenter, m_emptyText);
    }

    // Red only while the congregation sees it
    painter.setPen(QPen(m_active ? LIVE_COLOR : palette().color(QPalette::Mid), 3));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(area.adjusted(1, 1, -1, -1));
}

void LivePreviewWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    Q_UNUSED(event);
    emit doubleClicked();
}

void LivePreviewWidget::resizeEvent(QResizeEvent* event)
{
    Q_UNUSED(event);
    m_cacheValid = false;
}

QSize LivePreviewWidget::previewSize() const
{
    return QSize(16, 9).scaled(width(), height() - TITLE_HEIGHT, Qt::KeepAspectRatio);
}

void LivePreviewWidget::updateCachedPreview()
{
    const QSize size = previewSize();
    if (size.isEmpty()) {
        return;
    }

    // Render the preview using the shared renderer
    SlidePreviewRenderer::RenderOptions options;
    options.redLetterColor = m_redLetterColor;
    options.devicePixelRatio = devicePixelRatioF();
    m_cachedPreview = SlidePreviewRenderer::render(m_currentSlide, size, options);
    m_cacheValid = true;
}

} // namespace Clarity
