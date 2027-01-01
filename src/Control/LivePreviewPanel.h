// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "Core/Slide.h"
#include "LivePreviewWidget.h"
#include <QWidget>
#include <QPushButton>
#include <QLabel>
#include <QProgressBar>
#include <optional>

namespace Clarity {

/**
 * @brief Right side of the control window: what is on screen, what comes next,
 * and the controls for it.
 */
class LivePreviewPanel : public QWidget {
    Q_OBJECT

public:
    explicit LivePreviewPanel(QWidget* parent = nullptr);

    void setRedLetterColor(const QString& color);

    void setOutputSlide(const Slide& slide);
    void clearOutput();   ///< The screen is black
    void setNextSlide(const std::optional<Slide>& slide);   ///< None at the end

    void setOutputActive(bool active);       ///< The congregation sees the output: red border
    void setConfidenceActive(bool active);   ///< Also shows the timer buttons
    void setNdiActive(bool active);

    void setBlackoutActive(bool active);
    void setWhiteoutActive(bool active);
    void setClearTextActive(bool active);
    void setClearBgActive(bool active);

    void setAutoAdvanceCountdown(int seconds, int total);
    void setAutoAdvanceActive(bool active);
    void setAutoAdvancePaused(bool paused);

    // For the welcome tour
    QWidget* screenControls() const { return m_screenControls; }
    LivePreviewWidget* outputPreviewWidget() const { return m_outputPreview; }

signals:
    void outputDoubleClicked();
    void confidenceClicked();
    void blackoutClicked();
    void whiteoutClicked();
    void clearTextClicked();
    void clearBgClicked();
    void ndiClicked();
    void timerStartClicked();
    void timerPauseClicked();
    void timerResetClicked();

private:
    void updateMoreButton();

    LivePreviewWidget* m_outputPreview;
    LivePreviewWidget* m_nextPreview;
    QWidget* m_screenControls;
    QPushButton* m_blackoutButton;
    QPushButton* m_moreButton;
    QAction* m_whiteoutAction;
    QAction* m_clearTextAction;
    QAction* m_clearBgAction;
    QPushButton* m_stageButton;
    bool m_confidenceActive = false;
    QPushButton* m_ndiButton;
    QWidget* m_timerControls;

    QWidget* m_autoAdvanceWidget;
    QLabel* m_autoAdvanceLabel;
    QProgressBar* m_autoAdvanceProgress;
};

} // namespace Clarity
