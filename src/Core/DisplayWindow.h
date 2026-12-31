// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QScreen>
#include <QTimer>
#include <QWindow>

namespace Clarity {

class IpcClient;
class SleepBlocker;

/**
 * @brief Puts a display's fullscreen window on the right screen and keeps it there
 *
 * Used by both the output display and the confidence monitor.
 *
 * WHY THIS EXISTS: the window used to be placed once, at launch. If its screen
 * was missing, or was unplugged later, the slides went fullscreen over the
 * operator's own monitor, hiding the controls in the middle of a service, and
 * nothing moved them back when the projector returned.
 *
 * WHAT IT DOES: when the window's screen is not connected, the window is hidden
 * and available() is false, so the control app can say so. When the screen
 * comes back, the window reappears on it.
 *
 * THE SCREEN SETTING is either a screen index or AUTOMATIC, meaning "the screen
 * the operator is not using": the first one that isn't the primary screen. With
 * only one screen connected at launch, AUTOMATIC uses that one, so that Clarity
 * can still be tried out on a laptop.
 */
class DisplayWindow : public QObject {
    Q_OBJECT

public:
    static constexpr int AUTOMATIC = -1;
    static constexpr int NO_SCREEN = -1;

    /**
     * @param window The window to manage; not owned
     * @param screenSetting Screen index, or AUTOMATIC
     */
    DisplayWindow(QWindow* window, int screenSetting, QObject* parent = nullptr);

    /**
     * @brief Keep AUTOMATIC off the screen used by another display
     * @param otherSetting That display's own screen setting
     *
     * Without this, an automatic confidence monitor would cover the output.
     */
    void avoidScreenOf(int otherSetting);

    /**
     * @brief Make AUTOMATIC wait for a non-primary screen from the start
     *
     * For a display restarted after a crash. Its predecessor had a screen of
     * its own, so if that is gone now, it was unplugged; this process couldn't
     * know that, and would cover the operator's screen. Call before start().
     */
    void waitForOwnScreen() { m_hadOwnScreen = true; }

    /**
     * @brief Obey the control app's window commands and report back to it
     *
     * Handles "toggleVisibility", "toggleFullscreen" and "setScreen", and sends
     * "screenStatus" whenever the window's situation changes.
     */
    void setIpcClient(IpcClient* client);

    /**
     * @brief Keep the computer awake while this window is showing
     *
     * Not while it is hidden: an output left running in the background
     * shouldn't keep the computer on all week. Call before start().
     */
    void setSleepBlocker(SleepBlocker* blocker);

    /// Place the window and show it. Call once, when the window is ready.
    void start();

    /// Whether the screen this window belongs on is connected
    bool available() const { return m_available; }

    /// Whether the window is showing
    bool visible() const { return m_window && m_window->isVisible(); }

    /**
     * @brief Choose a screen; the rules behind the class description
     * @param setting Screen index, or AUTOMATIC
     * @param screenCount Number of connected screens
     * @param primary Index of the primary (operator's) screen
     * @param avoid Index of a screen AUTOMATIC should leave free, or NO_SCREEN
     * @return Screen index, or NO_SCREEN if the requested one isn't connected
     */
    static int chooseScreen(int setting, int screenCount, int primary, int avoid = NO_SCREEN);

public slots:
    void setScreenSetting(int setting);
    void toggleVisibility();
    void toggleFullscreen();

signals:
    /// available() or visible() may have changed
    void statusChanged();

private:
    void place();            ///< Move to the right screen, or hide if there is none
    void applyVisibility();  ///< Make the window match what was asked for
    void onScreenRemoved(QScreen* screen);
    void watchScreen(QScreen* screen);

    QPointer<QWindow> m_window;
    int m_setting;
    int m_avoidSetting = AUTOMATIC;
    bool m_avoidOther = false;
    bool m_started = false;
    bool m_available = false;
    bool m_wantVisible = true;       ///< What the operator asked for
    bool m_fullscreen = true;
    bool m_hadOwnScreen = false;     ///< AUTOMATIC has used a non-primary screen
    QPointer<QScreen> m_screen;      ///< Where the window was last placed
    QRect m_screenGeometry;          ///< That screen's geometry at the time
    QTimer m_settleTimer;
};

} // namespace Clarity
