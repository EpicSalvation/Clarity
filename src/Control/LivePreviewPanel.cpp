// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "LivePreviewPanel.h"
#include "AppStyle.h"
#include "PlaylistDelegate.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QStyle>

namespace Clarity {

static constexpr int PANEL_WIDTH = 230;

LivePreviewPanel::LivePreviewPanel(QWidget* parent)
    : QWidget(parent)
{
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    // None of the buttons may get the keyboard focus: Space would press it
    // instead of showing the next slide.
    const auto newButton = [this](const char* name, const QString& text, const QString& toolTip) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(name);
        button->setToolTip(toolTip);
        button->setFocusPolicy(Qt::NoFocus);
        return button;
    };

    m_outputPreview = new LivePreviewWidget(tr("On Screen"), this);
    m_outputPreview->setObjectName("outputPreview");
    m_outputPreview->setEmptyText(tr("Black"));
    layout->addWidget(m_outputPreview);

    // --- Black, and the less common ways to hide something ---
    m_screenControls = new QWidget(this);
    QHBoxLayout* screenLayout = new QHBoxLayout(m_screenControls);
    screenLayout->setContentsMargins(0, 0, 0, 0);
    screenLayout->setSpacing(6);
    m_blackoutButton = newButton("blackButton", tr("Black"), tr("Black screen on and off (B)"));
    m_blackoutButton->setCheckable(true);
    connect(m_blackoutButton, &QPushButton::clicked, this, &LivePreviewPanel::blackoutClicked);
    screenLayout->addWidget(m_blackoutButton, 1);

    QMenu* moreMenu = new QMenu(this);
    const auto addOverride = [&](const QString& text, const QString& key, auto signal) {
        // The keys are handled by the window, so they are only mentioned here
        QAction* action = moreMenu->addAction(text + "\t" + key);
        action->setCheckable(true);
        connect(action, &QAction::triggered, this, signal);
        return action;
    };
    m_whiteoutAction = addOverride(tr("White Screen"), "W", &LivePreviewPanel::whiteoutClicked);
    m_clearTextAction = addOverride(tr("Hide Text"), "T", &LivePreviewPanel::clearTextClicked);
    m_clearBgAction = addOverride(tr("Hide Background"), "R", &LivePreviewPanel::clearBgClicked);
    m_moreButton = newButton("moreButton", QString(), tr("White screen, hide the text or the background"));
    m_moreButton->setMenu(moreMenu);
    screenLayout->addWidget(m_moreButton, 1);
    updateMoreButton();
    layout->addWidget(m_screenControls);

    m_nextPreview = new LivePreviewWidget(tr("Next"), this);
    m_nextPreview->setObjectName("nextPreview");
    m_nextPreview->setEmptyText(tr("End of presentation"));
    layout->addWidget(m_nextPreview);

    // --- Other displays ---
    QHBoxLayout* displayLayout = new QHBoxLayout();
    displayLayout->setSpacing(6);
    m_stageButton = newButton("stageButton", tr("Stage"),
                              tr("Turn the confidence monitor for the people on stage on and off (C)"));
    m_stageButton->setCheckable(true);
    connect(m_stageButton, &QPushButton::clicked, this, [this] {
        m_stageButton->setChecked(m_confidenceActive);   // it changes when the display does
        emit confidenceClicked();
    });
    displayLayout->addWidget(m_stageButton, 1);
    m_ndiButton = newButton("ndiButton", tr("NDI"), tr("Turn the NDI stream on and off (N)"));
    connect(m_ndiButton, &QPushButton::clicked, this, &LivePreviewPanel::ndiClicked);
    displayLayout->addWidget(m_ndiButton, 1);
    layout->addLayout(displayLayout);

    // --- Timer on the confidence monitor ---
    m_timerControls = new QWidget(this);
    m_timerControls->setObjectName("timerControls");
    QHBoxLayout* timerLayout = new QHBoxLayout(m_timerControls);
    timerLayout->setContentsMargins(0, 0, 0, 0);
    timerLayout->setSpacing(4);
    timerLayout->addWidget(new QLabel(tr("Stage timer"), m_timerControls), 1);
    const auto addTimerButton = [&](const char* name, const QString& icon, const QString& toolTip, auto signal) {
        QPushButton* button = newButton(name, QString(), toolTip);
        button->setIcon(AppStyle::themedIcon(":/icons/" + icon + ".svg"));
        button->setIconSize(QSize(14, 14));
        button->setFixedSize(32, 28);
        connect(button, &QPushButton::clicked, this, signal);
        timerLayout->addWidget(button);
    };
    addTimerButton("timerStartButton", "play", tr("Start timer"), &LivePreviewPanel::timerStartClicked);
    addTimerButton("timerPauseButton", "pause", tr("Pause timer"), &LivePreviewPanel::timerPauseClicked);
    addTimerButton("timerResetButton", "stop", tr("Reset timer"), &LivePreviewPanel::timerResetClicked);
    m_timerControls->hide();
    layout->addWidget(m_timerControls);

    // --- Auto-advance countdown indicator ---
    m_autoAdvanceWidget = new QWidget(this);
    QVBoxLayout* autoAdvanceLayout = new QVBoxLayout(m_autoAdvanceWidget);
    autoAdvanceLayout->setContentsMargins(4, 4, 4, 4);
    autoAdvanceLayout->setSpacing(2);

    m_autoAdvanceLabel = new QLabel(tr("Auto-advance"), m_autoAdvanceWidget);
    m_autoAdvanceLabel->setAlignment(Qt::AlignCenter);
    QFont autoFont = m_autoAdvanceLabel->font();
    autoFont.setPointSize(autoFont.pointSize() - 1);
    m_autoAdvanceLabel->setFont(autoFont);
    autoAdvanceLayout->addWidget(m_autoAdvanceLabel);

    m_autoAdvanceProgress = new QProgressBar(m_autoAdvanceWidget);
    m_autoAdvanceProgress->setRange(0, 100);
    m_autoAdvanceProgress->setValue(0);
    m_autoAdvanceProgress->setTextVisible(false);
    m_autoAdvanceProgress->setFixedHeight(8);
    // Default look comes from the app stylesheet (accent chunk, rounded)
    autoAdvanceLayout->addWidget(m_autoAdvanceProgress);

    m_autoAdvanceWidget->setVisible(false);
    layout->addWidget(m_autoAdvanceWidget);

    // Wire double-click signals from child widgets to panel signals
    connect(m_outputPreview, &LivePreviewWidget::doubleClicked, this, &LivePreviewPanel::outputDoubleClicked);

    // Add stretch to push previews to the top
    layout->addStretch();

    // Set a fixed width for the panel
    setFixedWidth(PANEL_WIDTH);
    for (LivePreviewWidget* preview : {m_outputPreview, m_nextPreview})
        preview->setFixedHeight(LivePreviewWidget::heightForSlide(PANEL_WIDTH));
}

void LivePreviewPanel::setRedLetterColor(const QString& color)
{
    m_outputPreview->setRedLetterColor(color);
    m_nextPreview->setRedLetterColor(color);
}

void LivePreviewPanel::setOutputSlide(const Slide& slide)
{
    m_outputPreview->setSlide(slide);
}

void LivePreviewPanel::setNextSlide(const std::optional<Slide>& slide)
{
    if (slide)
        m_nextPreview->setSlide(*slide);
    else
        m_nextPreview->clear();
}

void LivePreviewPanel::clearOutput()
{
    m_outputPreview->clear();
}

void LivePreviewPanel::setOutputActive(bool active)
{
    m_outputPreview->setActive(active);
}

void LivePreviewPanel::setConfidenceActive(bool active)
{
    m_confidenceActive = active;
    m_stageButton->setChecked(active);
    m_timerControls->setVisible(active);
}

/// Applies the stylesheet again after a property it depends on has changed
static void setStyleProperty(QWidget* widget, const char* name, bool value)
{
    widget->setProperty(name, value);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

void LivePreviewPanel::setNdiActive(bool active)
{
    // Red when streaming, because a livestream is an audience too
    setStyleProperty(m_ndiButton, "live", active);
}

void LivePreviewPanel::setBlackoutActive(bool active)
{
    m_blackoutButton->setChecked(active);
}

void LivePreviewPanel::setWhiteoutActive(bool active)
{
    m_whiteoutAction->setChecked(active);
    updateMoreButton();
}

void LivePreviewPanel::setClearTextActive(bool active)
{
    m_clearTextAction->setChecked(active);
    updateMoreButton();
}

void LivePreviewPanel::setClearBgActive(bool active)
{
    m_clearBgAction->setChecked(active);
    updateMoreButton();
}

void LivePreviewPanel::updateMoreButton()
{
    // Says what is hidden, or nobody would know why the screen is white
    const QString active = m_whiteoutAction->isChecked() ? tr("White")
        : m_clearTextAction->isChecked() ? tr("No Text")
        : m_clearBgAction->isChecked() ? tr("No Backgr.") : QString();
    m_moreButton->setText(active.isEmpty() ? tr("More") : active);
    setStyleProperty(m_moreButton, "primary", !active.isEmpty());
}

void LivePreviewPanel::setAutoAdvanceCountdown(int seconds, int total)
{
    if (seconds <= 0 || total <= 0) {
        m_autoAdvanceLabel->setText(tr("Auto-advance"));
        m_autoAdvanceProgress->setValue(0);
        return;
    }

    m_autoAdvanceLabel->setText(tr("Auto-advance: %1s").arg(seconds));

    // Progress goes from 0 (full time remaining) to 100 (expired)
    int elapsed = total - seconds;
    int percent = (total > 0) ? qBound(0, (elapsed * 100) / total, 100) : 0;
    m_autoAdvanceProgress->setValue(percent);
}

void LivePreviewPanel::setAutoAdvanceActive(bool active)
{
    m_autoAdvanceWidget->setVisible(active);
}

void LivePreviewPanel::setAutoAdvancePaused(bool paused)
{
    if (paused) {
        // Amber chunk signals the paused state; theme QSS supplies the rest
        m_autoAdvanceProgress->setStyleSheet(
            QString("QProgressBar::chunk { background: %1; border-radius: 4px; }")
                .arg(AppStyle::warningColor().name())
        );
        // Append "(paused)" to label if not already there
        QString text = m_autoAdvanceLabel->text();
        if (!text.contains(tr("paused"))) {
            m_autoAdvanceLabel->setText(text + tr(" (paused)"));
        }
    } else {
        m_autoAdvanceProgress->setStyleSheet(QString());  // back to theme default
    }
}

} // namespace Clarity
