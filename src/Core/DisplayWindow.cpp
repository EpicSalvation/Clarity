// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "DisplayWindow.h"
#include "IpcClient.h"
#include "SleepBlocker.h"
#include <QDebug>
#include <QGuiApplication>
#include <QScreen>

namespace Clarity {

// Plugging in one projector, or waking from sleep, can produce a burst of
// screen events with half-updated geometry. Wait for this much quiet first.
static constexpr int SETTLE_MS = 250;

DisplayWindow::DisplayWindow(QWindow* window, int screenSetting, QObject* parent)
    : QObject(parent)
    , m_window(window)
    , m_setting(screenSetting)
{
    m_settleTimer.setSingleShot(true);
    m_settleTimer.setInterval(SETTLE_MS);
    connect(&m_settleTimer, &QTimer::timeout, this, &DisplayWindow::place);

    const auto placeWhenSettled = qOverload<>(&QTimer::start);
    connect(qGuiApp, &QGuiApplication::primaryScreenChanged, &m_settleTimer, placeWhenSettled);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &DisplayWindow::onScreenRemoved);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen* screen) {
        watchScreen(screen);
        m_settleTimer.start();
    });
    const QList<QScreen*> screens = QGuiApplication::screens();
    for (QScreen* screen : screens)
        watchScreen(screen);
}

void DisplayWindow::watchScreen(QScreen* screen)
{
    // Resolution or arrangement changed: a fullscreen window must follow
    connect(screen, &QScreen::geometryChanged, &m_settleTimer, qOverload<>(&QTimer::start));
}

void DisplayWindow::setIpcClient(IpcClient* client)
{
    connect(client, &IpcClient::messageReceived, this, [this](const QJsonObject& message) {
        const QString type = message["type"].toString();
        if (type == "toggleVisibility") {
            toggleVisibility();
        } else if (type == "toggleFullscreen") {
            toggleFullscreen();
        } else if (type == "setScreen") {
            // Only sent to displays that have to avoid the output's screen
            if (message.contains("avoid"))
                avoidScreenOf(message["avoid"].toInt(AUTOMATIC));
            setScreenSetting(message["screen"].toInt(AUTOMATIC));
        }
    });

    // The control app can't see this window, so tell it whenever something
    // changes, and again whenever it (re)connects.
    const auto report = [this, client] {
        if (!m_started || !client->isConnected())
            return;
        QJsonObject status;
        status["type"] = "screenStatus";
        status["clientType"] = client->clientType();
        status["available"] = available();
        status["visible"] = visible();
        status["ownScreen"] = m_hadOwnScreen;   // see waitForOwnScreen()
        client->sendMessage(status);
    };
    connect(client, &IpcClient::connected, this, report);
    connect(this, &DisplayWindow::statusChanged, client, report);
}

void DisplayWindow::setSleepBlocker(SleepBlocker* blocker)
{
    connect(this, &DisplayWindow::statusChanged, this, [this, blocker] {
        blocker->setActive(visible());
    });
}

void DisplayWindow::avoidScreenOf(int otherSetting)
{
    m_avoidOther = true;
    m_avoidSetting = otherSetting;
}

void DisplayWindow::start()
{
    m_started = true;
    place();
}

int DisplayWindow::chooseScreen(int setting, int screenCount, int primary, int avoid)
{
    if (setting != AUTOMATIC)
        return setting >= 0 && setting < screenCount ? setting : NO_SCREEN;

    for (int i = 0; i < screenCount; ++i) {
        if (i != primary && i != avoid)
            return i;
    }
    return primary;
}

void DisplayWindow::place()
{
    if (!m_started || !m_window)
        return;

    const QList<QScreen*> screens = QGuiApplication::screens();
    const int primary = screens.indexOf(QGuiApplication::primaryScreen());
    const int avoid = m_avoidOther
        ? chooseScreen(m_avoidSetting, screens.size(), primary) : NO_SCREEN;
    int target = chooseScreen(m_setting, screens.size(), primary, avoid);

    if (m_setting == AUTOMATIC && target != NO_SCREEN) {
        // Sharing the operator's screen is fine when there was never another
        // one. But if there was, it has been unplugged in mid-use: covering
        // the controls now is the worst time to do it, so wait for it instead.
        if (target != primary)
            m_hadOwnScreen = true;
        else if (m_hadOwnScreen)
            target = NO_SCREEN;
    }

    m_available = target != NO_SCREEN;
    if (!m_available) {
        qWarning() << "DisplayWindow: Screen not connected, waiting for it. Setting:"
                   << m_setting << "connected screens:" << screens.size();
        m_window->hide();
        m_screen.clear();
    } else {
        QScreen* screen = screens[target];
        // Compare with where we last put it rather than with the window's own
        // geometry, which some platforms report slightly off in fullscreen;
        // re-placing it needlessly would make the live output flicker.
        if (screen != m_screen || screen->geometry() != m_screenGeometry) {
            // A fullscreen window can't reliably be moved while it is showing
            m_window->hide();
            m_window->setScreen(screen);
            m_window->setGeometry(screen->geometry());
            m_screen = screen;
            m_screenGeometry = screen->geometry();
            qDebug() << "DisplayWindow: Using screen" << target << screen->name()
                     << screen->geometry();
        }
        applyVisibility();
    }
    emit statusChanged();
}

void DisplayWindow::applyVisibility()
{
    if (!m_wantVisible || !m_available)
        m_window->hide();
    else if (m_fullscreen)
        m_window->showFullScreen();
    else
        m_window->showNormal();
}

void DisplayWindow::onScreenRemoved(QScreen* screen)
{
    // Hide at once: left alone, the window would be moved to the primary
    // screen, on top of the operator's controls. place() decides what's next.
    if (m_window && screen == m_screen) {
        m_window->hide();
        m_screen.clear();
    }
    m_settleTimer.start();
}

void DisplayWindow::setScreenSetting(int setting)
{
    m_setting = setting;
    m_hadOwnScreen = false;   // a new choice, so past screens don't matter
    place();
}

void DisplayWindow::toggleVisibility()
{
    // With no screen to show on, there is nothing to toggle. Reporting the
    // status again tells the operator why nothing appeared.
    if (m_window && m_available) {
        m_wantVisible = !m_wantVisible;
        applyVisibility();
    }
    emit statusChanged();
}

void DisplayWindow::toggleFullscreen()
{
    m_fullscreen = !m_fullscreen;
    if (visible())
        applyVisibility();
}

} // namespace Clarity
