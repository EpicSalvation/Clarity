// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "Core/SettingsManager.h"
#include "Core/IpcServer.h"
#include <QObject>
#include <QProcess>
#include <QMap>
#include <QDateTime>
#include <QList>
#include <QStringList>

class QTimer;

namespace Clarity {

/**
 * @brief Manages output and confidence display processes
 *
 * Launches display processes as detached OS processes so they survive
 * controller shutdown or crash. Uses IPC "quit" messages for intentional
 * shutdown rather than OS-level process termination.
 */
class ProcessManager : public QObject {
    Q_OBJECT

public:
    explicit ProcessManager(QObject* parent = nullptr);
    ~ProcessManager();

    void setSettingsManager(SettingsManager* settingsManager);
    void setIpcServer(IpcServer* ipcServer);

    bool launchOutput(bool waitForOwnScreen = false);
    bool launchConfidence(bool waitForOwnScreen = false);
    bool launchNdi();

    /**
     * @brief Gracefully stop all running display processes via IPC "quit" message.
     *
     * Only sends IPC quit messages — does NOT use OS-level kill.
     * If a process has no IPC connection, it is left running.
     */
    void quitAll();

    /**
     * @brief Gracefully stop a specific process type via IPC "quit" message.
     * @param clientType The type of client to stop ("output", "confidence", "ndi")
     */
    void quitByType(const QString& clientType);

    /// Call when a display has identified itself over IPC: its launch succeeded
    void displayConnected(const QString& clientType);

    /// Whether a display was launched and hasn't connected yet
    bool isStarting(const QString& clientType) const { return m_starting.contains(clientType); }

    /**
     * @brief Relaunch a display that crashed
     * @param waitForOwnScreen The display had a screen other than the
     *        operator's; see DisplayWindow::waitForOwnScreen()
     * @return false if it wasn't relaunched, in particular because it has
     *         crashed too often lately. Restarting forever would make the
     *         screen flash endlessly if, say, one slide always crashes it.
     */
    bool restartAfterCrash(const QString& clientType, bool waitForOwnScreen = false);

signals:
    /// A display could not be started, or never connected after being started
    void launchFailed(const QString& clientType);

    /// The answer of isStarting() has changed for a display
    void startingChanged();

private:
    bool launch(const QString& clientType, const QStringList& args);
    QString getExecutablePath() const;
    int outputScreen() const;
    static QString screenArgument(const QString& option, int screen);

    // Generous, because a church PC may need a while for the first start
    static constexpr int CONNECT_TIMEOUT_MS = 15000;
    static constexpr int MAX_RESTARTS = 3;
    static constexpr int RESTART_WINDOW_S = 60;

    QMap<QString, qint64> m_pids;  // Maps client type to PID
    QMap<QString, QTimer*> m_starting;          // Launched, but not connected yet
    QMap<QString, QList<QDateTime>> m_restarts; // When each was restarted recently
    SettingsManager* m_settingsManager;
    IpcServer* m_ipcServer;
};

} // namespace Clarity
